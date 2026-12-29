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
 * TMapPainter draws the 2D map's rooms, exits, doors and labels onto any
 * QPainter, with no widget behind it, so an app built on mudlet_core alone can
 * draw the map itself.
 *
 * Why not a spec: Lua has no way to hand the painter a QPainter of its own, or
 * to read back a pixel it drew.
 *
 * Run with: ctest -R MapPainterTest -V
 */

#include <QFutureWatcher>
#include <QImage>
#include <QPainter>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QtTest/QtTest>

#include <memory>
#include <numbers>
#include <optional>

#include "ExitAppearance.h"
#include "Host.h"
#include "HostManager.h"
#include "MudletApp.h"
#include "MudletInstanceCoordinator.h"
#include "PortableModeTestHelper.h"
#include "RoomAppearance.h"
#include "TArea.h"
#include "TMap.h"
#include "TMapLabel.h"
#include "TMapPainter.h"
#include "TRoom.h"
#include "T2DMap.h"
#include "TNullMapView.h"
#include "TRoomDB.h"
#include "mapInfoContributorManager.h"
#include "mudlet.h"
#if defined(INCLUDE_3DMAPPER)
#include "glwidget.h"

#include <QOpenGLContext>
#endif

#include "GroupedTest.h"

class MapPainterTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;
    Host* mpHost = nullptr;
    int mAreaId = 0;
    const QString mProfileName = qsl("MapPainter-Test");

    static constexpr int scmWestRoom = 1;
    static constexpr int scmEastRoom = 2;
    static constexpr int scmRedEnvironment = 301;
    static constexpr int scmBlueEnvironment = 302;
    static constexpr int scmImageWidth = 400;
    static constexpr int scmImageHeight = 300;
    static constexpr float scmRoomPixels = 40.0f;
    // Where map (0, 0) lands; map y grows upwards, image y downwards
    static constexpr int scmOriginX = 100;
    static constexpr int scmOriginY = 150;

    static QColor lineColour() { return QColor(0, 255, 128); }

    TMap* map() const { return mpHost->mpMap.data(); }
    TRoomDB* roomDB() const { return mpHost->mpMap->mpRoomDB.get(); }

    static QPointF onImage(const QPointF& mapPoint) { return QPointF(scmOriginX + mapPoint.x() * scmRoomPixels, scmOriginY - mapPoint.y() * scmRoomPixels); }

    void deleteProfileDirectory() const
    {
        QDir dir(MudletApp::getMudletPath(enums::profileHomePath, mProfileName));
        if (dir.exists()) {
            dir.removeRecursively();
        }
    }

    TMapPainter::View view() const
    {
        TMapPainter::View view;
        view.mpMap = map();
        view.mpHost = mpHost;
        view.mSize = QSize(scmImageWidth, scmImageHeight);
        view.mRoomWidth = scmRoomPixels;
        view.mRoomHeight = scmRoomPixels;
        view.mRX = scmOriginX;
        view.mRY = scmOriginY;
        view.mAreaID = mAreaId;
        // Unblended pixels hold exactly the colour they were drawn in
        view.mMapperUseAntiAlias = false;
        return view;
    }

    static qreal distanceTo(const QLineF& segment, const QPointF& point)
    {
        const QPointF along = segment.p2() - segment.p1();
        const qreal lengthSquared = QPointF::dotProduct(along, along);
        const qreal t = lengthSquared > 0 ? std::clamp(QPointF::dotProduct(point - segment.p1(), along) / lengthSquared, 0.0, 1.0) : 0.0;
        return QLineF(point, segment.p1() + t * along).length();
    }

    // The image an export wrote, once the save it handed to a pool thread has reported back to its owner
    static QImage exported(const QObject* pSaveOwner, const QString& filePath)
    {
        if (!QTest::qWaitFor(
                    [pSaveOwner]() {
                        return pSaveOwner->findChildren<QFutureWatcherBase*>(QString(), Qt::FindDirectChildrenOnly).isEmpty();
                    },
                    10000)) {
            return QImage();
        }
        return QImage(filePath).convertToFormat(QImage::Format_ARGB32);
    }

    static bool holds(const QImage& image, const QColor& colour)
    {
        for (int y = 0; y < image.height(); ++y) {
            for (int x = 0; x < image.width(); ++x) {
                if (image.pixelColor(x, y) == colour) {
                    return true;
                }
            }
        }
        return false;
    }

    static QImage blankImage()
    {
        QImage image(scmImageWidth, scmImageHeight, QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::black);
        return image;
    }

    static QString saved(const QImage& image, const QString& name)
    {
        const QString path = qsl("%1/MapPainterTest-%2.png").arg(QDir::tempPath(), name);
        return image.save(path) ? qsl("The image is at %1").arg(path) : qsl("The image could not be saved to %1").arg(path);
    }

    static constexpr int scmPlayerMarkerStyle = 3;
    static QColor markerColour() { return QColor(255, 128, 0); }
    static QColor infoBoxColour() { return QColor(0, 128, 128); }
    // Centred on the west room at the area's zoom of 7.5, a map unit is 40 pixels across the 400 by 300 view
    static constexpr qreal scmViewZoom = 7.5;
    static QPoint westCentreInView() { return QPoint(200, 150); }
    static QPoint eastCentreInView() { return QPoint(280, 150); }

    // The player in the west room, drawn as a solid marker, and the settings T2DMap::init() takes from the profile
    void setUpPlayerView()
    {
        map()->mRoomIdHash[map()->mProfileName] = scmWestRoom;
        map()->mPlayerRoomStyle = scmPlayerMarkerStyle;
        map()->mPlayerRoomInnerDiameterPercentage = 0;
        map()->mPlayerRoomInnerColor = markerColour();
        map()->mPlayerRoomOuterColor = markerColour();
        roomDB()->getArea(mAreaId)->set2DMapZoom(scmViewZoom);
        mpHost->mMapperUseAntiAlias = false;
        mpHost->mMapperCenterSmallAreas = false;
        mpHost->mMapInfoBg = infoBoxColour();
    }

    TMapPainter::View playerView() const
    {
        TMapPainter::View view;
        view.mpMap = map();
        view.mpHost = mpHost;
        view.mSize = QSize(scmImageWidth, scmImageHeight);
        view.eSize = mpHost->mLineSize;
        view.mBSize = mpHost->mRoomBorderSize;
        view.rSize = mpHost->mRoomSize;
        view.mMapperUseAntiAlias = mpHost->mMapperUseAntiAlias;
        view.mLargeAreaExitArrows = mpHost->getLargeAreaExitArrows();
        view.mPlayerRoomColorGradientStops =
                RoomAppearance::playerRoomStops(map()->mPlayerRoomStyle, map()->mPlayerRoomInnerDiameterPercentage, map()->mPlayerRoomInnerColor, map()->mPlayerRoomOuterColor);
        return view;
    }

    static QImage paintedView(TMapPainter& painter, const TMapPainter::View& view, TMapPainter::PaintResult& result)
    {
        QImage image = blankImage();
        QPainter imagePainter(&image);
        painter.paintView(imagePainter, view, result);
        return image;
    }

    static QImage paintedView(TMapPainter& painter, const TMapPainter::View& view, TMapPainter::PaintResult& result, const qreal devicePixelRatio)
    {
        QImage image(qRound(scmImageWidth * devicePixelRatio), qRound(scmImageHeight * devicePixelRatio), QImage::Format_ARGB32_Premultiplied);
        image.setDevicePixelRatio(devicePixelRatio);
        image.fill(Qt::black);
        QPainter imagePainter(&image);
        painter.paintView(imagePainter, view, result);
        return image;
    }

    // The bounding box, in device pixels, of where two images of the same size differ
    static QRect differingPixels(const QImage& a, const QImage& b)
    {
        QRect box;
        for (int y = 0; y < a.height(); ++y) {
            for (int x = 0; x < a.width(); ++x) {
                if (a.pixel(x, y) != b.pixel(x, y)) {
                    box |= QRect(x, y, 1, 1);
                }
            }
        }
        return box;
    }

    // A symbol drawn at 1x and scaled up 2x without smoothing is made of 2 by 2 blocks of one colour
    static bool hasDetailFinerThanTwoDevicePixels(const QImage& image, const QRect& area)
    {
        for (int y = area.top() & ~1; y + 1 < image.height() && y <= area.bottom(); y += 2) {
            for (int x = area.left() & ~1; x + 1 < image.width() && x <= area.right(); x += 2) {
                const QRgb corner = image.pixel(x, y);
                if (image.pixel(x + 1, y) != corner || image.pixel(x, y + 1) != corner || image.pixel(x + 1, y + 1) != corner) {
                    return true;
                }
            }
        }
        return false;
    }

    // Where the east room's symbol lands in a fresh painter's view at a pixel ratio
    QRect eastSymbolPixels(const qreal devicePixelRatio)
    {
        TRoom* pRoom = roomDB()->getRoom(scmEastRoom);
        TMapPainter::PaintResult result;
        pRoom->mSymbol = qsl("W");
        TMapPainter withSymbol;
        const QImage symbol = paintedView(withSymbol, playerView(), result, devicePixelRatio);
        pRoom->mSymbol.clear();
        TMapPainter withoutSymbol;
        const QImage blank = paintedView(withoutSymbol, playerView(), result, devicePixelRatio);
        return differingPixels(symbol, blank);
    }

    // An info box line from a contributor of the test's own, which counts its calls and keeps what it was asked about
    struct InfoBoxCalls
    {
        int count = 0;
        int roomId = 0;
        int selectionSize = 0;
        int displayAreaId = 0;
    };
    std::shared_ptr<InfoBoxCalls> showInfoBox()
    {
        auto calls = std::make_shared<InfoBoxCalls>();
        map()->mMapInfoContributorManager->registerContributor(qsl("MapPainterTest"), [calls](int roomID, int selectionSize, int, int displayAreaId, QColor&) {
            ++calls->count;
            calls->roomId = roomID;
            calls->selectionSize = selectionSize;
            calls->displayAreaId = displayAreaId;
            return MapInfoProperties{false, false, qsl("Painted by the test"), QColor(Qt::white)};
        });
        mpHost->mMapInfoContributors = {qsl("MapPainterTest")};
        return calls;
    }

    void hideInfoBox()
    {
        map()->mMapInfoContributorManager->removeContributor(qsl("MapPainterTest"));
        mpHost->mMapInfoContributors.clear();
    }

    // What both the painter and the mapper widget must show of the view: the player's marker on the west room,
    // the east room, and the info box's background above its first line
    static QString probeFailure(const QImage& image)
    {
        if (image.pixelColor(westCentreInView()) != markerColour()) {
            return qsl("the player's marker is %1").arg(image.pixelColor(westCentreInView()).name());
        }
        if (image.pixelColor(eastCentreInView()) != QColor(Qt::blue)) {
            return qsl("the east room is %1").arg(image.pixelColor(eastCentreInView()).name());
        }
        if (image.pixelColor(12, 12) != infoBoxColour()) {
            return qsl("the info box corner is %1").arg(image.pixelColor(12, 12).name());
        }
        return QString();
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

        mudlet::start();
        mudlet::self()->setupConfig();
        QCOMPARE(MudletApp::getMudletPath(enums::mainPath), qsl("%1/mudlet").arg(mConfigDir.path()));
        mudlet::self()->takeOwnershipOfInstanceCoordinator(std::make_unique<MudletInstanceCoordinator>("MudletInstanceCoordinator"));
        mudlet::self()->init();
        mudlet::self()->setStorePasswordsSecurely(false);
        deleteProfileDirectory();

        auto* hostManager = HostManager::self();
        QVERIFY2(hostManager->addHost(mProfileName, qsl("23"), QString(), QString()), "failed to create the Host");
        mpHost = hostManager->getHost(mProfileName);
        QVERIFY(mpHost);
        QVERIFY(map());
    }

    void cleanupTestCase()
    {
        mpHost = nullptr;
        if (mudlet::self()) {
            deleteProfileDirectory();
            delete mudlet::self();
        }
        mSavedXdg.isNull() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", mSavedXdg);
    }

    // Two rooms two map units apart on one level, joined both ways, the west one in red and the east one in blue
    void init()
    {
        map()->mapClear();
        mAreaId = roomDB()->addArea(qsl("Painted area"));
        QVERIFY(mAreaId > 0);
        for (const auto& [roomId, x, environment] : {std::tuple{scmWestRoom, 0, scmRedEnvironment}, std::tuple{scmEastRoom, 2, scmBlueEnvironment}}) {
            QVERIFY(map()->addRoom(roomId));
            QVERIFY(map()->setRoomArea(roomId, mAreaId));
            QVERIFY(map()->setRoomCoordinates(roomId, x, 0, 0));
            roomDB()->getRoom(roomId)->environment = environment;
        }
        QVERIFY(map()->setExit(scmWestRoom, scmEastRoom, DIR_EAST));
        QVERIFY(map()->setExit(scmEastRoom, scmWestRoom, DIR_WEST));
        map()->mCustomEnvColors[scmRedEnvironment] = QColor(Qt::red);
        map()->mCustomEnvColors[scmBlueEnvironment] = QColor(Qt::blue);
        mpHost->mMapperShowRoomBorders = false;
    }

    // A room with a special exit has a white dot on its top right corner: on a round room where its edge crosses the
    // diagonal, so it stays on the room; and none with the markers turned off
    void aSpecialExitIsADotOnTheRoomsCorner()
    {
        TRoom* pRoom = roomDB()->getRoom(scmWestRoom);
        QVERIFY(pRoom);
        pRoom->setSpecialExit(scmEastRoom, qsl("climb tree"));
        const bool savedMarkers = mpHost->mMapperShowSpecialExitMarkers;
        auto restore = qScopeGuard([this, savedMarkers]() {
            mpHost->mMapperShowSpecialExitMarkers = savedMarkers;
        });
        const auto drawn = [&](const bool round) {
            TMapPainter::View roomView = view();
            roomView.mBubbleMode = round;
            TMapPainter painter;
            painter.setView(roomView);
            QImage image = blankImage();
            QPainter imagePainter(&image);
            QFont roomIdFont;
            QFont roomNameFont;
            QPen pen;
            const QPointF centre = onImage(QPointF(0, 0));
            painter.drawRoom(imagePainter, roomIdFont, roomNameFont, pen, pRoom, false, false, false, -1, centre.x(), centre.y(), false);
            return image;
        };
        // Half the default rSize of 0.5 is a quarter of the cell from the centre to the room's edge
        const qreal halfRoom = scmRoomPixels / 4.0;
        const QPointF centre = onImage(QPointF(0, 0));
        const QPoint squareCorner = (centre + QPointF(halfRoom, -halfRoom)).toPoint();
        const QPoint roundCorner = (centre + QPointF(halfRoom, -halfRoom) / std::numbers::sqrt2).toPoint();

        mpHost->mMapperShowSpecialExitMarkers = true;
        const QImage square = drawn(false);
        QVERIFY2(square.pixelColor(squareCorner) == QColor(Qt::white), qPrintable(saved(square, qsl("special-exit-square"))));
        const QImage round = drawn(true);
        QVERIFY2(round.pixelColor(roundCorner) == QColor(Qt::white), qPrintable(saved(round, qsl("special-exit-round"))));
        // Off the circle, where the square room's corner would be
        QVERIFY2(round.pixelColor(squareCorner) != QColor(Qt::white), qPrintable(saved(round, qsl("special-exit-round"))));

        mpHost->mMapperShowSpecialExitMarkers = false;
        const QImage off = drawn(false);
        QVERIFY2(off.pixelColor(squareCorner) != QColor(Qt::white), qPrintable(saved(off, qsl("special-exit-off"))));
    }

    // A custom line already shows its special exit, so a room whose every special exit has one gets no dot; grid mode
    // draws no exit lines, so there the dot stays
    void aSpecialExitWithACustomLineNeedsNoDot()
    {
        TRoom* pRoom = roomDB()->getRoom(scmWestRoom);
        QVERIFY(pRoom);
        pRoom->setSpecialExit(scmEastRoom, qsl("climb tree"));
        pRoom->setSpecialExit(scmEastRoom, qsl("swim"));
        const bool savedMarkers = mpHost->mMapperShowSpecialExitMarkers;
        auto restore = qScopeGuard([this, savedMarkers]() {
            mpHost->mMapperShowSpecialExitMarkers = savedMarkers;
        });
        mpHost->mMapperShowSpecialExitMarkers = true;
        const QPointF centre = onImage(QPointF(0, 0));
        const auto drawn = [&](const bool gridMode) {
            TMapPainter painter;
            painter.setView(view());
            QImage image = blankImage();
            {
                QPainter imagePainter(&image);
                QFont roomIdFont;
                QFont roomNameFont;
                QPen pen;
                painter.drawRoom(imagePainter, roomIdFont, roomNameFont, pen, pRoom, gridMode, false, false, -1, centre.x(), centre.y(), false);
            }
            return image;
        };
        // Where the dot sits differs between the modes, and nothing else drawn here is white
        const auto hasDot = [](const QImage& image) {
            for (int y = 0; y < image.height(); ++y) {
                for (int x = 0; x < image.width(); ++x) {
                    if (image.pixelColor(x, y) == QColor(Qt::white)) {
                        return true;
                    }
                }
            }
            return false;
        };
        const QList<QPointF> line{QPointF(1, 1)};

        pRoom->customLines[qsl("climb tree")] = line;
        const QImage oneLined = drawn(false);
        QVERIFY2(hasDot(oneLined), qPrintable(saved(oneLined, qsl("special-exit-one-lined"))));

        pRoom->customLines[qsl("swim")] = line;
        const QImage allLined = drawn(false);
        QVERIFY2(!hasDot(allLined), qPrintable(saved(allLined, qsl("special-exit-all-lined"))));
        const QImage allLinedGrid = drawn(true);
        QVERIFY2(hasDot(allLinedGrid), qPrintable(saved(allLinedGrid, qsl("special-exit-all-lined-grid"))));

        // A line with no points draws nothing
        pRoom->customLines[qsl("swim")] = {};
        const QImage emptyLine = drawn(false);
        QVERIFY2(hasDot(emptyLine), qPrintable(saved(emptyLine, qsl("special-exit-empty-line"))));

        // Nor does one that never leaves the room, as addCustomLine() makes to a room straight above or below
        pRoom->customLines[qsl("swim")] = {QPointF(pRoom->x(), pRoom->y())};
        const QImage pointLine = drawn(false);
        QVERIFY2(hasDot(pointLine), qPrintable(saved(pointLine, qsl("special-exit-point-line"))));
        // Or one drawn by hand, off the grid, that stays within the room's own cell
        pRoom->customLines[qsl("swim")] = {QPointF(pRoom->x() + 0.2, pRoom->y() - 0.2)};
        const QImage inCellLine = drawn(false);
        QVERIFY2(hasDot(inCellLine), qPrintable(saved(inCellLine, qsl("special-exit-in-cell-line"))));
    }

    // A special exit can be named like a normal one; where the room has that normal exit as well, a custom line by the
    // name is the normal exit's and shows nothing of the special one
    void aSpecialExitNamedLikeANormalExitKeepsItsDot()
    {
        TRoom* pRoom = roomDB()->getRoom(scmWestRoom);
        QVERIFY(pRoom);
        // The west room already has its normal exit east
        pRoom->setSpecialExit(scmEastRoom, qsl("e"));
        pRoom->customLines[qsl("e")] = {QPointF(1, 1)};
        const bool savedMarkers = mpHost->mMapperShowSpecialExitMarkers;
        auto restore = qScopeGuard([this, savedMarkers]() {
            mpHost->mMapperShowSpecialExitMarkers = savedMarkers;
        });
        mpHost->mMapperShowSpecialExitMarkers = true;
        const QPointF centre = onImage(QPointF(0, 0));
        const auto drawn = [&]() {
            TMapPainter painter;
            painter.setView(view());
            QImage image = blankImage();
            {
                QPainter imagePainter(&image);
                QFont roomIdFont;
                QFont roomNameFont;
                QPen pen;
                painter.drawRoom(imagePainter, roomIdFont, roomNameFont, pen, pRoom, false, false, false, -1, centre.x(), centre.y(), false);
            }
            return image;
        };
        // Nothing else drawn here is white
        const auto hasDot = [](const QImage& image) {
            for (int y = 0; y < image.height(); ++y) {
                for (int x = 0; x < image.width(); ++x) {
                    if (image.pixelColor(x, y) == QColor(Qt::white)) {
                        return true;
                    }
                }
            }
            return false;
        };

        const QImage withNormalExit = drawn();
        QVERIFY2(hasDot(withNormalExit), qPrintable(saved(withNormalExit, qsl("special-exit-named-like-a-normal-one"))));

        // Without the normal exit the line is the special exit's, and shows it; removing the exit took the line with it
        QVERIFY(map()->setExit(scmWestRoom, -1, DIR_EAST));
        QCOMPARE(pRoom->getExit(DIR_EAST), -1);
        pRoom->customLines[qsl("e")] = {QPointF(1, 1)};
        const QImage withoutNormalExit = drawn();
        QVERIFY2(!hasDot(withoutNormalExit), qPrintable(saved(withoutNormalExit, qsl("special-exit-named-like-a-normal-one-alone"))));
    }

    // A round room in grid mode fills its cell, the player's drawn by drawRoom() as much as the rest drawn in bulk, so
    // its dot is where drawGridModeRooms() puts the others'
    void aRoundGridRoomsSpecialExitDotIsWhereItsNeighboursIs()
    {
        TRoom* pRoom = roomDB()->getRoom(scmWestRoom);
        QVERIFY(pRoom);
        pRoom->setSpecialExit(scmEastRoom, qsl("climb tree"));
        const bool savedMarkers = mpHost->mMapperShowSpecialExitMarkers;
        auto restore = qScopeGuard([this, savedMarkers]() {
            mpHost->mMapperShowSpecialExitMarkers = savedMarkers;
        });
        mpHost->mMapperShowSpecialExitMarkers = true;
        TMapPainter::View roomView = view();
        roomView.mBubbleMode = true;
        TMapPainter painter;
        painter.setView(roomView);
        const QPointF centre = onImage(QPointF(0, 0));
        QImage image = blankImage();
        {
            QPainter imagePainter(&image);
            QFont roomIdFont;
            QFont roomNameFont;
            QPen pen;
            painter.drawRoom(imagePainter, roomIdFont, roomNameFont, pen, pRoom, true, false, false, -1, centre.x(), centre.y(), false);
        }
        QImage neighbours = blankImage();
        {
            QPainter imagePainter(&neighbours);
            ExitAppearance::paintSpecialExitMarker(imagePainter, centre.x(), centre.y(), scmRoomPixels, scmRoomPixels, 0.0, true);
        }
        // The dot is a few pixels across, so where it is centred tells more than whether one pixel is white
        const auto dotCentre = [](const QImage& dotImage) {
            QPointF sum;
            int whitePixels = 0;
            for (int y = 0; y < dotImage.height(); ++y) {
                for (int x = 0; x < dotImage.width(); ++x) {
                    if (dotImage.pixelColor(x, y) == QColor(Qt::white)) {
                        sum += QPointF(x + 0.5, y + 0.5);
                        ++whitePixels;
                    }
                }
            }
            return whitePixels > 0 ? std::optional<QPointF>(sum / whitePixels) : std::nullopt;
        };
        const auto drawn = dotCentre(image);
        const auto expected = dotCentre(neighbours);
        QVERIFY2(drawn.has_value(), qPrintable(saved(image, qsl("special-exit-round-grid"))));
        QVERIFY(expected.has_value());
        QVERIFY2(QLineF(*drawn, *expected).length() < 1.0,
                 qPrintable(qsl("the dot is centred at %1,%2, not at %3,%4 as on its neighbours: %5")
                                    .arg(drawn->x())
                                    .arg(drawn->y())
                                    .arg(expected->x())
                                    .arg(expected->y())
                                    .arg(saved(image, qsl("special-exit-round-grid")))));
    }

    // A room fills rSize of its cell, centred on its coordinates, in its environment's colour
    void aRoomIsFilledWithItsEnvironmentColour()
    {
        TMapPainter painter;
        painter.setView(view());
        QImage image = blankImage();
        {
            QPainter imagePainter(&image);
            QFont roomIdFont;
            QFont roomNameFont;
            QPen pen;
            for (const int roomId : {scmWestRoom, scmEastRoom}) {
                TRoom* pRoom = roomDB()->getRoom(roomId);
                const QPointF centre = onImage(QPointF(pRoom->x(), pRoom->y()));
                painter.drawRoom(imagePainter, roomIdFont, roomNameFont, pen, pRoom, false, false, false, -1, centre.x(), centre.y(), false);
            }
        }

        const QPoint westCentre = onImage(QPointF(0, 0)).toPoint();
        const QPoint eastCentre = onImage(QPointF(2, 0)).toPoint();
        QVERIFY2(image.pixelColor(westCentre) == QColor(Qt::red), qPrintable(saved(image, qsl("rooms"))));
        QVERIFY2(image.pixelColor(eastCentre) == QColor(Qt::blue), qPrintable(saved(image, qsl("rooms"))));
        // Half the default rSize of 0.5 is a quarter of the cell either side of the centre
        const int quarterCell = qRound(scmRoomPixels / 4);
        QVERIFY2(image.pixelColor(westCentre + QPoint(quarterCell - 2, 0)) == QColor(Qt::red), qPrintable(saved(image, qsl("rooms"))));
        QVERIFY2(image.pixelColor(westCentre + QPoint(quarterCell + 2, 0)) == QColor(Qt::black), qPrintable(saved(image, qsl("rooms"))));
    }

    // A pixel reads back as the map coordinates a room there is drawn at, and nothing before rooms are laid out
    void aPixelReadsBackAsTheMapCoordinatesDrawnThere()
    {
        const TMapPainter::View laidOut = view();
        for (const QPointF& mapPoint : {QPointF(0, 0), QPointF(2, 0), QPointF(-1.5, 2.25)}) {
            const std::optional<QPointF> read = laidOut.mapPointAt(onImage(mapPoint));
            QVERIFY(read);
            QCOMPARE(*read, mapPoint);
        }
        TMapPainter::View notLaidOut;
        QVERIFY(!notLaidOut.mapPointAt(QPointF(10, 10)));
    }

    // Once the map is deleted the widget reads no coordinates, though its last frame's scale is still there
    void aDeletedMapReadsNoCoordinates()
    {
        setUpPlayerView();
        T2DMap mapperMap;
        mapperMap.mpMap = map();
        mapperMap.mpHost = mpHost;
        mapperMap.init();
        mapperMap.resize(scmImageWidth, scmImageHeight);
        mapperMap.grab();
        const QPoint westCentre = onImage(QPointF(0, 0)).toPoint();
        QVERIFY(mapperMap.mapPointAt(westCentre));

        map()->mapClear();
        mapperMap.grab();
        QVERIFY(!mapperMap.mapPointAt(westCentre));
    }

    // Before the next repaint the frame drawn is still the one under the mouse: its level is the one read, not one a
    // level change has gone to, and an area deleted since reads nothing
    void theCoordinatesAreOfTheFrameDrawn()
    {
        setUpPlayerView();
        T2DMap mapperMap;
        mapperMap.mpMap = map();
        mapperMap.mpHost = mpHost;
        mapperMap.init();
        // Editing, so the level button steps onto level 1, which has no rooms
        mapperMap.mMapViewOnly = false;
        mapperMap.resize(scmImageWidth, scmImageHeight);
        mapperMap.grab();
        QCOMPARE(mapperMap.lastFrameZLevel(), 0);
        mapperMap.slot_shiftZup();
        QCOMPARE(mapperMap.getZLevel(), 1);
        QCOMPARE(mapperMap.lastFrameZLevel(), 0);

        const QPoint westCentre = onImage(QPointF(0, 0)).toPoint();
        QVERIFY(mapperMap.mapPointAt(westCentre));
        QVERIFY(roomDB()->removeArea(mAreaId));
        QVERIFY(!mapperMap.mapPointAt(westCentre));
    }

    // An area with no rooms yet is drawn like any other, so the mouse reads coordinates there too, as it does in the
    // frontend with no window: a script may place the area's first room or a label by them
    void anAreaWithNoRoomsReadsCoordinates()
    {
        setUpPlayerView();
        const int emptyAreaId = roomDB()->addArea(qsl("Empty area"));
        QVERIFY(emptyAreaId > 0);
        T2DMap mapperMap;
        mapperMap.mpMap = map();
        mapperMap.mpHost = mpHost;
        mapperMap.init();
        mapperMap.resize(scmImageWidth, scmImageHeight);
        mapperMap.grab();
        mapperMap.switchArea(emptyAreaId);
        mapperMap.grab();
        QCOMPARE(mapperMap.getAreaId(), emptyAreaId);
        QVERIFY2(mapperMap.mapPointAt(QPoint(scmImageWidth / 2, scmImageHeight / 2)), "no coordinates in an area without rooms");
    }

    // A room whose environment has no colour of its own takes the default room colour, which unset is the map's red
    void aRoomWithNoEnvironmentColourTakesTheDefaultRoomColour()
    {
        TRoom* pWestRoom = roomDB()->getRoom(scmWestRoom);
        pWestRoom->environment = 999;
        const QColor savedDefault = mpHost->mMapperDefaultRoomColor;
        auto restore = qScopeGuard([this, savedDefault]() {
            mpHost->mMapperDefaultRoomColor = savedDefault;
        });

        const auto drawnColour = [&]() {
            TMapPainter painter;
            painter.setView(view());
            QImage image = blankImage();
            QPainter imagePainter(&image);
            QFont roomIdFont;
            QFont roomNameFont;
            QPen pen;
            const QPointF centre = onImage(QPointF(0, 0));
            painter.drawRoom(imagePainter, roomIdFont, roomNameFont, pen, pWestRoom, false, false, false, -1, centre.x(), centre.y(), false);
            imagePainter.end();
            return image.pixelColor(centre.toPoint());
        };

        mpHost->mMapperDefaultRoomColor = QColor();
        QCOMPARE(drawnColour(), mpHost->mRed_2);
        mpHost->mMapperDefaultRoomColor = QColor(20, 160, 90);
        QCOMPARE(drawnColour(), QColor(20, 160, 90));
        QCOMPARE(map()->getColor(scmWestRoom), QColor(20, 160, 90));
        // A room with an environment of its own keeps it
        QCOMPARE(map()->getColor(scmEastRoom), QColor(Qt::blue));
    }

    // The original 3D view draws such a room in the default room colour too, once one is set; unset, in its own colour
    // for environment 1 as before. Needs OpenGL, which the offscreen platform ctest runs under does not have, so it
    // only runs where Qt's native platform is used, as with QT_QPA_PLATFORM=windows
    void theOriginal3DViewTakesTheDefaultRoomColour()
    {
#if defined(INCLUDE_3DMAPPER)
        if (QOpenGLContext probe; !probe.create()) {
            QSKIP("no OpenGL context on this platform");
        }
        roomDB()->getRoom(scmWestRoom)->environment = 999;
        map()->mRoomIdHash[map()->mProfileName] = scmWestRoom;
        const QColor savedDefault = mpHost->mMapperDefaultRoomColor;
        auto restore = qScopeGuard([this, savedDefault]() {
            mpHost->mMapperDefaultRoomColor = savedDefault;
        });
        const auto drawn = [this]() {
            GLWidget widget(map(), mpHost);
            widget.resize(400, 400);
            // Close in, as the view's zoom slider does: a tenth of the field of view, which is 60 degrees times
            // 150 / (angle + 300), so the rooms fill much of the view
            widget.slot_setScale(1200);
            widget.show();
            return QTest::qWaitForWindowExposed(&widget) ? widget.grabFramebuffer().convertToFormat(QImage::Format_ARGB32) : QImage();
        };
        // Clearly green, under whatever lighting the view applies
        const auto greenPixels = [](const QImage& image) {
            int count = 0;
            for (int y = 0; y < image.height(); ++y) {
                for (int x = 0; x < image.width(); ++x) {
                    const QColor colour = image.pixelColor(x, y);
                    count += colour.green() > colour.red() + 40 && colour.green() > colour.blue() + 40;
                }
            }
            return count;
        };

        mpHost->mMapperDefaultRoomColor = QColor();
        const QImage unset = drawn();
        QVERIFY(!unset.isNull());
        QVERIFY2(greenPixels(unset) == 0, qPrintable(saved(unset, qsl("gl-unset"))));
        mpHost->mMapperDefaultRoomColor = QColor(Qt::green);
        const QImage green = drawn();
        QVERIFY2(greenPixels(green) > 50, qPrintable(qsl("%1 green pixels. %2").arg(greenPixels(green)).arg(saved(green, qsl("gl-green")))));
#else
        QSKIP("built without the 3D mapper");
#endif
    }

    // A door is two strokes across the exit line, in the colour of its status
    void aDoorIsDrawnAcrossItsExitInItsStatusColour()
    {
        TRoom* pWestRoom = roomDB()->getRoom(scmWestRoom);
        QVERIFY(pWestRoom->setDoor(qsl("e"), 1));

        TMapPainter painter;
        painter.setView(view());
        QImage image = blankImage();
        const QLineF exitLine(onImage(QPointF(0, 0)), onImage(QPointF(2, 0)));
        {
            QPainter imagePainter(&image);
            QPen pen(Qt::white);
            pen.setWidthF(3.0);
            imagePainter.setPen(pen);
            painter.drawDoor(imagePainter, *pWestRoom, qsl("e"), exitLine);
        }

        const auto [strokeA, strokeB] = ExitAppearance::doorStrokes(exitLine, scmRoomPixels * 2);
        for (const QLineF& stroke : {strokeA, strokeB}) {
            QVERIFY2(image.pixelColor(stroke.center().toPoint()) == ExitAppearance::doorColor(1), qPrintable(saved(image, qsl("door"))));
        }
        // Nothing is drawn away from the two strokes, whose pen is 4.5 pixels wide
        int strayPixels = 0;
        for (int y = 0; y < image.height(); ++y) {
            for (int x = 0; x < image.width(); ++x) {
                if (image.pixelColor(x, y) != QColor(Qt::black) && distanceTo(strokeA, QPointF(x, y)) > 3.5 && distanceTo(strokeB, QPointF(x, y)) > 3.5) {
                    ++strayPixels;
                }
            }
        }
        QVERIFY2(strayPixels == 0, qPrintable(saved(image, qsl("door"))));
    }

    // A custom line replaces its exit's straight line and runs through its points in its own colour
    void aCustomLineIsDrawnThroughItsPoints()
    {
        TRoom* pWestRoom = roomDB()->getRoom(scmWestRoom);
        const QList<QPointF> points{QPointF(0, 2), QPointF(2, 2), QPointF(2, 0)};
        pWestRoom->customLines[qsl("e")] = points;
        pWestRoom->customLinesColor[qsl("e")] = lineColour();
        pWestRoom->customLinesStyle[qsl("e")] = Qt::SolidLine;
        pWestRoom->customLinesArrow[qsl("e")] = false;
        TArea* pArea = roomDB()->getArea(mAreaId);
        QVERIFY(pArea);

        TMapPainter painter;
        painter.setView(view());
        QImage image = blankImage();
        {
            QPainter imagePainter(&image);
            QPen pen(Qt::white);
            const float exitWidth = 3.0f;
            pen.setWidthF(exitWidth);
            imagePainter.setPen(pen);
            const QRect roomBounds = TMapPainter::viewportRoomBounds(scmOriginX, scmOriginY, scmRoomPixels, scmRoomPixels, scmImageWidth, scmImageHeight);
            const QList<int> viewportRooms = pArea->getGridIndex().roomsInViewport(0, roomBounds.left(), roomBounds.right(), roomBounds.top(), roomBounds.bottom());
            QList<TMapPainter::ExitToPaint> exitList;
            QMap<int, QPointF> areaExitsMap;
            painter.paintRoomExits(imagePainter, pen, exitList, pArea, 0, roomBounds, viewportRooms, exitWidth, areaExitsMap);
        }

        // The line leaves from the side of the room its exit points to, so its first stretch is slanted
        for (const QPointF& along : {QPointF(1, 2), QPointF(2, 1)}) {
            QVERIFY2(image.pixelColor(onImage(along).toPoint()) == lineColour(), qPrintable(saved(image, qsl("custom-line"))));
        }
        // Inside the loop the custom line draws, nothing else is drawn
        QVERIFY2(image.pixelColor(onImage(QPointF(1, 1)).toPoint()) == QColor(Qt::black), qPrintable(saved(image, qsl("custom-line"))));
    }

    // The east room's custom line west stands in for the west room's bent exit east only where it gets back to the west room
    void aCustomLineBackStandsInOnlyWhereItReachesTheRoom()
    {
        TRoom* pWestRoom = roomDB()->getRoom(scmWestRoom);
        TRoom* pEastRoom = roomDB()->getRoom(scmEastRoom);
        TMapPainter::ExitToPaint exit;
        exit.destination = pEastRoom;
        exit.destinationId = scmEastRoom;
        exit.direction = DIR_EAST;
        QVERIFY(!TMapPainter::returnExitHasCustomLine(*pWestRoom, exit));

        pEastRoom->customLines[qsl("w")] = {QPointF(1, 1), QPointF(0, 0)};
        QVERIFY(TMapPainter::returnExitHasCustomLine(*pWestRoom, exit));

        pEastRoom->customLines[qsl("w")] = {QPointF(1, 1)};
        QVERIFY2(!TMapPainter::returnExitHasCustomLine(*pWestRoom, exit), "a custom line stopping a room short of the west room stood in for its exit");
    }

    // The west room's exits east and north both lead to the east room, whose one way back, west, pairs with the exit
    // east: so the east room's custom line west stands in for that exit only, not for the one north as well
    void aCustomLineBackStandsInOnlyForTheExitItPairsWith()
    {
        TRoom* pWestRoom = roomDB()->getRoom(scmWestRoom);
        TRoom* pEastRoom = roomDB()->getRoom(scmEastRoom);
        QVERIFY(map()->setExit(scmWestRoom, scmEastRoom, DIR_NORTH));
        pEastRoom->customLines[qsl("w")] = {QPointF(1, 1), QPointF(0, 0)};
        TMapPainter::ExitToPaint east;
        east.destination = pEastRoom;
        east.destinationId = scmEastRoom;
        east.direction = DIR_EAST;
        TMapPainter::ExitToPaint north = east;
        north.direction = DIR_NORTH;

        QVERIFY(TMapPainter::returnExitHasCustomLine(*pWestRoom, east));
        QCOMPARE(TMapPainter::wayBack(*pWestRoom, north), 0);
        QVERIFY2(!TMapPainter::returnExitHasCustomLine(*pWestRoom, north), "the custom line for the exit east hid the exit north");
    }

    // Each exit back pairs with one exit, and both rooms come to the same pairs: otherwise one room draws a two-way line
    // the other draws again as a one-way arrow, or a pair both rooms could walk is left with two arrows
    void bothRoomsComeToTheSamePairs()
    {
        TRoom* pWestRoom = roomDB()->getRoom(scmWestRoom);
        TRoom* pEastRoom = roomDB()->getRoom(scmEastRoom);
        const auto exitTo = [](TRoom* pDestination, const int direction) {
            TMapPainter::ExitToPaint exit;
            exit.destination = pDestination;
            exit.destinationId = pDestination->getId();
            exit.direction = direction;
            return exit;
        };
        const auto checkPairs = [&](const QList<int>& westExits, const QList<int>& eastExits) {
            for (const int direction : {DIR_NORTH, DIR_NORTHEAST, DIR_EAST, DIR_SOUTHEAST, DIR_SOUTH, DIR_SOUTHWEST, DIR_WEST, DIR_NORTHWEST}) {
                QVERIFY(map()->setExit(scmWestRoom, westExits.contains(direction) ? scmEastRoom : -1, direction));
                QVERIFY(map()->setExit(scmEastRoom, eastExits.contains(direction) ? scmWestRoom : -1, direction));
            }
            for (const int direction : westExits) {
                const int back = TMapPainter::wayBack(*pWestRoom, exitTo(pEastRoom, direction));
                QVERIFY2(back, qPrintable(qsl("west exit %1 has no pair").arg(direction)));
                QCOMPARE(TMapPainter::wayBack(*pEastRoom, exitTo(pWestRoom, back)), direction);
            }
            for (const int direction : eastExits) {
                const int back = TMapPainter::wayBack(*pEastRoom, exitTo(pWestRoom, direction));
                QVERIFY2(back, qPrintable(qsl("east exit %1 has no pair").arg(direction)));
                QCOMPARE(TMapPainter::wayBack(*pWestRoom, exitTo(pEastRoom, back)), direction);
            }
        };
        checkPairs({DIR_NORTH, DIR_SOUTHWEST}, {DIR_NORTHEAST, DIR_NORTHWEST});
        checkPairs({DIR_NORTH, DIR_EAST}, {DIR_NORTHEAST, DIR_NORTHWEST});
    }

    // An exit looping back into its own room is not its own way back: it keeps its arrow unless the reverse exit loops
    // there too
    void aLoopIsOneWayUnlessTheReverseExitLoopsToo()
    {
        TRoom* pWestRoom = roomDB()->getRoom(scmWestRoom);
        QVERIFY(map()->setExit(scmWestRoom, scmWestRoom, DIR_NORTH));
        TMapPainter::ExitToPaint north;
        north.destination = pWestRoom;
        north.destinationId = scmWestRoom;
        north.direction = DIR_NORTH;

        QVERIFY2(TMapPainter::exitIsOneWay(*pWestRoom, north, true), "a loop alone was drawn as two-way, with no arrow");
        QVERIFY(map()->setExit(scmWestRoom, scmWestRoom, DIR_SOUTH));
        QVERIFY(!TMapPainter::exitIsOneWay(*pWestRoom, north, true));
        QCOMPARE(TMapPainter::wayBack(*pWestRoom, north), DIR_SOUTH);
    }

    // With several pairs between two rooms, each line goes in through the exit back it pairs with, so both lines of a
    // pair take one path: the west room's exit east pairs with the east room's exit northwest, not its first exit back
    void bothLinesOfAPairTakeOnePath()
    {
        TRoom* pWestRoom = roomDB()->getRoom(scmWestRoom);
        TRoom* pEastRoom = roomDB()->getRoom(scmEastRoom);
        QVERIFY(map()->setExit(scmWestRoom, scmEastRoom, DIR_NORTH));
        QVERIFY(map()->setExit(scmEastRoom, -1, DIR_WEST));
        QVERIFY(map()->setExit(scmEastRoom, scmWestRoom, DIR_NORTHEAST));
        QVERIFY(map()->setExit(scmEastRoom, scmWestRoom, DIR_NORTHWEST));
        TMapPainter::View pathView = view();
        pathView.mDirectionalExitLines = true;
        TMapPainter painter;
        painter.setView(pathView);
        TMapPainter::ExitToPaint east;
        east.destination = pEastRoom;
        east.destinationId = scmEastRoom;
        east.direction = DIR_EAST;
        TMapPainter::ExitToPaint northwest;
        northwest.destination = pWestRoom;
        northwest.destinationId = scmWestRoom;
        northwest.direction = DIR_NORTHWEST;
        QCOMPARE(TMapPainter::wayBack(*pWestRoom, east), DIR_NORTHWEST);
        const QPointF westCentre = onImage(QPointF(0, 0));
        const QPointF eastCentre = onImage(QPointF(2, 0));

        const QVector<QPointF> eastPath = painter.exitLinePath(*pWestRoom, east, westCentre, eastCentre);
        const QVector<QPointF> northwestPath = painter.exitLinePath(*pEastRoom, northwest, eastCentre, westCentre);

        // Out of the west room's east stub and in through the east room's northwest stub, and the same path back
        const QVector<QPointF> expected{westCentre, onImage(QPointF(0.5, 0)), onImage(QPointF(1.5, 0.5)), eastCentre};
        QCOMPARE(eastPath, expected);
        QCOMPARE(northwestPath, QVector<QPointF>(expected.crbegin(), expected.crend()));
    }

    // The map and its exported image decide one-way alike: with the east room's one way back, west, paired with the
    // exit east, the exit north is one-way there too
    void anExitNoExitBackPairsWithIsOneWay()
    {
        QVERIFY(map()->setExit(scmWestRoom, scmEastRoom, DIR_NORTH));
        TMapPainter::ExitToPaint east;
        east.destination = roomDB()->getRoom(scmEastRoom);
        east.destinationId = scmEastRoom;
        east.direction = DIR_EAST;
        TMapPainter::ExitToPaint north = east;
        north.direction = DIR_NORTH;
        const TRoom& westRoom = *roomDB()->getRoom(scmWestRoom);

        QVERIFY(!TMapPainter::exitIsOneWay(westRoom, east, true));
        QVERIFY(TMapPainter::exitIsOneWay(westRoom, north, true));
        QVERIFY(TMapPainter::exitIsOneWay(westRoom, north, false));
    }

    // The export's own drawing, not only the decision it shares: with the east room's one way back paired with the exit
    // east, the exit north is one-way there, dashed, as the map draws it with an arrow
    void anExportDrawsAnExitNoExitBackPairsWithAsOneWay()
    {
        QVERIFY(map()->setExit(scmWestRoom, scmEastRoom, DIR_NORTH));
        TMapPainter::View exportView = view();
        exportView.mDirectionalExitLines = true;
        TMapPainter painter;
        painter.setView(exportView);
        QObject saveOwner;
        const QString exportFile = qsl("%1/one-way-north.png").arg(mConfigDir.path());
        const auto [started, message] = painter.exportArea(mAreaId, exportFile, 0, 1.0, false, &saveOwner);
        QVERIFY2(started, qPrintable(message));
        const QImage image = exported(&saveOwner, exportFile);
        // Three rooms across at 50 pixels each, with two rooms' padding around: the west room's centre at 100,100 and
        // the east room's at 200,100
        QCOMPARE(image.size(), QSize(350, 250));
        const QColor background = image.pixelColor(5, 5);
        // The bent stretch from the west room's north stub to the east room's west stub, clear of both rooms
        const QPointF from(100, 75);
        const QPointF to(175, 100);
        // Pixel by pixel along it: a dash's gap is only a few pixels long
        int samples = 0;
        int gaps = 0;
        const int steps = qRound(QLineF(from, to).length() * 2);
        for (int step = steps / 5; step <= steps * 4 / 5; ++step) {
            const QPointF point = from + (to - from) * (static_cast<qreal>(step) / steps);
            ++samples;
            gaps += image.pixelColor(point.toPoint()) == background;
        }
        QVERIFY2(gaps < samples, qPrintable(qsl("the exit north was not drawn at all. %1").arg(saved(image, qsl("export-one-way")))));
        QVERIFY2(gaps > samples / 10, qPrintable(qsl("the exit north was drawn solid, as two-way. %1").arg(saved(image, qsl("export-one-way")))));
    }

    // A line keeps the shape it had: unpaired, the exit north still bends into the east room through its exit back
    void anUnpairedExitStillBendsInThroughAnExitBack()
    {
        QVERIFY(map()->setExit(scmWestRoom, scmEastRoom, DIR_NORTH));
        TMapPainter::View pathView = view();
        pathView.mDirectionalExitLines = true;
        TMapPainter painter;
        painter.setView(pathView);
        TMapPainter::ExitToPaint north;
        north.destination = roomDB()->getRoom(scmEastRoom);
        north.destinationId = scmEastRoom;
        north.direction = DIR_NORTH;
        const QPointF from = onImage(QPointF(0, 0));
        const QPointF to = onImage(QPointF(2, 0));

        const QVector<QPointF> path = painter.exitLinePath(*roomDB()->getRoom(scmWestRoom), north, from, to);

        // Out of the west room's north stub, in through the east room's west stub
        QCOMPARE(path.size(), 4);
        QCOMPARE(path.at(2), onImage(QPointF(1.5, 0)));
    }

    // The export decides alike: the exit north is drawn there, so the export with it differs from one without it
    void anExportDrawsAnExitTheCustomLineBackDoesNotPairWith()
    {
        roomDB()->getRoom(scmEastRoom)->customLines[qsl("w")] = {QPointF(1, 1), QPointF(0, 0)};
        const auto exportedMap = [this](const QString& name) {
            TMapPainter::View exportView = view();
            exportView.mDirectionalExitLines = true;
            TMapPainter painter;
            painter.setView(exportView);
            QObject saveOwner;
            const QString exportFile = qsl("%1/%2.png").arg(mConfigDir.path(), name);
            const auto [started, message] = painter.exportArea(mAreaId, exportFile, 0, 1.0, false, &saveOwner);
            return started ? exported(&saveOwner, exportFile) : QImage();
        };
        const QImage without = exportedMap(qsl("without-north"));
        QVERIFY(map()->setExit(scmWestRoom, scmEastRoom, DIR_NORTH));
        const QImage with = exportedMap(qsl("with-north"));
        QVERIFY(!without.isNull() && !with.isNull());
        QVERIFY2(with != without, qPrintable(qsl("the exit north was left out of the export: ") + saved(with, qsl("export-with-north"))));
    }

    // Two rooms just left of the view, whose east exits lead to each other: their bent line runs through their east
    // stubs half a cell to the right, inside the view, though both rooms' centres are outside it
    void aBentLineFromRoomsJustOutsideTheViewIsDrawn()
    {
        QVERIFY(map()->setRoomCoordinates(scmEastRoom, 0, -2, 0));
        QVERIFY(map()->setExit(scmWestRoom, scmEastRoom, DIR_EAST));
        QVERIFY(map()->setExit(scmEastRoom, scmWestRoom, DIR_EAST));
        QVERIFY(map()->setExit(scmEastRoom, -1, DIR_WEST));
        TArea* pArea = roomDB()->getArea(mAreaId);
        QVERIFY(pArea);

        // Map x 0 lands a quarter cell left of the view, so the stubs end a quarter cell inside it
        const int originX = -10;
        TMapPainter::View edgeView = view();
        edgeView.mRX = originX;
        edgeView.mDirectionalExitLines = true;
        TMapPainter painter;
        painter.setView(edgeView);
        QImage image = blankImage();
        {
            QPainter imagePainter(&image);
            QPen pen(Qt::white);
            const float exitWidth = 3.0f;
            pen.setWidthF(exitWidth);
            imagePainter.setPen(pen);
            const QRect roomBounds = TMapPainter::viewportRoomBounds(originX, scmOriginY, scmRoomPixels, scmRoomPixels, scmImageWidth, scmImageHeight);
            const QList<int> viewportRooms = pArea->getGridIndex().roomsInViewport(0, roomBounds.left(), roomBounds.right(), roomBounds.top(), roomBounds.bottom());
            QList<TMapPainter::ExitToPaint> exitList;
            QMap<int, QPointF> areaExitsMap;
            painter.paintRoomExits(imagePainter, pen, exitList, pArea, 0, roomBounds, viewportRooms, exitWidth, areaExitsMap);
        }

        // Along the stretch joining the two east stubs, solid since each east exit is the other's way back
        const int stubX = originX + qRound(scmRoomPixels / 2);
        int drawn = 0;
        for (int y = scmOriginY + 10; y < scmOriginY + 2 * qRound(scmRoomPixels) - 10; ++y) {
            for (int x = stubX - 3; x <= stubX + 3; ++x) {
                drawn += image.pixelColor(x, y) != QColor(Qt::black);
            }
        }
        QVERIFY2(drawn > 20, qPrintable(qsl("%1 pixels drawn. %2").arg(drawn).arg(saved(image, qsl("edge-bent")))));
    }

    // North from the west room leads to the east room, whose west exit leads back: walkable both ways, so with
    // directional lines it is one solid line without an arrow, the way back drawing the same bent path. Straight
    // lines keep calling it one-way, as the east room's south exit does not lead back.
    void aWayBackThroughAnotherExitIsTwoWayWithDirectionalLines()
    {
        QVERIFY(map()->setExit(scmWestRoom, -1, DIR_EAST));
        QVERIFY(map()->setExit(scmWestRoom, scmEastRoom, DIR_NORTH));
        TArea* pArea = roomDB()->getArea(mAreaId);
        QVERIFY(pArea);

        const auto paintedExits = [&](const bool directional) {
            TMapPainter::View exitsView = view();
            exitsView.mDirectionalExitLines = directional;
            TMapPainter painter;
            painter.setView(exitsView);
            QImage image = blankImage();
            QPainter imagePainter(&image);
            QPen pen(Qt::white);
            const float exitWidth = 3.0f;
            pen.setWidthF(exitWidth);
            imagePainter.setPen(pen);
            const QRect roomBounds = TMapPainter::viewportRoomBounds(scmOriginX, scmOriginY, scmRoomPixels, scmRoomPixels, scmImageWidth, scmImageHeight);
            const QList<int> viewportRooms = pArea->getGridIndex().roomsInViewport(0, roomBounds.left(), roomBounds.right(), roomBounds.top(), roomBounds.bottom());
            QList<TMapPainter::ExitToPaint> exitList;
            QMap<int, QPointF> areaExitsMap;
            painter.paintRoomExits(imagePainter, pen, exitList, pArea, 0, roomBounds, viewportRooms, exitWidth, areaExitsMap);
            return image;
        };
        const auto arrowPixels = [](const QImage& image) {
            int count = 0;
            for (int y = 0; y < image.height(); ++y) {
                for (int x = 0; x < image.width(); ++x) {
                    count += image.pixelColor(x, y) == ExitAppearance::oneWayArrowColor();
                }
            }
            return count;
        };

        const QImage straight = paintedExits(false);
        QVERIFY2(arrowPixels(straight) > 0, qPrintable(saved(straight, qsl("way-back-straight"))));
        const QImage bent = paintedExits(true);
        QVERIFY2(arrowPixels(bent) == 0, qPrintable(saved(bent, qsl("way-back-bent"))));
        // The west room's north stub, which only the bent line draws
        QVERIFY2(bent.pixelColor(onImage(QPointF(0, 0.4)).toPoint()) == QColor(Qt::white), qPrintable(saved(bent, qsl("way-back-bent"))));

        // With no way back at all it stays one-way either way
        QVERIFY(map()->setExit(scmEastRoom, -1, DIR_WEST));
        const QImage oneWay = paintedExits(true);
        QVERIFY2(arrowPixels(oneWay) > 0, qPrintable(saved(oneWay, qsl("way-back-none"))));
    }

    // An exported ring sits outside the room's border, which the room is drawn with after its exits: a thick one
    // would otherwise cover it
    void anExportedRingClearsTheRoomsBorder()
    {
        QVERIFY(map()->setExit(scmWestRoom, scmWestRoom, DIR_EAST));
        QVERIFY(map()->setExit(scmEastRoom, -1, DIR_WEST));
        const QColor savedForeground = mpHost->mFgColor_2;
        auto restore = qScopeGuard([this, savedForeground]() {
            mpHost->mFgColor_2 = savedForeground;
        });
        mpHost->mFgColor_2 = lineColour();
        TRoom* pWestRoom = roomDB()->getRoom(scmWestRoom);

        const auto ringPixels = [&](const QString& name) {
            TMapPainter painter;
            painter.setView(view());
            QObject saveOwner;
            const QString exportFile = qsl("%1/ring-%2.png").arg(mConfigDir.path(), name);
            const auto [started, message] = painter.exportArea(mAreaId, exportFile, 0, 4.0, false, &saveOwner);
            if (!started) {
                return -1;
            }
            const QImage image = exported(&saveOwner, exportFile);
            int count = 0;
            for (int y = 0; y < image.height(); ++y) {
                for (int x = 0; x < image.width(); ++x) {
                    count += image.pixelColor(x, y) == lineColour();
                }
            }
            return count;
        };

        const int unbordered = ringPixels(qsl("unbordered"));
        QVERIFY2(unbordered > 0, qPrintable(qsl("no ring exported (%1)").arg(unbordered)));
        pWestRoom->mBorderColor = QColor(Qt::magenta);
        pWestRoom->mBorderThickness = 20;
        const int bordered = ringPixels(qsl("bordered"));
        QVERIFY2(bordered * 10 >= unbordered * 9, qPrintable(qsl("the border covered the ring: %1 pixels of it shown, %2 without a border").arg(bordered).arg(unbordered)));
    }

    // An exit back into its own room is a hollow ring just outside the room on that side, with or without directional
    // lines: a line from the room to itself has no length to show
    void anExitBackIntoItsOwnRoomIsARing()
    {
        QVERIFY(map()->setExit(scmWestRoom, scmWestRoom, DIR_EAST));
        QVERIFY(map()->setExit(scmEastRoom, -1, DIR_WEST));
        TArea* pArea = roomDB()->getArea(mAreaId);
        QVERIFY(pArea);

        for (const bool directional : {false, true}) {
            TMapPainter::View exitsView = view();
            exitsView.mDirectionalExitLines = directional;
            TMapPainter painter;
            painter.setView(exitsView);
            QImage image = blankImage();
            {
                QPainter imagePainter(&image);
                QPen pen(Qt::white);
                const float exitWidth = 2.0f;
                pen.setWidthF(exitWidth);
                imagePainter.setPen(pen);
                const QRect roomBounds = TMapPainter::viewportRoomBounds(scmOriginX, scmOriginY, scmRoomPixels, scmRoomPixels, scmImageWidth, scmImageHeight);
                const QList<int> viewportRooms = pArea->getGridIndex().roomsInViewport(0, roomBounds.left(), roomBounds.right(), roomBounds.top(), roomBounds.bottom());
                QList<TMapPainter::ExitToPaint> exitList;
                QMap<int, QPointF> areaExitsMap;
                painter.paintRoomExits(imagePainter, pen, exitList, pArea, 0, roomBounds, viewportRooms, exitWidth, areaExitsMap);
            }

            // The room's edge is a quarter cell east of its centre at the default room size; the ring's radius is
            // 0.15 of a cell, so its centre is 0.4 of a cell east and its far side 0.55
            const QString where = saved(image, directional ? qsl("loop-bent") : qsl("loop-straight"));
            QVERIFY2(image.pixelColor(onImage(QPointF(0.55, 0)).toPoint() - QPoint(1, 0)) == QColor(Qt::white), qPrintable(where));
            QVERIFY2(image.pixelColor(onImage(QPointF(0.4, 0.15)).toPoint()) == QColor(Qt::white), qPrintable(where));
            QVERIFY2(image.pixelColor(onImage(QPointF(0.4, 0)).toPoint()) == QColor(Qt::black), qPrintable(where));
            // Nothing beyond the ring, nor on the room's other side
            QVERIFY2(image.pixelColor(onImage(QPointF(0.7, 0)).toPoint()) == QColor(Qt::black), qPrintable(where));
            QVERIFY2(image.pixelColor(onImage(QPointF(-0.4, 0)).toPoint()) == QColor(Qt::black), qPrintable(where));
        }
    }

    // An image label is scaled to fill the rectangle it is given
    void anImageLabelIsScaledIntoItsRectangle()
    {
        TMapLabel label;
        label.pix = QPixmap(10, 10);
        label.pix.fill(Qt::magenta);
        label.size = QSizeF(1.0, 1.0);

        TMapPainter painter;
        painter.setView(view());
        QImage image = blankImage();
        const QRectF paintRect(250, 50, 60, 40);
        {
            QPainter imagePainter(&image);
            painter.drawScaledLabel(imagePainter, paintRect.topLeft(), label, 1, paintRect);
        }

        QVERIFY2(image.pixelColor(paintRect.topLeft().toPoint() + QPoint(2, 2)) == QColor(Qt::magenta), qPrintable(saved(image, qsl("label"))));
        QVERIFY2(image.pixelColor(paintRect.bottomRight().toPoint() - QPoint(2, 2)) == QColor(Qt::magenta), qPrintable(saved(image, qsl("label"))));
        QVERIFY2(image.pixelColor(paintRect.bottomRight().toPoint() + QPoint(2, 2)) == QColor(Qt::black), qPrintable(saved(image, qsl("label"))));
        QCOMPARE(label.clickSize, paintRect.size());
        QCOMPARE(painter.textLabelPixmapCacheCount(), 1);
    }

    // A speedwalk runs Lua, which may delete the rooms being drawn, so a click the painter resolves is handed back
    // to whoever drew it rather than started
    void aClickOnARoomIsHandedBackAsAPendingSpeedwalk()
    {
        TMapPainter::View clickedView = view();
        clickedView.mPick = true;
        clickedView.mStartSpeedWalk = true;
        clickedView.mPHighlight = onImage(QPointF(2, 0)).toPoint();
        TMapPainter painter;
        painter.setView(clickedView);
        QImage image = blankImage();
        {
            QPainter imagePainter(&image);
            QFont roomIdFont;
            QFont roomNameFont;
            QPen pen;
            TRoom* pEastRoom = roomDB()->getRoom(scmEastRoom);
            const QPointF centre = onImage(QPointF(2, 0));
            painter.drawRoom(imagePainter, roomIdFont, roomNameFont, pen, pEastRoom, false, false, false, scmWestRoom, centre.x(), centre.y(), false);
        }

        QVERIFY(!painter.view().mPick);
        QVERIFY(!painter.view().mStartSpeedWalk);
        const auto pending = painter.takePendingSpeedWalk();
        QVERIFY(pending.has_value());
        QCOMPARE(pending->first, scmWestRoom);
        QCOMPARE(pending->second, scmEastRoom);
        QVERIFY(!painter.takePendingSpeedWalk().has_value());
    }

    // An export makes the room symbols at a room size of its own, so the view it was made from makes them again
    void aRoomDrawnAfterAnExportIsDrawnAsBefore()
    {
        roomDB()->getRoom(scmEastRoom)->mSymbol = qsl("W");
        TMapPainter painter;
        painter.setView(view());
        const auto drawnEastRoom = [this, &painter]() {
            QImage image = blankImage();
            QPainter imagePainter(&image);
            QFont roomIdFont;
            QFont roomNameFont;
            QPen pen;
            const QPointF centre = onImage(QPointF(2, 0));
            painter.drawRoom(imagePainter, roomIdFont, roomNameFont, pen, roomDB()->getRoom(scmEastRoom), false, false, false, scmWestRoom, centre.x(), centre.y(), false);
            return image;
        };
        const QImage before = drawnEastRoom();
        QCOMPARE(painter.symbolPixmapCacheCount(), 1);

        QObject saveOwner;
        const QString exportFile = qsl("%1/symbol-export.png").arg(mConfigDir.path());
        const auto [exportStarted, exportMessage] = painter.exportArea(mAreaId, exportFile, 0, 1.0, false, &saveOwner);
        QVERIFY2(exportStarted, qPrintable(exportMessage));
        QVERIFY(!exported(&saveOwner, exportFile).isNull());

        const QImage after = drawnEastRoom();
        QVERIFY2(after == before, qPrintable(saved(after, qsl("after-export")) + qsl("; ") + saved(before, qsl("before-export"))));
    }

    // With no main window the map is drawn by the same code as the mapper's, so an export is the same image
    void anExportWithNoMainWindowIsTheMappersImage()
    {
        TRoom* pWestRoom = roomDB()->getRoom(scmWestRoom);
        TRoom* pEastRoom = roomDB()->getRoom(scmEastRoom);
        QVERIFY(pWestRoom->setDoor(qsl("e"), 2));
        pWestRoom->customLines[qsl("n")] = QList<QPointF>{QPointF(0, 2), QPointF(2, 2)};
        pWestRoom->customLinesColor[qsl("n")] = lineColour();
        pWestRoom->customLinesStyle[qsl("n")] = Qt::DashLine;
        pWestRoom->customLinesArrow[qsl("n")] = true;
        pWestRoom->calcRoomDimensions();
        pEastRoom->setExitStub(DIR_NORTH, true);
        const int otherAreaId = roomDB()->addArea(qsl("Elsewhere"));
        constexpr int roomElsewhere = 3;
        QVERIFY(map()->addRoom(roomElsewhere));
        QVERIFY(map()->setRoomArea(roomElsewhere, otherAreaId));
        QVERIFY(map()->setRoomCoordinates(roomElsewhere, 4, 0, 0));
        QVERIFY(map()->setExit(scmEastRoom, roomElsewhere, DIR_EAST));
        TArea* pArea = roomDB()->getArea(mAreaId);
        TMapLabel label;
        label.pos = QVector3D(-2, 2, 0);
        label.size = QSizeF(1, 1);
        label.pix = QPixmap(10, 10);
        label.pix.fill(Qt::magenta);
        pArea->mMapLabels.insert(1, label);
        mpHost->mShowRoomID = true;
        auto restoreRoomIds = qScopeGuard([this]() {
            mpHost->mShowRoomID = false;
        });

        // What dlgMapper's constructor sets on its 2D map
        T2DMap mapperMap;
        mapperMap.mpMap = map();
        mapperMap.mpHost = mpHost;
        mapperMap.init();
        mapperMap.mShowRoomID = mpHost->mShowRoomID;
        mapperMap.mBubbleMode = mpHost->mBubbleMode;
        TNullMapView nullView(mpHost);

        const QString mapperFile = qsl("%1/mapper.png").arg(mConfigDir.path());
        const QString nullViewFile = qsl("%1/null-view.png").arg(mConfigDir.path());
        const auto [mapperExported, mapperMessage] = mapperMap.exportAreaToImage(mAreaId, mapperFile, 0, 1.0);
        QVERIFY2(mapperExported, qPrintable(mapperMessage));
        const auto [nullViewExported, nullViewMessage] = nullView.exportAreaToImage(mAreaId, nullViewFile, 0, 1.0, false);
        QVERIFY2(nullViewExported, qPrintable(nullViewMessage));

        const QImage mapperImage = exported(&mapperMap, mapperFile);
        const QImage nullViewImage = exported(&nullView, nullViewFile);
        QVERIFY(!mapperImage.isNull());
        QVERIFY(!nullViewImage.isNull());
        QVERIFY(holds(mapperImage, Qt::red));
        QVERIFY(holds(mapperImage, Qt::blue));
        QVERIFY(holds(mapperImage, Qt::magenta));
        QCOMPARE(nullViewImage.size(), mapperImage.size());
        QVERIFY2(nullViewImage == mapperImage, qPrintable(saved(nullViewImage, qsl("null-view-export")) + qsl("; ") + saved(mapperImage, qsl("mapper-export"))));
    }

    // A whole view is painted centred on the player, with their marker, the rooms around them and the info box
    void aViewIsPaintedCentredOnThePlayer()
    {
        setUpPlayerView();
        const auto calls = showInfoBox();
        auto removeInfoBox = qScopeGuard([this]() {
            hideInfoBox();
        });

        TMapPainter painter;
        TMapPainter::PaintResult result;
        const QImage image = paintedView(painter, playerView(), result);

        const QString failure = probeFailure(image);
        QVERIFY2(failure.isEmpty(), qPrintable(failure + qsl("; ") + saved(image, qsl("view"))));
        // Half a cell is a room's whole width at the default room size, so the cell's edge is the background
        QVERIFY2(image.pixelColor(eastCentreInView() + QPoint(18, 0)) == mpHost->mBgColor_2, qPrintable(saved(image, qsl("view"))));
        QCOMPARE(result.view.mAreaID, mAreaId);
        QCOMPARE(result.view.mRoomID, scmWestRoom);
        QCOMPARE(result.view.mRX, westCentreInView().x());
        QCOMPARE(result.view.mRY, westCentreInView().y());
        QCOMPARE(result.view.xyzoom, scmViewZoom);
        QVERIFY(result.view.mShiftMode);
        QVERIFY(result.areaChanged.has_value());
        QCOMPARE(result.areaChanged->first, mAreaId);
        QCOMPARE(result.areaChanged->second, -2);
        QCOMPARE(calls->count, 1);
        QCOMPARE(calls->roomId, scmWestRoom);
        QCOMPARE(calls->displayAreaId, mAreaId);
    }

    // On a high-DPI screen a symbol is drawn with every pixel the screen has, at the same size and place as on a 1x screen
    void aSymbolIsDrawnAtTheScreensPixelRatio()
    {
        setUpPlayerView();
        hideInfoBox();
        for (const bool gridMode : {false, true}) {
            roomDB()->getArea(mAreaId)->gridMode = gridMode;
            const QRect atOne = eastSymbolPixels(1.0);
            const QRect atTwo = eastSymbolPixels(2.0);
            const QString where = qsl("grid mode %1: at 1x %2,%3 %4x%5; at 2x %6,%7 %8x%9")
                                          .arg(gridMode ? qsl("on") : qsl("off"))
                                          .arg(atOne.x())
                                          .arg(atOne.y())
                                          .arg(atOne.width())
                                          .arg(atOne.height())
                                          .arg(atTwo.x())
                                          .arg(atTwo.y())
                                          .arg(atTwo.width())
                                          .arg(atTwo.height());
            QVERIFY2(!atOne.isEmpty(), qPrintable(where));
            QVERIFY2(qAbs(atTwo.left() - atOne.left() * 2) <= 2 && qAbs(atTwo.top() - atOne.top() * 2) <= 2, qPrintable(where));
            QVERIFY2(qAbs(atTwo.right() - atOne.right() * 2 - 1) <= 2 && qAbs(atTwo.bottom() - atOne.bottom() * 2 - 1) <= 2, qPrintable(where));

            roomDB()->getRoom(scmEastRoom)->mSymbol = qsl("W");
            TMapPainter painter;
            TMapPainter::PaintResult result;
            const QImage image = paintedView(painter, playerView(), result, 2.0);
            QVERIFY2(hasDetailFinerThanTwoDevicePixels(image, atTwo), qPrintable(where + qsl("; ") + saved(image, qsl("high-dpi-symbol"))));
        }
    }

    // Moving the view to a screen of another pixel ratio must not reuse the symbols made for the old one
    void movingToAnotherScreenRemakesTheSymbols()
    {
        setUpPlayerView();
        hideInfoBox();
        roomDB()->getRoom(scmEastRoom)->mSymbol = qsl("W");
        for (const auto& [from, to] : {std::pair{1.0, 2.0}, std::pair{2.0, 1.0}}) {
            TMapPainter painter;
            TMapPainter freshPainter;
            TMapPainter::PaintResult result;
            paintedView(painter, playerView(), result, from);
            const QImage moved = paintedView(painter, result.view, result, to);
            const QImage fresh = paintedView(freshPainter, playerView(), result, to);
            QVERIFY(!eastSymbolPixels(to).isEmpty());
            roomDB()->getRoom(scmEastRoom)->mSymbol = qsl("W");
            const QString name = qsl("moved-%1x-to-%2x").arg(from).arg(to);
            QVERIFY2(moved == fresh, qPrintable(saved(moved, name) + qsl("; ") + saved(fresh, name + qsl("-fresh"))));
        }
    }

    // An area image exported at a zoom draws its symbols at that zoom, not scaled up from 1x
    void anExportedSymbolIsDrawnAtTheExportsZoom()
    {
        setUpPlayerView();
        TRoom* pRoom = roomDB()->getRoom(scmEastRoom);
        const auto exportedAtTwo = [this](const QString& name) {
            TMapPainter painter;
            painter.setView(playerView());
            QObject saveOwner;
            const QString exportFile = qsl("%1/%2.png").arg(mConfigDir.path(), name);
            const auto [exportStarted, exportMessage] = painter.exportArea(mAreaId, exportFile, 0, 2.0, false, &saveOwner);
            return exportStarted ? exported(&saveOwner, exportFile) : QImage();
        };
        pRoom->mSymbol = qsl("W");
        const QImage symbol = exportedAtTwo(qsl("zoomed-symbol"));
        pRoom->mSymbol.clear();
        const QImage blank = exportedAtTwo(qsl("zoomed-blank"));
        QVERIFY(!symbol.isNull() && symbol.size() == blank.size());
        const QRect symbolPixels = differingPixels(symbol, blank);
        QVERIFY2(!symbolPixels.isEmpty(), qPrintable(saved(symbol, qsl("zoomed-export"))));
        QVERIFY2(hasDetailFinerThanTwoDevicePixels(symbol, symbolPixels), qPrintable(saved(symbol, qsl("zoomed-export"))));
    }

    // At a zoom so small that a symbol has no device pixels at all, there is nothing to paint it on
    void anExportTooSmallForItsSymbolsLeavesThemOut()
    {
        setUpPlayerView();
        roomDB()->getRoom(scmEastRoom)->mSymbol = qsl("W");
        TMapPainter painter;
        painter.setView(playerView());
        QObject saveOwner;
        const QString exportFile = qsl("%1/tiny-export.png").arg(mConfigDir.path());
        QTest::failOnWarning(QRegularExpression(qsl("^QPainter::")));
        const auto [exportStarted, exportMessage] = painter.exportArea(mAreaId, exportFile, 0, 0.01, false, &saveOwner);
        QVERIFY2(exportStarted, qPrintable(exportMessage));
        QVERIFY(!exported(&saveOwner, exportFile).isNull());
    }

    // In grid mode a room fills its whole cell
    void aGridModeViewFillsEachCell()
    {
        setUpPlayerView();
        roomDB()->getArea(mAreaId)->gridMode = true;

        TMapPainter painter;
        TMapPainter::PaintResult result;
        const QImage image = paintedView(painter, playerView(), result);

        for (const QPoint& offset : {QPoint(0, 0), QPoint(18, 0), QPoint(-18, 18)}) {
            QVERIFY2(image.pixelColor(eastCentreInView() + offset) == QColor(Qt::blue), qPrintable(saved(image, qsl("grid"))));
        }
        QVERIFY2(image.pixelColor(eastCentreInView() + QPoint(-40, 0)) == mpHost->mBgColor_2, qPrintable(saved(image, qsl("grid"))));
    }

    // In grid mode a round room fills its cell too, the player's as much as any other
    void aRoundGridModePlayerRoomIsAsBigAsItsNeighbours()
    {
        setUpPlayerView();
        hideInfoBox();
        roomDB()->getArea(mAreaId)->gridMode = true;
        const quint8 savedMarkerDiameter = map()->mPlayerRoomOuterDiameterPercentage;
        auto restore = qScopeGuard([this, savedMarkerDiameter]() {
            map()->mPlayerRoomOuterDiameterPercentage = savedMarkerDiameter;
        });
        // Small enough to leave the player's room showing around it
        map()->mPlayerRoomOuterDiameterPercentage = 30;
        TMapPainter::View roundView = playerView();
        roundView.mBubbleMode = true;

        TMapPainter painter;
        TMapPainter::PaintResult result;
        const QImage image = paintedView(painter, roundView, result);

        const auto widthInColour = [&image](const QPoint& centre, const QColor& colour) {
            const int half = qRound(scmRoomPixels / 2.0f);
            int left = centre.x() + half;
            int right = centre.x() - half - 1;
            for (int x = centre.x() - half; x < centre.x() + half; ++x) {
                if (image.pixelColor(x, centre.y()) == colour) {
                    left = qMin(left, x);
                    right = qMax(right, x);
                }
            }
            return right - left + 1;
        };
        const int player = widthInColour(westCentreInView(), QColor(Qt::red));
        const int neighbour = widthInColour(eastCentreInView(), QColor(Qt::blue));
        QVERIFY2(neighbour > scmRoomPixels * 0.9f && qAbs(player - neighbour) <= 1,
                 qPrintable(qsl("the player's room is %1 pixels wide, its neighbour %2: %3").arg(player).arg(neighbour).arg(saved(image, qsl("round-grid-player")))));
    }

    // Zoomed out to a couple of pixels a room, a room is a blob of its colour and the player's still has its marker
    void aZoomedOutViewDrawsRoomsAsBlobs()
    {
        setUpPlayerView();
        roomDB()->getArea(mAreaId)->set2DMapZoom(150.0);

        TMapPainter painter;
        TMapPainter::PaintResult result;
        const QImage image = paintedView(painter, playerView(), result);

        QVERIFY(result.view.mRoomWidth < TMapPainter::cLodPixelThreshold);
        QVERIFY2(image.pixelColor(westCentreInView() + QPoint(4, 0)) == QColor(Qt::blue), qPrintable(saved(image, qsl("lod"))));
        QVERIFY2(image.pixelColor(westCentreInView()) == markerColour(), qPrintable(saved(image, qsl("lod"))));
    }

    // An unscaled label is drawn at its pixmap's size, so one hanging off the view's left or top edge still shows
    // the part of it inside, even where its stored size, scaled by the zoom, would end before the edge
    void anUnscaledLabelOverTheViewsEdgeShowsItsVisiblePart()
    {
        setUpPlayerView();
        TArea* pArea = roomDB()->getArea(mAreaId);
        QVERIFY(pArea);
        // A map unit is 40 pixels, with map (0, 0) at the view's (200, 150); a quarter unit is 10 pixels
        const auto addLabel = [pArea](const int id, const QPointF& topLeftInView, const bool showOnTop) {
            TMapLabel label;
            label.pix = QPixmap(100, 40);
            label.pix.fill(Qt::magenta);
            label.size = QSizeF(0.25, 0.25);
            label.noScaling = true;
            label.showOnTop = showOnTop;
            label.pos = QVector3D((topLeftInView.x() - 200) / 40.0, (150 - topLeftInView.y()) / 40.0, 0);
            pArea->mMapLabels.insert(id, label);
        };
        addLabel(1, QPointF(-30, 220), true);
        addLabel(2, QPointF(300, -20), false);

        TMapPainter painter;
        TMapPainter::PaintResult result;
        const QImage image = paintedView(painter, playerView(), result);

        QVERIFY2(image.pixelColor(10, 240) == QColor(Qt::magenta), qPrintable(saved(image, qsl("unscaled-label-left"))));
        QVERIFY2(image.pixelColor(350, 10) == QColor(Qt::magenta), qPrintable(saved(image, qsl("unscaled-label-top"))));
    }

    // An export sizes its image by the rooms alone, so an unscaled label can hang off its left or top edge too
    void anUnscaledLabelOverAnExportsEdgeShowsItsVisiblePart()
    {
        TArea* pArea = roomDB()->getArea(mAreaId);
        QVERIFY(pArea);
        // The two rooms span map x 0 to 2 on y 0, so a room is 50 pixels with map (0, 0) at the image's (100, 100)
        const auto addLabel = [pArea](const int id, const QPointF& topLeftInImage, const bool showOnTop) {
            TMapLabel label;
            label.pix = QPixmap(100, 40);
            label.pix.fill(Qt::magenta);
            label.size = QSizeF(0.25, 0.25);
            label.noScaling = true;
            label.showOnTop = showOnTop;
            label.pos = QVector3D((topLeftInImage.x() - 100) / 50.0, (100 - topLeftInImage.y()) / 50.0, 0);
            pArea->mMapLabels.insert(id, label);
        };
        addLabel(1, QPointF(-25, 150), true);
        addLabel(2, QPointF(250, -20), false);

        TMapPainter painter;
        painter.setView(view());
        QObject saveOwner;
        const QString exportFile = qsl("%1/unscaled-label-export.png").arg(mConfigDir.path());
        const auto [exportStarted, exportMessage] = painter.exportArea(mAreaId, exportFile, 0, 1.0, false, &saveOwner);
        QVERIFY2(exportStarted, qPrintable(exportMessage));
        const QImage image = exported(&saveOwner, exportFile);
        QCOMPARE(image.size(), QSize(350, 250));

        QVERIFY2(image.pixelColor(10, 170) == QColor(Qt::magenta), qPrintable(saved(image, qsl("unscaled-label-export-left"))));
        QVERIFY2(image.pixelColor(300, 10) == QColor(Qt::magenta), qPrintable(saved(image, qsl("unscaled-label-export-top"))));
    }

    // The info box starts to the right of the selection's room list while that is shown
    void theInfoBoxStartsRightOfTheSelectionList()
    {
        setUpPlayerView();
        showInfoBox();
        auto removeInfoBox = qScopeGuard([this]() {
            hideInfoBox();
        });
        TMapPainter::View view = playerView();
        view.mSelectionListVisible = true;
        view.mSelectionListX = 0;
        view.mSelectionListWidth = 100;

        TMapPainter painter;
        TMapPainter::PaintResult result;
        const QImage image = paintedView(painter, view, result);

        QVERIFY2(image.pixelColor(112, 12) == infoBoxColour(), qPrintable(saved(image, qsl("info-box"))));
        QVERIFY2(image.pixelColor(12, 12) != infoBoxColour(), qPrintable(saved(image, qsl("info-box"))));
    }

    // Following the player into another area drops the selected rooms left behind, and says the area changed
    void followingThePlayerIntoAnotherAreaPrunesTheSelection()
    {
        setUpPlayerView();
        const int otherAreaId = roomDB()->addArea(qsl("Left behind"));
        constexpr int roomLeftBehind = 3;
        QVERIFY(map()->addRoom(roomLeftBehind));
        QVERIFY(map()->setRoomArea(roomLeftBehind, otherAreaId));
        QVERIFY(map()->setRoomCoordinates(roomLeftBehind, 0, 0, 0));
        const auto calls = showInfoBox();
        auto removeInfoBox = qScopeGuard([this]() {
            hideInfoBox();
        });
        TMapPainter::View view = playerView();
        view.mAreaID = otherAreaId;
        view.mLastViewedAreaID = otherAreaId;
        view.mMultiSelectionSet = {scmWestRoom, roomLeftBehind};
        view.mMultiSelectionHighlightRoomId = roomLeftBehind;
        view.mSelectionListVisible = true;
        view.mSelectionListWidth = 100;

        TMapPainter painter;
        TMapPainter::PaintResult result;
        const QImage image = paintedView(painter, view, result);

        QVERIFY(result.selectionPruned);
        QCOMPARE(result.view.mMultiSelectionSet, QSet<int>{scmWestRoom});
        QCOMPARE(result.view.mMultiSelectionHighlightRoomId, scmWestRoom);
        QVERIFY(!result.view.mSelectionListVisible);
        QVERIFY(result.areaChanged.has_value());
        QCOMPARE(result.areaChanged->first, mAreaId);
        QCOMPARE(result.areaChanged->second, otherAreaId);
        QCOMPARE(result.view.mLastViewedAreaID, mAreaId);
        QCOMPARE(calls->roomId, scmWestRoom);
        QCOMPARE(calls->selectionSize, 1);
        QVERIFY2(image.pixelColor(12, 12) == infoBoxColour(), qPrintable(saved(image, qsl("pruned"))));
    }

    // A click on an area exit's marker is handed back as a speedwalk to the room it leads to
    void aClickOnAnAreaExitIsHandedBackAsAPendingSpeedwalk()
    {
        setUpPlayerView();
        const int otherAreaId = roomDB()->addArea(qsl("Through the exit"));
        constexpr int roomThroughTheExit = 3;
        QVERIFY(map()->addRoom(roomThroughTheExit));
        QVERIFY(map()->setRoomArea(roomThroughTheExit, otherAreaId));
        QVERIFY(map()->setRoomCoordinates(roomThroughTheExit, 4, 0, 0));
        QVERIFY(map()->setExit(scmEastRoom, roomThroughTheExit, DIR_EAST));
        TMapPainter::View view = playerView();
        view.mAreaID = mAreaId;
        view.mPick = true;
        view.mStartSpeedWalk = true;
        // The marker is a room's width beyond the room the exit leaves
        view.mPHighlight = eastCentreInView() + QPoint(40, 0);

        TMapPainter painter;
        TMapPainter::PaintResult result;
        paintedView(painter, view, result);

        QVERIFY(!result.view.mPick);
        QVERIFY(!result.view.mStartSpeedWalk);
        QVERIFY(result.pendingSpeedWalk.has_value());
        QCOMPARE(result.pendingSpeedWalk->first, scmWestRoom);
        QCOMPARE(result.pendingSpeedWalk->second, roomThroughTheExit);
    }

    // The mapper widget draws through the painter, so it shows the same view
    void theMapperWidgetPaintsTheSameView()
    {
        setUpPlayerView();
        showInfoBox();
        auto removeInfoBox = qScopeGuard([this]() {
            hideInfoBox();
        });
        T2DMap mapperMap;
        mapperMap.mpMap = map();
        mapperMap.mpHost = mpHost;
        mapperMap.init();
        mapperMap.setPlayerRoomStyle(map()->mPlayerRoomStyle);
        mapperMap.resize(scmImageWidth, scmImageHeight);

        const QImage image = mapperMap.grab().toImage().convertToFormat(QImage::Format_ARGB32);

        QCOMPARE(image.size(), QSize(scmImageWidth, scmImageHeight));
        const QString failure = probeFailure(image);
        QVERIFY2(failure.isEmpty(), qPrintable(failure + qsl("; ") + saved(image, qsl("mapper-widget"))));
        QCOMPARE(mapperMap.getAreaId(), mAreaId);
        QCOMPARE(mapperMap.getCenterRoomId(), scmWestRoom);
    }

    // Viewing, the map cannot be panned so far that no room is left in view; editing, it can go anywhere. Each view
    // goes by its own mode, as map windows keep one apiece, whatever the profile's says.
    void viewingKeepsTheMapsRoomsInView()
    {
        setUpPlayerView();
        hideInfoBox();
        const bool savedViewOnly = mpHost->mMapViewOnly;
        auto restore = qScopeGuard([this, savedViewOnly]() {
            mpHost->mMapViewOnly = savedViewOnly;
        });
        // Panned a hundred rooms east of the east room, the player's room still the one the view last followed
        TMapPainter::View panned = playerView();
        panned.mAreaID = mAreaId;
        panned.mRoomID = scmWestRoom;
        panned.mShiftMode = true;
        panned.mMapCenterX = 102.0;
        panned.mMapCenterY = 0.0;

        for (const bool viewOnly : {true, false}) {
            panned.mMapViewOnly = viewOnly;
            mpHost->mMapViewOnly = !viewOnly;
            // A pending move would centre on the player instead, whatever the pan
            map()->mNewMove = false;
            TMapPainter painter;
            TMapPainter::PaintResult result;
            const QImage image = paintedView(painter, panned, result);
            if (viewOnly) {
                // The east room, at x 2, is a room in from the view's west edge
                QVERIFY2(result.view.mMapCenterX < 102.0, qPrintable(saved(image, qsl("pan-viewing"))));
                const qreal westEdge = result.view.mMapCenterX - result.view.xspan / 2.0;
                QVERIFY2(westEdge <= 1.0 + 1e-6, qPrintable(qsl("the view starts at x %1, past the east room. %2").arg(westEdge).arg(saved(image, qsl("pan-viewing")))));
                QVERIFY2(holds(image, QColor(Qt::blue)), qPrintable(saved(image, qsl("pan-viewing"))));
            } else {
                QCOMPARE(result.view.mMapCenterX, 102.0);
            }
        }
    }

    // The same north and south. The rooms are moved off y 0, where a y bound with its sign flipped would be the same,
    // to 3 north: the view's y runs south, so its rooms are at -3 there, and must stay a room inside either edge
    void viewingKeepsTheMapsRoomsInViewNorthAndSouth()
    {
        setUpPlayerView();
        hideInfoBox();
        for (const int roomId : {scmWestRoom, scmEastRoom}) {
            TRoom* pRoom = roomDB()->getRoom(roomId);
            QVERIFY(map()->setRoomCoordinates(roomId, pRoom->x(), 3, 0));
        }
        TMapPainter::View panned = playerView();
        panned.mAreaID = mAreaId;
        panned.mRoomID = scmWestRoom;
        panned.mShiftMode = true;
        panned.mMapViewOnly = true;
        panned.mMapCenterX = 1.0;

        for (const qreal pannedTo : {100.0, -100.0}) {
            panned.mMapCenterY = pannedTo;
            map()->mNewMove = false;
            TMapPainter painter;
            TMapPainter::PaintResult result;
            const QImage image = paintedView(painter, panned, result);
            const qreal northEdge = result.view.mMapCenterY - result.view.yspan / 2.0;
            const qreal southEdge = result.view.mMapCenterY + result.view.yspan / 2.0;
            if (pannedTo > 0) {
                QVERIFY2(northEdge <= -4.0 + 1e-6, qPrintable(qsl("panned south, the view starts at y %1, past the rooms at -3. %2").arg(northEdge).arg(saved(image, qsl("pan-south")))));
            } else {
                QVERIFY2(southEdge >= -2.0 - 1e-6, qPrintable(qsl("panned north, the view ends at y %1, short of the rooms at -3. %2").arg(southEdge).arg(saved(image, qsl("pan-north")))));
            }
            QVERIFY2(holds(image, QColor(Qt::blue)), qPrintable(saved(image, pannedTo > 0 ? qsl("pan-south") : qsl("pan-north"))));
        }
    }

    // A label shows on a level of its own, such as a legend, and far off from the rooms, so it is as much worth reaching
    void viewingAMapLabelIsAsMuchWorthReachingAsARoom()
    {
        setUpPlayerView();
        hideInfoBox();
        TArea* pArea = roomDB()->getArea(mAreaId);
        QVERIFY(pArea);
        const auto removeLabels = qScopeGuard([pArea]() {
            pArea->mMapLabels.clear();
        });
        QVERIFY(map()->setRoomCoordinates(scmEastRoom, 2, 0, 5));
        TMapLabel legend;
        legend.pos = QVector3D(0, 0, 1);
        legend.size = QSizeF(1, 1);
        pArea->mMapLabels.insert(1, legend);
        TMapLabel farOff;
        farOff.pos = QVector3D(50, 0, 0);
        farOff.size = QSizeF(2, 1);
        pArea->mMapLabels.insert(2, farOff);

        // The level buttons stop at the label's level
        const bool savedViewOnly = mpHost->mMapViewOnly;
        auto restore = qScopeGuard([this, savedViewOnly]() {
            mpHost->mMapViewOnly = savedViewOnly;
        });
        mpHost->mMapViewOnly = true;
        T2DMap mapperMap;
        mapperMap.mpMap = map();
        mapperMap.mpHost = mpHost;
        mapperMap.init();
        mapperMap.resize(scmImageWidth, scmImageHeight);
        mapperMap.grab();
        QCOMPARE(mapperMap.getZLevel(), 0);
        mapperMap.slot_shiftZup();
        QCOMPARE(mapperMap.getZLevel(), 1);

        // and panning reaches the label far off on the rooms' level
        TMapPainter::View panned = playerView();
        panned.mAreaID = mAreaId;
        panned.mRoomID = scmWestRoom;
        panned.mShiftMode = true;
        panned.mMapViewOnly = true;
        panned.mMapCenterX = 51.0;
        panned.mMapCenterY = 0.0;
        map()->mNewMove = false;
        TMapPainter painter;
        TMapPainter::PaintResult result;
        const QImage image = paintedView(painter, panned, result);
        QVERIFY2(qFuzzyCompare(result.view.mMapCenterX, 51.0), qPrintable(qsl("panned to the label, the view was held at x %1. %2").arg(result.view.mMapCenterX).arg(saved(image, qsl("pan-label")))));
    }

    // A level with neither rooms nor labels, which a script can still show, is not held to the rooms of other levels
    void viewingALevelWithNothingOnItIsNotHeldToOtherLevels()
    {
        setUpPlayerView();
        hideInfoBox();
        TMapPainter::View panned = playerView();
        panned.mAreaID = mAreaId;
        panned.mRoomID = scmWestRoom;
        panned.mShiftMode = true;
        panned.mMapViewOnly = true;
        panned.mMapCenterZ = 3;
        panned.mMapCenterX = 102.0;
        panned.mMapCenterY = 0.0;
        map()->mNewMove = false;
        TMapPainter painter;
        TMapPainter::PaintResult result;
        const QImage image = paintedView(painter, panned, result);
        QVERIFY2(qFuzzyCompare(result.view.mMapCenterX, 102.0),
                 qPrintable(qsl("on an empty level the view was held at x %1. %2").arg(result.view.mMapCenterX).arg(saved(image, qsl("pan-empty-level")))));
    }

    // While the mapper's 3D view shows, its level buttons step it a level at a time, and the 2D map steps with it
    void viewingTheLevelButtonsStepWithTheThreeDView()
    {
        setUpPlayerView();
        hideInfoBox();
        QVERIFY(map()->setRoomCoordinates(scmEastRoom, 2, 0, 5));
        const bool savedViewOnly = mpHost->mMapViewOnly;
        auto restore = qScopeGuard([this, savedViewOnly]() {
            mpHost->mMapViewOnly = savedViewOnly;
        });
        mpHost->mMapViewOnly = true;
        T2DMap mapperMap;
        mapperMap.mpMap = map();
        mapperMap.mpHost = mpHost;
        mapperMap.init();
        mapperMap.resize(scmImageWidth, scmImageHeight);
        mapperMap.grab();
        mapperMap.mStepsWith3DView = true;

        mapperMap.slot_shiftZup();
        QCOMPARE(mapperMap.getZLevel(), 1);
    }

    // Viewing, the level buttons go to the next level with rooms and no further; editing, a level at a time
    void viewingTheLevelButtonsGoOnlyToLevelsWithRooms()
    {
        setUpPlayerView();
        hideInfoBox();
        QVERIFY(map()->setRoomCoordinates(scmEastRoom, 2, 0, 5));
        const bool savedViewOnly = mpHost->mMapViewOnly;
        auto restore = qScopeGuard([this, savedViewOnly]() {
            mpHost->mMapViewOnly = savedViewOnly;
        });
        mpHost->mMapViewOnly = true;
        T2DMap mapperMap;
        mapperMap.mpMap = map();
        mapperMap.mpHost = mpHost;
        mapperMap.init();
        mapperMap.resize(scmImageWidth, scmImageHeight);
        mapperMap.grab();
        QCOMPARE(mapperMap.getZLevel(), 0);

        mapperMap.slot_shiftZdown();
        QCOMPARE(mapperMap.getZLevel(), 0);
        mapperMap.slot_shiftZup();
        QCOMPARE(mapperMap.getZLevel(), 5);
        mapperMap.slot_shiftZup();
        QCOMPARE(mapperMap.getZLevel(), 5);

        mpHost->mMapViewOnly = false;
        mapperMap.mMapViewOnly = false;
        mapperMap.slot_shiftZup();
        QCOMPARE(mapperMap.getZLevel(), 6);
    }

    // centerview() pans the main mapper to a room as a drag would: the player stays where they are, and the view only
    // goes back to them once they move
    void theMapperPansToARoomWithoutMovingThePlayer()
    {
        setUpPlayerView();
        hideInfoBox();
        T2DMap mapperMap;
        mapperMap.mpMap = map();
        mapperMap.mpHost = mpHost;
        mapperMap.init();
        mapperMap.setPlayerRoomStyle(map()->mPlayerRoomStyle);
        mapperMap.resize(scmImageWidth, scmImageHeight);
        const auto centre = [&mapperMap]() {
            return mapperMap.grab().toImage().convertToFormat(QImage::Format_ARGB32).pixelColor(westCentreInView());
        };
        QCOMPARE(centre(), markerColour());

        QVERIFY(mapperMap.centerview(scmEastRoom).first);
        // A second frame too: the pan has to outlast the one it was made for
        for (int frame = 0; frame < 2; ++frame) {
            QCOMPARE(centre(), QColor(Qt::blue));
        }
        QCOMPARE(map()->mRoomIdHash.value(map()->mProfileName), scmWestRoom);

        map()->mRoomIdHash[map()->mProfileName] = scmEastRoom;
        QCOMPARE(centre(), markerColour());
    }

    // The info box's Lua reads the area from the mapper, as getMapZoom() and setMapZoom() do, so the frame has moved it
    // there by then; and an export from that Lua leaves the frame to finish as it was drawing it
    void theInfoBoxLuaSeesTheFramesAreaAndCanExport()
    {
        setUpPlayerView();
        T2DMap mapperMap;
        mapperMap.mpMap = map();
        mapperMap.mpHost = mpHost;
        mapperMap.init();
        mapperMap.setPlayerRoomStyle(map()->mPlayerRoomStyle);
        mapperMap.resize(scmImageWidth, scmImageHeight);
        const QString exportFile = qsl("%1/from-the-info-box.png").arg(mConfigDir.path());
        QList<int> areasSeen;
        map()->mMapInfoContributorManager->registerContributor(qsl("MapPainterTest"), [&mapperMap, &areasSeen, exportFile, this](int, int, int, int, QColor&) {
            areasSeen.append(mapperMap.getAreaId());
            if (areasSeen.size() == 1) {
                mapperMap.exportAreaToImage(mAreaId, exportFile, 0, 1.0);
            }
            return MapInfoProperties{false, false, qsl("Painted by the test"), QColor(Qt::white)};
        });
        mpHost->mMapInfoContributors = {qsl("MapPainterTest")};
        auto removeInfoBox = qScopeGuard([this]() {
            hideInfoBox();
        });

        const QImage image = mapperMap.grab().toImage().convertToFormat(QImage::Format_ARGB32);
        mapperMap.grab();

        QCOMPARE(areasSeen, (QList<int>{mAreaId, mAreaId}));
        QVERIFY(!exported(&mapperMap, exportFile).isNull());
        const QString failure = probeFailure(image);
        QVERIFY2(failure.isEmpty(), qPrintable(failure + qsl("; ") + saved(image, qsl("info-box-export"))));
        QCOMPARE(roomDB()->getArea(mAreaId)->get2DMapZoom(), scmViewZoom);
        QCOMPARE(mapperMap.getAreaId(), mAreaId);
        QCOMPARE(mapperMap.getCenterRoomId(), scmWestRoom);
    }

    // Square and round rooms make their symbols at different sizes, and each painter keeps its own, so one painter
    // switching to round rooms leaves another to remake its symbols when it switches
    void eachPainterRemakesItsSymbolsForRoundRooms()
    {
        setUpPlayerView();
        hideInfoBox();
        roomDB()->getRoom(scmEastRoom)->mSymbol = qsl("W");
        TMapPainter::View roundView = playerView();
        roundView.mBubbleMode = true;

        TMapPainter painter;
        TMapPainter otherPainter;
        TMapPainter freshPainter;
        TMapPainter::PaintResult squareResult;
        paintedView(painter, playerView(), squareResult);
        TMapPainter::PaintResult result;
        paintedView(otherPainter, roundView, result);
        // As the painter's caller keeps the view between frames, so the room size the symbols were made at
        TMapPainter::View roundAgain = squareResult.view;
        roundAgain.mBubbleMode = true;
        const QImage round = paintedView(painter, roundAgain, result);
        const QImage fresh = paintedView(freshPainter, roundView, result);
        QVERIFY2(round == fresh, qPrintable(saved(round, qsl("round")) + qsl("; ") + saved(fresh, qsl("round-fresh"))));
    }

    // A grid mode room fills its whole cell, so its symbol is made at a different size: switching an area in or out
    // of grid mode at the same zoom must not reuse the symbols made for the other mode
    void switchingGridModeRemakesTheSymbols()
    {
        setUpPlayerView();
        hideInfoBox();
        TArea* pArea = roomDB()->getArea(mAreaId);

        // The player's room is drawn apart from the rest in grid mode; a see-through marker leaves its symbol visible
        map()->mPlayerRoomInnerColor = Qt::transparent;
        map()->mPlayerRoomOuterColor = Qt::transparent;
        for (const int roomId : {scmEastRoom, scmWestRoom}) {
            TRoom* pRoom = roomDB()->getRoom(roomId);
            for (const bool startInGridMode : {false, true}) {
                pRoom->mSymbol = qsl("W");
                pArea->gridMode = startInGridMode;
                TMapPainter painter;
                TMapPainter freshPainter;
                TMapPainter::PaintResult result;
                paintedView(painter, playerView(), result);
                pArea->gridMode = !startInGridMode;
                const QImage switched = paintedView(painter, result.view, result);
                const QImage fresh = paintedView(freshPainter, playerView(), result);
                const QString name = qsl("room%1-%2").arg(QString::number(roomId), startInGridMode ? qsl("out-of-grid") : qsl("into-grid"));
                QVERIFY2(switched == fresh, qPrintable(saved(switched, name) + qsl("; ") + saved(fresh, name + qsl("-fresh"))));
                pRoom->mSymbol.clear();
                TMapPainter blankPainter;
                const QImage blank = paintedView(blankPainter, playerView(), result);
                QVERIFY2(fresh != blank, qPrintable(qsl("no symbol was drawn, so the comparison proves nothing: ") + saved(fresh, name + qsl("-fresh"))));
            }
        }
    }

    // A double-click no room or area exit takes is spent with its frame, or a later one would act on whatever moved
    // under it
    void aClickNothingTakesIsSpentWithItsFrame()
    {
        setUpPlayerView();
        hideInfoBox();
        TMapPainter::View view = playerView();
        view.mPick = true;
        view.mStartSpeedWalk = true;
        view.mPHighlight = westCentreInView() - QPoint(80, 0);

        TMapPainter painter;
        TMapPainter::PaintResult result;
        paintedView(painter, view, result);

        QVERIFY(!result.view.mPick);
        QVERIFY(!result.view.mStartSpeedWalk);
        QVERIFY(!result.pendingSpeedWalk.has_value());
    }

    // So is one on a frame that draws no area, with or without saying why, or the first frame that has one would
    // act on it
    void aClickOnAFrameWithNoAreaIsSpent()
    {
        setUpPlayerView();
        hideInfoBox();
        TMapPainter::View view = playerView();
        view.mPick = true;
        view.mStartSpeedWalk = true;
        view.mPHighlight = eastCentreInView();
        // A secondary view stays on its own area, which may be gone
        view.mIsSecondaryView = true;
        view.mAreaID = mAreaId + 1;
        QVERIFY(!roomDB()->getArea(view.mAreaID));
        TMapPainter painter;
        TMapPainter::PaintResult result;
        paintedView(painter, view, result);
        QVERIFY(!result.view.mPick);
        QVERIFY(!result.view.mStartSpeedWalk);

        view.mIsSecondaryView = false;
        map()->mapClear();
        for (const bool suppressed : {false, true}) {
            view.mSuppressEmptyStateMessage = suppressed;
            paintedView(painter, view, result);
            QVERIFY(!result.view.mPick);
            QVERIFY(!result.view.mStartSpeedWalk);
        }
    }
};

#include "MapPainterTest.moc"
MUDLET_GROUPED_TEST_MAIN(MapPainterTest)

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

#include <QDir>
#include <QImage>
#include <QPainter>
#include <QPointer>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest/QtTest>

#include <algorithm>
#include <cmath>
#include <optional>

#include "Host.h"
#include "HostManager.h"
#include "MudletApp.h"
#include "PortableModeTestHelper.h"
#include "THeadlessSession.h"
#include "TLuaInterpreter.h"
#include "TMap.h"
#include "TMapViewFrontend.h"

#include "GroupedTest.h"

// An app that embeds Mudlet drawing the profile's 2D map, as the GUI's mapper shows it
class HeadlessSessionMapTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;

    static constexpr int scmWidth = 400;
    static constexpr int scmHeight = 300;
    static QColor westColour() { return QColor(200, 30, 30); }
    static QColor eastColour() { return QColor(30, 30, 200); }

    // Rooms 7 and 8 two apart, east and west of each other, in an area of that name, the map centred on 7; and
    // what a test reads of a speedwalk and of the selection
    static QString twoRoomsLua(const QString& area)
    {
        return qsl(R"lua(
headlessArea = addAreaName("%1")
for id, x in pairs({[7] = 0, [8] = 2}) do
  addRoom(id)
  setRoomArea(id, headlessArea)
  setRoomCoordinates(id, x, 0, 0)
end
setExit(7, 8, "e")
setExit(8, 7, "w")
setMapZoom(10, headlessArea)
centerview(7)
function doSpeedWalk() headlessWalk = table.concat(speedWalkDir, ",") .. " to " .. table.concat(speedWalkPath, ",") end
function headlessSelection()
  local selection = getMapSelection()
  local rooms = selection.rooms or {}
  table.sort(rooms)
  return table.concat(rooms, ",") .. " centre " .. tostring(selection.center)
end
)lua")
                .arg(area);
    }

    static bool writeProfile(const QString& name)
    {
        const QString saveFolder = MudletApp::getMudletPath(enums::profileXmlFilesPath, name);
        if (!QDir().mkpath(saveFolder)) {
            return false;
        }
        QFile saveFile(qsl("%1/2020-01-01#00-00-00.xml").arg(saveFolder));
        if (!saveFile.open(QIODevice::WriteOnly)) {
            return false;
        }
        saveFile.write(R"(<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE MudletPackage>
<MudletPackage version="1.001">
<HostPackage><Host></Host></HostPackage>
</MudletPackage>
)");
        return true;
    }

    static QString luaGlobalString(Host* host, const char* name)
    {
        lua_State* L = host->getLuaInterpreter()->getLuaGlobalState();
        lua_getglobal(L, name);
        const QString value = lua_isstring(L, -1) ? QString::fromUtf8(lua_tostring(L, -1)) : QString();
        lua_pop(L, 1);
        return value;
    }

    static QImage blankImage()
    {
        QImage image(scmWidth, scmHeight, QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::black);
        return image;
    }

    static std::optional<QImage> rendered(THeadlessSession& session)
    {
        QImage image = blankImage();
        QPainter painter(&image);
        if (!session.renderMap(painter, image.size())) {
            return std::nullopt;
        }
        painter.end();
        return image;
    }

    // The rooms the map's last draw put down, as "id:x,y" to the nearest pixel, lowest id first
    static QString whereDrawn(const THeadlessSession& session)
    {
        const auto view = session.mapView(THeadlessSession::MapTarget::script);
        if (!view) {
            return qsl("(none drawn)");
        }
        QList<THeadlessSession::MapRoom> rooms = view->rooms;
        std::sort(rooms.begin(), rooms.end(), [](const THeadlessSession::MapRoom& a, const THeadlessSession::MapRoom& b) {
            return a.id < b.id;
        });
        QStringList where;
        for (const THeadlessSession::MapRoom& room : rooms) {
            where.append(qsl("%1:%2,%3").arg(room.id).arg(qRound(room.position.x())).arg(qRound(room.position.y())));
        }
        return where.join(QLatin1Char(' '));
    }

    static QString saved(const QImage& image, const QString& name)
    {
        const QString path = qsl("%1/HeadlessSessionMapTest-%2.png").arg(QDir::tempPath(), name);
        return image.save(path) ? qsl("The image is at %1").arg(path) : qsl("The image could not be saved to %1").arg(path);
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
        QCOMPARE(MudletApp::getMudletPath(enums::mainPath), qsl("%1/mudlet").arg(mConfigDir.path()));
        QVERIFY2(!HostManager::self(), "A profile pool already exists, so a session cannot make its own.");
    }

    void cleanupTestCase() { mSavedXdg.isNull() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", mSavedXdg); }

    // Room 5 in the west area and room 6 in the east one, each the only room of its area and away from its
    // area's origin, so only a view centred on the room has it in the middle
    void test_anAppDrawsTheMapCentredOnThePlayer()
    {
        const QString name = qsl("Headless Map Drawn");
        QVERIFY(writeProfile(name));
        THeadlessSession session;
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);

        QVERIFY(!rendered(session));
        QCOMPARE(session.errorString(), qsl("No map is open; a script opens one, as with openMapWidget()."));

        QVERIFY(session.runLua(qsl(R"lua(
openMapWidget()
headlessWest = addAreaName("Headless West")
headlessEast = addAreaName("Headless East")
setCustomEnvColor(301, 200, 30, 30, 255)
setCustomEnvColor(302, 30, 30, 200, 255)
addRoom(5)
setRoomArea(5, headlessWest)
setRoomCoordinates(5, 3, 2, 0)
setRoomEnv(5, 301)
addRoom(6)
setRoomArea(6, headlessEast)
setRoomCoordinates(6, -4, 1, 0)
setRoomEnv(6, 302)
setMapZoom(10, headlessWest)
setMapZoom(10, headlessEast)
headlessAreaChanges = ""
registerAnonymousEventHandler("sysMapAreaChanged", function(_, areaId, lastAreaId)
  headlessAreaChanges = headlessAreaChanges .. areaId .. ":" .. lastAreaId .. " "
end)
headlessMapInfoCalls = 0
registerMapInfo("HeadlessCount", function(roomId)
  headlessMapInfoCalls = headlessMapInfoCalls + 1
  headlessMapInfoRoom = roomId
  return "counted"
end)
enableMapInfo("HeadlessCount")
-- With no player's room the mapper centres on whichever room the map hands it first
centerview(5)
)lua")));
        const QString westId = luaGlobalString(session.host(), "headlessWest");
        const QString eastId = luaGlobalString(session.host(), "headlessEast");
        // A ring with a clear middle, so the room shows through the player's marker
        TMap* pMap = session.host()->mpMap.data();
        pMap->mPlayerRoomStyle = 1;
        pMap->mPlayerRoomInnerDiameterPercentage = 70;
        QTest::qWait(50);

        QSignalSpy repaints(&session, &THeadlessSession::mapRepaintRequested);
        QVERIFY(session.runLua(qsl("centerview(5)")));
        QCOMPARE(repaints.count(), 0);
        QTRY_COMPARE_WITH_TIMEOUT(repaints.count(), 1, 5000);
        QCOMPARE(repaints.at(0).at(0).toString(), name);
        QTest::qWait(100);
        // centerview() asks for the area to be shown and for the player's area, which the GUI paints as one
        QCOMPARE(repaints.count(), 1);

        const std::optional<QImage> west = rendered(session);
        QVERIFY2(west, qPrintable(session.errorString()));
        QVERIFY2(west->pixelColor(scmWidth / 2, scmHeight / 2) == westColour(), qPrintable(saved(*west, qsl("west"))));
        QCOMPARE(luaGlobalString(session.host(), "headlessMapInfoCalls"), qsl("1"));
        QCOMPARE(luaGlobalString(session.host(), "headlessMapInfoRoom"), qsl("5"));
        QCOMPARE(luaGlobalString(session.host(), "headlessAreaChanges"), qsl("%1:-2 ").arg(westId));
        QVERIFY(rendered(session));
        QCOMPARE(luaGlobalString(session.host(), "headlessMapInfoCalls"), qsl("2"));
        {
            QImage image = blankImage();
            QPainter painter(&image);
            QVERIFY(!session.renderMap(painter, QSize(8, scmHeight)));
            QCOMPARE(session.errorString(), qsl("The map is drawn at 10 by 10 pixels or more, not 8 by 300."));
        }
        QCOMPARE(luaGlobalString(session.host(), "headlessMapInfoCalls"), qsl("2"));

        // Hidden, the map widget's view does not paint for itself, so only the app's draw follows the player
        QVERIFY(session.runLua(qsl("closeMapWidget()")));
        QVERIFY(session.runLua(qsl("centerview(6)")));
        QTRY_COMPARE_WITH_TIMEOUT(repaints.count(), 2, 5000);
        QTest::qWait(100);
        QCOMPARE(luaGlobalString(session.host(), "headlessAreaChanges"), qsl("%1:-2 ").arg(westId));
        const std::optional<QImage> east = rendered(session);
        QVERIFY2(east, qPrintable(session.errorString()));
        QVERIFY2(east->pixelColor(scmWidth / 2, scmHeight / 2) == eastColour(), qPrintable(saved(*east, qsl("east"))));
        QCOMPARE(luaGlobalString(session.host(), "headlessAreaChanges"), qsl("%1:-2 %2:%1 ").arg(westId, eastId));
        QCOMPARE(luaGlobalString(session.host(), "headlessMapInfoRoom"), qsl("6"));
        QVERIFY(rendered(session));
        QCOMPARE(luaGlobalString(session.host(), "headlessAreaChanges"), qsl("%1:-2 %2:%1 ").arg(westId, eastId));

        QVERIFY(session.shutdown(false));
        QVERIFY(!rendered(session));
        QCOMPARE(session.errorString(), qsl("No profile is open."));
    }

    // centerview(roomID, false) shows another room as a pan would and leaves the player where they are; the view
    // follows the player again once they move
    void test_centerviewCanShowARoomWithoutMovingThePlayer()
    {
        const QString name = qsl("Headless Map Panned");
        QVERIFY(writeProfile(name));
        THeadlessSession session;
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        QVERIFY(session.runLua(qsl(R"lua(
openMapWidget()
headlessWest = addAreaName("Headless West")
headlessEast = addAreaName("Headless East")
setCustomEnvColor(301, 200, 30, 30, 255)
setCustomEnvColor(302, 30, 30, 200, 255)
addRoom(5)
setRoomArea(5, headlessWest)
setRoomCoordinates(5, 3, 2, 0)
setRoomEnv(5, 301)
addRoom(6)
setRoomArea(6, headlessEast)
setRoomCoordinates(6, -4, 1, 0)
setRoomEnv(6, 302)
addRoom(7)
setRoomArea(7, headlessWest)
setRoomCoordinates(7, 5, 2, 0)
setRoomEnv(7, 301)
setMapZoom(10, headlessWest)
setMapZoom(10, headlessEast)
centerview(5)
)lua")));
        // A ring with a clear middle, so the room shows through the player's marker
        TMap* pMap = session.host()->mpMap.data();
        pMap->mPlayerRoomStyle = 1;
        pMap->mPlayerRoomInnerDiameterPercentage = 70;
        // paint() follows the player on the next pass of the event loop
        QTest::qWait(50);
        std::optional<QImage> image = rendered(session);
        QVERIFY2(image, qPrintable(session.errorString()));
        QVERIFY2(image->pixelColor(scmWidth / 2, scmHeight / 2) == westColour(), qPrintable(saved(*image, qsl("panned-start"))));

        QVERIFY(session.runLua(qsl("headlessPanned = tostring(centerview(6, false))")));
        QCOMPARE(luaGlobalString(session.host(), "headlessPanned"), qsl("true"));
        QTest::qWait(50);
        QCOMPARE(pMap->mRoomIdHash.value(session.host()->getName()), 5);
        // Drawn twice, as a pan has to survive the frame after it
        for (const QString& frame : {qsl("panned"), qsl("panned-again")}) {
            image = rendered(session);
            QVERIFY2(image, qPrintable(session.errorString()));
            QVERIFY2(image->pixelColor(scmWidth / 2, scmHeight / 2) == eastColour(), qPrintable(saved(*image, frame)));
        }
        QVERIFY(!session.mapView(THeadlessSession::MapTarget::script)->following);

        QVERIFY(session.runLua(qsl("centerview(7)")));
        QTest::qWait(50);
        image = rendered(session);
        QVERIFY2(image, qPrintable(session.errorString()));
        QVERIFY2(image->pixelColor(scmWidth / 2, scmHeight / 2) == westColour(), qPrintable(saved(*image, qsl("followed"))));
        QVERIFY(session.mapView(THeadlessSession::MapTarget::script)->following);

        // A move and then a pan before the next frame: the pan is the later request, so it is the one shown
        QVERIFY(session.runLua(qsl("centerview(5) centerview(6, false)")));
        QTest::qWait(50);
        image = rendered(session);
        QVERIFY2(image, qPrintable(session.errorString()));
        QVERIFY2(image->pixelColor(scmWidth / 2, scmHeight / 2) == eastColour(), qPrintable(saved(*image, qsl("moved-then-panned"))));

        // A view id beyond int's range is refused, not narrowed to 0, which would have moved the player
        QVERIFY(session.runLua(qsl("headlessHugeView = tostring(pcall(centerview, 7, 4294967296))")));
        QCOMPARE(luaGlobalString(session.host(), "headlessHugeView"), qsl("false"));
        QCOMPARE(pMap->mRoomIdHash.value(session.host()->getName()), 5);

        QVERIFY(session.shutdown(false));
    }

    // The GUI paints its map as the widget is shown, so an app hears it should draw when a script opens the map, shows
    // it again or replaces it with an embedded mapper, with nothing else changed
    void test_openingShowingOrReplacingTheMapAsksForADraw()
    {
        const QString name = qsl("Headless Map Shown");
        QVERIFY(writeProfile(name));
        THeadlessSession session;
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        QVERIFY(session.runLua(qsl(R"lua(
local area = addAreaName("Headless Shown")
addRoom(1)
setRoomArea(1, area)
)lua")));
        QSignalSpy repaints(&session, &THeadlessSession::mapRepaintRequested);
        QTest::qWait(100);
        QCOMPARE(repaints.count(), 0);

        QVERIFY(session.runLua(qsl("openMapWidget()")));
        QTRY_COMPARE_WITH_TIMEOUT(repaints.count(), 1, 5000);
        QVERIFY(session.runLua(qsl("closeMapWidget()")));
        QTest::qWait(100);
        QCOMPARE(repaints.count(), 1);
        QVERIFY(session.runLua(qsl("openMapWidget()")));
        QTRY_COMPARE_WITH_TIMEOUT(repaints.count(), 2, 5000);
        QVERIFY(session.runLua(qsl("closeMapWidget()")));
        QTest::qWait(100);
        QCOMPARE(repaints.count(), 2);
        QVERIFY(session.runLua(qsl("createMapper(0, 0, 400, 300)")));
        QTRY_COMPARE_WITH_TIMEOUT(repaints.count(), 3, 5000);
        QVERIFY2(rendered(session), qPrintable(session.errorString()));
        QVERIFY(session.shutdown(false));
    }

    // A map info contributor may replace the hidden map widget with an embedded mapper, as it may in the GUI, while
    // the draw that called it still paints the widget's view, which goes once the event loop runs, as the GUI's dock
    void test_aContributorReplacingTheMapWidgetLeavesTheDrawItsView()
    {
        const QString name = qsl("Headless Map Replaced");
        QVERIFY(writeProfile(name));
        THeadlessSession session;
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        QVERIFY(session.runLua(qsl(R"lua(
openMapWidget()
local area = addAreaName("Headless Replaced")
addRoom(1)
setRoomArea(1, area)
centerview(1)
closeMapWidget()
registerMapInfo("HeadlessReplace", function()
  if not headlessReplaced then
    headlessReplaced = tostring(createMapper(0, 0, 400, 300))
  end
  return "replacing"
end)
enableMapInfo("HeadlessReplace")
)lua")));
        QTest::qWait(50);
        const QPointer<QObject> widgetView = dynamic_cast<QObject*>(session.host()->mapViewFrontend());
        QVERIFY(widgetView);

        QVERIFY2(rendered(session), qPrintable(session.errorString()));
        QCOMPARE(luaGlobalString(session.host(), "headlessReplaced"), qsl("true"));
        QVERIFY(widgetView);
        QVERIFY(dynamic_cast<QObject*>(session.host()->mapViewFrontend()) != widgetView.data());
        QTRY_VERIFY_WITH_TIMEOUT(!widgetView, 5000);
        QVERIFY2(rendered(session), qPrintable(session.errorString()));
        QVERIFY(session.shutdown(false));
    }

    // Every draw calls the contributor again, so its error reaches the error console once rather than per draw
    void test_aFailingContributorReportsItsErrorOnce()
    {
        const QString name = qsl("Headless Map Info Error");
        QVERIFY(writeProfile(name));
        THeadlessSession session;
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        QVERIFY(session.runLua(qsl(R"lua(
openMapWidget()
local area = addAreaName("Headless Info Error")
addRoom(1)
setRoomArea(1, area)
centerview(1)
headlessFailures = 0
registerMapInfo("HeadlessFailing", function()
  headlessFailures = headlessFailures + 1
  error("headless map info failure")
end)
enableMapInfo("HeadlessFailing")
)lua")));
        QTest::qWait(50);
        QSignalSpy errors(session.host(), &Host::signal_errorConsolePrint);
        const auto reports = [&errors](const QString& text) {
            int count = 0;
            for (const QList<QVariant>& arguments : std::as_const(errors)) {
                count += arguments.at(0).toString().contains(text);
            }
            return count;
        };

        QVERIFY2(rendered(session), qPrintable(session.errorString()));
        QVERIFY2(rendered(session), qPrintable(session.errorString()));
        QVERIFY(luaGlobalString(session.host(), "headlessFailures").toInt() >= 2);
        QCOMPARE(reports(qsl("headless map info failure")), 1);

        // Registering it again is a new callback, whose error is news
        QVERIFY(session.runLua(qsl(R"lua(
registerMapInfo("HeadlessFailing", function() error("headless map info failure") end)
)lua")));
        QVERIFY2(rendered(session), qPrintable(session.errorString()));
        QVERIFY2(rendered(session), qPrintable(session.errorString()));
        QCOMPARE(reports(qsl("headless map info failure")), 2);

        // An error raised with something other than a string is reported by its type
        QVERIFY(session.runLua(qsl(R"lua(
registerMapInfo("HeadlessFailing", function() error({}) end)
)lua")));
        QVERIFY2(rendered(session), qPrintable(session.errorString()));
        QVERIFY2(rendered(session), qPrintable(session.errorString()));
        QCOMPARE(reports(qsl("headless map info failure")), 2);
        QCOMPARE(reports(qsl("error object is a table value")), 1);

        // A later error with different text is still reported, so one before GMCP arrives does not hide it
        QVERIFY(session.runLua(qsl(R"lua(
headlessMapInfoMode = "early"
registerMapInfo("HeadlessFailing", function()
  if headlessMapInfoMode == "early" then error("headless early failure") end
  if headlessMapInfoMode == "late" then error("headless late failure") end
  return "fine"
end)
)lua")));
        QVERIFY2(rendered(session), qPrintable(session.errorString()));
        QVERIFY(session.runLua(qsl(R"lua(headlessMapInfoMode = "working")lua")));
        QVERIFY2(rendered(session), qPrintable(session.errorString()));
        QVERIFY(session.runLua(qsl(R"lua(headlessMapInfoMode = "late")lua")));
        QVERIFY2(rendered(session), qPrintable(session.errorString()));
        QVERIFY2(rendered(session), qPrintable(session.errorString()));
        QCOMPARE(reports(qsl("headless late failure")), 1);

        // Failing for one room only, as when two views show different rooms, is still the one error
        QVERIFY(session.runLua(qsl(R"lua(
addRoom(2)
setRoomArea(2, getRoomArea(1))
registerMapInfo("HeadlessFailing", function(roomID)
  if roomID == 2 then error("headless room failure") end
  return "fine"
end)
)lua")));
        for (int i = 0; i < 3; ++i) {
            QVERIFY(session.runLua(qsl("centerview(1)")));
            QVERIFY2(rendered(session), qPrintable(session.errorString()));
            QVERIFY(session.runLua(qsl("centerview(2)")));
            QVERIFY2(rendered(session), qPrintable(session.errorString()));
        }
        QCOMPARE(reports(qsl("headless room failure")), 1);

        // Two views on rooms that fail differently take turns, which must not report both on every paint
        QVERIFY(session.runLua(qsl(R"lua(
registerMapInfo("HeadlessFailing", function(roomID)
  error("headless failure in room " .. roomID)
end)
)lua")));
        for (int i = 0; i < 3; ++i) {
            QVERIFY(session.runLua(qsl("centerview(1)")));
            QVERIFY2(rendered(session), qPrintable(session.errorString()));
            QVERIFY(session.runLua(qsl("centerview(2)")));
            QVERIFY2(rendered(session), qPrintable(session.errorString()));
        }
        QCOMPARE(reports(qsl("headless failure in room")), 2);

        // An error whose text changes on every call is not reported on every paint for ever, and the last report says so
        QVERIFY(session.runLua(qsl(R"lua(
headlessChangingCalls = 0
registerMapInfo("HeadlessFailing", function()
  headlessChangingCalls = headlessChangingCalls + 1
  error("headless changing failure " .. headlessChangingCalls)
end)
)lua")));
        for (int i = 0; i < 40; ++i) {
            QVERIFY2(rendered(session), qPrintable(session.errorString()));
        }
        QVERIFY(luaGlobalString(session.host(), "headlessChangingCalls").toInt() >= 40);
        QCOMPARE(reports(qsl("headless changing failure")), 17);
        QCOMPARE(reports(qsl("further errors from this map info are not shown")), 1);
        QVERIFY(session.shutdown(false));
    }

    // Room symbols are kept as pixmaps made at the room's size in the symbol font, so a draw after either changes
    // makes them again as the mapper does, and so does one after an export, which makes them at a size of its own
    void test_symbolsAreRemadeAfterTheirSizeFontOrAnExportChanges()
    {
        const QString name = qsl("Headless Map Symbols");
        QVERIFY(writeProfile(name));
        THeadlessSession session;
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        QVERIFY(session.runLua(qsl(R"lua(
openMapWidget()
headlessSymbolsArea = addAreaName("Headless Symbols")
setCustomEnvColor(301, 30, 30, 200, 255)
addRoom(1)
setRoomArea(1, headlessSymbolsArea)
setRoomEnv(1, 301)
setRoomChar(1, "W")
setMapZoom(10, headlessSymbolsArea)
centerview(1)
)lua")));
        TMap* pMap = session.host()->mpMap.data();
        pMap->mPlayerRoomStyle = 1;
        pMap->mPlayerRoomInnerDiameterPercentage = 70;
        QTest::qWait(50);
        // Another zoom is another room size, which makes the pixmaps again
        const auto remade = [&session]() -> std::optional<QImage> {
            if (!session.runLua(qsl("setMapZoom(11)")) || !rendered(session) || !session.runLua(qsl("setMapZoom(10)"))) {
                return std::nullopt;
            }
            return rendered(session);
        };

        const std::optional<QImage> before = rendered(session);
        QVERIFY(before);
        QVERIFY(session.runLua(qsl("setConfig('mapRoomSize', 8)")));
        const std::optional<QImage> resized = rendered(session);
        const std::optional<QImage> resizedRemade = remade();
        QVERIFY(resized && resizedRemade);
        QVERIFY2(*resized != *before, qPrintable(saved(*resized, qsl("resized"))));
        QVERIFY2(*resized == *resizedRemade, qPrintable(saved(*resized, qsl("resized")) + qsl("; ") + saved(*resizedRemade, qsl("resized-remade"))));

        QVERIFY(session.runLua(qsl("setConfig('mapSymbolFontScaling', 2.0)")));
        const std::optional<QImage> rescaled = rendered(session);
        const std::optional<QImage> rescaledRemade = remade();
        QVERIFY(rescaled && rescaledRemade);
        QVERIFY2(*rescaled != *resizedRemade, qPrintable(saved(*rescaled, qsl("rescaled"))));
        QVERIFY2(*rescaled == *rescaledRemade, qPrintable(saved(*rescaled, qsl("rescaled")) + qsl("; ") + saved(*rescaledRemade, qsl("rescaled-remade"))));

        const QString exportPath = qsl("%1/HeadlessSessionMapTest-symbols-export.png").arg(mConfigDir.path());
        QVERIFY(session.runLua(qsl("assert(exportAreaImage(headlessSymbolsArea, [[%1]]))").arg(exportPath)));
        const std::optional<QImage> afterExport = rendered(session);
        QVERIFY(afterExport);
        QVERIFY2(*afterExport == *rescaledRemade, qPrintable(saved(*afterExport, qsl("after-export"))));
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(exportPath), 10000);
        QVERIFY(session.shutdown(false));
    }

    // A map info contributor may export an area while the app draws, as it may while the GUI paints, and the draw
    // finishes with its own view: the next draw hears of no area change again, and the area keeps its zoom
    void test_anExportFromAContributorLeavesTheDrawItsView()
    {
        const QString name = qsl("Headless Map Exported Mid-draw");
        QVERIFY(writeProfile(name));
        THeadlessSession session;
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        const QString exportPath = qsl("%1/HeadlessSessionMapTest-mid-draw-export.png").arg(mConfigDir.path());
        QVERIFY(session.runLua(qsl(R"lua(
openMapWidget()
headlessExportArea = addAreaName("Headless Exported Mid-draw")
setCustomEnvColor(301, 30, 30, 200, 255)
addRoom(1)
setRoomArea(1, headlessExportArea)
setRoomEnv(1, 301)
setMapZoom(10, headlessExportArea)
centerview(1)
headlessAreaChanges = ""
registerAnonymousEventHandler("sysMapAreaChanged", function(_, areaId, lastAreaId)
  headlessAreaChanges = headlessAreaChanges .. areaId .. ":" .. lastAreaId .. " "
end)
registerMapInfo("HeadlessExport", function()
  if headlessExportPath and not headlessExported then
    headlessExported = tostring(exportAreaImage(headlessExportArea, headlessExportPath))
  end
  return "exporting"
end)
enableMapInfo("HeadlessExport")
)lua")));
        QTest::qWait(50);
        const QString areaId = luaGlobalString(session.host(), "headlessExportArea");
        const std::optional<QImage> before = rendered(session);
        QVERIFY2(before, qPrintable(session.errorString()));
        QCOMPARE(luaGlobalString(session.host(), "headlessAreaChanges"), qsl("%1:-2 ").arg(areaId));

        QVERIFY(session.runLua(qsl("headlessExportPath = [[%1]]").arg(exportPath)));
        QVERIFY(rendered(session));
        QCOMPARE(luaGlobalString(session.host(), "headlessExported"), qsl("true"));
        const std::optional<QImage> after = rendered(session);
        QVERIFY(after);

        QCOMPARE(luaGlobalString(session.host(), "headlessAreaChanges"), qsl("%1:-2 ").arg(areaId));
        QVERIFY(session.runLua(qsl("assert(getMapZoom(headlessExportArea) == 10)")));
        // Below the info box, whose render time a debug build prints
        const QRect belowInfoBox(0, scmHeight / 3, scmWidth, scmHeight - scmHeight / 3);
        QVERIFY2(after->copy(belowInfoBox) == before->copy(belowInfoBox), qPrintable(saved(*before, qsl("before-mid-draw-export")) + qsl("; ") + saved(*after, qsl("after-mid-draw-export"))));
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(exportPath), 10000);
        QVERIFY(session.shutdown(false));
    }

    // A repaint cue still queued as one run ends must not hold back the next run's first
    void test_aRepaintQueuedBeforeARestartDoesNotHoldBackTheNextRunsFirst()
    {
        const QString name = qsl("Headless Map Restarted");
        QVERIFY(writeProfile(name));
        THeadlessSession session;
        QSignalSpy repaints(&session, &THeadlessSession::mapRepaintRequested);
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        QVERIFY(session.runLua(qsl("openMapWidget()")));
        QVERIFY(session.shutdown(false));
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        // Whether the first run's cue went out depends on whether shutdown() turned the event loop before the run ended
        const qsizetype firstRunRepaints = repaints.count();
        QVERIFY(session.runLua(qsl("openMapWidget()")));
        // Posted behind the cue, as a later paint of the shown map would send another
        std::optional<qsizetype> repaintsByNextTurn;
        QMetaObject::invokeMethod(
                this,
                [&repaints, &repaintsByNextTurn]() {
                    repaintsByNextTurn = repaints.count();
                },
                Qt::QueuedConnection);
        QTRY_VERIFY_WITH_TIMEOUT(repaintsByNextTurn.has_value(), 5000);
        QCOMPARE(*repaintsByNextTurn, firstRunRepaints + 1);
        QVERIFY(session.shutdown(false));
    }

    // With mapCenterSmallAreas on, T2DMap centres an area that fits on the area rather than the player, which it
    // works out only once it knows its size, so a draw redoes the centring the shown mapper did before
    void test_aSmallAreaIsCentredAsTheMapperCentresIt()
    {
        const QString name = qsl("Headless Map Small Area");
        QVERIFY(writeProfile(name));
        THeadlessSession session;
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        session.host()->mMapperCenterSmallAreas = true;
        QVERIFY(session.runLua(qsl(R"lua(
openMapWidget()
local area = addAreaName("Headless Small")
setCustomEnvColor(301, 200, 30, 30, 255)
setCustomEnvColor(302, 30, 30, 200, 255)
addRoom(1)
setRoomArea(1, area)
setRoomCoordinates(1, 0, 0, 0)
setRoomEnv(1, 301)
addRoom(2)
setRoomArea(2, area)
setRoomCoordinates(2, 4, 0, 0)
setRoomEnv(2, 302)
setMapZoom(10, area)
centerview(1)
)lua")));
        TMap* pMap = session.host()->mpMap.data();
        pMap->mPlayerRoomStyle = 1;
        pMap->mPlayerRoomInnerDiameterPercentage = 70;
        QTest::qWait(50);

        // At a zoom of 10 the 300 pixels high view is 10 rooms high, so the rooms are 60 pixels either side of the middle
        const std::optional<QImage> image = rendered(session);
        QVERIFY2(image, qPrintable(session.errorString()));
        QVERIFY2(image->pixelColor(scmWidth / 2 - 60, scmHeight / 2) == westColour(), qPrintable(saved(*image, qsl("small-west"))));
        QVERIFY2(image->pixelColor(scmWidth / 2 + 60, scmHeight / 2) == eastColour(), qPrintable(saved(*image, qsl("small-east"))));
        QVERIFY(session.shutdown(false));
    }

    // Rooms 7 and 8 a room apart, 30 pixels to a room at a zoom of 10 in 300 pixels, so room 8 is 60 pixels right of
    // room 7 in the middle
    void test_anAppsClickOnAnOverlayIsTheScripts()
    {
        const QString name = qsl("Headless Map Overlay");
        QVERIFY(writeProfile(name));
        THeadlessSession session;
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        const THeadlessSession::MapPointerEvent onRoom8{.position = QPointF(scmWidth / 2 + 60, scmHeight / 2)};
        QVERIFY(session.runLua(qsl("openMapWidget()") + twoRoomsLua(qsl("Headless Overlay")) + qsl(R"lua(
local x, y, z = getRoomCoordinates(8)
addMapOverlay(getRoomArea(8), 'over8', {clickable = true, z = z, shapes = {{closed = true, points = {x - 0.4, y - 0.4, x + 0.4, y - 0.4, x + 0.4, y + 0.4, x - 0.4, y + 0.4}}}})
headlessOverlayEvents = {}
for _, name in ipairs({'sysMapWindowMousePressed', 'sysMapWindowOverlayClicked', 'sysMapWindowMouseDoubleClicked'}) do
  registerAnonymousEventHandler(name, function(event, button, area, x, y, z, room, overlay)
    headlessOverlayEvents[#headlessOverlayEvents + 1] = event .. ':' .. tostring(room) .. ':' .. tostring(overlay)
  end)
end
)lua")));
        QTest::qWait(50);
        QVERIFY(rendered(session));

        // The app reports no release, so its press on an overlay is also the overlay's click
        QVERIFY(session.mapPointer(onRoom8));
        QVERIFY(session.runLua(qsl("headlessSelected = headlessSelection()")));
        QCOMPARE(luaGlobalString(session.host(), "headlessSelected"), qsl(" centre nil"));
        QVERIFY(session.mapPointer({.type = THeadlessSession::MapPointerEvent::Type::doubleClick, .position = onRoom8.position}));
        QCOMPARE(luaGlobalString(session.host(), "headlessWalk"), QString());
        QVERIFY(session.runLua(qsl("headlessOverlayLog = table.concat(headlessOverlayEvents, ',')")));
        QCOMPARE(luaGlobalString(session.host(), "headlessOverlayLog"), qsl("sysMapWindowMousePressed:8:over8,sysMapWindowOverlayClicked:8:over8,sysMapWindowMouseDoubleClicked:8:over8"));

        // That double click is spent, so one on the room with the overlay gone walks there
        QVERIFY(session.runLua(qsl("removeMapOverlay(getRoomArea(8), 'over8')")));
        QVERIFY(session.mapPointer({.type = THeadlessSession::MapPointerEvent::Type::doubleClick, .position = onRoom8.position}));
        QCOMPARE(luaGlobalString(session.host(), "headlessWalk"), qsl("e to 8"));

        QVERIFY(session.shutdown(false));
    }

    // The app's press is also its click, so a press handler that takes the overlay away or shows another area leaves no click
    void test_anAppsPressThatRemovesTheOverlayOrLeavesTheAreaIsNoClick()
    {
        const QString name = qsl("Headless Map Overlay Gone");
        QVERIFY(writeProfile(name));
        THeadlessSession session;
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        const THeadlessSession::MapPointerEvent onRoom8{.position = QPointF(scmWidth / 2 + 60, scmHeight / 2)};
        QVERIFY(session.runLua(qsl("openMapWidget()") + twoRoomsLua(qsl("Headless Overlay Gone")) + qsl(R"lua(
local otherArea = addAreaName("Headless Elsewhere")
addRoom(9)
setRoomArea(9, otherArea)
setRoomCoordinates(9, 0, 0, 0)
addRoom(10)
setRoomArea(10, headlessArea)
setRoomCoordinates(10, 2, 0, 1)
function headlessAddOverlay()
  local x, y, z = getRoomCoordinates(8)
  addMapOverlay(getRoomArea(8), 'over8', {clickable = true, z = z, shapes = {{closed = true, points = {x - 0.4, y - 0.4, x + 0.4, y - 0.4, x + 0.4, y + 0.4, x - 0.4, y + 0.4}}}})
end
headlessAddOverlay()
headlessOnPress = nil
headlessOverlayEvents = {}
for _, name in ipairs({'sysMapWindowMousePressed', 'sysMapWindowOverlayClicked'}) do
  registerAnonymousEventHandler(name, function(event, button, area, x, y, z, room, overlay)
    headlessOverlayEvents[#headlessOverlayEvents + 1] = event .. ':' .. tostring(overlay)
    if event == 'sysMapWindowMousePressed' and headlessOnPress then headlessOnPress() end
  end)
end
)lua")));
        QTest::qWait(50);
        QVERIFY(rendered(session));

        QVERIFY(session.runLua(qsl("headlessOnPress = function() removeMapOverlay(getRoomArea(8), 'over8') end")));
        QVERIFY(session.mapPointer(onRoom8));
        QVERIFY(session.runLua(qsl("headlessOverlayLog = table.concat(headlessOverlayEvents, ',')")));
        QCOMPARE(luaGlobalString(session.host(), "headlessOverlayLog"), qsl("sysMapWindowMousePressed:over8"));

        // Showing another area at once, moving the player there for the next paint to follow, and showing another level
        for (const QString& centring : {qsl("centerview(9, false)"), qsl("centerview(9)"), qsl("centerview(10, false)")}) {
            QVERIFY(session.runLua(qsl("headlessAddOverlay() centerview(7) headlessOverlayEvents = {} headlessOnPress = function() %1 end").arg(centring)));
            QTest::qWait(50);
            QVERIFY(rendered(session));
            QVERIFY(session.mapPointer(onRoom8));
            QVERIFY(session.runLua(qsl("headlessOverlayLog = table.concat(headlessOverlayEvents, ',')")));
            QVERIFY2(luaGlobalString(session.host(), "headlessOverlayLog") == qsl("sysMapWindowMousePressed:over8"), qPrintable(centring));
        }

        QVERIFY(session.shutdown(false));
    }

    // The first frame at a zoom draws an overlay directly and the next stamps the pixmap made then, which must not
    // be told apart: not at its stroked, dashed and rounded edges or its text, and not at a fractional scale
    void test_aStampedOverlayLooksAsOneDrawnDirectly()
    {
        const QString name = qsl("Headless Map Overlay Stamped");
        QVERIFY(writeProfile(name));
        THeadlessSession session;
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        QVERIFY(session.runLua(qsl("openMapWidget()") + twoRoomsLua(qsl("Headless Overlay Stamped")) + qsl(R"lua(
addMapOverlay(headlessArea, 'outline', {shapes = {
  {closed = true, radius = 0.3, points = {-0.7, -0.6, 2.7, -0.6, 2.7, 0.9, -0.7, 0.9}, fill = {40, 120, 200, 90},
   color = {240, 200, 60, 200}, width = 0.15, dash = true, text = 'Edge text'},
  {points = {-0.5, 1.3, 1, 0.4, 2.5, 1.3}, width = 0.3, color = {200, 60, 60, 180}},
}})
)lua")));
        QTest::qWait(50);
        const auto frame = [&session](const qreal scale) -> std::optional<QImage> {
            QImage image(QSize(scmWidth, scmHeight) * scale, QImage::Format_ARGB32_Premultiplied);
            image.setDevicePixelRatio(scale);
            image.fill(Qt::black);
            QPainter painter(&image);
            if (!session.renderMap(painter, QSize(scmWidth, scmHeight))) {
                return std::nullopt;
            }
            painter.end();
            return image;
        };

        for (const qreal scale : {1.0, 1.25, 1.5}) {
            for (const QString& zoom : {qsl("10"), qsl("10.3"), qsl("10.7"), qsl("11.1")}) {
                QVERIFY(session.runLua(qsl("setMapZoom(%1, headlessArea)").arg(zoom)));
                const std::optional<QImage> direct = frame(scale);
                const std::optional<QImage> stamped = frame(scale);
                QVERIFY2(direct && stamped, qPrintable(session.errorString()));
                int differing = 0;
                int largest = 0;
                QRect spread;
                for (int y = 0; y < direct->height(); ++y) {
                    for (int x = 0; x < direct->width(); ++x) {
                        const QColor a = direct->pixelColor(x, y);
                        const QColor b = stamped->pixelColor(x, y);
                        if (a != b) {
                            ++differing;
                            largest = std::max({largest, std::abs(a.red() - b.red()), std::abs(a.green() - b.green()), std::abs(a.blue() - b.blue())});
                            spread |= QRect(x, y, 1, 1);
                        }
                    }
                }
                const QString where = qsl("scale %1 zoom %2: %3 pixels differ by up to %4 in %5,%6 %7x%8")
                                              .arg(scale)
                                              .arg(zoom)
                                              .arg(differing)
                                              .arg(largest)
                                              .arg(spread.x())
                                              .arg(spread.y())
                                              .arg(spread.width())
                                              .arg(spread.height());
                // Text blended into the pixmap and then onto the map may round a level apart from text blended once
                QVERIFY2(largest <= 2, qPrintable(where + qsl(". ") + saved(*direct, qsl("direct")) + qsl(", ") + saved(*stamped, qsl("stamped"))));
            }
        }
        QVERIFY(session.shutdown(false));
    }

    // No script hears the app's own map, so an overlay there leaves the room under it to the click
    void test_theAppsOwnMapWalksUnderAnOverlay()
    {
        const QString name = qsl("Headless App Map Overlay");
        QVERIFY(writeProfile(name));
        THeadlessSession session;
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        QVERIFY(session.runLua(twoRoomsLua(qsl("Headless App Overlay")) + qsl(R"lua(
local x, y, z = getRoomCoordinates(8)
addMapOverlay(getRoomArea(8), 'over8', {clickable = true, z = z, shapes = {{closed = true, points = {x - 0.4, y - 0.4, x + 0.4, y - 0.4, x + 0.4, y + 0.4, x - 0.4, y + 0.4}}}})
)lua")));
        // The walk starts here: with no player room the painter takes whichever room the hash gives first
        session.host()->mpMap->mRoomIdHash[session.host()->getName()] = 7;
        QImage image = blankImage();
        QPainter painter(&image);
        QVERIFY2(session.renderAppMap(painter, image.size()), qPrintable(session.errorString()));
        QVERIFY2(session.showRoomOnAppMap(8), qPrintable(session.errorString()));
        QVERIFY2(session.renderAppMap(painter, image.size()), qPrintable(session.errorString()));
        painter.end();

        // Where that frame drew room 8
        const auto view = session.mapView(THeadlessSession::MapTarget::app);
        QVERIFY(view);
        const auto room8 = std::find_if(view->rooms.cbegin(), view->rooms.cend(), [](const THeadlessSession::MapRoom& room) {
            return room.id == 8;
        });
        QVERIFY2(room8 != view->rooms.cend(), "the app's map drew no room 8");
        const QPointF onRoom8 = room8->position;
        QVERIFY2(session.appMapPointer({.position = onRoom8}), qPrintable(session.errorString()));
        QVERIFY2(session.appMapPointer({.type = THeadlessSession::MapPointerEvent::Type::doubleClick, .position = onRoom8}), qPrintable(session.errorString()));
        QCOMPARE(luaGlobalString(session.host(), "headlessWalk"), qsl("e to 8"));

        QVERIFY(session.shutdown(false));
    }

    void test_anAppClicksDoubleClicksAndZoomsTheMap()
    {
        using Pointer = THeadlessSession::MapPointerEvent;
        const QString name = qsl("Headless Map Pointer");
        QVERIFY(writeProfile(name));
        THeadlessSession session;
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        const Pointer onRoom8{.position = QPointF(scmWidth / 2 + 60, scmHeight / 2)};
        QVERIFY(!session.mapPointer(onRoom8));
        QCOMPARE(session.errorString(), qsl("No map is open; a script opens one, as with openMapWidget()."));

        QVERIFY(session.runLua(qsl("openMapWidget()") + twoRoomsLua(qsl("Headless Pointer")) + qsl(R"lua(
headlessPresses = 0
registerAnonymousEventHandler("sysMapWindowMousePressEvent", function() headlessPresses = headlessPresses + 1 end)
)lua")));
        QTest::qWait(50);
        QVERIFY(!session.mapPointer(onRoom8));
        QCOMPARE(session.errorString(), qsl("The map has not been drawn yet; the position is in what renderMap() drew."));
        QVERIFY(rendered(session));

        QSignalSpy repaints(&session, &THeadlessSession::mapRepaintRequested);
        QVERIFY(session.mapPointer(onRoom8));
        QCOMPARE(luaGlobalString(session.host(), "headlessPresses"), qsl("1"));
        QVERIFY(session.runLua(qsl("headlessSelected = headlessSelection()")));
        QCOMPARE(luaGlobalString(session.host(), "headlessSelected"), qsl("8 centre 8"));
        QTRY_COMPARE_WITH_TIMEOUT(repaints.count(), 1, 5000);
        QVERIFY(session.mapPointer({.position = QPointF(scmWidth / 2, scmHeight / 2), .modifiers = Qt::ControlModifier}));
        QVERIFY(session.runLua(qsl("headlessSelected = headlessSelection()")));
        // Either is nearest the middle of two, so which is the centre is left to the order of a QSet
        QVERIFY(luaGlobalString(session.host(), "headlessSelected").startsWith(qsl("7,8 centre ")));
        // A press away from the rooms clears the selection, and a right press only raises the event, its menu being
        // the GUI's
        QVERIFY(session.mapPointer({.position = QPointF(10, 10)}));
        QVERIFY(session.runLua(qsl("headlessSelected = headlessSelection()")));
        QCOMPARE(luaGlobalString(session.host(), "headlessSelected"), qsl(" centre nil"));
        QVERIFY(session.mapPointer({.position = onRoom8.position, .button = Qt::RightButton}));
        QVERIFY(session.runLua(qsl("headlessSelected = headlessSelection()")));
        QCOMPARE(luaGlobalString(session.host(), "headlessSelected"), qsl(" centre nil"));
        QCOMPARE(luaGlobalString(session.host(), "headlessPresses"), qsl("4"));

        QVERIFY(!session.mapPointer({.type = Pointer::Type::doubleClick, .position = onRoom8.position, .button = Qt::RightButton}));
        QCOMPARE(session.errorString(), qsl("Only a double-click of the left button acts on the map."));
        QCOMPARE(luaGlobalString(session.host(), "headlessWalk"), QString());
        QVERIFY(session.mapPointer({.type = Pointer::Type::doubleClick, .position = onRoom8.position}));
        QCOMPARE(luaGlobalString(session.host(), "headlessWalk"), qsl("e to 8"));

        // As the GUI's with invertMapZoom off, five notches turned towards the player zoom out about the pointer
        QVERIFY(!session.mapPointer({.type = Pointer::Type::wheel, .position = onRoom8.position, .angleDelta = QPoint(0, 59)}));
        QCOMPARE(session.errorString(), qsl("Less than half a notch of the wheel does not zoom the map."));
        QVERIFY(session.mapPointer({.type = Pointer::Type::wheel, .position = onRoom8.position, .angleDelta = QPoint(0, -600)}));
        QVERIFY(session.runLua(qsl("headlessZoom = getMapZoom()")));
        QVERIFY2(qFuzzyCompare(luaGlobalString(session.host(), "headlessZoom").toDouble(), 10.0 * std::pow(1.07, 5)), qPrintable(luaGlobalString(session.host(), "headlessZoom")));
        // Room 8 stays under the pointer
        const std::optional<QImage> zoomed = rendered(session);
        QVERIFY(zoomed);
        QVERIFY2(zoomed->pixelColor(onRoom8.position.toPoint()) != Qt::black, qPrintable(saved(*zoomed, qsl("zoomed"))));
        QVERIFY2(zoomed->pixelColor(onRoom8.position.toPoint() + QPoint(0, 12)) == Qt::black, qPrintable(saved(*zoomed, qsl("zoomed"))));

        QVERIFY(session.shutdown(false));
        QVERIFY(!session.mapPointer(onRoom8));
        QCOMPARE(session.errorString(), qsl("No profile is open."));
    }

    void test_anAppSwitchesTheMapBetweenViewingAndEditing()
    {
        const QString name = qsl("Headless Map Mode");
        QVERIFY(writeProfile(name));
        THeadlessSession session;
        QVERIFY(session.mapViewOnly());
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        // A save from before the setting was kept, as this one, is read as editing
        QVERIFY(!session.mapViewOnly());
        QVERIFY(!session.setMapViewOnly(true));
        QCOMPARE(session.errorString(), qsl("No map is open; a script opens one, as with openMapWidget()."));
        QVERIFY(!session.mapViewOnly());

        // Each map made in a profile saved as editing says so as it opens, as the GUI's does; one shown again does not
        QSignalSpy switched(&session, &THeadlessSession::mapViewOnlyChanged);
        QVERIFY(session.runLua(qsl(R"lua(
headlessModes = ""
registerAnonymousEventHandler("mapModeChangeEvent", function(_, mode)
  headlessModes = headlessModes .. mode .. (getMapZoom() and not headlessWithin and "(mapper);" or ";")
end)
registerAnonymousEventHandler("mapOpenEvent", function() headlessModes = headlessModes .. "open;" end)
headlessNewNameModes = ""
registerAnonymousEventHandler("sysMapModeChanged", function(_, mode) headlessNewNameModes = headlessNewNameModes .. mode .. ";" end)
headlessArea = addAreaName("Headless Mode Area")
headlessView = createMapView(headlessArea)
)lua")));
        // A secondary map view says so too, and carries the GUI's item
        QCOMPARE(luaGlobalString(session.host(), "headlessModes"), qsl("editing;"));
        QVERIFY(session.setMapViewOnly(true));
        QVERIFY(session.mapViewOnly());
        QCOMPARE(luaGlobalString(session.host(), "headlessModes"), qsl("editing;viewing;"));
        QCOMPARE(luaGlobalString(session.host(), "headlessNewNameModes"), qsl("editing;viewing;"));
        QCOMPARE(switched.count(), 1);
        QVERIFY(session.runLua(qsl("createMapView(headlessArea)")));
        QCOMPARE(luaGlobalString(session.host(), "headlessModes"), qsl("editing;viewing;"));
        QVERIFY(session.setMapViewOnly(false));
        QVERIFY(session.runLua(qsl("closeAllMapViews() headlessModes = ''")));
        QVERIFY(!session.setMapViewOnly(true));
        switched.clear();

        // The handler runs before the map is there, as the GUI's does
        QVERIFY(session.runLua(qsl("openMapWidget() closeMapWidget()")));
        QCOMPARE(luaGlobalString(session.host(), "headlessModes"), qsl("editing;open;"));
        QVERIFY(!session.setMapViewOnly(true));
        QCOMPARE(session.errorString(), qsl("No map is open; a script opens one, as with openMapWidget()."));
        QVERIFY(!session.mapViewOnly());
        // A handler that makes the mapper itself leaves that one, and the open event comes twice as in the GUI
        QVERIFY(session.runLua(qsl(R"lua(
registerAnonymousEventHandler("mapModeChangeEvent", function()
  if headlessWithin then return end
  headlessWithin = true
  headlessModes = headlessModes .. "in;"
  createMapper(0, 0, 50, 50)
  headlessModes = headlessModes .. "out;"
end)
createMapper(0, 0, 100, 100)
)lua")));
        QCOMPARE(luaGlobalString(session.host(), "headlessModes"), qsl("editing;open;editing;in;editing;open;out;open;"));
        QCOMPARE(switched.count(), 0);

        QVERIFY(session.setMapViewOnly(true));
        QCOMPARE(switched.count(), 1);
        switched.clear();
        QVERIFY(session.runLua(qsl("headlessModes = ''")));
        QVERIFY(session.setMapViewOnly(true));
        QCOMPARE(switched.count(), 0);
        QCOMPARE(luaGlobalString(session.host(), "headlessModes"), QString());
        QSignalSpy repaints(&session, &THeadlessSession::mapRepaintRequested);
        QVERIFY(session.setMapViewOnly(false));
        QVERIFY(!session.mapViewOnly());
        QVERIFY(!session.host()->mMapViewOnly);
        QCOMPARE(luaGlobalString(session.host(), "headlessModes"), qsl("editing;"));
        QCOMPARE(switched.count(), 1);
        QCOMPARE(switched.constLast().at(0).toString(), name);
        QCOMPARE(switched.constLast().at(1).toBool(), false);
        QTRY_COMPARE(repaints.count(), 1);

        QVERIFY(session.setMapViewOnly(true));
        QVERIFY(session.mapViewOnly());
        QCOMPARE(luaGlobalString(session.host(), "headlessModes"), qsl("editing;viewing;"));
        QCOMPARE(switched.count(), 2);
        QCOMPARE(switched.constLast().at(1).toBool(), true);

        QVERIFY(session.shutdown(false));
        QVERIFY(!session.setMapViewOnly(false));
        QCOMPARE(session.errorString(), qsl("No profile is open."));
        QVERIFY(session.mapViewOnly());
    }

    // While the map widget's map is being made the widget is there and its map is not, as in the GUI
    void test_aModeHandlerReachingTheMapWidgetBeingMadeFindsItThere()
    {
        struct Case
        {
            QString within;
            QString outer;
            QString heard;
            QString after;
        };
        const QList<Case> cases = {
                {qsl("return openMapWidget()"), qsl("openMapWidget()"), qsl("editing<true>open;"), qsl("true")},
                {qsl("return closeMapWidget()"), qsl("openMapWidget()"), qsl("editing<nil map widget already closed>open;"), qsl("true")},
                // One mapper is left: the widget the handler opened and hid goes as one hidden before does
                {qsl("openMapWidget() return closeMapWidget()"),
                 qsl("createMapper(0, 0, 100, 100)"),
                 qsl("editing<editing;open;true>open;"),
                 qsl("nil cannot create map widget. Do you already use an embedded mapper?")},
                // The mapper the handler made is left, with mapOpenEvent raised again as the map widget's map loads
                {qsl("return createMapper(0, 0, 100, 100)"),
                 qsl("openMapWidget()"),
                 qsl("editing<editing;open;true>open;"),
                 qsl("nil cannot create map widget. Do you already use an embedded mapper?")},
        };
        int number = 0;
        for (const Case& item : cases) {
            const QString name = qsl("Headless Map Mode Within %1").arg(++number);
            QVERIFY(writeProfile(name));
            THeadlessSession session;
            QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
            QVERIFY(!session.mapViewOnly());
            QVERIFY(session.runLua(qsl(R"lua(
headlessHeard = ""
local function said(ok, why) return tostring(ok) .. (why and " " .. why or "") end
registerAnonymousEventHandler("mapOpenEvent", function() headlessHeard = headlessHeard .. "open;" end)
registerAnonymousEventHandler("mapModeChangeEvent", function(_, mode)
  if headlessWithin then headlessHeard = headlessHeard .. mode .. ";" return end
  headlessWithin = true
  headlessHeard = headlessHeard .. mode .. "<"
  local result = said((function() %1 end)())
  headlessHeard = headlessHeard .. result .. ">"
end)
%2
headlessAfter = said(openMapWidget())
)lua")
                                           .arg(item.within, item.outer)));
            QCOMPARE(luaGlobalString(session.host(), "headlessHeard"), item.heard);
            QCOMPARE(luaGlobalString(session.host(), "headlessAfter"), item.after);
            QVERIFY(session.shutdown(false));
        }
    }

    // As over the GUI's map: getMapMousePosition() follows a move with no button held, and is nil once the mouse has
    // left the map, or the map it was over is gone
    void test_getMapMousePositionFollowsTheMouseAndForgetsIt()
    {
        const QString name = qsl("Headless Map Mouse Leaves");
        QVERIFY(writeProfile(name));
        THeadlessSession session;
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        QVERIFY(session.setMainWindowSize(QSize(800, 600)));
        QVERIFY(session.runLua(qsl(R"lua(
createMapper(100, 50, %1, %2)
headlessArea = addAreaName("Headless Mouse Leaves")
addRoom(5)
setRoomArea(5, headlessArea)
setRoomCoordinates(5, 3, 2, 4)
setMapZoom(10, headlessArea)
centerview(5)
function headlessMapMouse()
  local x, y, z = getMapMousePosition()
  if not x then
    return "nil " .. y
  end
  return string.format("%.1f %.1f %d", x, y, z)
end
)lua")
                                       .arg(scmWidth)
                                       .arg(scmHeight)));
        QTest::qWait(50);
        QVERIFY(rendered(session));
        const auto mapMouse = [&session]() {
            session.runLua(qsl("headlessMapMouseNow = headlessMapMouse()"));
            return luaGlobalString(session.host(), "headlessMapMouseNow");
        };
        using Type = THeadlessSession::WindowPointerEvent::Type;
        const QPointF centre(scmWidth / 2.0, scmHeight / 2.0);

        QVERIFY(session.pointer(qsl("mapper"), {.type = Type::move, .position = centre}));
        QCOMPARE(mapMouse(), qsl("3.0 2.0 4"));
        QVERIFY(session.pointer(qsl("mapper"), {.type = Type::leave, .position = centre}));
        QCOMPARE(mapMouse(), qsl("nil the mouse is not over the 2D map"));

        QVERIFY(session.pointer(qsl("mapper"), {.type = Type::move, .position = centre}));
        QCOMPARE(mapMouse(), qsl("3.0 2.0 4"));
        // Panned to another level and not drawn again yet: still the level of the frame the mouse is over
        QVERIFY(session.runLua(qsl("addRoom(6) setRoomArea(6, headlessArea) setRoomCoordinates(6, 0, 0, 7) assert(centerview(6, false))")));
        QCOMPARE(mapMouse(), qsl("3.0 2.0 4"));
        QVERIFY(session.runLua(qsl("deleteMap()")));
        QCOMPARE(mapMouse(), qsl("nil the mouse is not over the 2D map"));
        QVERIFY(session.shutdown(false));
    }

    void test_deleteMapRaisesSysMapDeleted()
    {
        const QString name = qsl("Headless Delete Map Event");
        QVERIFY(writeProfile(name));
        THeadlessSession session;
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        QVERIFY(session.runLua(qsl("mapDeletedCount = 0; registerAnonymousEventHandler('sysMapDeleted', function() mapDeletedCount = mapDeletedCount + 1 end); addRoom(1)")));
        QVERIFY(session.deleteMap());
        QCOMPARE(luaGlobalString(session.host(), "mapDeletedCount"), qsl("1"));
        QVERIFY(session.shutdown(false));
    }

    // getMapMousePosition() gives the map coordinates where the app last had the mouse on the map, already in what a
    // press raises
    void test_getMapMousePositionIsWhereTheAppHadTheMouseOnTheMap()
    {
        const QString name = qsl("Headless Map Mouse Coordinates");
        QVERIFY(writeProfile(name));
        THeadlessSession session;
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        QVERIFY(session.runLua(qsl(R"lua(
openMapWidget()
headlessArea = addAreaName("Headless Mouse Coordinates")
addRoom(5)
setRoomArea(5, headlessArea)
setRoomCoordinates(5, 3, 2, 4)
setMapZoom(10, headlessArea)
centerview(5)
function headlessMapMouse()
  local x, y, z = getMapMousePosition()
  if not x then
    return "nil " .. y
  end
  return string.format("%.1f %.1f %d", x, y, z)
end
registerAnonymousEventHandler("sysMapWindowMousePressEvent", function() headlessPressedOn = headlessMapMouse() end)
)lua")));
        QTest::qWait(50);
        const auto mapMouse = [&session]() {
            session.runLua(qsl("headlessMapMouseNow = headlessMapMouse()"));
            return luaGlobalString(session.host(), "headlessMapMouseNow");
        };
        QVERIFY(rendered(session));
        QCOMPARE(mapMouse(), qsl("nil the mouse is not over the 2D map"));

        // The view is centred on room 5, so the middle of what was drawn is its place
        QVERIFY(session.mapPointer({.position = QPointF(scmWidth / 2.0, scmHeight / 2.0)}));
        QCOMPARE(luaGlobalString(session.host(), "headlessPressedOn"), qsl("3.0 2.0 4"));
        QCOMPARE(mapMouse(), qsl("3.0 2.0 4"));
        // East and north are right and up on the screen
        QVERIFY(session.mapPointer({.position = QPointF(scmWidth - 1.0, 0.0)}));
        session.runLua(qsl("local x, y = getMapMousePosition() headlessFurther = tostring(x > 3 and y > 2)"));
        QCOMPARE(luaGlobalString(session.host(), "headlessFurther"), qsl("true"));
        QVERIFY(session.shutdown(false));
    }

    // The mapper is 100 by 50 into a user window the app put at 200 by 100 of the main window's area
    void test_getMousePositionFollowsTheMapsPointer()
    {
        using Pointer = THeadlessSession::MapPointerEvent;
        const QString name = qsl("Headless Map Mouse Position");
        QVERIFY(writeProfile(name));
        THeadlessSession session;
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        QVERIFY(session.setMainWindowSize(QSize(800, 600)));
        QVERIFY(session.runLua(qsl(R"lua(
openUserWindow("uw")
createMapper("uw", 100, 50, %1, %2)
headlessArea = addAreaName("Headless Mouse Position")
addRoom(7)
setRoomArea(7, headlessArea)
setRoomCoordinates(7, 0, 0, 0)
centerview(7)
function headlessMouse()
  local x, y = getMousePosition()
  return tostring(x) .. " " .. tostring(y)
end
registerAnonymousEventHandler("sysMapWindowMousePressEvent", function() headlessPressedAt = headlessMouse() end)
)lua")
                                       .arg(scmWidth)
                                       .arg(scmHeight)));
        QVERIFY(session.setUserWindowGeometry(qsl("uw"), QRect(200, 100, 550, 450), false));
        QTest::qWait(50);
        const auto mouse = [&session]() {
            session.runLua(qsl("headlessMouseNow = headlessMouse()"));
            return luaGlobalString(session.host(), "headlessMouseNow");
        };

        // Not before the map is drawn, which the position is in
        QVERIFY(!session.mapPointer({.position = QPointF(30, 40)}));
        QCOMPARE(mouse(), qsl("nil the profile has no main window"));
        QVERIFY(rendered(session));
        // What the press raises already reads where it was
        QVERIFY(session.mapPointer({.position = QPointF(30, 40)}));
        QCOMPARE(luaGlobalString(session.host(), "headlessPressedAt"), qsl("330 190"));
        QVERIFY(session.mapPointer({.type = Pointer::Type::wheel, .position = QPointF(10, 20), .angleDelta = QPoint(0, -600)}));
        QCOMPARE(mouse(), qsl("310 170"));
        // The pointer is there whether or not the map does anything for it
        QVERIFY(!session.mapPointer({.type = Pointer::Type::doubleClick, .position = QPointF(11, 21), .button = Qt::RightButton}));
        QCOMPARE(mouse(), qsl("311 171"));
        // but the GUI's mouse could not be over a mapper that does not show
        QVERIFY(session.runLua(qsl(R"(hideWindow("uw"))")));
        QVERIFY(session.mapPointer({.position = QPointF(30, 40)}));
        QCOMPARE(luaGlobalString(session.host(), "headlessPressedAt"), qsl("311 171"));
        QVERIFY(session.shutdown(false));
    }

    // Rooms 7 and 8 as above, in a mapper 100 by 50 into the main window's area, drawn at its size
    void test_theWindowsPointerReachesTheMapper()
    {
        using Type = THeadlessSession::WindowPointerEvent::Type;
        const QString name = qsl("Headless Mapper Window Pointer");
        QVERIFY(writeProfile(name));
        THeadlessSession session;
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        QVERIFY(session.setMainWindowSize(QSize(800, 600)));
        QVERIFY(session.runLua(qsl("createMapper(100, 50, %1, %2)").arg(scmWidth).arg(scmHeight) + twoRoomsLua(qsl("Headless Mapper Window"))
                               + qsl(R"lua(
headlessPresses = 0
registerAnonymousEventHandler("sysMapWindowMousePressEvent", function()
  headlessPresses = headlessPresses + 1
  headlessPressedAt = table.concat({getMousePosition()}, " ")
end)
createLabel("glass", %1, %2, 50, 50, 1)
enableClickthrough("glass")
)lua")
                                         .arg(100 + scmWidth / 2 - 25)
                                         .arg(50 + scmHeight / 2 - 25)));
        QTest::qWait(50);
        const QPointF onRoom8(scmWidth / 2 + 60, scmHeight / 2);
        const auto global = [&session](const char* name, const QString& setting = QString()) {
            session.runLua(setting);
            return luaGlobalString(session.host(), name);
        };

        QVERIFY(!session.pointer(qsl("mapper"), {.type = Type::press, .position = onRoom8, .button = Qt::LeftButton, .buttons = Qt::LeftButton}));
        QCOMPARE(session.errorString(), qsl("The map has not been drawn yet; the position is in what renderMap() drew."));
        QVERIFY(session.pointer(qsl("mapper"), {.type = Type::release, .position = onRoom8, .button = Qt::LeftButton}));
        QVERIFY(rendered(session));

        // A press selects the room there and raises the map's event, at that point of the main window's area
        QVERIFY2(session.pointer(qsl("mapper"), {.type = Type::press, .position = onRoom8, .button = Qt::LeftButton, .buttons = Qt::LeftButton}), qPrintable(session.errorString()));
        QCOMPARE(global("headlessPresses"), qsl("1"));
        QCOMPARE(global("headlessPressedAt"), qsl("%1 %2").arg(100 + onRoom8.x()).arg(50 + onRoom8.y()));
        QCOMPARE(global("headlessSelected", qsl("headlessSelected = headlessSelection()")), qsl("8 centre 8"));
        // The GUI's drag with the left button would size a selection here, the map being edited, or pan a view-only map
        QVERIFY(!session.pointer(qsl("mapper"), {.type = Type::move, .position = QPointF(10, 10), .buttons = Qt::LeftButton}));
        QCOMPARE(session.errorString(), qsl("The map's drags are not available with no main window."));
        QVERIFY(session.pointer(qsl("mapper"), {.type = Type::release, .position = QPointF(10, 10), .button = Qt::LeftButton}));
        QVERIFY(session.pointer(qsl("mapper"), {.type = Type::move, .position = QPointF(10, 10)}));
        QCOMPARE(global("headlessPresses"), qsl("1"));

        // What the GUI's map ignores is taken: a double-click with any button but the left alone held
        QVERIFY(session.pointer(qsl("mapper"), {.type = Type::doubleClick, .position = onRoom8, .button = Qt::RightButton, .buttons = Qt::RightButton}));
        QVERIFY(session.pointer(qsl("mapper"), {.type = Type::release, .position = onRoom8, .button = Qt::RightButton}));
        QVERIFY(session.pointer(qsl("mapper"), {.type = Type::press, .position = onRoom8, .button = Qt::RightButton, .buttons = Qt::RightButton}));
        // and, while the map is only viewed, a move with the right button held
        session.host()->mMapViewOnly = true;
        QVERIFY2(session.pointer(qsl("mapper"), {.type = Type::move, .position = QPointF(10, 10), .buttons = Qt::RightButton}), qPrintable(session.errorString()));
        session.host()->mMapViewOnly = false;
        QVERIFY(!session.pointer(qsl("mapper"), {.type = Type::move, .position = QPointF(10, 10), .buttons = Qt::RightButton}));
        QVERIFY(session.pointer(qsl("mapper"), {.type = Type::doubleClick, .position = onRoom8, .button = Qt::LeftButton, .buttons = Qt::LeftButton | Qt::RightButton}));
        QVERIFY(session.pointer(qsl("mapper"), {.type = Type::release, .position = onRoom8, .button = Qt::LeftButton, .buttons = Qt::RightButton}));
        QVERIFY(session.pointer(qsl("mapper"), {.type = Type::release, .position = onRoom8, .button = Qt::RightButton}));
        QCOMPARE(global("headlessWalk"), QString());
        QVERIFY(session.pointer(qsl("mapper"), {.type = Type::doubleClick, .position = onRoom8, .button = Qt::LeftButton, .buttons = Qt::LeftButton}));
        QVERIFY(session.pointer(qsl("mapper"), {.type = Type::release, .position = onRoom8, .button = Qt::LeftButton}));
        QCOMPARE(global("headlessWalk"), qsl("e to 8"));

        // A click-through label over the mapper passes the press to the map, at the point under it: room 7
        QVERIFY(session.pointer(qsl("glass"), {.type = Type::press, .position = QPointF(25, 25), .button = Qt::LeftButton, .buttons = Qt::LeftButton}));
        QVERIFY(session.pointer(qsl("glass"), {.type = Type::release, .position = QPointF(25, 25), .button = Qt::LeftButton}));
        QCOMPARE(global("headlessPresses"), qsl("3"));
        QCOMPARE(global("headlessSelected", qsl("headlessSelected = headlessSelection()")), qsl("7 centre 7"));

        // and less than half a notch of the wheel
        QVERIFY(session.pointer(qsl("mapper"), {.type = Type::wheel, .position = onRoom8, .angleDelta = QPoint(0, 59)}));
        QCOMPARE(global("headlessZoom", qsl("headlessZoom = getMapZoom()")).toDouble(), 10.0);
        QVERIFY(session.pointer(qsl("mapper"), {.type = Type::wheel, .position = onRoom8, .angleDelta = QPoint(0, -600)}));
        const QString zoom = global("headlessZoom", qsl("headlessZoom = getMapZoom()"));
        QVERIFY2(qFuzzyCompare(zoom.toDouble(), 10.0 * std::pow(1.07, 5)), qPrintable(zoom));

        // A point of a mapper the script has resized is not that point of the map last drawn
        QVERIFY(session.runLua(qsl("createMapper(100, 50, %1, %2)").arg(scmWidth + 40).arg(scmHeight)));
        QTest::qWait(50);
        QVERIFY(!session.pointer(qsl("mapper"), {.type = Type::press, .position = onRoom8, .button = Qt::LeftButton, .buttons = Qt::LeftButton}));
        QCOMPARE(session.errorString(),
                 qsl("The map was last drawn at %1 by %2 pixels and its window is %3 by %2; the position is in what renderMap() drew.").arg(scmWidth).arg(scmHeight).arg(scmWidth + 40));
        QVERIFY(session.pointer(qsl("mapper"), {.type = Type::release, .position = onRoom8, .button = Qt::LeftButton}));
        QCOMPARE(global("headlessPresses"), qsl("3"));
        QVERIFY(session.shutdown(false));
    }

    // Rooms 7 and 8 in one area and room 9 in another, with the map widget open: a selection loses a room deleted
    // from the map, and the rooms left behind when the shown map follows the player into another area, as the GUI's
    void test_aSelectionLosesDeletedRoomsAndThoseLeftBehind()
    {
        const QString name = qsl("Headless Map Selection");
        QVERIFY(writeProfile(name));
        THeadlessSession session;
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        QVERIFY(session.runLua(qsl(R"lua(
openMapWidget()
local area = addAreaName("Headless Selected")
for id, x in pairs({[7] = 0, [8] = 2}) do
  addRoom(id)
  setRoomArea(id, area)
  setRoomCoordinates(id, x, 0, 0)
end
addRoom(9)
setRoomArea(9, addAreaName("Headless Elsewhere"))
setMapZoom(10, area)
centerview(7)
function headlessSelection()
  local selection = getMapSelection()
  local rooms = selection.rooms or {}
  table.sort(rooms)
  return table.concat(rooms, ",") .. " centre " .. tostring(selection.center)
end
)lua")));
        QTest::qWait(50);
        QVERIFY(rendered(session));
        const auto selection = [&session]() {
            return session.runLua(qsl("headlessSelected = headlessSelection()")) ? luaGlobalString(session.host(), "headlessSelected") : qsl("(failed)");
        };

        QVERIFY(session.mapPointer({.position = QPointF(scmWidth / 2 + 60, scmHeight / 2)}));
        QCOMPARE(selection(), qsl("8 centre 8"));
        QVERIFY(session.runLua(qsl("deleteRoom(8)")));
        QCOMPARE(selection(), qsl(" centre nil"));

        QVERIFY(session.mapPointer({.position = QPointF(scmWidth / 2, scmHeight / 2)}));
        QCOMPARE(selection(), qsl("7 centre 7"));
        QVERIFY(session.runLua(qsl("centerview(9)")));
        QTest::qWait(100);
        QCOMPARE(selection(), qsl(" centre nil"));
        QVERIFY(session.shutdown(false));
    }

    // Rooms 7 and 8 in one area and rooms 9 and 10 in another, each pair a room apart, with the map widget closed so
    // that only the app's draws move the view: a double-click acts on the frame the app drew, and no later one, nor
    // one that has followed the player since
    void test_aDoubleClickActsOnlyOnTheFrameTheAppDrew()
    {
        const QString name = qsl("Headless Map Double Click");
        QVERIFY(writeProfile(name));
        THeadlessSession session;
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        QVERIFY(session.runLua(qsl(R"lua(
openMapWidget()
local here = addAreaName("Headless Here")
local there = addAreaName("Headless There")
for id, room in pairs({[7] = {here, 0}, [8] = {here, 2}, [9] = {there, 0}, [10] = {there, 2}}) do
  addRoom(id)
  setRoomArea(id, room[1])
  setRoomCoordinates(id, room[2], 0, 0)
end
setExit(7, 8, "e")
setExit(8, 7, "w")
setExit(9, 10, "e")
setMapZoom(10, here)
setMapZoom(10, there)
centerview(7)
closeMapWidget()
function doSpeedWalk() headlessWalk = table.concat(speedWalkDir, ",") .. " to " .. table.concat(speedWalkPath, ",") end
)lua")));
        QTest::qWait(50);
        QVERIFY(rendered(session));

        // Nothing is a room west of room 7, until the player moves to room 8 and the view with them
        QVERIFY(session.mapPointer({.type = THeadlessSession::MapPointerEvent::Type::doubleClick, .position = QPointF(scmWidth / 2 - 60, scmHeight / 2)}));
        QCOMPARE(luaGlobalString(session.host(), "headlessWalk"), QString());
        QVERIFY(session.runLua(qsl("centerview(8)")));
        QVERIFY(rendered(session));
        QCOMPARE(luaGlobalString(session.host(), "headlessWalk"), QString());

        // Room 10 is east of room 9, but the app has not drawn the move there
        QVERIFY(session.runLua(qsl("centerview(9)")));
        QVERIFY(session.mapPointer({.type = THeadlessSession::MapPointerEvent::Type::doubleClick, .position = QPointF(scmWidth / 2 + 60, scmHeight / 2)}));
        QCOMPARE(luaGlobalString(session.host(), "headlessWalk"), QString());
        QVERIFY(rendered(session));
        QVERIFY(session.mapPointer({.type = THeadlessSession::MapPointerEvent::Type::doubleClick, .position = QPointF(scmWidth / 2 + 60, scmHeight / 2)}));
        QCOMPARE(luaGlobalString(session.host(), "headlessWalk"), qsl("e to 10"));
        QVERIFY(session.shutdown(false));
    }

    // Rooms 7 and 8 a room apart in one area at a zoom of 10 and room 9 in another at 20, with the map widget open, so
    // the view follows the player as the event loop runs: a press, a double-click and a wheel turn still act on what
    // the app drew, until it draws the move
    void test_thePointerActsOnWhatTheAppDrewBeforeItDrawsAMove()
    {
        using Pointer = THeadlessSession::MapPointerEvent;
        const QString name = qsl("Headless Map Undrawn Move");
        QVERIFY(writeProfile(name));
        THeadlessSession session;
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        QVERIFY(session.runLua(qsl(R"lua(
openMapWidget()
headlessHere = addAreaName("Headless Drawn")
headlessThere = addAreaName("Headless Not Drawn")
for id, room in pairs({[7] = {headlessHere, 0}, [8] = {headlessHere, 2}, [9] = {headlessThere, 0}}) do
  addRoom(id)
  setRoomArea(id, room[1])
  setRoomCoordinates(id, room[2], 0, 0)
end
setExit(8, 7, "w")
setMapZoom(10, headlessHere)
setMapZoom(20, headlessThere)
centerview(7)
function doSpeedWalk() headlessWalk = table.concat(speedWalkDir, ",") .. " to " .. table.concat(speedWalkPath, ",") end
function headlessSelection()
  local selection = getMapSelection()
  local rooms = selection.rooms or {}
  table.sort(rooms)
  return table.concat(rooms, ",") .. " centre " .. tostring(selection.center)
end
)lua")));
        QTest::qWait(50);
        QVERIFY(rendered(session));
        const auto selection = [&session]() {
            return session.runLua(qsl("headlessSelected = headlessSelection()")) ? luaGlobalString(session.host(), "headlessSelected") : qsl("(failed)");
        };
        const QPointF onRoom7(scmWidth / 2, scmHeight / 2);
        const QPointF onRoom8(scmWidth / 2 + 60, scmHeight / 2);

        QVERIFY(session.runLua(qsl("centerview(8)")));
        QTest::qWait(50);
        QVERIFY(session.mapPointer({.position = onRoom8}));
        QCOMPARE(selection(), qsl("8 centre 8"));
        QVERIFY(session.mapPointer({.position = onRoom7}));
        QCOMPARE(selection(), qsl("7 centre 7"));
        QVERIFY(session.mapPointer({.type = Pointer::Type::doubleClick, .position = onRoom7}));
        QCOMPARE(luaGlobalString(session.host(), "headlessWalk"), qsl("w to 7"));

        QVERIFY(session.runLua(qsl("centerview(9)")));
        QTest::qWait(50);
        QVERIFY(session.mapPointer({.type = Pointer::Type::wheel, .position = onRoom7, .angleDelta = QPoint(0, -600)}));
        QVERIFY(session.runLua(qsl("headlessZoomHere, headlessZoomThere = getMapZoom(headlessHere), getMapZoom(headlessThere)")));
        QVERIFY2(qFuzzyCompare(luaGlobalString(session.host(), "headlessZoomHere").toDouble(), 10.0 * std::pow(1.07, 5)), qPrintable(luaGlobalString(session.host(), "headlessZoomHere")));
        QCOMPARE(luaGlobalString(session.host(), "headlessZoomThere"), qsl("20"));

        // Drawn, the move is what the pointer acts on
        QVERIFY(rendered(session));
        QVERIFY(session.mapPointer({.position = onRoom7}));
        QCOMPARE(selection(), qsl("9 centre 9"));
        QVERIFY(session.shutdown(false));
    }

    // Rooms 7, 8 and 11 two map units apart in a row at a zoom of 10, so 60 pixels apart: a zoom from a script or the
    // wheel that the app has not drawn yet leaves a double-click and a press to hit the room drawn under them
    void test_thePointerActsOnWhatTheAppDrewBeforeItDrawsAZoom()
    {
        using Pointer = THeadlessSession::MapPointerEvent;
        const QString name = qsl("Headless Map Undrawn Zoom");
        QVERIFY(writeProfile(name));
        THeadlessSession session;
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        QVERIFY(session.runLua(qsl(R"lua(
openMapWidget()
local area = addAreaName("Headless Zoomed")
for id, x in pairs({[7] = 0, [8] = 2, [11] = 4}) do
  addRoom(id)
  setRoomArea(id, area)
  setRoomCoordinates(id, x, 0, 0)
end
setExit(7, 8, "e")
setExit(8, 11, "e")
setMapZoom(10, area)
centerview(7)
function doSpeedWalk() headlessWalk = table.concat(speedWalkDir, ",") .. " to " .. table.concat(speedWalkPath, ",") end
function headlessSelection()
  local selection = getMapSelection()
  local rooms = selection.rooms or {}
  table.sort(rooms)
  return table.concat(rooms, ",") .. " centre " .. tostring(selection.center)
end
)lua")));
        QTest::qWait(50);
        QVERIFY(rendered(session));
        const QPointF onRoom8(scmWidth / 2 + 60, scmHeight / 2);

        // At a zoom of 20 room 11 would be where room 8 was drawn
        QVERIFY(session.runLua(qsl("setMapZoom(20)")));
        QVERIFY(session.mapPointer({.type = Pointer::Type::doubleClick, .position = onRoom8}));
        QCOMPARE(luaGlobalString(session.host(), "headlessWalk"), qsl("e to 8"));
        QVERIFY(session.runLua(qsl("assert(getMapZoom() == 20)")));

        // A wheel turn about room 8 moves the view's centre and changes the zoom, neither of which is drawn yet
        const auto selection = [&session]() {
            return session.runLua(qsl("headlessSelected = headlessSelection()")) ? luaGlobalString(session.host(), "headlessSelected") : qsl("(failed)");
        };
        const QPointF onRoom7(scmWidth / 2, scmHeight / 2);
        QVERIFY(session.runLua(qsl("setMapZoom(10)")));
        QVERIFY(rendered(session));
        QVERIFY(session.mapPointer({.type = Pointer::Type::wheel, .position = onRoom8, .angleDelta = QPoint(0, -600)}));
        QVERIFY(session.mapPointer({.position = onRoom7}));
        QCOMPARE(selection(), qsl("7 centre 7"));
        QVERIFY(session.mapPointer({.position = onRoom8}));
        QCOMPARE(selection(), qsl("8 centre 8"));

        // Drawn, room 8 stays under the pointer the wheel turned about, with room 7 drawn closer to it
        QVERIFY(rendered(session));
        QVERIFY(session.runLua(qsl("headlessZoom = getMapZoom()")));
        const qreal zoom = luaGlobalString(session.host(), "headlessZoom").toDouble();
        QVERIFY2(qFuzzyCompare(zoom, 10.0 * std::pow(1.07, 5)), qPrintable(QString::number(zoom)));
        QVERIFY(session.mapPointer({.position = onRoom8 - QPointF(60 * 10 / zoom, 0)}));
        QCOMPARE(selection(), qsl("7 centre 7"));
        QVERIFY(session.mapPointer({.position = onRoom8}));
        QCOMPARE(selection(), qsl("8 centre 8"));
        QVERIFY(session.shutdown(false));
    }

    // A double-click paints the drawn area at its own zoom to find the room under it, which makes the symbol pixmaps
    // at that size; a draw of another area at the size last drawn must make them again
    void test_aDoubleClickLeavesTheSymbolsToBeRemadeAtTheSizeDrawnNext()
    {
        using Pointer = THeadlessSession::MapPointerEvent;
        const QString name = qsl("Headless Map Double Click Symbols");
        QVERIFY(writeProfile(name));
        THeadlessSession session;
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        QVERIFY(session.runLua(qsl(R"lua(
openMapWidget()
headlessHere = addAreaName("Headless Drawn")
headlessThere = addAreaName("Headless Moved To")
for id, room in pairs({[7] = {headlessHere, 0}, [8] = {headlessHere, 2}, [9] = {headlessThere, 0}, [10] = {headlessThere, 2}}) do
  addRoom(id)
  setRoomArea(id, room[1])
  setRoomCoordinates(id, room[2], 0, 0)
  setRoomChar(id, "W")
end
setMapZoom(10, headlessHere)
setMapZoom(10, headlessThere)
centerview(7)
)lua")));
        QTest::qWait(50);
        QVERIFY(rendered(session));

        QVERIFY(session.runLua(qsl("centerview(9)")));
        QTest::qWait(50);
        QVERIFY(session.mapPointer({.type = Pointer::Type::wheel, .position = QPointF(scmWidth / 2, scmHeight / 2), .angleDelta = QPoint(0, -600)}));
        QVERIFY(session.mapPointer({.type = Pointer::Type::doubleClick, .position = QPointF(5, 5)}));
        const std::optional<QImage> drawn = rendered(session);
        QVERIFY(drawn);

        QVERIFY(session.runLua(qsl("setConfig('mapRoomSize', getConfig('mapRoomSize'))")));
        const std::optional<QImage> remade = rendered(session);
        QVERIFY(remade);
        QVERIFY2(*drawn == *remade, qPrintable(saved(*drawn, qsl("double-click-symbols")) + qsl("; ") + saved(*remade, qsl("double-click-symbols-remade"))));
        QVERIFY(session.shutdown(false));
    }

    // A map with no rooms is drawn without a room to take a double-click, which is spent all the same rather than
    // left for the first frame that has rooms
    void test_aDoubleClickOnAMapWithNoRoomsIsSpent()
    {
        const QString name = qsl("Headless Map Empty Double Click");
        QVERIFY(writeProfile(name));
        THeadlessSession session;
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        QVERIFY(session.runLua(qsl(R"lua(
openMapWidget()
function doSpeedWalk() headlessWalk = table.concat(speedWalkDir, ",") .. " to " .. table.concat(speedWalkPath, ",") end
)lua")));
        QTest::qWait(50);
        QVERIFY(rendered(session));
        QVERIFY(session.mapPointer({.type = THeadlessSession::MapPointerEvent::Type::doubleClick, .position = QPointF(scmWidth / 2 + 60, scmHeight / 2)}));

        QVERIFY(session.runLua(qsl(R"lua(
local area = addAreaName("Headless Was Empty")
for id, x in pairs({[1] = 0, [2] = 2}) do
  addRoom(id)
  setRoomArea(id, area)
  setRoomCoordinates(id, x, 0, 0)
end
setExit(1, 2, "e")
setMapZoom(10, area)
centerview(1)
)lua")));
        QTest::qWait(50);
        QVERIFY(rendered(session));
        QCOMPARE(luaGlobalString(session.host(), "headlessWalk"), QString());
        QVERIFY(session.shutdown(false));
    }

    // A map with no rooms draws why it shows none, which a press may land on but a wheel turn has nothing to zoom
    void test_aWheelTurnOnAMapShowingNoAreaSaysSo()
    {
        const QString name = qsl("Headless Map No Area");
        QVERIFY(writeProfile(name));
        THeadlessSession session;
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        QVERIFY(session.runLua(qsl(R"lua(
openMapWidget()
headlessPresses = 0
registerAnonymousEventHandler("sysMapWindowMousePressEvent", function() headlessPresses = headlessPresses + 1 end)
)lua")));
        QTest::qWait(50);
        const THeadlessSession::MapPointerEvent notch{.type = THeadlessSession::MapPointerEvent::Type::wheel, .position = QPointF(scmWidth / 2, scmHeight / 2), .angleDelta = QPoint(0, 120)};
        QVERIFY2(rendered(session), qPrintable(session.errorString()));
        QVERIFY(session.mapPointer({.position = QPointF(scmWidth / 2, scmHeight / 2)}));
        QCOMPARE(luaGlobalString(session.host(), "headlessPresses"), qsl("1"));
        QVERIFY(!session.mapPointer(notch));
        QCOMPARE(session.errorString(), qsl("The map drawn last shows no area to zoom."));

        // Its last room gone, an area is still there but no longer drawn
        QVERIFY(session.runLua(qsl(R"lua(
local area = addAreaName("Headless Emptied")
addRoom(1)
setRoomArea(1, area)
centerview(1)
)lua")));
        QTest::qWait(50);
        QVERIFY(rendered(session));
        QVERIFY2(session.mapPointer(notch), qPrintable(session.errorString()));
        QVERIFY(session.runLua(qsl("deleteRoom(1)")));
        QVERIFY(rendered(session));
        QVERIFY(!session.mapPointer(notch));
        QCOMPARE(session.errorString(), qsl("The map drawn last shows no area to zoom."));
        QVERIFY(session.shutdown(false));
    }

    // Names that differ only in case are listed in area-id order, so a view whose area goes picks the
    // same one of them as a map window does
    void test_aViewWhoseAreaGoesFallsBackAsAMapWindowDoes()
    {
        const QString name = qsl("Headless Map Area Fallback");
        QVERIFY(writeProfile(name));
        THeadlessSession session;
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        QVERIFY(session.runLua(qsl(R"lua(
local firstTwin = assert(addAreaName("aardvark"))
assert(addAreaName("Aardvark"))
local doomed = assert(addAreaName("Zulu"))
local view = assert(createMapView(doomed))
assert(deleteArea("Zulu"))
headlessFallback = tostring(getMapViewInfo(view).areaId == firstTwin)
)lua")));
        QCOMPARE(luaGlobalString(session.host(), "headlessFallback"), qsl("true"));
        QVERIFY(session.shutdown(false));
    }

    // A press handler may replace the hidden map widget with an embedded mapper while the press still has its view
    void test_aPressHandlerReplacingTheMapWidgetLeavesThePressItsView()
    {
        const QString name = qsl("Headless Map Press Replaced");
        QVERIFY(writeProfile(name));
        THeadlessSession session;
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        QVERIFY(session.runLua(qsl(R"lua(
openMapWidget()
local area = addAreaName("Headless Press Replaced")
addRoom(1)
setRoomArea(1, area)
centerview(1)
closeMapWidget()
registerAnonymousEventHandler("sysMapWindowMousePressEvent", function()
  headlessReplaced = headlessReplaced or tostring(createMapper(0, 0, 400, 300))
end)
)lua")));
        QTest::qWait(50);
        QVERIFY(rendered(session));
        const QPointer<QObject> widgetView = dynamic_cast<QObject*>(session.host()->mapViewFrontend());
        QVERIFY(widgetView);

        QVERIFY(session.mapPointer({.position = QPointF(scmWidth / 2, scmHeight / 2)}));
        QCOMPARE(luaGlobalString(session.host(), "headlessReplaced"), qsl("true"));
        QVERIFY(widgetView);
        QTRY_VERIFY_WITH_TIMEOUT(!widgetView, 5000);
        QVERIFY(session.shutdown(false));
    }

    // The map info box runs the profile's Lua, which cannot run in the middle of a line being written; a
    // repaint request comes from the event loop, so its handler may draw at once
    void test_drawingTheMapIsRefusedFromAnOutputLineHandler()
    {
        const QString name = qsl("Headless Map Mid Write");
        QVERIFY(writeProfile(name));
        THeadlessSession session;
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        QVERIFY(session.runLua(qsl(R"lua(
openMapWidget()
local area = addAreaName("Headless Mid Write")
addRoom(1)
setRoomArea(1, area)
centerview(1)
)lua")));

        std::optional<bool> drawnMidWrite;
        std::optional<bool> pointedMidWrite;
        QString errorMidWrite;
        connect(&session, &THeadlessSession::outputLine, this, [&session, &drawnMidWrite, &errorMidWrite, &pointedMidWrite](const QString&, const QString& text) {
            if (text == qsl("headless map line")) {
                drawnMidWrite = rendered(session).has_value();
                errorMidWrite = session.errorString();
                pointedMidWrite = session.mapPointer({.position = QPointF(scmWidth / 2, scmHeight / 2)});
            }
        });
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(qsl("refused")));
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(qsl("refused")));
        QVERIFY(session.runLua(qsl(R"lua(feedTriggers("headless map line\n"))lua")));
        QCOMPARE(drawnMidWrite, std::optional(false));
        QCOMPARE(pointedMidWrite, std::optional(false));
        QVERIFY2(errorMidWrite.startsWith(qsl("Refused from a handler of outputLine")), qPrintable(errorMidWrite));
        QVERIFY2(rendered(session), qPrintable(session.errorString()));

        std::optional<bool> drawnOnRequest;
        connect(&session, &THeadlessSession::mapRepaintRequested, this, [&session, &drawnOnRequest](const QString&) {
            drawnOnRequest = rendered(session).has_value();
        });
        QVERIFY(session.runLua(qsl("setMapZoom(5)")));
        QTRY_VERIFY_WITH_TIMEOUT(drawnOnRequest.has_value(), 5000);
        QVERIFY2(*drawnOnRequest, qPrintable(session.errorString()));
        QVERIFY(session.shutdown(false));
    }

    // The app's own map has scripts see a map open, but it keeps its own centre, so a script's pan finds none to move
    void test_aPanWithOnlyTheAppsMapIsRefused()
    {
        const QString name = qsl("Headless Map App Pan");
        QVERIFY(writeProfile(name));
        THeadlessSession session;
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        QVERIFY(session.runLua(twoRoomsLua(qsl("Headless App Pan"))));
        QImage image = blankImage();
        QPainter painter(&image);
        QVERIFY2(session.renderAppMap(painter, image.size()), qPrintable(session.errorString()));
        painter.end();
        QVERIFY(session.host()->mapOpen());
        QVERIFY(session.runLua(qsl("headlessPanned = tostring(centerview(8, false))")));
        QCOMPARE(luaGlobalString(session.host(), "headlessPanned"), qsl("nil"));
        QVERIFY(session.shutdown(false));
    }

    // A move is one flag the first map to draw it clears, so both maps, shown or hidden, have to follow it
    void test_aMoveBringsBackBothMaps()
    {
        const QString name = qsl("Headless Map Both Follow");
        QVERIFY(writeProfile(name));
        THeadlessSession session;
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        QVERIFY(session.runLua(qsl("openMapWidget()") + twoRoomsLua(qsl("Headless Both Follow"))));
        QImage image = blankImage();
        const auto drawBoth = [&session, &image]() {
            QPainter painter(&image);
            const bool script = session.renderMap(painter, image.size());
            const bool app = session.renderAppMap(painter, image.size());
            return script && app;
        };
        for (const bool hidden : {false, true}) {
            if (hidden) {
                QVERIFY(session.runLua(qsl("closeMapWidget()")));
            }
            QVERIFY2(drawBoth(), qPrintable(session.errorString()));
            QVERIFY(session.showRoomOnAppMap(8));
            QVERIFY(session.centreMapOnRoom(8));
            QVERIFY2(drawBoth(), qPrintable(session.errorString()));
            QVERIFY(!session.mapView(THeadlessSession::MapTarget::app)->following);
            QVERIFY(!session.mapView(THeadlessSession::MapTarget::script)->following);
            QVERIFY(session.runLua(qsl("centerview(7)")));
            QTest::qWait(50);
            QVERIFY2(drawBoth(), qPrintable(session.errorString()));
            QVERIFY2(session.mapView(THeadlessSession::MapTarget::script)->following, hidden ? "hidden" : "shown");
            QVERIFY2(session.mapView(THeadlessSession::MapTarget::app)->following, hidden ? "hidden" : "shown");
        }
        QVERIFY(session.shutdown(false));
    }

    // Nothing has drawn the map's start, which asks each map to centre on the player, so the room shown must outlast it
    void test_theAppsMapShowsARoomBeforeItFirstDraws()
    {
        const QString name = qsl("Headless Map App Room");
        QVERIFY(writeProfile(name));
        THeadlessSession session;
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        QVERIFY(session.runLua(twoRoomsLua(qsl("Headless App Room"))));
        QVERIFY(!session.showRoomOnAppMap(999));
        QVERIFY2(!session.host()->mapOpen(), "a room not in the map made the app's map");
        session.host()->mpMap->mRoomIdHash[session.host()->getName()] = 7;
        QVERIFY2(session.showRoomOnAppMap(8), qPrintable(session.errorString()));
        QTest::qWait(50);
        QImage image = blankImage();
        QPainter painter(&image);
        QVERIFY2(session.renderAppMap(painter, image.size()), qPrintable(session.errorString()));
        painter.end();
        const auto view = session.mapView(THeadlessSession::MapTarget::app);
        QVERIFY(view);
        QVERIFY(!view->following);
        const auto room8 = std::find_if(view->rooms.cbegin(), view->rooms.cend(), [](const THeadlessSession::MapRoom& room) {
            return room.id == 8;
        });
        QVERIFY(room8 != view->rooms.cend());
        QVERIFY2(QLineF(room8->position, QPointF(scmWidth / 2.0, scmHeight / 2.0)).length() < 2, "room 8 is not in the middle");
        QVERIFY(session.shutdown(false));
    }

    // As the GUI's area box, and until the next draw mapView() still says what the last one laid out
    void test_showingAnAreaRaisesItsChangeAndLeavesMapViewToTheDraw()
    {
        const QString name = qsl("Headless Map Area Shown");
        QVERIFY(writeProfile(name));
        THeadlessSession session;
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        QVERIFY(session.runLua(qsl("openMapWidget()") + twoRoomsLua(qsl("Headless Area Shown")) + qsl(R"lua(
headlessOther = addAreaName("Headless Area Other")
addRoom(9)
setRoomArea(9, headlessOther)
setRoomCoordinates(9, 50, 50, 0)
headlessAreaChanges = ""
registerAnonymousEventHandler("sysMapAreaChanged", function(_, areaId, lastAreaId)
  headlessAreaChanges = headlessAreaChanges .. areaId .. ":" .. lastAreaId .. " "
end)
)lua")));
        QTest::qWait(50);
        QVERIFY(rendered(session));
        const int firstArea = luaGlobalString(session.host(), "headlessArea").toInt();
        const int otherArea = luaGlobalString(session.host(), "headlessOther").toInt();
        QVERIFY(session.runLua(qsl(R"(headlessAreaChanges = "")")));

        QVERIFY(session.showMapArea(THeadlessSession::MapTarget::script, otherArea));
        QCOMPARE(luaGlobalString(session.host(), "headlessAreaChanges"), qsl("%1:%2 ").arg(otherArea).arg(firstArea));
        auto view = session.mapView(THeadlessSession::MapTarget::script);
        QCOMPARE(view->areaId, firstArea);
        QCOMPARE(view->rooms.size(), 2);

        QVERIFY(rendered(session));
        view = session.mapView(THeadlessSession::MapTarget::script);
        QCOMPARE(view->areaId, otherArea);
        QCOMPARE(view->rooms.size(), 1);
        QCOMPARE(view->rooms.at(0).id, 9);
        QCOMPARE(luaGlobalString(session.host(), "headlessAreaChanges"), qsl("%1:%2 ").arg(otherArea).arg(firstArea));
        QVERIFY(session.shutdown(false));
    }

    void test_closingTheAppsMapFromAHandlerOfItsDrawLeavesTheDraw()
    {
        const QString name = qsl("Headless Map App Closed");
        QVERIFY(writeProfile(name));
        THeadlessSession session;
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        QVERIFY(session.runLua(twoRoomsLua(qsl("Headless App Closed")) + qsl(R"lua(
registerMapInfo("HeadlessEcho", function() echo("drawn\n") return "echoed" end)
enableMapInfo("HeadlessEcho")
)lua")));
        QImage image = blankImage();
        QPainter painter(&image);
        QVERIFY2(session.renderAppMap(painter, image.size()), qPrintable(session.errorString()));
        int closes = 0;
        connect(&session, &THeadlessSession::localText, this, [&session, &closes]() {
            ++closes;
            session.closeAppMap();
        });
        QVERIFY2(session.renderAppMap(painter, image.size()), qPrintable(session.errorString()));
        session.disconnect(this);
        QVERIFY(closes > 0);
        QVERIFY(!session.mapView(THeadlessSession::MapTarget::app));
        QVERIFY2(session.renderAppMap(painter, image.size()), qPrintable(session.errorString()));
        painter.end();
        QVERIFY(session.mapView(THeadlessSession::MapTarget::app));
        QVERIFY(session.shutdown(false));
    }

    void test_aLoadedMapFileShowsOneAudit()
    {
        const QString name = qsl("Headless Map File Audit");
        QVERIFY(writeProfile(name));
        THeadlessSession session;
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        QVERIFY(session.runLua(twoRoomsLua(qsl("Headless File Audit"))));
        QTemporaryDir dir;
        const QString dat = dir.filePath(qsl("audit.dat"));
        QVERIFY2(session.saveMapFile(dat), qPrintable(session.errorString()));
        const QString xml = dir.filePath(qsl("audit.xml"));
        QFile file(xml);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(R"(<?xml version="1.0" encoding="UTF-8"?>
<map>
 <areas>
  <area id="1" name="Headless Xml Area"/>
 </areas>
 <rooms>
  <room id="1" area="1" title="Entrance" environment="2">
   <coord x="0" y="0" z="0"/>
  </room>
 </rooms>
</map>
)");
        file.close();
        const auto audits = [&session]() {
            session.runLua(qsl(R"lua(
headlessAudits = 0
for _, line in ipairs(getLines(0, getLastLineNumber("main") + 1)) do
  if line:find("Map audit starting", 1, true) then headlessAudits = headlessAudits + 1 end
end
headlessAudits = tostring(headlessAudits)
)lua"));
            return luaGlobalString(session.host(), "headlessAudits").toInt();
        };
        int before = audits();
        QVERIFY2(session.loadMapFile(xml), qPrintable(session.errorString()));
        QCOMPARE(audits() - before, 1);
        before = audits();
        QVERIFY2(session.loadMapFile(dat), qPrintable(session.errorString()));
        QCOMPARE(audits() - before, 1);
        QVERIFY(session.shutdown(false));
    }

    // sysMapLoaded comes after everything else a load changes, as in the GUI, so no draw request follows its handlers
    void test_aLoadedJsonMapIsAnnouncedOnceBeforeSysMapLoaded()
    {
        const QString name = qsl("Headless Map Json Announce");
        QVERIFY(writeProfile(name));
        THeadlessSession session;
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        QVERIFY(session.runLua(twoRoomsLua(qsl("Headless Json Announce"))));
        QTemporaryDir dir;
        const QString json = dir.filePath(qsl("announce.json"));
        QVERIFY2(session.saveMapFile(json), qPrintable(session.errorString()));
        QVERIFY(session.runLua(qsl(R"lua(
headlessMapLoads = 0
registerAnonymousEventHandler("sysMapLoaded", function() headlessMapLoads = headlessMapLoads + 1 end)
)lua")));
        // For each time the load is announced, how many sysMapLoaded events came before it
        QStringList announced;
        connect(session.host()->mpMap.data(), &TMap::signal_mapLoaded, this, [&announced, &session]() {
            announced.append(luaGlobalString(session.host(), "headlessMapLoads"));
        });
        const bool loaded = session.loadMapFile(json);
        session.host()->mpMap->disconnect(this);
        QVERIFY2(loaded, qPrintable(session.errorString()));
        QCOMPARE(announced.join(QLatin1Char(',')), qsl("0"));
        QCOMPARE(luaGlobalString(session.host(), "headlessMapLoads"), qsl("1"));
        QVERIFY(session.shutdown(false));
    }

    void test_aLoadedXmlMapIsAnnouncedOnceBeforeSysMapLoaded()
    {
        const QString name = qsl("Headless Map Xml Announce");
        QVERIFY(writeProfile(name));
        THeadlessSession session;
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        QVERIFY(session.runLua(twoRoomsLua(qsl("Headless Xml Announce"))));
        QTemporaryDir dir;
        const QString xml = dir.filePath(qsl("announce.xml"));
        QFile file(xml);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(R"(<?xml version="1.0" encoding="UTF-8"?>
<map>
 <areas>
  <area id="1" name="Headless Xml Loaded"/>
 </areas>
 <rooms>
  <room id="1" area="1" title="Entrance" environment="2">
   <coord x="0" y="0" z="0"/>
  </room>
 </rooms>
</map>
)");
        file.close();
        QVERIFY(session.runLua(qsl(R"lua(
headlessMapLoads = 0
registerAnonymousEventHandler("sysMapLoaded", function() headlessMapLoads = headlessMapLoads + 1 end)
)lua")));
        // For each time the load is announced, whether it shows the player's area and how many sysMapLoaded events came before it
        QStringList announced;
        int showRequests = 0;
        connect(session.host()->mpMap.data(), &TMap::signal_mapLoaded, this, [&announced, &session](const bool showPlayerArea) {
            announced.append(qsl("%1 after %2").arg(showPlayerArea ? qsl("true") : qsl("false"), luaGlobalString(session.host(), "headlessMapLoads")));
        });
        connect(session.host()->mpMap.data(), &TMap::signal_mapperShowRequested, this, [&showRequests]() {
            ++showRequests;
        });
        const bool loaded = session.loadMapFile(xml);
        session.host()->mpMap->disconnect(this);
        QVERIFY2(loaded, qPrintable(session.errorString()));
        QCOMPARE(announced.join(QLatin1Char(',')), qsl("true after 0"));
        QCOMPARE(showRequests, 1);
        QCOMPARE(luaGlobalString(session.host(), "headlessMapLoads"), qsl("1"));
        QVERIFY(session.shutdown(false));
    }

    // Only the previous map put back is announced, never what the import read before the damage stopped it
    void test_aDamagedXmlMapLeavesThePreviousMapAndAnnouncesItsReturn()
    {
        const QString name = qsl("Headless Map Xml Damaged");
        QVERIFY(writeProfile(name));
        THeadlessSession session;
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        QVERIFY(session.runLua(twoRoomsLua(qsl("Headless Xml Kept"))));
        QTemporaryDir dir;
        const QString xml = dir.filePath(qsl("damaged.xml"));
        QFile file(xml);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(R"(<?xml version="1.0" encoding="UTF-8"?>
<map>
 <areas>
  <area id="1" name="Headless Xml Damaged"/>
 </rooms>
</map>
)");
        file.close();
        QVERIFY(session.runLua(qsl(R"lua(
headlessMapLoads = 0
registerAnonymousEventHandler("sysMapLoaded", function() headlessMapLoads = headlessMapLoads + 1 end)
)lua")));
        QStringList announced;
        int showRequests = 0;
        connect(session.host()->mpMap.data(), &TMap::signal_mapLoaded, this, [&announced, &session](const bool showPlayerArea) {
            announced.append(qsl("%1 after %2").arg(showPlayerArea ? qsl("true") : qsl("false"), luaGlobalString(session.host(), "headlessMapLoads")));
        });
        connect(session.host()->mpMap.data(), &TMap::signal_mapperShowRequested, this, [&showRequests]() {
            ++showRequests;
        });
        const bool loaded = session.loadMapFile(xml);
        session.host()->mpMap->disconnect(this);
        QVERIFY2(!loaded, "a map file with mismatched tags was loaded");
        QCOMPARE(announced.join(QLatin1Char(',')), qsl("false after 0"));
        QCOMPARE(showRequests, 1);
        QCOMPARE(luaGlobalString(session.host(), "headlessMapLoads"), qsl("0"));
        QVERIFY(session.runLua(qsl(R"lua(
headlessKept = tostring(roomExists(7) and roomExists(8) and getRoomArea(7) == headlessArea and getAreaTable()["Headless Xml Damaged"] == nil)
)lua")));
        QCOMPARE(luaGlobalString(session.host(), "headlessKept"), qsl("true"));
        QVERIFY(session.shutdown(false));
    }

    // As the GUI's map search, which flies there with the selection pruned and only the area list following
    void test_centringOnARoomOfAnotherAreaKeepsOnlyItsSelection()
    {
        const QString name = qsl("Headless Map Centre Other Area");
        QVERIFY(writeProfile(name));
        THeadlessSession session;
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        QVERIFY(session.runLua(qsl("openMapWidget()") + twoRoomsLua(qsl("Headless Centre Other")) + qsl(R"lua(
headlessOther = addAreaName("Headless Centre Elsewhere")
addRoom(9)
setRoomArea(9, headlessOther)
setRoomCoordinates(9, 50, 50, 0)
headlessAreaChanges = ""
registerAnonymousEventHandler("sysMapAreaChanged", function(_, areaId, lastAreaId)
  headlessAreaChanges = headlessAreaChanges .. areaId .. ":" .. lastAreaId .. " "
end)
)lua")));
        QTest::qWait(50);
        QVERIFY(rendered(session));
        QVERIFY(session.mapPointer({.position = QPointF(scmWidth / 2 + 60, scmHeight / 2)}));
        QVERIFY(session.centreMapOnRoom(7));
        QVERIFY(session.runLua(qsl("headlessSelected = headlessSelection()")));
        QCOMPARE(luaGlobalString(session.host(), "headlessSelected"), qsl("8 centre 8"));
        QVERIFY(session.runLua(qsl(R"(headlessAreaChanges = "")")));

        QVERIFY(session.centreMapOnRoom(9));
        QTest::qWait(50);
        QVERIFY(rendered(session));
        QCOMPARE(session.mapView(THeadlessSession::MapTarget::script)->areaId, luaGlobalString(session.host(), "headlessOther").toInt());
        QVERIFY(session.runLua(qsl("headlessSelected = headlessSelection()")));
        QCOMPARE(luaGlobalString(session.host(), "headlessSelected"), qsl(" centre nil"));
        QCOMPARE(luaGlobalString(session.host(), "headlessAreaChanges"), QString());
        QVERIFY(session.shutdown(false));
    }

    // The map centred on room 8, or shown in another area, before the app draws it: a press and a double-click on
    // room 8 as drawn still act on it, and the press's selection is then pruned to the area the next draw shows
    void test_thePointerActsOnWhatTheAppDrewBeforeItDrawsACentring()
    {
        using Pointer = THeadlessSession::MapPointerEvent;
        const QString name = qsl("Headless Map Undrawn Centring");
        QVERIFY(writeProfile(name));
        THeadlessSession session;
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        QVERIFY(session.runLua(qsl("openMapWidget()") + twoRoomsLua(qsl("Headless Undrawn Centring")) + qsl(R"lua(
headlessOther = addAreaName("Headless Undrawn Elsewhere")
addRoom(9)
setRoomArea(9, headlessOther)
setRoomCoordinates(9, 50, 50, 0)
)lua")));
        QTest::qWait(50);
        QVERIFY(rendered(session));
        const QPointF onRoom8(scmWidth / 2 + 60, scmHeight / 2);
        QVERIFY(session.mapPointer({.position = onRoom8}));
        QVERIFY(rendered(session));
        // A press off the rooms leaves nothing selected for a double-click there to take as picked
        QVERIFY(session.mapPointer({.position = QPointF(10, 10)}));
        QVERIFY(session.mapPointer({.type = Pointer::Type::doubleClick, .position = QPointF(10, 10)}));
        QCOMPARE(luaGlobalString(session.host(), "headlessWalk"), QString());

        QVERIFY(session.centreMapOnRoom(8));
        QVERIFY(session.mapPointer({.position = onRoom8}));
        QVERIFY(session.runLua(qsl("headlessSelected = headlessSelection()")));
        QCOMPARE(luaGlobalString(session.host(), "headlessSelected"), qsl("8 centre 8"));
        QVERIFY(session.mapPointer({.type = Pointer::Type::doubleClick, .position = onRoom8}));
        QCOMPARE(luaGlobalString(session.host(), "headlessWalk"), qsl("e to 8"));

        QVERIFY(session.runLua(qsl(R"(headlessWalk = "")")));
        QVERIFY(rendered(session));
        QVERIFY(session.showMapArea(THeadlessSession::MapTarget::script, luaGlobalString(session.host(), "headlessOther").toInt()));
        const QPointF onRoom8Centred(scmWidth / 2, scmHeight / 2);
        QVERIFY(session.mapPointer({.position = onRoom8Centred}));
        QVERIFY(session.runLua(qsl("headlessSelected = headlessSelection()")));
        QCOMPARE(luaGlobalString(session.host(), "headlessSelected"), qsl(" centre nil"));
        QVERIFY(session.mapPointer({.type = Pointer::Type::doubleClick, .position = onRoom8Centred}));
        QCOMPARE(luaGlobalString(session.host(), "headlessWalk"), qsl("e to 8"));
        QVERIFY(session.shutdown(false));
    }

    // Rooms 7, 8 east of it and 9 north of it, 2 apart, 30 pixels to a map unit at a zoom of 10 in 300 pixels
    void test_aDragAndAPinchMoveWhatWasDrawn()
    {
        const QString name = qsl("Headless Map Touch");
        QVERIFY(writeProfile(name));
        THeadlessSession session;
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        QVERIFY(session.runLua(qsl("openMapWidget()") + twoRoomsLua(qsl("Headless Touch")) + qsl(R"lua(
addRoom(9)
setRoomArea(9, headlessArea)
setRoomCoordinates(9, 0, 2, 0)
)lua")));
        QTest::qWait(50);
        const auto script = THeadlessSession::MapTarget::script;
        const QPointF middle(scmWidth / 2.0, scmHeight / 2.0);
        QVERIFY(!session.moveMapView(script, QPointF(30, 0), 1.0, middle));
        QCOMPARE(session.errorString(), qsl("The map has not been drawn yet; it moves what renderMap() drew."));
        QVERIFY(rendered(session));
        QCOMPARE(whereDrawn(session), qsl("7:200,150 8:260,150 9:200,90"));

        // Room 8 stays under the pinch, with the others twice as far from it
        QSignalSpy repaints(&session, &THeadlessSession::mapRepaintRequested);
        QVERIFY2(session.moveMapView(script, QPointF(), 2.0, QPointF(260, 150)), qPrintable(session.errorString()));
        QTRY_VERIFY_WITH_TIMEOUT(!repaints.isEmpty(), 5000);
        QVERIFY(!session.mapView(script)->following);
        QCOMPARE(whereDrawn(session), qsl("7:200,150 8:260,150 9:200,90"));
        QVERIFY(rendered(session));
        QCOMPARE(session.mapView(script)->zoom, 5.0);
        QCOMPARE(qRound(session.mapView(script)->roomSize), 60);
        QCOMPARE(whereDrawn(session), qsl("7:140,150 8:260,150 9:140,30"));
        QVERIFY(session.runLua(qsl("headlessZoom = getMapZoom()")));
        QCOMPARE(luaGlobalString(session.host(), "headlessZoom"), qsl("5"));

        // Down the screen is south on the map
        QVERIFY(session.moveMapView(script, QPointF(30, 45), 1.0, middle));
        QVERIFY(rendered(session));
        QCOMPARE(whereDrawn(session), qsl("7:170,195 8:290,195 9:170,75"));

        // The drag comes first, so the pinch is about where room 7 is dragged to
        QVERIFY(session.moveMapView(script, QPointF(-60, 0), 0.5, QPointF(110, 195)));
        QVERIFY(rendered(session));
        QCOMPARE(session.mapView(script)->zoom, 10.0);
        QCOMPARE(whereDrawn(session), qsl("7:110,195 8:170,195 9:110,135"));

        // A pinch about the middle alone keeps following the player
        QVERIFY(session.followPlayerOnMap(script));
        QVERIFY(rendered(session));
        QCOMPARE(whereDrawn(session), qsl("7:200,150 8:260,150 9:200,90"));
        QVERIFY(session.moveMapView(script, QPointF(), 2.0, middle));
        QVERIFY(session.mapView(script)->following);
        QVERIFY(rendered(session));
        QCOMPARE(whereDrawn(session), qsl("7:200,150 8:320,150 9:200,30"));
        QVERIFY(session.shutdown(false));
    }

    // Each move is of what the one before it left, at that one's zoom, though none of them is drawn yet
    void test_severalMovesBeforeTheNextDrawAddUp()
    {
        const QString name = qsl("Headless Map Touch Moves");
        QVERIFY(writeProfile(name));
        THeadlessSession session;
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        QVERIFY(session.runLua(qsl("openMapWidget()") + twoRoomsLua(qsl("Headless Touch Moves")) + qsl(R"lua(
addRoom(9)
setRoomArea(9, headlessArea)
setRoomCoordinates(9, 0, 2, 0)
)lua")));
        QTest::qWait(50);
        const auto script = THeadlessSession::MapTarget::script;
        const QPointF middle(scmWidth / 2.0, scmHeight / 2.0);
        QVERIFY(rendered(session));
        QVERIFY(session.moveMapView(script, QPointF(30, 0), 1.0, middle));
        QVERIFY(session.moveMapView(script, QPointF(0, 30), 1.0, middle));
        QVERIFY(session.moveMapView(script, QPointF(), 2.0, middle));
        QVERIFY(session.moveMapView(script, QPointF(-60, 0), 1.0, middle));
        QVERIFY(session.moveMapView(script, QPointF(), 1.25, middle));
        QCOMPARE(whereDrawn(session), qsl("7:200,150 8:260,150 9:200,90"));
        QCOMPARE(session.mapView(script)->zoom, 10.0);
        QVERIFY(rendered(session));
        QCOMPARE(session.mapView(script)->zoom, 4.0);
        QCOMPARE(whereDrawn(session), qsl("7:200,225 8:350,225 9:200,75"));
        QVERIFY(session.shutdown(false));
    }

    // Laid out at twice the size and drawn scaled down, the map keeps to the frame's pixels: what is drawn, where
    // mapView() says, what the pointer hits and what a drag, a pinch and the wheel move
    void test_aMapLaidOutLargerKeepsToTheFramesPixels()
    {
        using Pointer = THeadlessSession::MapPointerEvent;
        const QString name = qsl("Headless Map Laid Out Larger");
        QVERIFY(writeProfile(name));
        THeadlessSession session;
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        QVERIFY(session.runLua(qsl("openMapWidget()") + twoRoomsLua(qsl("Headless Laid Out Larger")) + qsl(R"lua(
addRoom(9)
setRoomArea(9, headlessArea)
setRoomCoordinates(9, 0, 2, 0)
setCustomEnvColor(302, 30, 30, 200, 255)
setRoomEnv(8, 302)
)lua")));
        QTest::qWait(50);
        const auto script = THeadlessSession::MapTarget::script;
        const auto drawnLarger = [&session]() -> std::optional<QImage> {
            QImage image = blankImage();
            QPainter painter(&image);
            if (!session.renderMap(painter, image.size(), 2.0)) {
                return std::nullopt;
            }
            painter.end();
            return image;
        };
        const std::optional<QImage> image = drawnLarger();
        QVERIFY2(image, qPrintable(session.errorString()));
        QCOMPARE(qRound(session.mapView(script)->roomSize), 30);
        QCOMPARE(whereDrawn(session), qsl("7:200,150 8:260,150 9:200,90"));
        QVERIFY2(image->pixelColor(260, 150) == eastColour(), qPrintable(saved(*image, qsl("larger"))));
        QVERIFY2(image->pixelColor(260, 162) == Qt::black, qPrintable(saved(*image, qsl("larger"))));

        const QPointF onRoom8(260, 150);
        QVERIFY(session.mapPointer({.position = onRoom8}));
        QVERIFY(session.runLua(qsl("headlessSelected = headlessSelection()")));
        QCOMPARE(luaGlobalString(session.host(), "headlessSelected"), qsl("8 centre 8"));
        // The painter takes a selected room as picked, so with room 8 selected a double-click anywhere walks there
        QVERIFY(session.mapPointer({.position = QPointF(10, 10)}));
        QVERIFY(session.mapPointer({.type = Pointer::Type::doubleClick, .position = onRoom8}));
        QCOMPARE(luaGlobalString(session.host(), "headlessWalk"), qsl("e to 8"));

        // Dragged 30 pixels right, room 8 is where the pinch about it leaves it
        QVERIFY(session.moveMapView(script, QPointF(30, 0), 2.0, QPointF(290, 150)));
        QVERIFY(drawnLarger());
        QCOMPARE(qRound(session.mapView(script)->roomSize), 60);
        QCOMPARE(whereDrawn(session), qsl("7:170,150 8:290,150 9:170,30"));

        // As the GUI's, five notches turned towards the player zoom out about the pointer
        QVERIFY(session.mapPointer({.type = Pointer::Type::wheel, .position = QPointF(290, 150), .angleDelta = QPoint(0, -600)}));
        QVERIFY(drawnLarger());
        QVERIFY2(qFuzzyCompare(session.mapView(script)->zoom, 5.0 * std::pow(1.07, 5)), qPrintable(QString::number(session.mapView(script)->zoom)));
        QVERIFY2(whereDrawn(session).contains(qsl("8:290,150")), qPrintable(whereDrawn(session)));
        QVERIFY(session.shutdown(false));
    }
};

#include "HeadlessSessionMapTest.moc"
MUDLET_GROUPED_TEST_MAIN(HeadlessSessionMapTest)

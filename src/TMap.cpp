/***************************************************************************
 *   Copyright (C) 2008-2013 by Heiko Koehn - KoehnHeiko@googlemail.com    *
 *   Copyright (C) 2014-2017 by Ahmed Charles - acharles@outlook.com       *
 *   Copyright (C) 2014-2024, 2026 by Stephen Lyons - slysven1@pm.me       *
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


#include "TMap.h"

#include "Host.h"
#include "HostManager.h"
#include "MudletApp.h"
#include "RoomAppearance.h"
#include "TAppFrontend.h"
#include "TArea.h"
#include "TAreaGraph.h"
#include "TEvent.h"
#include "TLabelModel.h"
#include "TMapLabel.h"
#include "TMapViewFrontend.h"
#include "TMapViewsFrontend.h"
#include "TNullMapViews.h"
#include "TRoomDB.h"
#include "XMLimport.h"
#include "TLuaInterpreter.h"
#include "mapInfoContributorManager.h"

#include <QBuffer>
#include <QDataStream>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QFontMetrics>
#include <QImageWriter>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QJsonValue>
#include <QMetaMethod>
#include <QPainter>
#include <QPixmap>
#include <QSaveFile>
#include <QScopeGuard>
#include <QSizeF>
#include <QTimer>
#include <QtEndian>
#include <QXmlStreamReader>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <queue>
#include <tuple>

#ifndef Q_MOC_RUN
#include <boost/range/iterator_range.hpp>
#endif

using namespace std::chrono_literals;

namespace {
// A map's URL as the console and the debug log show it: its scheme and host. A game can put a user name and
// password in the rest, or a token in its path or query.
QString shownUrl(const QUrl& url)
{
    return url.adjusted(QUrl::RemoveUserInfo | QUrl::RemovePath | QUrl::RemoveQuery | QUrl::RemoveFragment).toString();
}

// A reply's error text names its URL, which it shows as shownUrl() does
QString withShownUrl(QString text, const QNetworkReply& reply)
{
    QList<std::pair<QString, QString>> forms;
    for (const QUrl& url : {reply.request().url(), reply.url()}) {
        const QString shown = shownUrl(url);
        for (const QString& form : {url.toString(), url.toString(QUrl::FullyEncoded), url.toDisplayString()}) {
            // An empty one would be replaced between every character
            if (!form.isEmpty() && form != shown) {
                forms.append({form, shown});
            }
        }
    }
    // Longest first: a redirect can add to the URL asked for, whose replacement would leave what it added behind
    std::sort(forms.begin(), forms.end(), [](const std::pair<QString, QString>& a, const std::pair<QString, QString>& b) {
        return a.first.size() > b.first.size();
    });
    for (const auto& [form, shown] : forms) {
        text.replace(form, shown);
    }
    return text;
}

// An image label is painted scaled from its pixmap, so past this many pixels a
// bigger one only costs memory: at 30000 pixels square it is gigabytes.
constexpr qreal cMaxImageLabelPixels = 4096.0 * 4096.0;

// A map file can carry a room symbol scaling factor that TMap's own setter
// would refuse - hand-edited, from a third-party tool, or written by a Mudlet
// whose JSON reader truncated it (issue #10176). Loading cannot go through the
// setter, which would mark the freshly loaded map as unsaved, so it comes
// through here instead: 0 and below blanks every room symbol, which is worse
// than a factor that is merely not what the file said.
qreal usableSymbolFontFudgeFactor(const qreal fromFile)
{
    if (!qIsFinite(fromFile)) {
        // NaN compares false against both bounds, so qBound() cannot be relied
        // on to sort it out
        return 1.0;
    }
    return qBound(TMap::scmMinimumSymbolFontFudgeFactor, fromFile, TMap::scmMaximumSymbolFontFudgeFactor);
}

// qRound() of a number an int cannot hold asserts in a debug build and is undefined
// behaviour otherwise, so a damaged JSON map's number reads as 0 instead
int jsonInt(const QJsonValue& value)
{
    const double number = value.toDouble();
    if (!(number >= std::numeric_limits<int>::min() && number <= std::numeric_limits<int>::max())) {
        return 0;
    }
    return qRound(number);
}

// Not QFont::PreferNoShaping: Qt's unshaped text path treats Private Use Area
// code points as unprintable, which blanks every symbol from an icon font.
QFont::StyleStrategy symbolFontStyleStrategy(const bool onlySymbolFontUsed)
{
    return static_cast<QFont::StyleStrategy>((onlySymbolFontUsed ? QFont::NoFontMerging : 0) | QFont::PreferOutline | QFont::PreferAntialias | QFont::PreferQuality);
}

// Qt 6's QFont::toString() stores an OpenType weight (Normal is 400, Light is
// 300) and, on Qt 6.12, 19 comma-separated fields. fromString() reads that
// weight on the old 0-99 scale when it is given only the first 10 fields, and
// the closest old weight to 300, 400 or 700 is Black, which comes back as 900.
// A weight above 99 is already OpenType, so the description has to be kept
// whole. A weight still on the 0-99 scale is a Qt 5 description, or the old
// QFont(QString) duplication of one, and only its first 10 fields are real.
QString symbolFontDescriptionForFromString(const QStringList& fields)
{
    if (fields.size() >= 5 && fields.at(4).toInt() > 99) {
        return fields.join(QLatin1Char(','));
    }
    return fields.mid(0, 10).join(QLatin1Char(','));
}

enum class MapFileCheckResult { ValidMap, NotAMap, ParseError };

struct MapFileCheck
{
    MapFileCheckResult result;
    QString errorString;
};

// A file holds map data only if its root element is <map>. XMLimport reads a
// <MudletPackage> document as a package, and anything else - a game's HTML "no
// map here" page answered with a 200, say - as a well-formed document full of
// elements it does not recognise: either way it reports success having put no
// rooms on the map it was asked to fill. A file that is not XML at all is told
// apart from those, so that a damaged map is not reported as somebody else's
// web page.
MapFileCheck fileHoldsMapData(QFile& file)
{
    const qint64 startPosition = file.pos();
    MapFileCheck check{MapFileCheckResult::NotAMap, QString()};
    QXmlStreamReader reader(&file);
    while (!reader.atEnd()) {
        if (reader.readNext() == QXmlStreamReader::StartElement) {
            // XML allows only one root element, so the first start element is it
            check.result = (reader.name() == qsl("map")) ? MapFileCheckResult::ValidMap : MapFileCheckResult::NotAMap;
            break;
        }
    }

    if (reader.hasError()) {
        check.result = MapFileCheckResult::ParseError;
        check.errorString = reader.errorString();
    }

    // The reader buffers ahead, so the parse proper has to be given the file
    // back where it was rather than where the scan above left it
    file.seek(startPosition);
    return check;
}

// For a profile in the GUI before it has its view manager
class TNullMapViewsFrontend final : public TMapViewsFrontend
{
public:
    std::pair<int, QString> createView(int) override { return {0, qsl("no view manager available")}; }
    std::pair<bool, QString> closeView(int viewId) override { return {false, qsl("view %1 not found").arg(viewId)}; }
    int closeAllViews() override { return 0; }
    TSecondaryMapViewFrontend* view(int) override { return nullptr; }
    QList<int> getViewIds() const override { return {}; }
    void updateAllViews() override {}
    void switchViewsShowingArea(int) override {}
    void update3DViewAvailability() override {}
};
} // anonymous namespace

// Restores font information from userData that was stored during binary serialization.
// Font data is stored as "family|pointSize|weight|italic" to avoid binary format version changes.
// Call before restoreLabelOutlineColorFromUserData(), which takes the outline key this reads
// to tell a label that had no font, whose font it then clears to an empty family.
void TMap::restoreLabelFontFromUserData(TMapLabel& label, int labelId, QMap<QString, QString>& userData)
{
    const QString fontKey = qsl("system.labelFont_%1").arg(labelId);
    if (userData.contains(fontKey)) {
        const QStringList fontParts = userData.take(fontKey).split(QLatin1Char('|'));
        if (fontParts.size() == 4) {
            label.font = QFont(fontParts.at(0), fontParts.at(1).toInt(), fontParts.at(2).toInt(), fontParts.at(3).toInt() != 0);
        } else {
            qWarning("TMap: Failed to parse font data for label %d, expected 4 parts but got %lld", labelId, fontParts.size());
        }
    } else if (userData.contains(qsl("system.labelOutlineColor_%1").arg(labelId))) {
        // A file that keeps outline colors writes a font for every label with
        // one, so this label had none, and a default QFont would invent one
        label.font = QFont(QString());
    }
}

// Outline color data is stored as "r|g|b|a" to avoid binary format version changes.
void TMap::restoreLabelOutlineColorFromUserData(TMapLabel& label, int labelId, QMap<QString, QString>& userData)
{
    const QString colorKey = qsl("system.labelOutlineColor_%1").arg(labelId);
    if (userData.contains(colorKey)) {
        const QStringList colorParts = userData.take(colorKey).split(QLatin1Char('|'));
        if (colorParts.size() == 4) {
            label.outlineColor = QColor(colorParts.at(0).toInt(), colorParts.at(1).toInt(), colorParts.at(2).toInt(), colorParts.at(3).toInt());
        } else {
            qWarning("TMap: Failed to parse outline color data for label %d, expected 4 parts but got %lld", labelId, colorParts.size());
        }
    }
}

// The SVG a label is drawn from is stored as user data, to avoid binary format version changes, and base64-encoded, as it
// may be in any text encoding. Its name is user data too. Older versions pass both on unread, also once the label they were for is deleted and
// its id is another's, so they count only for a label with the picture they were saved with.
void TMap::restoreLabelSvgFromUserData(TMapLabel& label, int labelId, QMap<QString, QString>& userData)
{
    const QByteArray svg = QByteArray::fromBase64(userData.take(qsl("system.labelSvg_%1").arg(labelId)).toLatin1());
    const QString name = userData.take(qsl("system.labelName_%1").arg(labelId));
    const QString fingerprint = userData.take(qsl("system.labelPicture_%1").arg(labelId));
    if ((svg.isEmpty() && name.isEmpty()) || fingerprint != label.pictureFingerprint()) {
        return;
    }
    label.name = name;
    if (svg.isEmpty()) {
        return;
    }
    if (TMapLabel::usableSvg(svg)) {
        label.svg = svg;
    } else {
        qWarning("TMap: Cannot use the SVG of label %d, it keeps the picture saved with it", labelId);
    }
}

TMapViewsFrontend* TMap::mapViewsFrontend() const
{
    if (mpViewsFrontend) {
        return mpViewsFrontend;
    }
    if (mpNullViews) {
        return mpNullViews;
    }
    static TNullMapViewsFrontend noViews;
    return &noViews;
}

TMap::TMap(Host* pH, const QString& profileName)
: mDefaultAreaName(tr("Default Area"))
, mUnnamedAreaName(tr("Unnamed Area"))
, mpRoomDB(std::make_unique<TRoomDB>(this))
, mpHost(pH)
, mProfileName(profileName)
, mpNullViews(TAppFrontend::hasView() ? nullptr : new TNullMapViews(pH, this))
{
    // TODO: https://github.com/Mudlet/Mudlet/issues/6436
    // According to Qt Docs we should really only have one of these
    // (QNetworkAccessManager) for the whole application, but: each profile's
    // TLuaInterpreter; each profile's ctelnet and now each profile's TMap
    // (was dlgMapper) instance has one...!
    mpNetworkAccessManager = new QNetworkAccessManager(this);

    mMapInfoContributorManager = new MapInfoContributorManager(this, pH);
    mpAreaGraph = std::make_unique<TAreaGraph>(this);

    connect(mpNetworkAccessManager, &QNetworkAccessManager::finished, this, &TMap::slot_replyFinished);
}

TMap::~TMap()
{
    if (!mStoredMessages.isEmpty()) {
        qWarning() << "TMap::~TMap() Instance being destroyed before it could display some messages,\n"
                   << "messages are:\n"
                   << "------------";
        for (const auto& message : std::as_const(mStoredMessages)) {
            qWarning() << message << "\n------------";
        }
    }
}

// The names scripts pass to hideMapMenuItem(); they are API, so never rename one.
const QStringList& TMap::builtInMenuItemNames()
{
    static const QStringList names{qsl("downloadMap"),
                                   qsl("loadMap"),
                                   qsl("createMap"),
                                   qsl("createRoom"),
                                   qsl("moveRoom"),
                                   qsl("configureRoom"),
                                   qsl("setExits"),
                                   qsl("createExitLine"),
                                   qsl("spreadRooms"),
                                   qsl("shrinkRooms"),
                                   qsl("deleteRoom"),
                                   qsl("moveToPosition"),
                                   qsl("moveToArea"),
                                   qsl("configureAreas"),
                                   qsl("createLabel"),
                                   qsl("exportAreaImage"),
                                   qsl("setPlayerLocation"),
                                   qsl("switchMapMode")};
    return names;
}

bool TMap::menuItemShown(const QString& itemName) const
{
    Q_ASSERT_X(builtInMenuItemNames().contains(itemName), "TMap::menuItemShown", "item name missing from builtInMenuItemNames()");
    return !mHiddenMenuItems.contains(itemName);
}

void TMap::refreshMapperColours()
{
    ++mRevision;
    emit signal_mapperColoursChanged();
}

void TMap::mapClear()
{
    ++mRevision;
    mpRoomDB->clearMapDB();
    mEnvColors.clear();
    mRoomIdHash.clear();
    mCustomEnvColors.clear();
    // Need to restore the default colours:
    restore16ColorSet();
    clearRoutes();
    mVersion = mDefaultVersion;
    mUserData.clear();
    ++mMapRevision;

    // mSaveVersion is not reset - so that any new Mudlet map file saves are to
    // whatever version was previously set/deduced

    // Must also reset the mapper area selection control to reflect that it now
    // only has the "Default Area" after TRoomDB::clearMapDB() has been run.
    emit signal_mapCleared();
}

void TMap::deleteMap()
{
    mapClear();
    updateArea(-1);

    Host* pHost = mpHost;
    if (!pHost) {
        return;
    }
    TEvent event{};
    event.mArgumentList.append(qsl("sysMapDeleted"));
    event.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
    pHost->raiseEvent(event);
}

void TMap::clearRoutes()
{
    mTargetID = 0;
    mPathList.clear();
    mDirList.clear();
    mWeightList.clear();
    roomidToIndex.clear();
    edgeHash.clear();
    locations.clear();
    mMapGraphNeedsUpdate = true;
    mNewMove = true;
}

// The supplied message should contain a localised message and no "WARNING:" or other prefixes:
void TMap::logError(const QString& msg)
{
    /*: Used to print a map error in the Errors console in the Editor, %1 is the
 message text and a line-feed is also appended.*/
    emit mpHost->signal_errorConsolePrint(tr("[MAP ERROR:] %1").arg(msg).append(QChar::LineFeed), QColor(255, 128, 0), QColor(Qt::black));
    mpHost->addUnreadError();
}

// Not used:
//void TMap::exportMapToDatabase()
//{
//    QString dbName = QFileDialog::getSaveFileName( 0, "Chose db file name." );
//    QString script = QString("exportMapToDatabse([[%1]])").arg(dbName);
//    mpHost->mLuaInterpreter.compileAndExecuteScript( script );
//}

//void TMap::importMapFromDatabase()
//{
//    QString dbName = QFileDialog::getOpenFileName( 0, "Chose db file name." );
//    QString script = QString("importMapFromDatabase([[%1]])").arg(dbName);
//    mpHost->mLuaInterpreter.compileAndExecuteScript( script );
//}

bool TMap::setRoomArea(int id, int area)
{
    TRoom* pR = mpRoomDB->getRoom(id);
    if (!pR) {
        logError(tr("Can not set room with RoomID %1 to AreaID %2. Room does not exist!").arg(QString::number(id), QString::number(area)));
        return false;
    }

    TArea* pA = mpRoomDB->getArea(area);
    if (!pA) {
        // Uh oh, the area doesn't seem to exist as a TArea instance, let's check
        // to see if it exists as a name only:
        if (!mpRoomDB->getAreaNamesMap().contains(area)) {
            // Ah, no it doesn't so moan:
            logError(tr("Can not set room with RoomID %1 to AreaID %2. Area does not exist!").arg(QString::number(id), QString::number(area)));
            return false;
        }
        // If got to this point then there is NOT a TArea instance for the given
        // area Id but there is a Name - and the pR->setArea(...) call WILL
        // instantiate the required TArea structure - this seems a bit twisty
        // and convoluted, but it was how previous code was wired up and we need
        // to retain the API for the lua subsystem...
    } else if (pR->getArea() == area && pA->getAreaRooms().contains(id)) {
        // Mapping scripts set the area of every room they arrive in, and redoing
        // it would make the next path search rebuild the whole map's graph.
        // A new room's area is -1 before that area holds it, hence the second test.
        return true;
    }

    const bool result = pR->setArea(area);
    if (result) {
        mMapGraphNeedsUpdate = true;
        setUnsaved(__func__);
    }
    return result;
}

bool TMap::addRoom(int id)
{
    if (mpRoomDB->addRoom(id)) {
        mMapGraphNeedsUpdate = true;
        setUnsaved(__func__);
        return true;
    }
    return false;
}

bool TMap::setRoomCoordinates(int id, int x, int y, int z)
{
    TRoom* pR = mpRoomDB->getRoom(id);
    if (!pR) {
        return false;
    }

    const int oldX = pR->x();
    const int oldY = pR->y();
    const int oldZ = pR->z();

    // Before moveRoom(), which re-measures exits to this room from its stored position; the area
    // indexes use the coordinates passed in, so they don't mind the order.
    pR->setCoordinates(x, y, z);

    if (oldX != x || oldY != y || oldZ != z) {
        TArea* pA = mpRoomDB->getArea(pR->getArea());
        if (pA) {
            // Atomically update both indices for any coordinate change.
            pA->moveRoom(id, oldZ, oldX, oldY, z, x, y);
        }
        // The renderer culls the room's exits by these bounds, which include its custom lines' points
        pR->calcRoomDimensions();
    }

    setUnsaved(__func__);
    return true;
}

int compSign(int a, int b)
{
    return (a < 0) == (b < 0);
}

// Will connect the exit stub in the indicated direction to a suitable room
// i.e. in the "right" (x,y,z) location AND with a stub in the reverse direction
// IN THE SAME AREA as the fromRoomId numbered room and also create the exit in
// the reverse direction from the other room - otherwise it will report the
// reason why it cannot.
QString TMap::connectExitStubByDirection(const int fromRoomId, const int dirType)
{
    Q_ASSERT_X(scmReverseDirections.contains(dirType), "TMap::connectExitStubByDirection(...)", "there is no scmReverseDirections.value() for the given dirType");

    TRoom* pFromR = mpRoomDB->getRoom(fromRoomId);
    if (!pFromR) {
        return qsl("fromID (%1) does not exist").arg(fromRoomId);
    }
    const int area = pFromR->getArea();
    // This will get converted to a positive value on first use:
    int minDistance = -1;
    int minDistanceRoom = 0;
    int meanSquareDistance = 0;

    if (!pFromR->exitStubs.contains(dirType)) {
        return qsl("fromID (%1) does not have an exit stub in the given direction '%2' (%3)").arg(QString::number(fromRoomId), TRoom::dirCodeToString(dirType), QString::number(dirType));
    }

    const int reverseDir = scmReverseDirections.value(dirType);
    // In and out have no unit vector, and the zero vector they get here matches a room at the same coordinates
    const QVector3D unitVector = scmUnitVectors.value(dirType);
    // QVector3D is composed of floating point values so we need to round them
    // if we want to assign them to integral variables without compiler warnings!
    const int ux = qRound(unitVector.x());
    const int uy = qRound(unitVector.y());
    const int uz = qRound(unitVector.z());
    const int rx = pFromR->x();
    const int ry = pFromR->y();
    const int rz = pFromR->z();
    int dx = 0;
    int dy = 0;
    int dz = 0;
    TArea* pA = mpRoomDB->getArea(area);
    if (!pA) {
        return qsl("fromID (%1) room does not have an area").arg(fromRoomId);
    }

    QSetIterator<int> itRoom(pA->getAreaRooms());
    while (itRoom.hasNext()) {
        auto toRoom = itRoom.next();
        auto pToR = mpRoomDB->getRoom(toRoom);
        if (!pToR || pToR->getId() == fromRoomId) {
            continue;
        }

        // New test - does this room have a stub exit in the wanted reverse
        // direction:
        if (!pToR->exitStubs.contains(reverseDir)) {
            continue;
        }

        if (uz) {
            dz = pToR->z() - rz;
            if (!compSign(dz, uz) || !dz) {
                continue;
            }

        } else {
            //to avoid lower/upper floors from stealing stubs
            if (pToR->z() != rz) {
                continue;
            }
        }

        if (ux) {
            dx = pToR->x() - rx;
            if (!compSign(dx, ux) || !dx) {
                //we do !dx pRto make sure we have a component in the desired direction
                continue;
            }

        } else {
            //to avoid rooms on same plane from stealing stubs
            if (pToR->x() != rx) {
                continue;
            }
        }

        if (uy) {
            dy = pToR->y() - ry;
            //if the sign is the SAME here we keep it b/c we flip our y coordinate.
            if (compSign(dy, uy) || !dy) {
                continue;
            }

        } else {
            //to avoid rooms on same plane from stealing stubs
            if (pToR->y() != ry) {
                continue;
            }
        }

        meanSquareDistance = dx * dx + dy * dy + dz * dz;
        if (Q_UNLIKELY(minDistance == -1) || (meanSquareDistance < minDistance)) {
            // The first alternative above is the initialisaton case:
            minDistanceRoom = toRoom;
            minDistance = meanSquareDistance;
        }
    }

    if (minDistanceRoom) {
        auto pToR = mpRoomDB->getRoom(minDistanceRoom);
        if (!pToR) {
            // Technically this should be redundant as we have already checked
            // that this room existed in the above while() loop!
            return qsl("nearest room in the indicated direction (%1) does not exist").arg(minDistanceRoom);
        }

        setExit(fromRoomId, minDistanceRoom, dirType);
        setExit(minDistanceRoom, fromRoomId, scmReverseDirections.value(dirType));
        setUnsaved(__func__);
        return {};
    }

    return qsl("fromID (%1) does not have another room in the indicated direction '%2' (%3) with an exit stub in the reverse direction to connect to in its area")
            .arg(QString::number(fromRoomId), TRoom::dirCodeToString(dirType), QString::number(dirType));
}

// Will connect an exit stub from the fromRoomId numbered room to the toRoomId
// numbered room and also connect the corresponding stub exit in the reverse
// direction of the toRoomId room back to the fromRoomId provided the second
// room has a stub in the reverse direction.
// Unlike the connectExitStubByDirection(...) method the relative placement of
// the two rooms is not considered - and indeed the toRoomId room need not be
// IN THE SAME AREA as the fromRoomId numbered room - otherwise it will report
// the reason why it cannot.
// It will only work if there is a single matching pair of stub exits between
// the two rooms - if there are more than one it will fail and invite the
// use of the Lua function with three arguments that include a direction and
// thus use connectExitStubByDirectionAndToId(...) instead:
QString TMap::connectExitStubByToId(const int fromRoomId, const int toRoomId)
{
    auto pFromR = mpRoomDB->getRoom(fromRoomId);
    if (!pFromR) {
        return qsl("fromID (%1) does not exist").arg(fromRoomId);
    }

    if (toRoomId == fromRoomId) {
        return qsl("fromID and toID are the same (%1)").arg(fromRoomId);
    }

    auto pToR = mpRoomDB->getRoom(toRoomId);
    if (!pToR) {
        return qsl("toID (%1) room does not exist").arg(toRoomId);
    }

    if (pFromR->exitStubs.isEmpty()) {
        return qsl("fromID (%1) does not have any stub exits").arg(fromRoomId);
    }

    if (pToR->exitStubs.isEmpty()) {
        return qsl("toID (%1) does not have any stub exits").arg(toRoomId);
    }

    QSet<int> const fromRoomStubs{pFromR->exitStubs.cbegin(), pFromR->exitStubs.cend()};
    QListIterator<int> itToRoomStubs{pToR->exitStubs};
    QSet<int> toReverseStubDirections;
    while (itToRoomStubs.hasNext()) {
        auto direction = itToRoomStubs.next();
        Q_ASSERT_X(scmReverseDirections.contains(direction), "TMap::connectExitStubByToId(...)", "there is no scmReverseDirections.value() for a particular direction encountered");
        toReverseStubDirections.insert(scmReverseDirections.value(direction));
    }

    QSet<int> usableStubDirections{fromRoomStubs};
    usableStubDirections.detach();
    usableStubDirections = usableStubDirections.intersect(toReverseStubDirections);
    // Now we need to count how big this set is:
    if (usableStubDirections.isEmpty()) {
        return qsl("no pairs of reverse stubs found between rooms %1 and %2").arg(QString::number(fromRoomId), QString::number(toRoomId));
    }
    if (usableStubDirections.count() > 1) {
        QStringList useableStubDirectionTexts;
        QSetIterator<int> itUseableStub(usableStubDirections);
        while (itUseableStub.hasNext()) {
            auto direction = itUseableStub.next();
            useableStubDirectionTexts << qsl("'%1' (%2)").arg(TRoom::dirCodeToString(direction), QString::number(direction));
        }
        return qsl("multiple pairs of reverse stubs found between rooms %1 and %2, please try again with the three argument function and one of the follow directions: %3")
                .arg(QString::number(fromRoomId), QString::number(toRoomId), useableStubDirectionTexts.join(QLatin1String(", ")));
    }

    // else we must have just one direction:
    const int usableStubDirection = *(usableStubDirections.constBegin());
    setExit(fromRoomId, toRoomId, usableStubDirection);
    setExit(toRoomId, fromRoomId, scmReverseDirections.value(usableStubDirection));
    setUnsaved(__func__);
    return {};
}

// Will connect an exit stub in the indicated direction from the fromRoomId
// numbered room to the toRoomId numbered room and also connect the
// corresponding stub exit in the reverse direction of the toRoomId room back to
// the fromRoomId provided the second room has a stub in the reverse direction.
// Unlike the connectExitStubByDirection(...) method the relative placement of
// the two rooms is not considered - and indeed the toRoomId room need not be
// IN THE SAME AREA as the fromRoomId numbered room - otherwise it will report
// the reason why it cannot.
QString TMap::connectExitStubByDirectionAndToId(const int fromRoomId, const int dirType, const int toRoomId)
{
    Q_ASSERT_X(scmReverseDirections.contains(dirType), "TMap::connectExitStubByDirectionAndToId(...)", "there is no scmReverseDirections.value() for the given dirType");

    auto pFromR = mpRoomDB->getRoom(fromRoomId);
    if (!pFromR) {
        return qsl("fromID (%1) does not exist").arg(fromRoomId);
    }

    if (toRoomId == fromRoomId) {
        return qsl("fromID and toID are the same (%1)").arg(fromRoomId);
    }

    if (!pFromR->exitStubs.contains(dirType)) {
        return qsl("fromID (%1) does not have an exit stub in the given direction '%2' (%3)").arg(QString::number(fromRoomId), TRoom::dirCodeToString(dirType), QString::number(dirType));
    }

    auto pToR = mpRoomDB->getRoom(toRoomId);
    if (!pToR) {
        return qsl("toID (%1) room does not exist").arg(toRoomId);
    }

    if (!pToR->exitStubs.contains(scmReverseDirections.value(dirType))) {
        return qsl("toID (%1) does not have an exit stub in the reverse direction '%2' (%3) of that given '%4' (%5)")
                .arg(QString::number(toRoomId),
                     TRoom::dirCodeToString(scmReverseDirections.value(dirType)),
                     QString::number(scmReverseDirections.value(dirType)),
                     TRoom::dirCodeToString(dirType),
                     QString::number(dirType));
    }

    setExit(fromRoomId, toRoomId, dirType);
    setExit(toRoomId, fromRoomId, scmReverseDirections.value(dirType));
    setUnsaved(__func__);
    return {};
}

int TMap::createNewRoomID(int minimumId)
{
    return mpRoomDB->lowestFreeRoomId(std::max(minimumId, 1));
}

bool TMap::setExit(int from, int to, int dir)
{
    // FIXME: This along with TRoom->setExit need to be unified to a controller.
    TRoom* pR = mpRoomDB->getRoom(from);
    TRoom* pR_to = mpRoomDB->getRoom(to);

    if (!pR) {
        return false;
    }
    if (!pR_to && to > 0) {
        return false;
    }
    if (to < 1) {
        to = -1;
    }
    if (to > 0 && pR->getExit(dir) == to && !pR->hasExitStub(dir)) {
        return mpRoomDB->getArea(pR->getArea()) != nullptr;
    }

    bool ret = true;

    switch (dir) {
    case DIR_NORTH:
        pR->setNorth(to);
        break;
    case DIR_NORTHEAST:
        pR->setNortheast(to);
        break;
    case DIR_NORTHWEST:
        pR->setNorthwest(to);
        break;
    case DIR_EAST:
        pR->setEast(to);
        break;
    case DIR_WEST:
        pR->setWest(to);
        break;
    case DIR_SOUTH:
        pR->setSouth(to);
        break;
    case DIR_SOUTHEAST:
        pR->setSoutheast(to);
        break;
    case DIR_SOUTHWEST:
        pR->setSouthwest(to);
        break;
    case DIR_UP:
        pR->setUp(to);
        break;
    case DIR_DOWN:
        pR->setDown(to);
        break;
    case DIR_IN:
        pR->setIn(to);
        break;
    case DIR_OUT:
        pR->setOut(to);
        break;
    default:
        ret = false;
    }
    pR->setExitStub(dir, false);
    if (ret && to == -1) {
        pR->removeExitExtras(dir);
    }
    mMapGraphNeedsUpdate = true;
    TArea* pA = mpRoomDB->getArea(pR->getArea());
    if (!pA) {
        return false;
    }
    pA->determineAreaExitsOfRoom(pR->getId());
    mpRoomDB->updateEntranceMap(pR);
    setUnsaved(__func__);
    return ret;
}

void TMap::audit()
{
    // init areas
    QElapsedTimer _time;
    _time.start();

    { // Blocked - just to limit the scope of infoMsg...!
        const QString infoMsg = tr("[ INFO ]  - Map audit starting...");
        postMessage(infoMsg);
    }

    // The old mpRoomDB->initAreasForOldMaps() was a subset of these checks

    QHash<int, int> roomRemapping; // These are populated by the auditRooms(...)
    QHash<int, int> areaRemapping; // call and contain "Keys" of old ids and
                                   // "Values" of new ids to use in their stead

    if (mVersion < 16) {
        // convert old style labels, wasn't made version conditional in past but
        // not likely to be an issue in recent map file format versions (say 16+)

        QMapIterator<int, TArea*> itArea(mpRoomDB->getAreaMap());
        while (itArea.hasNext()) {
            itArea.next();
            const int areaID = itArea.key();
            TArea* pArea = mpRoomDB->getArea(areaID);
            if (!pArea) {
                continue;
            }
            if (!pArea->mMapLabels.isEmpty()) {
                QList<int> const labelIDList = pArea->mMapLabels.keys();
                for (const int& i : labelIDList) {
                    TMapLabel const l = pArea->mMapLabels.value(i);
                    if (l.pix.isNull()) {
                        // Note that two of the last three arguments here
                        // (false, 40.0) are not the defaults (true, 30.0) used
                        // now:
                        const int newID = createMapLabel(areaID, l.text, l.pos.x(), l.pos.y(), l.pos.z(), l.fgColor, l.bgColor, true, false, false, 40.0, 50, std::nullopt, l.fgColor);
                        if (newID > -1) {
                            if (smShowMapAuditErrors) {
                                const QString msg = tr("[ INFO ] - CONVERTING: old style label, areaID:%1 labelID:%2.").arg(areaID).arg(i);
                                postMessage(msg);
                            }
                            appendAreaErrorMsg(areaID, tr("[ INFO ] - Converting old style label id: %1.").arg(i));
                            pArea->mMapLabels[i] = pArea->mMapLabels.take(newID);

                        } else {
                            if (smShowMapAuditErrors) {
                                const QString msg = tr("[ WARN ] - CONVERTING: cannot convert old style label in area with id: %1,  label id is: %2.").arg(areaID).arg(i);
                                postMessage(msg);
                            }
                            appendAreaErrorMsg(areaID, tr("[ WARN ] - CONVERTING: cannot convert old style label with id: %1.").arg(i));
                        }
                    }
                }
            }
        }
    }

    // A damaged file can hold a NaN or infinite label size, which the 2D map cannot round to pixels
    for (auto* pArea : mpRoomDB->getAreaMap()) {
        for (auto& label : pArea->mMapLabels) {
            if (!std::isfinite(label.size.width())) {
                label.size.setWidth(label.pix.width());
            }
            if (!std::isfinite(label.size.height())) {
                label.size.setHeight(label.pix.height());
            }
        }
    }

    mpRoomDB->auditRooms(roomRemapping, areaRemapping);
    // The player's room was read from the file under the id the audit just replaced;
    // 0 is no room at all, not a room 0 the file may also hold
    for (int& playerRoomId : mRoomIdHash) {
        if (playerRoomId) {
            playerRoomId = roomRemapping.value(playerRoomId, playerRoomId);
        }
    }

    // The second half of old mpRoomDB->initAreasForOldMaps() - needed to fixup
    // all the (TArea *)->areaExits() that were built wrongly previously,
    // calcSpan() may not be required to be done here and now but it is in my
    // sights as a target for revision in the future. Slysven
    QMapIterator<int, TArea*> itArea(mpRoomDB->getAreaMap());
    while (itArea.hasNext()) {
        itArea.next();
        // The audit bypasses the setters, so no room re-filed its own index entry:
        itArea.value()->markLodExitIndexDirty();
        itArea.value()->clean();
    }

    { // Blocked - just to limit the scope of infoMsg...!
        const QString infoMsg = tr("[  OK  ]  - Auditing of map completed (%1s). Enjoy your game...").arg(_time.nsecsElapsed() * 1.0e-9, 0, 'f', 2);
        postMessage(infoMsg);
        appendErrorMsg(infoMsg);
    }

    // It may have removed or renumbered rooms and areas, bypassing the setters that count changes
    ++mRevision;
    mpHost->getLuaInterpreter()->condenseMapLoad();
}

// This may be duplicating TArea class functionality:
QList<int> TMap::detectRoomCollisions(int id)
{
    QList<int> collList;
    TRoom* pR = mpRoomDB->getRoom(id);
    if (!pR) {
        return collList;
    }
    const int area = pR->getArea();
    const int x = pR->x();
    const int y = pR->y();
    const int z = pR->z();
    TArea* pA = mpRoomDB->getArea(area);
    if (!pA) {
        return collList;
    }

    QSetIterator<int> itRoom(pA->getAreaRooms());
    while (itRoom.hasNext()) {
        const int checkRoomId = itRoom.next();
        pR = mpRoomDB->getRoom(checkRoomId);
        if (!pR) {
            continue;
        }
        if (pR->x() == x && pR->y() == y && pR->z() == z) {
            collList.push_back(checkRoomId);
        }
    }

    return collList;
}

// Not used:
//void TMap::astBreitenAnpassung( int id, int id2 )
//{
//}

//void TMap::astHoehenAnpassung( int id, int id2 )
//{
//}

//void TMap::getConnectedNodesGreaterThanX( int id, int min )
//{
//}

//void TMap::getConnectedNodesSmallerThanX( int id, int min )
//{
//}

//void TMap::getConnectedNodesGreaterThanY( int id, int min )
//{
//}

//void TMap::getConnectedNodesSmallerThanY( int id, int min )
//{
//}

bool TMap::gotoRoom(int r)
{
    mTargetID = r;
    return findPath(mRoomIdHash.value(mProfileName), r);
}

// As can be seen this only sets the target and start point for a path find
// the speedwalk is instigated by the Host class caller...
bool TMap::gotoRoom(int r1, int r2)
{
    return findPath(r1, r2);
}

void TMap::addDirectionalRoute(std::vector<std::pair<int, route>>& bestRoutes,
                               const QMap<QString, int>& exitWeights,
                               bool recheckTargetLocks,
                               unsigned int source,
                               TRoom* pSourceR,
                               int target,
                               quint8 direction,
                               const QString& exitKey)
{
    if (target <= 0 || static_cast<int>(source) == target) {
        return;
    }

    if (pSourceR->isLocked) {
        return;
    }

    const bool isSpecialExit = direction == DIR_OTHER;

    if (isSpecialExit) {
        if (pSourceR->hasSpecialExitLock(exitKey)) {
            return;
        }
    } else if (pSourceR->hasExitLock(direction)) {
        return;
    }

    // initGraph() only indexed the rooms that exist and were not locked, so one lookup rules out the rest.
    const int targetIndex = roomidToIndex.value(target, -1);
    if (targetIndex < 0) {
        return;
    }
    TRoom* pTargetR = locations[targetIndex].pR;
    if (recheckTargetLocks && pTargetR->isLocked) {
        return;
    }

    int cost = exitWeights.value(exitKey, pTargetR->getWeight());
    TLuaInterpreter* interpreter = mpHost ? mpHost->getLuaInterpreter() : nullptr;
    if (interpreter && interpreter->hasExitWeightFilter()) {
        const TLuaInterpreter::ExitWeightFilterResult filterResult = interpreter->applyExitWeightFilter(static_cast<int>(source), exitKey);
        if (filterResult.blocked) {
            return;
        }
        cost = filterResult.weightOverride.value_or(cost);
    }

    route r;
    r.direction = direction;
    if (isSpecialExit) {
        r.specialExitName = exitKey;
    }
    r.cost = cost;

    for (auto& [bestTargetIndex, bestRoute] : bestRoutes) {
        if (bestTargetIndex == targetIndex) {
            if (bestRoute.cost > r.cost) {
                bestRoute = r;
            }
            return;
        }
    }
    bestRoutes.emplace_back(targetIndex, r);
}

void TMap::initGraph()
{
    QElapsedTimer _time;
    _time.start();
    const ScriptCallbackScope callbackScope(this);
    mGraphBuildInProgress = true;
    // Before the build, as the exit weight filter can edit rooms the build has already read
    mMapGraphNeedsUpdate = false;
    locations.clear();
    locations.reserve(mpRoomDB->getRoomMap().size());
    roomidToIndex.clear();
    roomidToIndex.reserve(mpRoomDB->getRoomMap().size());
    unsigned int roomCount = 0;
    unsigned int edgeCount = 0;
    int unusableRoomCount = 0;
    qsizetype exitCount = 0;
    QHashIterator<int, TRoom*> itRoom = mpRoomDB->getRoomMap();
    while (itRoom.hasNext()) {
        itRoom.next();
        TRoom* pR = itRoom.value();
        if (itRoom.key() < 1 || !pR || pR->isLocked) {
            ++unusableRoomCount;
            continue;
        }
        for (const int target : {pR->getNorth(),
                                 pR->getNortheast(),
                                 pR->getEast(),
                                 pR->getSoutheast(),
                                 pR->getSouth(),
                                 pR->getSouthwest(),
                                 pR->getWest(),
                                 pR->getNorthwest(),
                                 pR->getUp(),
                                 pR->getDown(),
                                 pR->getIn(),
                                 pR->getOut()}) {
            exitCount += target > 0;
        }
        exitCount += pR->getSpecialExits().size();

        location l;
        l.pR = pR;
        l.id = itRoom.key();
        l.x = pR->x();
        l.y = pR->y();
        l.z = pR->z();
        // locations is std::vector<location> and (locations.at(k)).id will give room ID value
        locations.push_back(l);
        // This command maps usable TRooms (key) to index of entry in locations (for route finding).
        // It loses invalid and unusable (i.e. locked) rooms
        roomidToIndex.insert(itRoom.key(), roomCount++);
    }

    // Emptied rather than rebuilt, so each room keeps its edge list's storage: freeing it all and allocating
    // it again cost about a fifth of a rebuild.
    for (std::size_t i = 0, previousRoomCount = boost::num_vertices(g); i < previousRoomCount; ++i) {
        boost::clear_out_edges(i, g);
    }
    // Only ever the last vertex, which boost removes without renumbering the rest.
    while (boost::num_vertices(g) > roomCount) {
        boost::remove_vertex(boost::num_vertices(g) - 1, g);
    }
    while (boost::num_vertices(g) < roomCount) {
        boost::add_vertex(g);
    }

    // The only place g is cleared or grown (deletions and reloads come via mMapGraphNeedsUpdate), so the
    // only place search state goes stale. A surviving mSearchTouched entry past a shrunken roomCount
    // would make the next search write out of bounds.
    resetSearchState(roomCount);

    // Sized from the exits, which bound the edges, as each growth rehashes every edge so far. Not cleared:
    // overwriting the last build's entries costs less than freeing and reallocating them, and edges that
    // are gone are never looked up.
    edgeHash.reserve(exitCount);

    // Now identify the routes between rooms, and pick out the best edges of parallel ones.
    // A room has a handful of exits, so a reused list beats a hash table built per room.
    std::vector<std::pair<int, route>> bestRoutes;
    TLuaInterpreter* interpreter = mpHost ? mpHost->getLuaInterpreter() : nullptr;
    // The filter is the only script that runs mid-build, and it can lock rooms after they were indexed,
    // then clear itself.
    const bool recheckTargetLocks = interpreter && interpreter->hasExitWeightFilter();
    cost mostChebyshevPerCost = 0;
    cost mostEuclideanPerCost = 0;
    bool freeDistance = false;
    for (std::size_t sourceIndex = 0; sourceIndex < locations.size(); ++sourceIndex) {
        const location& l = locations[sourceIndex];
        unsigned const int source = l.id;
        TRoom* pSourceR = l.pR;
        bestRoutes.clear();
        QMap<QString, int> const exitWeights = pSourceR->getExitWeights();

        addDirectionalRoute(bestRoutes, exitWeights, recheckTargetLocks, source, pSourceR, pSourceR->getNorth(), DIR_NORTH, qsl("n"));
        addDirectionalRoute(bestRoutes, exitWeights, recheckTargetLocks, source, pSourceR, pSourceR->getEast(), DIR_EAST, qsl("e"));
        addDirectionalRoute(bestRoutes, exitWeights, recheckTargetLocks, source, pSourceR, pSourceR->getSouth(), DIR_SOUTH, qsl("s"));
        addDirectionalRoute(bestRoutes, exitWeights, recheckTargetLocks, source, pSourceR, pSourceR->getWest(), DIR_WEST, qsl("w"));
        addDirectionalRoute(bestRoutes, exitWeights, recheckTargetLocks, source, pSourceR, pSourceR->getUp(), DIR_UP, qsl("up"));
        addDirectionalRoute(bestRoutes, exitWeights, recheckTargetLocks, source, pSourceR, pSourceR->getDown(), DIR_DOWN, qsl("down"));
        addDirectionalRoute(bestRoutes, exitWeights, recheckTargetLocks, source, pSourceR, pSourceR->getNortheast(), DIR_NORTHEAST, qsl("ne"));
        addDirectionalRoute(bestRoutes, exitWeights, recheckTargetLocks, source, pSourceR, pSourceR->getSoutheast(), DIR_SOUTHEAST, qsl("se"));
        addDirectionalRoute(bestRoutes, exitWeights, recheckTargetLocks, source, pSourceR, pSourceR->getSouthwest(), DIR_SOUTHWEST, qsl("sw"));
        addDirectionalRoute(bestRoutes, exitWeights, recheckTargetLocks, source, pSourceR, pSourceR->getNorthwest(), DIR_NORTHWEST, qsl("nw"));
        addDirectionalRoute(bestRoutes, exitWeights, recheckTargetLocks, source, pSourceR, pSourceR->getIn(), DIR_IN, qsl("in"));
        addDirectionalRoute(bestRoutes, exitWeights, recheckTargetLocks, source, pSourceR, pSourceR->getOut(), DIR_OUT, qsl("out"));

        QMapIterator<QString, int> itSpecialExit(pSourceR->getSpecialExits());
        while (itSpecialExit.hasNext()) {
            itSpecialExit.next();

            addDirectionalRoute(bestRoutes, exitWeights, recheckTargetLocks, source, pSourceR, itSpecialExit.value(), DIR_OTHER, itSpecialExit.key());
        } // End of while(itSpecialExit.hasNext())

        // Now we have eliminated possible duplicate and useless edges we can create and
        // insert the remainder into the BGL graph:
        // Not part of boost's documented interface, but one allocation per room instead of a regrowth per exit.
        g.out_edge_list(sourceIndex).reserve(bestRoutes.size());
        for (const auto& [targetIndex, bestRoute] : bestRoutes) {
            edge_descriptor e;
            bool inserted; // This is always going to be false as it gets set if
                           // we had tried to insert a parallel edge into a graph
                           // that does not support them - but we've just been
                           // and disposed of those already!
            tie(e, inserted) = add_edge(sourceIndex, targetIndex, bestRoute.cost, g);
            const location& targetLocation = locations[targetIndex];
            const coordinateSpan edgeSpan = spanBetween(l, targetLocation);
            if (bestRoute.cost > 0) {
                mostChebyshevPerCost = std::max(mostChebyshevPerCost, edgeSpan.chebyshev / bestRoute.cost);
                mostEuclideanPerCost = std::max(mostEuclideanPerCost, edgeSpan.euclidean / bestRoute.cost);
            } else if (edgeSpan.chebyshev > 0) {
                freeDistance = true;
            }
            edgeHash.insert(qMakePair(source, static_cast<unsigned int>(targetLocation.id)), bestRoute);
            // The key is made from the QPair<edgeSourceRoomId, edgeTargetRoomId>...
            edgeCount++;
        }
    }

    mHeuristicScale = heuristicScale();
    if (!freeDistance) {
        if (mostChebyshevPerCost > 0) {
            mHeuristicScale.chebyshev = 1 / mostChebyshevPerCost;
        }
        if (mostEuclideanPerCost > 0) {
            mHeuristicScale.euclidean = 1 / mostEuclideanPerCost;
        }
    }

    mGraphBuildInProgress = false;
    ++mPathGraphRevision;
    qDebug() << "TMap::initGraph() INFO: built graph with:" << locations.size() << "(" << roomCount << ") locations(roomCount), and discarded" << unusableRoomCount
             << "other NOT usable rooms and found:" << edgeCount << "distinct, usable edges in:" << _time.nsecsElapsed() * 1.0e-6
             << "ms, heuristic scale (Chebyshev, euclidean):" << mHeuristicScale.chebyshev << mHeuristicScale.euclidean;
}

// Refill rather than only resize, or stale values below the old room count survive a shrink.
void TMap::resetSearchState(const std::size_t roomCount)
{
    mSearchPredecessor.resize(roomCount);
    for (std::size_t i = 0; i < roomCount; ++i) {
        mSearchPredecessor[i] = i;
    }
    mSearchDistance.assign(roomCount, std::numeric_limits<cost>::max());
    mSearchState.assign(roomCount, 0);
    mSearchTouched.clear();
}

// Not boost::astar_search(): it resets four property maps for every room in the map before starting,
// ~55ms on the 2.3M-room Aetherspace map, 10x an ordinary search. Here state persists across
// searches and only the rooms the last one wrote are reset.
bool TMap::searchGraph(const vertex start, const vertex goal)
{
    // 0 is unreached. Only 0 and stateExpanded are tested:
    // writing stateFrontier stops a room being listed in mSearchTouched twice.
    static constexpr quint8 stateFrontier = 1;
    static constexpr quint8 stateExpanded = 2;

    // A failed search touches every reachable room, and the list would hold 8 bytes a room for the
    // session. Past half the map, free it and refill instead, likely cheaper by then too (unmeasured).
    if (mSearchTouched.size() > mSearchPredecessor.size() / 2) {
        resetSearchState(mSearchPredecessor.size());
        std::vector<vertex>().swap(mSearchTouched);
    } else {
        for (const vertex touched : mSearchTouched) {
            mSearchPredecessor[touched] = touched;
            mSearchDistance[touched] = std::numeric_limits<cost>::max();
            mSearchState[touched] = 0;
        }
        mSearchTouched.clear();
    }

    const WeightMap weights = boost::get(boost::edge_weight, g);
    distance_heuristic<mygraph_t, cost, std::vector<location>> heuristic(locations, goal, mHeuristicScale);

    // Estimate, then the negated cost so far, so that ties go to the room furthest along: on a grid
    // every room in the band of equally short routes ties, and expanding them all swamps the search.
    typedef std::tuple<cost, cost, vertex> frontierEntry;
    std::priority_queue<frontierEntry, std::vector<frontierEntry>, std::greater<frontierEntry>> frontier;

    mSearchDistance[start] = 0;
    mSearchState[start] = stateFrontier;
    mSearchTouched.push_back(start);
    frontier.push({heuristic(start), 0, start});

    while (!frontier.empty()) {
        const vertex current = std::get<2>(frontier.top());
        frontier.pop();
        if (mSearchState[current] == stateExpanded) {
            // Stale duplicate: a cheaper route was queued later.
            continue;
        }
        mSearchState[current] = stateExpanded;
        if (current == goal) {
            return true;
        }

        for (const auto& exit : boost::make_iterator_range(boost::out_edges(current, g))) {
            const vertex neighbour = boost::target(exit, g);
            const cost throughCurrent = mSearchDistance[current] + boost::get(weights, exit);
            if (throughCurrent >= mSearchDistance[neighbour]) {
                continue;
            }
            if (mSearchState[neighbour] == 0) {
                mSearchTouched.push_back(neighbour);
            }
            mSearchDistance[neighbour] = throughCurrent;
            mSearchPredecessor[neighbour] = current;
            // Never an expanded room: costs are whole numbers of at least 1 and the heuristic is consistent,
            // so a room is expanded at its least cost, and its rounding is far below 1.
            mSearchState[neighbour] = stateFrontier;
            frontier.push({throughCurrent + heuristic(neighbour), -throughCurrent, neighbour});
        }
    }

    return false;
}

bool TMap::findPath(int from, int to)
{
    mPathList.clear();
    mDirList.clear();
    mWeightList.clear();
    // Clear the previous path data here so that if the following test is
    // passed, the data is empty - and valid for THAT case!

    if (mGraphBuildInProgress) {
        return false;
    }

    if (mMapGraphNeedsUpdate) {
        initGraph();
        // Once more if the exit weight filter edited the map mid-build, then no more: a filter that edits
        // on every build would otherwise rebuild the graph on every search
        if (mMapGraphNeedsUpdate) {
            initGraph();
            mMapGraphNeedsUpdate = false;
        }
    }

    QElapsedTimer t;
    t.start();

    if (from == to) {
        return true; // Take a short-cut for trivial "already there" case!
    }

    TRoom* pFrom = mpRoomDB->getRoom(from);
    TRoom* pTo = mpRoomDB->getRoom(to);

    if (!pFrom || !pTo) {
        qDebug() << "TMap::findPath(" << from << "," << to << ") FAIL: NULL TRoom pointer for start or target rooms!";
        return false;
    }

    bool hasUsableExit = false;

    if (pFrom->getNorth() > 0 && (!pFrom->hasExitLock(DIR_NORTH))) {
        hasUsableExit = true;
    }
    if (!hasUsableExit && pFrom->getSouth() > 0 && (!pFrom->hasExitLock(DIR_SOUTH))) {
        hasUsableExit = true;
    }
    if (!hasUsableExit && pFrom->getWest() > 0 && (!pFrom->hasExitLock(DIR_WEST))) {
        hasUsableExit = true;
    }
    if (!hasUsableExit && pFrom->getEast() > 0 && (!pFrom->hasExitLock(DIR_EAST))) {
        hasUsableExit = true;
    }
    if (!hasUsableExit && pFrom->getUp() > 0 && (!pFrom->hasExitLock(DIR_UP))) {
        hasUsableExit = true;
    }
    if (!hasUsableExit && pFrom->getDown() > 0 && (!pFrom->hasExitLock(DIR_DOWN))) {
        hasUsableExit = true;
    }
    if (!hasUsableExit && pFrom->getNortheast() > 0 && (!pFrom->hasExitLock(DIR_NORTHEAST))) {
        hasUsableExit = true;
    }
    if (!hasUsableExit && pFrom->getNorthwest() > 0 && (!pFrom->hasExitLock(DIR_NORTHWEST))) {
        hasUsableExit = true;
    }
    if (!hasUsableExit && pFrom->getSoutheast() > 0 && (!pFrom->hasExitLock(DIR_SOUTHEAST))) {
        hasUsableExit = true;
    }
    if (!hasUsableExit && pFrom->getSouthwest() > 0 && (!pFrom->hasExitLock(DIR_SOUTHWEST))) {
        hasUsableExit = true;
    }
    if (!hasUsableExit && pFrom->getIn() > 0 && (!pFrom->hasExitLock(DIR_IN))) {
        hasUsableExit = true;
    }
    if (!hasUsableExit && pFrom->getOut() > 0 && (!pFrom->hasExitLock(DIR_OUT))) {
        hasUsableExit = true;
    }
    if (!hasUsableExit) {
        // No available normal exits from this room so check the special ones
        QStringList specialExitCommands = pFrom->getSpecialExits().keys();
        while (!specialExitCommands.isEmpty()) {
            if (!pFrom->hasSpecialExitLock(specialExitCommands.at(0))) {
                hasUsableExit = true;
                break;
            }
            specialExitCommands.removeFirst();
        }
    }
    if (!hasUsableExit) {
        qDebug() << "TMap::findPath(" << from << "," << to << ") FAIL: no usable exits from start room!";
        return false; // No available exits from the start room so give up!
    }

    if (!roomidToIndex.contains(from)) {
        qDebug() << "TMap::findPath(" << from << "," << to << ") FAIL: start room not in map graph!";
        return false;
        // The start room is NOT one that has been included in the BGL graph
        // probably because it is locked - so no route finding can be done
    }
    vertex const start = roomidToIndex.value(from);

    if (!roomidToIndex.contains(to)) {
        qDebug() << "TMap::findPath(" << from << "," << to << ") FAIL: target room not in map graph!";
        return false;
        // The target room is NOT one that has been included in the BGL graph
        // probably because it is locked - so no route finding can be done
    }
    vertex const goal = roomidToIndex.value(to);

    const auto vertexCount = static_cast<std::size_t>(num_vertices(g));
    if (vertexCount == 0) {
        qDebug() << "TMap::findPath(" << from << "," << to << ") FAIL: map graph has no vertices.";
        return false;
    }

    if (static_cast<std::size_t>(start) >= vertexCount || static_cast<std::size_t>(goal) >= vertexCount) {
        qWarning().nospace().noquote() << "TMap::findPath(" << from << "," << to << ") FAIL: start or target vertex outside of graph range (vertexCount=" << vertexCount << ").";
        return false;
    }

    // The check above only bounds searchGraph()'s unchecked indexing if the state matches the graph,
    // and boost::add_edge() on a vecS graph silently grows it to fit an out-of-range index.
    if (mSearchPredecessor.size() != vertexCount) {
        qWarning().nospace().noquote() << "TMap::findPath(" << from << "," << to << ") WARN: search state (" << mSearchPredecessor.size() << ") is out of step with the graph (" << vertexCount
                                       << ") - resetting it.";
        resetSearchState(vertexCount);
    }

    if (!searchGraph(start, goal)) {
        qDebug() << "TMap::findPath(" << from << "," << to << ") INFO: did NOT find path in:" << t.nsecsElapsed() * 1.0e-6 << "ms.";
        return false;
    }

    qDebug() << "TMap::findPath(" << from << "," << to << ") INFO: time elapsed in A*:" << t.nsecsElapsed() * 1.0e-6 << "ms.";
    t.restart();

    vertex currentVertex = goal;
    unsigned int currentRoomId = (locations.at(currentVertex)).id;

    // We step through the found path BACKWARDS so advance (well retard)
    // the "previous" one first, and it will be the SOURCE vertex for the
    // edge and current will be the TARGET vertex:
    vertex previousVertex = currentVertex;
    do {
        previousVertex = mSearchPredecessor[currentVertex];
        if (previousVertex == currentVertex) {
            qDebug() << "TMap::findPath(" << from << "," << to << ") WARN: unable to build a path in:" << t.nsecsElapsed() * 1.0e-6 << "ms.";
            mPathList.clear();
            mDirList.clear();
            mWeightList.clear(); // Reset any partial results...
            return false;
        }
        const unsigned int previousRoomId = (locations.at(previousVertex)).id;
        QPair<unsigned int, unsigned int> const edgeRoomIdPair = qMakePair(previousRoomId, currentRoomId);
        const route r = edgeHash.value(edgeRoomIdPair);
        mPathList.prepend(currentRoomId);
        Q_ASSERT_X(r.cost > 0, "TMap::findPath()", "broken path {QPair made from source and target roomIds for a path step NOT found in QHash table of all possible steps.}");
        // Above was found to be triggered by the situation described in:
        // https://bugs.launchpad.net/mudlet/+bug/1263447 on 2015-07-17 but
        // this is because previousVertex was the same as currentVertex after
        // the "previousVertex = p[currentVertex]" operation at the start of
        // the do{} loop - added a test for this so should bail out if it
        // happens - Slysven
        mWeightList.prepend(r.cost);
        switch (r.direction) {
            /*
             * Do not translate the directions into the user's locale here,
             * that is to be done in the profile specific doSpeedwalk()
             * function of the mapper package as the language of the MUD
             * need not be the native language of the user - translating
             * them here makes the mapper harder to code as it has to
             * accommodate all the possible languages the GUI of Mudlet was
             * configured to support!
             */
        case DIR_NORTH:
            mDirList.prepend(qsl("n"));
            break;
        case DIR_NORTHEAST:
            mDirList.prepend(qsl("ne"));
            break;
        case DIR_EAST:
            mDirList.prepend(qsl("e"));
            break;
        case DIR_SOUTHEAST:
            mDirList.prepend(qsl("se"));
            break;
        case DIR_SOUTH:
            mDirList.prepend(qsl("s"));
            break;
        case DIR_SOUTHWEST:
            mDirList.prepend(qsl("sw"));
            break;
        case DIR_WEST:
            mDirList.prepend(qsl("w"));
            break;
        case DIR_NORTHWEST:
            mDirList.prepend(qsl("nw"));
            break;
        case DIR_UP:
            mDirList.prepend(qsl("up"));
            break;
        case DIR_DOWN:
            mDirList.prepend(qsl("down"));
            break;
        case DIR_IN:
            mDirList.prepend(qsl("in"));
            break;
        case DIR_OUT:
            mDirList.prepend(qsl("out"));
            break;
        case DIR_OTHER:
            mDirList.prepend(r.specialExitName);
            break;
        default:
            qWarning().nospace().noquote() << "TMap::findPath(" << from << ", " << to << ") WARNING - found route between rooms (from id: " << previousRoomId << ", to id: " << currentRoomId
                                           << ") with an invalid DIR_xxxx code: " << r.direction << " - the path will not be valid!";
        }
        currentVertex = previousVertex;
        currentRoomId = previousRoomId;
    } while (currentVertex != start);

    qDebug() << "TMap::findPath(" << from << "," << to << ") INFO: found path in:" << t.nsecsElapsed() * 1.0e-6 << "ms.";
    return true;
}

bool TMap::serialize(QDataStream& ofs, int saveVersion)
{
    if (saveVersion > mMaxVersion) {
        const QString errMsg = tr("[ ERROR ] - The format version \"%1\" you are trying to save the map with is too new\n"
                                  "for this version of Mudlet. Supported are only formats up to version %2.")
                                       .arg(QString::number(saveVersion), QString::number(mMaxVersion));
        appendErrorMsgWithNoLf(errMsg, false);
        postMessage(errMsg);
        return false;
    }
    if (saveVersion != 0 && saveVersion < mMinVersion) {
        //: Shown when a map save asks for a format version older than this Mudlet can write. %1 is the version asked for, %2 the oldest one supported.
        const QString errMsg = tr("[ ERROR ] - The format version \"%1\" you are trying to save the map with is too old\n"
                                  "for this version of Mudlet. Supported are only formats from version %2.")
                                       .arg(QString::number(saveVersion), QString::number(mMinVersion));
        appendErrorMsgWithNoLf(errMsg, false);
        postMessage(errMsg);
        return false;
    }

    auto oldSaveVersion = mSaveVersion;

    // if 0 we default to current version selected
    if (saveVersion != 0) {
        mSaveVersion = saveVersion;
    }

    if (mSaveVersion != mVersion) {
        const QString message = tr("[ ALERT ] - Saving map in format version \"%1\" that is different than \"%2\" which\n"
                                   "it was loaded as. This may be an issue if you want to share the resulting\n"
                                   "map with others relying on the original format.")
                                        .arg(mSaveVersion)
                                        .arg(mVersion);
        appendErrorMsgWithNoLf(message, false);
        mpHost->mTelnet.postMessage(message);
    }

    if (mSaveVersion != mDefaultVersion) {
        const QString message = tr("[ WARN ]  - Saving map in format version \"%1\" different from the\n"
                                   "recommended map version %2 for this version of Mudlet.")
                                        .arg(mSaveVersion)
                                        .arg(mDefaultVersion);
        appendErrorMsgWithNoLf(message, false);
        postMessage(message);
    }

    ofs << mSaveVersion;
    ofs << mEnvColors;
    ofs << mpRoomDB->getAreaNamesMap();
    ofs << mCustomEnvColors;
    ofs << mpRoomDB->hashToRoomID;
    if (mSaveVersion < 19) {
        // Save the data in the map user data for older versions - use a local
        // copy so that saving does not modify the live map's user data:
        QMap<QString, QString> userData{mUserData};
        userData.insert(qsl("system.fallback_mapSymbolFont"), mMapSymbolFont.toString());
        userData.insert(qsl("system.fallback_mapSymbolFontFudgeFactor"), QString::number(mMapSymbolFontFudgeFactor));
        userData.insert(qsl("system.fallback_onlyUseMapSymbolFont"), mIsOnlyMapSymbolFontToBeUsed ? qsl("true") : qsl("false"));
        ofs << userData;
    } else {
        ofs << mUserData;
        // Save the data directly in supported format versions (19 and above)
        ofs << mMapSymbolFont;
        ofs << mMapSymbolFontFudgeFactor;
        ofs << mIsOnlyMapSymbolFontToBeUsed;
    }

    // Qt 6 changed the return type of QMap<T1, T2>::size() to qsizetype which
    // is an int64 rather than the int32 of Qt5 - but we need to use the latter
    // to retain compatibility:
    ofs << static_cast<qint32>(mpRoomDB->getAreaMap().size());

    // serialize area table
    QMapIterator<int, TArea*> itAreaList(mpRoomDB->getAreaMap());
    while (itAreaList.hasNext()) {
        itAreaList.next();
        const int areaID = itAreaList.key();
        TArea* pA = itAreaList.value();
        ofs << areaID;
        if (mSaveVersion >= 18) {
            ofs << pA->rooms;
        } else {
            // Switched to a (faster) QSet<int> from a QList<int> in version 18
            QList<int> const _oldList = pA->rooms.values();
            ofs << _oldList;
        }
        ofs << pA->zLevels;
        ofs << pA->mAreaExits;
        ofs << pA->gridMode;
        ofs << pA->max_x;
        ofs << pA->max_y;
        ofs << pA->max_z;
        ofs << pA->min_x;
        ofs << pA->min_y;
        ofs << pA->min_z;
        ofs << pA->span;
        ofs << pA->xmaxForZ;
        ofs << pA->ymaxForZ;
        ofs << pA->xminForZ;
        ofs << pA->yminForZ;
        ofs << pA->pos;
        ofs << pA->isZone;
        ofs << pA->zoneAreaRef;
        // A local copy so that saving does not modify the live area's user data,
        // holding only the file-only keys for what this save writes:
        QMap<QString, QString> userData{pA->mUserData};
        TArea::dropFileOnlyUserData(userData);
        if (mSaveVersion >= 21) {
            // Revised in version 21 to store the value directly:
            ofs << pA->mLast2DMapZoom;
        } else {
            userData.insert(QLatin1String("system.fallback_map2DZoom"), QString::number(pA->get2DMapZoom()));
        }
        // Store font and outline color info for labels in userData (avoids binary format version change)
        const auto permanentLabelsList{pA->getPermanentLabelIds()};
        for (const auto labelID : permanentLabelsList) {
            const auto label = pA->mMapLabels.value(labelID);
            if (!label.font.family().isEmpty()) {
                if (label.font.family().contains(QLatin1Char('|'))) {
                    qWarning("TMap::serialize() - Font family '%s' for label %d contains pipe character, font may not deserialize correctly", qUtf8Printable(label.font.family()), labelID);
                }
                const QString fontKey = qsl("system.labelFont_%1").arg(labelID);
                const QString fontValue = qsl("%1|%2|%3|%4").arg(label.font.family()).arg(label.font.pointSize()).arg(label.font.weight()).arg(label.font.italic() ? 1 : 0);
                userData.insert(fontKey, fontValue);
            }
            if (!label.svg.isEmpty()) {
                userData.insert(qsl("system.labelSvg_%1").arg(labelID), QString::fromLatin1(label.svg.toBase64()));
            }
            if (!label.name.isEmpty()) {
                userData.insert(qsl("system.labelName_%1").arg(labelID), label.name);
            }
            if (!label.svg.isEmpty() || !label.name.isEmpty()) {
                userData.insert(qsl("system.labelPicture_%1").arg(labelID), label.pictureFingerprint());
            }
            const QString outlineColorKey = qsl("system.labelOutlineColor_%1").arg(labelID);
            const QString outlineColorValue = qsl("%1|%2|%3|%4").arg(label.outlineColor.red()).arg(label.outlineColor.green()).arg(label.outlineColor.blue()).arg(label.outlineColor.alpha());
            userData.insert(outlineColorKey, outlineColorValue);
        }
        ofs << userData;
        if (mSaveVersion >= 21) {
            // Revised in version 21 to store labels within the TArea class:
            // Also we now have temporary labels, so we need to count the
            // permanent ones first to use as the count for ones to store:
            ofs << static_cast<qint32>(permanentLabelsList.size());
            QListIterator<int> itMapLabelId(permanentLabelsList);
            while (itMapLabelId.hasNext()) {
                const auto labelID = itMapLabelId.next();
                const auto label = pA->mMapLabels.value(labelID);
                ofs << labelID;
                ofs << label.pos;
                ofs << label.size;
                ofs << label.text;
                ofs << label.fgColor;
                ofs << label.bgColor;
                ofs << label.pix;
                ofs << label.noScaling;
                ofs << label.showOnTop;
            }
        }
    }

    if (mSaveVersion >= 18) {
        // Revised in version 18 to store mRoomId as a per profile case so that
        // sharing/copying between profiles respects each profile's player
        // location
        ofs << mRoomIdHash;
    } else {
        ofs << mRoomIdHash.value(mProfileName);
    }

    if (mSaveVersion < 21) {
        // Before version 21 the map labels were stored within this class:
        // First we have the number of labels per area - we need this as there
        // is no delimiter between each area's map labels
        QMap<int, TArea*> areasWithPermanentLabels;
        // Need to count the areas that have mapLabels:
        QMapIterator<int, TArea*> itArea(mpRoomDB->getAreaMap());
        while (itArea.hasNext()) {
            // Now we have temporary labels we need to identify areas with
            // permanent ones:
            itArea.next();
            auto pArea = itArea.value();
            if (pArea && !pArea->mMapLabels.isEmpty() && pArea->hasPermanentLabels()) {
                areasWithPermanentLabels.insert(itArea.key(), itArea.value());
            }
        }
        ofs << static_cast<qint32>(areasWithPermanentLabels.count());
        QMapIterator<int, TArea*> itAreaWithLabels(areasWithPermanentLabels);
        while (itAreaWithLabels.hasNext()) {
            itAreaWithLabels.next();
            auto pArea = itAreaWithLabels.value();
            auto permanentLabelIdsList = pArea->getPermanentLabelIds();
            // number of (permanent) labels in this area:
            ofs << static_cast<qint32>(permanentLabelIdsList.size());

            // only used to assign labels to the area:
            ofs << itAreaWithLabels.key();
            QListIterator<int> itPerminentMapLabelIds(permanentLabelIdsList);
            while (itPerminentMapLabelIds.hasNext()) {
                auto labelID = itPerminentMapLabelIds.next();
                ofs << labelID; //label ID
                TMapLabel const label = pArea->mMapLabels.value(labelID);
                ofs << label.pos;
                ofs << QPointF(); // dummy value - not actually used
                ofs << label.size;
                ofs << label.text;
                ofs << label.fgColor;
                ofs << label.bgColor;
                ofs << label.pix;
                ofs << label.noScaling;
                ofs << label.showOnTop;
            }
        }
    }

    QHashIterator<int, TRoom*> it(mpRoomDB->getRoomMap());
    while (it.hasNext()) {
        it.next();
        TRoom* pR = it.value();
        if (!pR) {
            qDebug() << "TMap::serialize(...) skipping a room with a NULL TRoom pointer:" << it.key();
            continue;
        }

        ofs << pR->getId();
        ofs << pR->getArea();
        ofs << pR->x();
        ofs << pR->y();
        ofs << pR->z();
        ofs << pR->getNorth();
        ofs << pR->getNortheast();
        ofs << pR->getEast();
        ofs << pR->getSoutheast();
        ofs << pR->getSouth();
        ofs << pR->getSouthwest();
        ofs << pR->getWest();
        ofs << pR->getNorthwest();
        ofs << pR->getUp();
        ofs << pR->getDown();
        ofs << pR->getIn();
        ofs << pR->getOut();
        ofs << pR->environment;
        ofs << pR->getWeight();
        ofs << pR->name;
        ofs << pR->isLocked;
        if (mSaveVersion >= 21) {
            ofs << pR->hidden;
            ofs << pR->getSpecialExits();
        } else {
            QMultiMap<int, QString> oldSpecialExits;
            QMapIterator<QString, int> itSpecialExit(pR->getSpecialExits());
            while (itSpecialExit.hasNext()) {
                itSpecialExit.next();
                oldSpecialExits.insert(itSpecialExit.value(), (pR->hasSpecialExitLock(itSpecialExit.key()) ? QLatin1Char('1') : QLatin1Char('0')) % itSpecialExit.key());
            }
            ofs << oldSpecialExits;
        }
        if (mSaveVersion >= 19) {
            ofs << pR->mSymbol;
        } else {
            qint8 oldCharacterCode = 0;
            if (!pR->mSymbol.isEmpty()) {
                // There is something for a symbol
                const QChar firstChar = pR->mSymbol.at(0);
                if (pR->mSymbol.length() == 1 && firstChar.row() == 0 && firstChar.cell() > 32) {
                    // It is something that can be represented by the past unsigned short
                    oldCharacterCode = firstChar.toLatin1();
                } else {
                    // Not representable - put in a '?' for older Mudlet
                    // versions that cannot display the character and will not
                    // parse the value placed in the room's user data:
                    oldCharacterCode = QChar('?').toLatin1();
                }
            }
            ofs << oldCharacterCode;
        }

        if (mSaveVersion >= 21) {
            ofs << pR->mSymbolColor;
        }

        // Formats before 21 carry the hidden flag and symbol color - and
        // formats before 19 the symbol - as user data fallbacks; use a local
        // copy so that saving does not modify the live room's user data.
        // TRoom::restore() strips each key again when loading a format that
        // carries it, so none may appear in formats which store the value
        // directly in the stream:
        QMap<QString, QString> userData{pR->userData};
        if (mSaveVersion < 21) {
            if (pR->hidden) {
                userData.insert(QLatin1String("system.fallback_hidden"), QLatin1String("true"));
            }
            if (pR->mSymbolColor.isValid()) {
                userData.insert(QLatin1String("system.fallback_symbol_color"), pR->mSymbolColor.name());
            }
        }
        if (mSaveVersion < 19 && !pR->mSymbol.isEmpty()) {
            userData.insert(QLatin1String("system.fallback_symbol"), pR->mSymbol);
        }
        // Border properties are stored in userData (not binary stream) to avoid map bloat, in every format
        if (pR->mBorderColor.isValid()) {
            userData.insert(ROOM_UI_BORDERCOLOR, pR->mBorderColor.name(QColor::HexArgb));
        } else {
            userData.remove(ROOM_UI_BORDERCOLOR);
        }
        if (pR->mBorderThickness > 0) {
            userData.insert(ROOM_UI_BORDERTHICKNESS, QString::number(pR->mBorderThickness));
        } else {
            userData.remove(ROOM_UI_BORDERTHICKNESS);
        }
        ofs << userData;
        if (mSaveVersion >= 20) {
            // Before version 20 stored the style as an Latin1 string, the color
            // as a QList<int> for the RGB components and used UPPER case for
            // the NORMAL exit direction keys...
            ofs << pR->customLines;
            ofs << pR->customLinesArrow;
            ofs << pR->customLinesColor;
            ofs << pR->customLinesStyle;
        } else {
            QMap<QString, QList<QPointF>> oldLinesData;
            QMapIterator<QString, QList<QPointF>> itCustomLine(pR->customLines);
            while (itCustomLine.hasNext()) {
                itCustomLine.next();
                const QString direction(itCustomLine.key());
                if (direction == QLatin1String("n") || direction == QLatin1String("e") || direction == QLatin1String("s") || direction == QLatin1String("w") || direction == QLatin1String("up")
                    || direction == QLatin1String("down") || direction == QLatin1String("ne") || direction == QLatin1String("se") || direction == QLatin1String("sw")
                    || direction == QLatin1String("nw") || direction == QLatin1String("in") || direction == QLatin1String("out")) {
                    oldLinesData.insert(itCustomLine.key().toUpper(), itCustomLine.value());
                } else {
                    oldLinesData.insert(itCustomLine.key(), itCustomLine.value());
                }
            }
            ofs << oldLinesData;

            QMap<QString, bool> oldLinesArrowData;
            QMapIterator<QString, bool> itCustomLineArrow(pR->customLinesArrow);
            while (itCustomLineArrow.hasNext()) {
                itCustomLineArrow.next();
                const QString direction(itCustomLineArrow.key());
                if (direction == QLatin1String("n") || direction == QLatin1String("e") || direction == QLatin1String("s") || direction == QLatin1String("w") || direction == QLatin1String("up")
                    || direction == QLatin1String("down") || direction == QLatin1String("ne") || direction == QLatin1String("se") || direction == QLatin1String("sw")
                    || direction == QLatin1String("nw") || direction == QLatin1String("in") || direction == QLatin1String("out")) {
                    oldLinesArrowData.insert(itCustomLineArrow.key().toUpper(), itCustomLineArrow.value());
                } else {
                    oldLinesArrowData.insert(itCustomLineArrow.key(), itCustomLineArrow.value());
                }
            }
            ofs << oldLinesArrowData;

            QMap<QString, QList<int>> oldLinesColorData;
            QMapIterator<QString, QColor> itCustomLineColor(pR->customLinesColor);
            while (itCustomLineColor.hasNext()) {
                itCustomLineColor.next();
                const QString direction(itCustomLineColor.key());
                QList<int> colorComponents;
                colorComponents << itCustomLineColor.value().red() << itCustomLineColor.value().green() << itCustomLineColor.value().blue();
                if (direction == QLatin1String("n") || direction == QLatin1String("e") || direction == QLatin1String("s") || direction == QLatin1String("w") || direction == QLatin1String("up")
                    || direction == QLatin1String("down") || direction == QLatin1String("ne") || direction == QLatin1String("se") || direction == QLatin1String("sw")
                    || direction == QLatin1String("nw") || direction == QLatin1String("in") || direction == QLatin1String("out")) {
                    oldLinesColorData.insert(itCustomLineColor.key().toUpper(), colorComponents);
                } else {
                    oldLinesColorData.insert(itCustomLineColor.key(), colorComponents);
                }
            }
            ofs << oldLinesColorData;

            QMap<QString, QString> oldLineStyleData;
            QMapIterator<QString, Qt::PenStyle> itCustomLineStyle(pR->customLinesStyle);
            while (itCustomLineStyle.hasNext()) {
                itCustomLineStyle.next();
                QString direction(itCustomLineStyle.key());
                if (direction == QLatin1String("n") || direction == QLatin1String("e") || direction == QLatin1String("s") || direction == QLatin1String("w") || direction == QLatin1String("up")
                    || direction == QLatin1String("down") || direction == QLatin1String("ne") || direction == QLatin1String("se") || direction == QLatin1String("sw")
                    || direction == QLatin1String("nw") || direction == QLatin1String("in") || direction == QLatin1String("out")) {
                    direction = direction.toUpper();
                }
                switch (itCustomLineStyle.value()) {
                case Qt::DotLine:
                    oldLineStyleData.insert(direction, QLatin1String("dot line"));
                    break;
                case Qt::DashLine:
                    oldLineStyleData.insert(direction, QLatin1String("dash line"));
                    break;
                case Qt::DashDotLine:
                    oldLineStyleData.insert(direction, QLatin1String("dash dot line"));
                    break;
                case Qt::DashDotDotLine:
                    oldLineStyleData.insert(direction, QLatin1String("dash dot dot line"));
                    break;
                case Qt::SolidLine:
                    [[fallthrough]];
                default:
                    oldLineStyleData.insert(direction, QLatin1String("solid line"));
                }
            }
            ofs << oldLineStyleData;
        }
        if (mSaveVersion >= 21) {
            ofs << pR->getSpecialExitLocks();
        }
        ofs << pR->exitLocks;
        ofs << pR->exitStubs;
        ofs << pR->getExitWeights();
        ofs << pR->doors;
    }

    // reset to the old map version
    mSaveVersion = oldSaveVersion;
    return true;
}

// file is expected to be linked to a file name but not be opened; ifs is not
// expected to be linked to any IODevice. On success file will be opened and
// ifs will be part way through it (has read the first 4 bytes which encode the
// map file version). On failure both will be in the same states as initial one:
bool TMap::validatePotentialMapFile(QFile& file, QDataStream& ifs)
{
    int version = 0;
    if (!file.open(QFile::ReadOnly)) {
        const QString errMsg = tr(R"([ ERROR ] - Unable to open map file for reading: "%1"!)").arg(file.fileName());
        appendErrorMsg(errMsg, false);
        postMessage(errMsg);
        return false;
    }

    ifs.setDevice(&file);
    // QFont's binary format changed at Qt 5.13; every Mudlet file stream pins 5.12 for compatibility:
    ifs.setVersion(QDataStream::Qt_5_12);
    ifs >> version;
    if ((version < 1) || (version > 127)) {
        const QString errMsg = tr("[ ALERT ] - File does not seem to be a Mudlet Map file. The part that indicates\n"
                                  "its format version seems to be \"%1\" and that doesn't make sense. The file is:\n"
                                  "\"%2\".")
                                       .arg(version)
                                       .arg(file.fileName());
        appendErrorMsgWithNoLf(errMsg);
        postMessage(errMsg);
        const QString infoMsg = tr("[ INFO ]  - Ignoring this unlikely map file.");
        appendErrorMsgWithNoLf(infoMsg);
        postMessage(infoMsg);
        ifs.setDevice(nullptr);
        file.close();
        return false;
    }
    if (version > mMaxVersion) {
        const QString errMsg = tr("[ ALERT ] - Map file is too new. Its format version \"%1\" is higher than this version of\n"
                                  "Mudlet can handle (%2)! The file is:\n\"%3\".")
                                       .arg(version)
                                       .arg(mMaxVersion)
                                       .arg(file.fileName());
        appendErrorMsgWithNoLf(errMsg);
        postMessage(errMsg);
        const QString infoMsg = tr("[ INFO ]  - You will need to update your Mudlet to read the map file.");
        appendErrorMsgWithNoLf(infoMsg);
        postMessage(infoMsg);
        ifs.setDevice(nullptr);
        file.close();
        return false;
    }

    if (version < 4) {
        const QString alertMsg = tr("[ ALERT ] - Map file is really old. Its format version \"%1\" is so ancient that\n"
                                    "this version of Mudlet may not gain enough information from\n"
                                    "it but it will try! The file is: \"%2\".")
                                         .arg(version)
                                         .arg(file.fileName());
        appendErrorMsgWithNoLf(alertMsg, false);
        postMessage(alertMsg);
        const QString infoMsg = tr("[ INFO ]  - You might wish to donate THIS map file to the Mudlet Museum!\n"
                                   "There is so much data that it DOES NOT have that you could be\n"
                                   "better off starting again...");
        appendErrorMsgWithNoLf(infoMsg, false);
        postMessage(infoMsg);
    } else {
        // Less than (but not less than 4) or equal to default version
        const QString infoMsg = tr("[ INFO ]  - Reading map. Format version: %1. File:\n"
                                   "\"%2\",\n"
                                   "please wait...")
                                        .arg(version)
                                        .arg(file.fileName());
        appendErrorMsg(tr(R"([ INFO ]  - Reading map. Format version: %1. File: "%2".)").arg(version).arg(file.fileName()), false);
        postMessage(infoMsg);
    }
    mVersion = version;
    mSaveVersion = mDefaultVersion; // Make the save version the default one - unless the user intervenes

    return true;
}

// QDataStream hands a list's length prefix straight to QList::reserve(), so a
// corrupt one in a map file asks for gigabytes (#10689). Call this before
// every QList read from a binary map - QSet and QMap readers do not reserve -
// and read a QMap holding QLists an entry at a time, as TRoom::restore() does.
// A length the rest of the file could not hold fails the stream. Reads carry
// on after that, out of step, so the loops over areas, labels and rooms check
// the status and stop at the end of the record being read.
bool TMap::listLengthFits(QDataStream& ifs, const qint64 minBytesPerElement)
{
    Q_ASSERT(minBytesPerElement > 0);
    if (ifs.status() != QDataStream::Ok) {
        return false;
    }
    QIODevice* pDevice = ifs.device();
    // bytesAvailable() is only the rest of the file on a random access device,
    // so on anything else there is nothing to check against
    if (!pDevice || pDevice->isSequential()) {
        return true;
    }
    // A four byte length is only right while the stream stays at Qt_5_12:
    // from Qt_6_7 a larger one can follow it
    Q_ASSERT(ifs.version() < QDataStream::Qt_6_7);
    constexpr qint64 lengthSize = sizeof(quint32);
    quint32 rawLength = 0;
    if (pDevice->peek(reinterpret_cast<char*>(&rawLength), lengthSize) != lengthSize) {
        ifs.setStatus(QDataStream::ReadPastEnd);
        return false;
    }
    const quint32 length = qFromBigEndian<quint32>(&rawLength);
    // Most lists in a map are empty, and bytesAvailable() asks the OS for the file size
    if (!length) {
        return true;
    }
    const qint64 bytesLeft = pDevice->bytesAvailable() - lengthSize;
    if (length > bytesLeft / minBytesPerElement) {
        qWarning().nospace() << "TMap::listLengthFits() WARNING - the list at byte " << pDevice->pos() << " of the map file claims " << length << " entries, more than the " << bytesLeft
                             << " bytes left could hold; reading stops here.";
        ifs.setStatus(QDataStream::ReadCorruptData);
        return false;
    }
    return true;
}

bool TMap::restore(QString location)
{
    const MapOperationScope operationScope(this);
    qDebug().noquote().nospace() << "TMap::restore(\"" << location << "\") INFO: restoring map of Profile: \"" << mProfileName << "\" URL: " << mpHost->getUrl();
    mpHost->waitForMapAutosave();

    if (location.isEmpty()) {
        // The newest file is not always one that loads - it can have been cut
        // short or damaged outside Mudlet, or written by a newer Mudlet - so
        // the next newest that does is the one to fall back on
        const QString folder = MudletApp::getMudletPath(enums::profileMapsPath, mProfileName);
        const QStringList entries = QDir(folder).entryList({qsl("*.[dD][aA][tT]"), qsl("*.[jJ][sS][oO][nN]")}, QDir::Files, QDir::Time);
        for (const QString& entry : entries) {
            // A closing profile asks for this, and the close waits on it
            if (mapOperationAbortRequested()) {
                return false;
            }
            const QString fileName = qsl("%1/%2").arg(folder, entry);
            if (entry != entries.constFirst()) {
                //: Shown before each older map file of a profile that is tried because a newer one could not be loaded. %1 is the older file's path and name.
                const QString infoMsg = tr("[ INFO ]  - Trying the next newest map file instead:\n"
                                           "\"%1\".")
                                                .arg(fileName);
                appendErrorMsgWithNoLf(infoMsg);
                postMessage(infoMsg);
            }
            if (!fileName.endsWith(qsl(".json"), Qt::CaseInsensitive)) {
                if (restore(fileName)) {
                    return true;
                }
            } else {
                // readJsonMapFile() refuses to start while another JSON import or export, or a map download
                // with no mapper on screen, is running
                const bool mapProgressInUse = mMapProgressStandalone;
                auto [isOk, message] = readJsonMapFile(fileName, true);
                if (isOk) {
                    return true;
                }
                //: Shown when a JSON map file of a profile could not be loaded. %1 is the reason, %2 the file's path and name.
                const QString errMsg = tr("[ ALERT ] - Failed to load a Mudlet JSON Map file, reason:\n"
                                          "%1; the file is:\n"
                                          "\"%2\".")
                                               .arg(message, fileName);
                appendErrorMsgWithNoLf(errMsg);
                postMessage(errMsg);
                // Nothing wrong with the file then, so an older one is no better
                if (mapProgressInUse || mapOperationAbortRequested() || message == tr("aborted by user")) {
                    //: Shown after a JSON map file of a profile was stopped rather than found damaged, so no older map file is loaded in its place.
                    const QString stopMsg = tr("[ INFO ]  - No older map file will be tried instead.");
                    appendErrorMsgWithNoLf(stopMsg);
                    postMessage(stopMsg);
                    return false;
                }
                //: Shown after a JSON map file of a profile could not be loaded.
                const QString infoMsg = tr("[ INFO ]  - Ignoring this map file.");
                appendErrorMsgWithNoLf(infoMsg);
                postMessage(infoMsg);
            }
            emit signal_mapProgressRepaintWanted();
        }
        return false;
    }

    QElapsedTimer _time;
    _time.start();
    QDataStream ifs;
    QFile file(location);
    const int previousVersion = mVersion;
    const int previousSaveVersion = mSaveVersion;
    bool canRestore = validatePotentialMapFile(file, ifs);

    // Read into a fresh room database, swapped in only once the whole file has
    // been read, so that one which fails part way leaves the loaded map alone
    std::unique_ptr<TRoomDB> pNewRoomDB;
    QMap<int, int> previousEnvColors;
    QMap<int, QColor> previousCustomEnvColors;
    QMap<QString, QString> previousUserData;
    QHash<QString, int> previousRoomIdHash;
    const QFont previousSymbolFont = mMapSymbolFont;
    const qreal previousSymbolFontFudgeFactor = mMapSymbolFontFudgeFactor;
    const bool previousOnlySymbolFontUsed = mIsOnlyMapSymbolFontToBeUsed;
    if (canRestore) {
        pNewRoomDB = std::make_unique<TRoomDB>(this);
        previousEnvColors.swap(mEnvColors);
        previousCustomEnvColors.swap(mCustomEnvColors);
        previousUserData.swap(mUserData);
        previousRoomIdHash.swap(mRoomIdHash);

        // As all but the room reading have version checks the fact that sub-4
        // files will still be parsed despite canRestore being false is probably OK
        if (mVersion >= 4) {
            ifs >> mEnvColors;
            pNewRoomDB->restoreAreaMap(ifs);
        }
        if (mVersion >= 5) {
            ifs >> mCustomEnvColors;
        }
        if (mVersion >= 7) {
            ifs >> pNewRoomDB->hashToRoomID;
            for (const auto& [hash, roomId] : pNewRoomDB->hashToRoomID.asKeyValueRange()) {
                pNewRoomDB->roomIDToHash.insert(roomId, hash);
            }
        }

        if (mVersion >= 17) {
            ifs >> mUserData;
            if (mVersion >= 19) {
                // Read the data from the file directly in version 19 or later
                ifs >> mMapSymbolFont;
                if (mVersion < 21) {
                    // Formats 19 and 20 could be saved from a font built with
                    // QFont(QString), which duplicated the tail of its
                    // description. Shortening every long description to 10
                    // fields also hits a healthy Qt 6 font, whose toString()
                    // is longer than 15 fields, and turns its weight into
                    // Black (900). Repair only a description that is still on
                    // the old weight scale.
                    const QString description = mMapSymbolFont.toString();
                    const QString repaired = symbolFontDescriptionForFromString(description.split(QLatin1String(",")));
                    if (repaired != description) {
                        mMapSymbolFont.fromString(repaired);
                    }
                }
                ifs >> mMapSymbolFontFudgeFactor;
                ifs >> mIsOnlyMapSymbolFontToBeUsed;
                // Clean up stale fallback keys that past versions could leave
                // behind in the live map's user data (and thus in files saved
                // from it) after saving in a format before 19:
                mUserData.remove(qsl("system.fallback_mapSymbolFont"));
                mUserData.remove(qsl("system.fallback_mapSymbolFontFudgeFactor"));
                mUserData.remove(qsl("system.fallback_onlyUseMapSymbolFont"));
            } else {
                // Fallback to reading the data from the map user data - and
                // remove it from the data the user will see:
                // BUGFIX: Using QFont::toString() and then using that to
                // construct a font again afterwards via a QFont(string) was
                // incorrect as it seemed to cause the last to duplicated the
                // last nine elements each time. The details of the ::toString()
                // ::fromString() methods are not currently documented so the
                // only details are documented in the source:
                // https://code.qt.io/cgit/qt/qtbase.git/tree/src/gui/text/qfont.cpp?h=5.15#n2070
                // and:
                // https://code.qt.io/cgit/qt/qtbase.git/tree/src/gui/text/qfont.cpp?h=5.15#n2128
                // A Qt 5 description, and the duplication of one, is read from
                // its first 10 fields. A Qt 6 description carries an OpenType
                // weight above 99 and has to be kept whole, or fromString()
                // turns Light, Normal and Bold into Black (900):
                const QStringList fontStrings{mUserData.take(qsl("system.fallback_mapSymbolFont")).split(QLatin1Char(','))};
                const QString fontString{symbolFontDescriptionForFromString(fontStrings)};
                const QString fontFudgeFactorString = mUserData.take(qsl("system.fallback_mapSymbolFontFudgeFactor"));
                const QString onlyUseSymbolFontString = mUserData.take(qsl("system.fallback_onlyUseMapSymbolFont"));
                if (!fontString.isEmpty()) {
                    mMapSymbolFont.fromString(fontString);
                }
                if (!fontFudgeFactorString.isEmpty()) {
                    mMapSymbolFontFudgeFactor = fontFudgeFactorString.toDouble();
                }
                if (!onlyUseSymbolFontString.isEmpty()) {
                    mIsOnlyMapSymbolFontToBeUsed = (onlyUseSymbolFontString != QLatin1String("false"));
                }
            }
        }

        mMapSymbolFont.setStyleStrategy(symbolFontStyleStrategy(mIsOnlyMapSymbolFontToBeUsed));
        mMapSymbolFontFudgeFactor = usableSymbolFontFudgeFactor(mMapSymbolFontFudgeFactor);
        if (mVersion >= 14) {
            int areaSize = 0;
            ifs >> areaSize;
            // restore area table
            for (int i = 0; i < areaSize && ifs.status() == QDataStream::Ok; i++) {
                auto pA = new TArea(this, pNewRoomDB.get());
                int areaID = 0;
                ifs >> areaID;
                if (mVersion >= 18) {
                    // In version 18 changed from QList<int> to QSet<int> as the later is
                    // faster in many of the cases where we use it.
                    ifs >> pA->rooms;
                } else {
                    QList<int> oldRoomsList;
                    if (listLengthFits(ifs, sizeof(qint32))) {
                        ifs >> oldRoomsList;
                    }
                    pA->rooms = QSet<int>{oldRoomsList.begin(), oldRoomsList.end()};
                }
                // Can be useful when analysing suspect map files!
                //                qDebug() << "TMap::restore(...)" << "Area:" << areaID;
                //                qDebug() << "Rooms:" << pA->rooms;
                if (listLengthFits(ifs, sizeof(qint32))) {
                    ifs >> pA->zLevels;
                }
                ifs >> pA->mAreaExits;
                ifs >> pA->gridMode;
                ifs >> pA->max_x;
                ifs >> pA->max_y;
                ifs >> pA->max_z;
                ifs >> pA->min_x;
                ifs >> pA->min_y;
                ifs >> pA->min_z;
                ifs >> pA->span;
                if (mVersion >= 17) {
                    ifs >> pA->xmaxForZ;
                    ifs >> pA->ymaxForZ;
                    ifs >> pA->xminForZ;
                    ifs >> pA->yminForZ;
                } else {
                    QMap<int, int> dummyMinMaxForZ;
                    ifs >> pA->xmaxForZ;
                    ifs >> pA->ymaxForZ;
                    ifs >> dummyMinMaxForZ;
                    ifs >> pA->xminForZ;
                    ifs >> pA->yminForZ;
                    ifs >> dummyMinMaxForZ;
                }
                ifs >> pA->pos;
                ifs >> pA->isZone;
                ifs >> pA->zoneAreaRef;
                if (mVersion >= 21) {
                    ifs >> pA->mLast2DMapZoom;
                    ifs >> pA->mUserData;
                } else if (mVersion >= 17) {
                    ifs >> pA->mUserData;
                    pA->set2DMapZoom(pA->mUserData.take(QLatin1String("system.fallback_map2DZoom")).toDouble());
                }
                if (mVersion >= 21) {
                    int mapLabelsCount = -1;
                    ifs >> mapLabelsCount;
                    for (int i = 0; i < mapLabelsCount && ifs.status() == QDataStream::Ok; ++i) {
                        int labelId = -1;
                        ifs >> labelId;
                        TMapLabel label;
                        ifs >> label.pos;
                        ifs >> label.size;
                        ifs >> label.text;
                        ifs >> label.fgColor;
                        ifs >> label.bgColor;
                        ifs >> label.pix;
                        ifs >> label.noScaling;
                        ifs >> label.showOnTop;
                        restoreLabelFontFromUserData(label, labelId, pA->mUserData);
                        restoreLabelOutlineColorFromUserData(label, labelId, pA->mUserData);
                        restoreLabelSvgFromUserData(label, labelId, pA->mUserData);
                        pA->mMapLabels.insert(labelId, label);
                    }
                }
                pNewRoomDB->restoreSingleArea(areaID, pA);
            }
        }

        if (!pNewRoomDB->getAreaMap().keys().contains(-1)) {
            auto pDefaultA = new TArea(this, pNewRoomDB.get());
            pNewRoomDB->restoreSingleArea(-1, pDefaultA);
            const QString defaultAreaInsertionMsg = tr("[ INFO ]  - Default (reset) area (for rooms that have not been assigned to an\n"
                                                       "area) not found, adding reserved -1 id.");
            appendErrorMsgWithNoLf(defaultAreaInsertionMsg, false);
            if (smShowMapAuditErrors) {
                postMessage(defaultAreaInsertionMsg);
            }
        }

        if (mVersion >= 18) {
            // In version 18 we changed to store the "userRoom" for each profile
            // so that when copied/shared between profiles they do not interfere
            // with each other's saved value
            ifs >> mRoomIdHash;
        } else if (mVersion >= 12) {
            int oldRoomId = 0;
            ifs >> oldRoomId;
            mRoomIdHash[mProfileName] = oldRoomId;
        }

        if (mVersion >= 11 && mVersion <= 20) {
            // After version 20 the map labels have been moved to each area
            int areasWithLabelsTotal = 0;
            ifs >> areasWithLabelsTotal;
            int areasWithLabelsCounter = 0;
            while (!ifs.atEnd() && ifs.status() == QDataStream::Ok && areasWithLabelsCounter < areasWithLabelsTotal) {
                int areaID = -1;
                int areaLabelsTotal = 0;
                ifs >> areaLabelsTotal;
                // Only used to identify the area for this batch of labels:
                ifs >> areaID;
                int areaLabelCounter = 0;
                auto pA = pNewRoomDB->getArea(areaID);
                while (!ifs.atEnd() && ifs.status() == QDataStream::Ok && areaLabelCounter < areaLabelsTotal) {
                    int labelID = 0;
                    ifs >> labelID;
                    TMapLabel label;
                    if (mVersion >= 12) {
                        // From version 12 labels could be placed on any level,
                        // so they have a z coordinate:
                        ifs >> label.pos;
                    } else {
                        QPointF labelPos2D;
                        ifs >> labelPos2D;
                        label.pos = QVector3D(labelPos2D);
                    }
                    // There was an unused QPointF in versions prior to 21
                    QPointF dummyPointF;
                    ifs >> dummyPointF;
                    ifs >> label.size;
                    ifs >> label.text;
                    ifs >> label.fgColor;
                    ifs >> label.bgColor;
                    ifs >> label.pix;
                    if (mVersion >= 15) {
                        ifs >> label.noScaling;
                        ifs >> label.showOnTop;
                    }
                    if (pA) {
                        restoreLabelFontFromUserData(label, labelID, pA->mUserData);
                        restoreLabelOutlineColorFromUserData(label, labelID, pA->mUserData);
                        restoreLabelSvgFromUserData(label, labelID, pA->mUserData);
                        pA->mMapLabels.insert(labelID, label);
                    }
                    ++areaLabelCounter;
                    // Else: we dump labels for areas not in map - this should
                    // not be happening nowadays but did in the past - see
                    // PR #4369
                }
                ++areasWithLabelsCounter;
            }
        }

        // whatever the labels did not take is for labels that no longer exist
        for (auto* pA : pNewRoomDB->getAreaMap()) {
            TArea::dropFileOnlyUserData(pA->mUserData);
        }

        qsizetype roomsInAreas = 0;
        for (const auto* pA : pNewRoomDB->getAreaMap()) {
            roomsInAreas += pA->rooms.size();
        }
        pNewRoomDB->reserveEntrances(roomsInAreas);

        // A corrupt stream carries on reading, out of step with the records,
        // so stop at the first sign of one rather than make rooms of the rest
        while (!ifs.atEnd() && ifs.status() == QDataStream::Ok) {
            int i = 0;
            ifs >> i;
            auto pT = new TRoom(pNewRoomDB.get());
            pT->restore(ifs, i, mVersion);
            pNewRoomDB->restoreSingleRoom(i, pT);
        }

        if (ifs.status() != QDataStream::Ok) {
            //: Shown when a binary map file ends, or stops making sense, part way through. %1 is the file's path and name.
            const QString errMsg = tr("[ ALERT ] - The map file is truncated or damaged, so it could not be read completely. The file is:\n"
                                      "\"%1\".")
                                           .arg(file.fileName());
            appendErrorMsgWithNoLf(errMsg);
            postMessage(errMsg);
            mEnvColors.swap(previousEnvColors);
            mCustomEnvColors.swap(previousCustomEnvColors);
            mUserData.swap(previousUserData);
            mRoomIdHash.swap(previousRoomIdHash);
            mMapSymbolFont = previousSymbolFont;
            mMapSymbolFontFudgeFactor = previousSymbolFontFudgeFactor;
            mIsOnlyMapSymbolFontToBeUsed = previousOnlySymbolFontUsed;
            mVersion = previousVersion;
            mSaveVersion = previousSaveVersion;
            return false;
        }

        areasAboutToBeDeleted();
        pNewRoomDB->dropParentsThatAreNoZone();
        pNewRoomDB->repairAreaParents();
        pNewRoomDB->updateAllIsZone();
        std::unique_ptr<TRoomDB> previousRoomDB = std::exchange(mpRoomDB, std::move(pNewRoomDB));
        mpRoomDB->continueGenerationOf(*previousRoomDB);
        previousRoomDB.reset();
        clearRoutes();
        emit signal_mapCleared();

        restore16ColorSet();

        // Recalculate area bounds to fix any corrupted yminForZ/ymaxForZ values
        // from older map files (bug where first room's Y wasn't negated)
        const QList<int> areaIds = mpRoomDB->getAreaIDList();
        for (int areaId : areaIds) {
            TArea* pA = mpRoomDB->getArea(areaId);
            if (pA) {
                pA->calcSpan();
            }
        }

        const QString okMsg = tr("[ INFO ]  - Successfully read the map file (%1s), checking some\n"
                                 "consistency details...")
                                      .arg(_time.nsecsElapsed() * 1.0e-9, 0, 'f', 2);

        postMessage(okMsg);
        appendErrorMsgWithNoLf(okMsg);
        if (canRestore) {
            // The symbol settings were assigned to the members directly above,
            // rather than through the setters, so that loading a map does not
            // mark it unsaved. Everything mirroring them still has to be told -
            // the rendered symbol caches and any open preferences dialog - and
            // only now, with the rooms in place for the glyph usage table:
            flushSymbolCaches();
            emit signal_mapSymbolFontChanged();
            return true;
        }
    }

    return canRestore; //FIXME
}

// Reads the newest binary (.dat) map file from the profile and retrieves some stats and data,
// including the current player room - was mRoomId in 12 to pre-18 map files and
// is in mRoomIdHash since then so that it can be reinserted into a map that is
// copied across (if the room STILL exists)!  This is to avoid a replacement map
// (copied/shared) from one profile to another from repositioning the other
// player location. Though this is written as a member function it is intended
// also for use to retrieve details from maps from OTHER profiles, importantly
// it does (or should) NOT interact with this TMap instance...!
bool TMap::retrieveMapFileStats(QString profile, QString* latestFileName = nullptr, int* fileVersion = nullptr, int* roomId = nullptr, qsizetype* areaCount = nullptr, qsizetype* roomCount = nullptr)
{
    if (profile.isEmpty()) {
        return false;
    }

    if (Host* pProfileHost = HostManager::self() ? HostManager::self()->getHost(profile) : nullptr) {
        pProfileHost->waitForMapAutosave();
    }
    const QString folder = MudletApp::getMudletPath(enums::profileMapsPath, profile);
    // Only binary maps can be read here: the first bytes of a JSON export or other
    // text file read as a format version far beyond ours, so no player room is read
    const QStringList entries = QDir(folder).entryList({qsl("*.[dD][aA][tT]")}, QDir::Files, QDir::Time);

    if (entries.isEmpty()) {
        return false;
    }

    // As the files are sorted by time this gets the latest one
    QFile file(qsl("%1/%2").arg(folder, entries.at(0)));

    if (!file.open(QFile::ReadOnly)) {
        const QString errMsg = tr(R"([ ERROR ] - Unable to open map file for reading: "%1"!)").arg(file.fileName());
        appendErrorMsg(errMsg, false);
        postMessage(errMsg);
        return false;
    }

    if (latestFileName) {
        *latestFileName = file.fileName();
    }
    int otherProfileVersion = 0;
    QDataStream ifs(&file);
    ifs.setVersion(QDataStream::Qt_5_12);
    ifs >> otherProfileVersion;

    const QString infoMsg = tr(R"([ INFO ]  - Checking map file "%1", format version "%2".)").arg(file.fileName()).arg(otherProfileVersion);
    appendErrorMsg(infoMsg, false);
    if (smShowMapAuditErrors) {
        postMessage(infoMsg);
    }

    if (otherProfileVersion > mDefaultVersion) {
        if (MudletApp::release() || MudletApp::publicTest()) {
            // This is a release/public test version - should not support any map file versions higher that it was built for
            if (fileVersion) {
                *fileVersion = otherProfileVersion;
            }
            file.close();
            return true;
        }
        // Is a development version so check against mMaxVersion
        if (otherProfileVersion > mMaxVersion) {
            // Oh dear, can't handle THIS
            if (fileVersion) {
                *fileVersion = otherProfileVersion;
            }
            file.close();
            return true;
        }
        if (fileVersion) {
            *fileVersion = otherProfileVersion;
        }

    } else {
        if (fileVersion) {
            *fileVersion = otherProfileVersion;
        }
    }

    if (otherProfileVersion >= 4) {
        // envColorMap
        QMap<int, int> _dummyQMapIntInt;
        ifs >> _dummyQMapIntInt;

        // AreaNamesMap
        QMap<int, QString> _dummyQMapIntQString;
        ifs >> _dummyQMapIntQString;
    }

    if (otherProfileVersion >= 5) {
        // mCustomEnvColors
        QMap<int, QColor> _dummyQMapIntQColor;
        ifs >> _dummyQMapIntQColor;
    }

    if (otherProfileVersion >= 7) {
        // hashToRoomID
        QMap<QString, int> _dummyQMapQStringInt;
        ifs >> _dummyQMapQStringInt;
    }

    if (otherProfileVersion >= 17) {
        // userMapData
        QMap<QString, QString> _dummyQMapQStringQString;
        ifs >> _dummyQMapQStringQString;
        if (otherProfileVersion >= 19) {
            QFont _dummyQFont;
            ifs >> _dummyQFont;
            double _dummyDouble;
            ifs >> _dummyDouble;
            bool _dummyBool;
            ifs >> _dummyBool;
        }
    }

    if (otherProfileVersion >= 14) {
        int readAreaSize;
        ifs >> readAreaSize;
        qsizetype areaSize = static_cast<qsizetype>(readAreaSize);
        if (areaCount) {
            *areaCount = areaSize;
        }
        // read each area
        for (qsizetype i = 0; i < areaSize && ifs.status() == QDataStream::Ok; ++i) {
            TArea pA(nullptr, nullptr);
            int areaID;
            ifs >> areaID;
            ifs >> pA.rooms;
            if (listLengthFits(ifs, sizeof(qint32))) {
                ifs >> pA.zLevels;
            }
            ifs >> pA.mAreaExits;
            ifs >> pA.gridMode;
            ifs >> pA.max_x;
            ifs >> pA.max_y;
            ifs >> pA.max_z;
            ifs >> pA.min_x;
            ifs >> pA.min_y;
            ifs >> pA.min_z;
            ifs >> pA.span;
            if (otherProfileVersion >= 17) {
                ifs >> pA.xmaxForZ;
                ifs >> pA.ymaxForZ;
                ifs >> pA.xminForZ;
                ifs >> pA.yminForZ;
            } else {
                QMap<int, int> dummyMinMaxForZ;
                ifs >> pA.xmaxForZ;
                ifs >> pA.ymaxForZ;
                ifs >> dummyMinMaxForZ;
                ifs >> pA.xminForZ;
                ifs >> pA.yminForZ;
                ifs >> dummyMinMaxForZ;
            }
            ifs >> pA.pos;
            ifs >> pA.isZone;
            ifs >> pA.zoneAreaRef;
            if (otherProfileVersion >= 21) {
                ifs >> pA.mLast2DMapZoom;
            }
            if (otherProfileVersion >= 17) {
                ifs >> pA.mUserData;
            }
            if (otherProfileVersion >= 21) {
                int mapLabelsCount = -1;
                ifs >> mapLabelsCount;
                for (int i = 0; i < mapLabelsCount && ifs.status() == QDataStream::Ok; ++i) {
                    int labelId = -1;
                    ifs >> labelId;
                    TMapLabel label;
                    ifs >> label.pos;
                    ifs >> label.size;
                    ifs >> label.text;
                    ifs >> label.fgColor;
                    ifs >> label.bgColor;
                    ifs >> label.pix;
                    ifs >> label.noScaling;
                    ifs >> label.showOnTop;
                }
            }
        }
    }

    if (otherProfileVersion >= 18) {
        // In version 18 we changed to store the "userRoom" for each profile
        // so that when copied/shared between profiles they do not interfere
        // with each other's saved value
        QHash<QString, int> _dummyQHashQStringInt;
        ifs >> _dummyQHashQStringInt;
        if (roomId) {
            *roomId = _dummyQHashQStringInt.value(profile);
        }
    } else if (otherProfileVersion >= 12) {
        int oldRoomId;
        ifs >> oldRoomId;
        if (roomId) {
            *roomId = oldRoomId;
        }
    } else {
        if (roomId) {
            *roomId = -1; // Not found value
        }
    }

    if (otherProfileVersion >= 11 && otherProfileVersion <= 20) {
        int areasWithLabelsTotal = 0;
        ifs >> areasWithLabelsTotal;
        int areasWithLabelsCounter = 0;
        while (!ifs.atEnd() && ifs.status() == QDataStream::Ok && areasWithLabelsCounter < areasWithLabelsTotal) {
            int areaID = -1;
            int areaLabelsTotal = 0;
            ifs >> areaLabelsTotal;
            ifs >> areaID;
            int areaLabelCounter = 0;
            while (!ifs.atEnd() && ifs.status() == QDataStream::Ok && areaLabelCounter < areaLabelsTotal) {
                int labelID;
                ifs >> labelID;
                TMapLabel label;
                if (otherProfileVersion >= 12) {
                    ifs >> label.pos;
                } else {
                    QPointF oldLabelPos;
                    ifs >> oldLabelPos;
                    label.pos = QVector3D(oldLabelPos);
                }
                QPointF dummyPointF;
                ifs >> dummyPointF;
                ifs >> label.size;
                ifs >> label.text;
                ifs >> label.fgColor;
                ifs >> label.bgColor;
                ifs >> label.pix;
                if (otherProfileVersion >= 15) {
                    ifs >> label.noScaling;
                    ifs >> label.showOnTop;
                }
                ++areaLabelCounter;
            }
            ++areasWithLabelsCounter;
        }
    }

    TRoom _pT(nullptr);
    QSet<int> _dummyRoomIdSet;
    while (!ifs.atEnd() && ifs.status() == QDataStream::Ok) {
        int i;
        ifs >> i;
        _pT.restore(ifs, i, otherProfileVersion);
        // Can't do mpRoomDB->restoreSingleRoom( ifs, i, pT ) as it would mess up
        // this TMap::mpRoomDB
        // So emulate using _dummyRoomIdSet
        if (i > 0 && !_dummyRoomIdSet.contains(i)) {
            _dummyRoomIdSet.insert(i);
        }
    }
    if (roomCount) {
        *roomCount = _dummyRoomIdSet.count();
    }

    return true;
}

//NOLINT(readability-make-member-function-const)
int TMap::createMapLabel(int area,
                         const QString& text,
                         float x,
                         float y,
                         float z,
                         QColor fg,
                         QColor bg,
                         bool showOnTop,
                         bool noScaling,
                         bool temporary,
                         qreal zoom,
                         int fontSize,
                         std::optional<QString> fontName,
                         QColor outline)
{
    auto pA = mpRoomDB->getArea(area);
    if (!pA) {
        return -1;
    }

    if (text.isEmpty()) {
        return -1;
    }

    TMapLabel label;
    label.text = text;
    label.bgColor = bg;
    label.fgColor = fg;
    label.outlineColor = outline;
    label.size = QSizeF(100, 100);
    label.pos = QVector3D(x, y, z);
    label.showOnTop = showOnTop;
    label.noScaling = noScaling;
    label.temporary = temporary;

    const QRect canvas(0, 0, 2000, 2000);
    const QRectF textRect(20, 70, 2000, 2000);
    const int textFlags = Qt::AlignLeft | Qt::AlignTop;

    QFont font(fontName.has_value() ? fontName.value() : QString(), fontSize);
    label.font = font;

    // Lays the text out without drawing it, the same way drawText() does, so
    // only the part of the canvas the label keeps needs allocating and filling
    QRectF br;
    {
        QPixmap probe(1, 1);
        QPainter probePainter(&probe);
        probePainter.setFont(font);
        br = probePainter.boundingRect(textRect, textFlags, label.text);
    }
    const QRect brRect = br.normalized().toRect();
    // QPixmap::copy() clips to the pixmap and copies all of it for an empty rectangle
    QRect kept = brRect.intersected(canvas);
    if (kept.isEmpty()) {
        kept = canvas;
    }

    QPixmap pix(kept.size());
    pix.fill(Qt::transparent);

    QPainter lp(&pix);
    lp.translate(-kept.topLeft());
    lp.fillRect(canvas, label.bgColor);
    lp.setRenderHint(QPainter::Antialiasing);
    lp.setFont(font);

    QPen outlinePen(label.outlineColor);
    outlinePen.setWidth(1);
    lp.setPen(outlinePen);

    // Asking for the bounding rectangle makes Qt lay out every line; without it,
    // text exactly as tall as textRect is laid out short and left unclipped
    QRectF drawnBr;
    if (label.fgColor != label.outlineColor) {
        lp.drawText(textRect.translated(-1, 0), textFlags, label.text, &drawnBr);
        lp.drawText(textRect.translated(1, 0), textFlags, label.text, &drawnBr);
        lp.drawText(textRect.translated(0, -1), textFlags, label.text, &drawnBr);
        lp.drawText(textRect.translated(0, 1), textFlags, label.text, &drawnBr);
    }
    lp.setPen(label.fgColor);
    lp.drawText(textRect, textFlags, label.text, &drawnBr);
    lp.end();

    label.size = br.normalized().size();
    label.pix = pix;
    const QSizeF s = QSizeF(label.size.width() / zoom, label.size.height() / zoom);
    label.size = s;
    label.clickSize = s;

    const int labelId = pA->createLabelId();
    if (Q_LIKELY(labelId >= 0)) {
        pA->mMapLabels.insert(labelId, label);
        emit signal_mapLabelsChanged();
    }

    if (!temporary) {
        setUnsaved(__func__);
    }
    return labelId;
}

int TMap::createMapImageLabel(int area, QString imagePath, float x, float y, float z, float width, float height, float zoom, bool showOnTop, bool temporary)
{
    auto pA = mpRoomDB->getArea(area);
    if (!pA) {
        return -1;
    }

    TMapLabel label;
    label.size = QSizeF(width, height);
    label.pos = QVector3D(x, y, z);
    label.showOnTop = showOnTop;
    // This method is only called from the TLuaInterpreter class and the value
    // passed was hard-coded to this value:
    label.noScaling = false;
    label.temporary = temporary;

    QSizeF pixSize(static_cast<qreal>(width * zoom), static_cast<qreal>(height * zoom));
    const qreal pixels = pixSize.width() * pixSize.height();
    if (qIsFinite(pixels) && pixels > cMaxImageLabelPixels) {
        pixSize *= std::sqrt(cMaxImageLabelPixels / pixels);
    }
    if (TLabelModel::svgCandidate(imagePath)) {
        if (QFile file(imagePath); file.open(QIODevice::ReadOnly)) {
            const QByteArray svg = file.readAll();
            if (TMapLabel::usableSvg(svg)) {
                label.pix = TMapLabel::renderSvg(svg, pixSize.toSize());
            }
            if (!label.pix.isNull()) {
                label.svg = svg;
            }
        }
    }
    if (label.svg.isEmpty()) {
        const QPixmap imagePixmap = QPixmap(imagePath);
        if (imagePixmap.isNull()) {
            return scmUnreadableImageLabel;
        }
        QPixmap pix = QPixmap(pixSize.toSize());
        pix.fill(Qt::transparent);
        QPainter lp(&pix);
        lp.drawPixmap(QPoint(0, 0), imagePixmap.scaled(pixSize.toSize()));
        label.pix = pix;
    }
    label.size = QSizeF(width, height);

    const int labelId = pA->createLabelId();
    if (Q_LIKELY(labelId >= 0)) {
        pA->mMapLabels.insert(labelId, label);
        emit signal_mapLabelsChanged();
    }

    if (!temporary) {
        setUnsaved(__func__);
    }
    return labelId;
}

void TMap::deleteMapLabel(int area, int labelId)
{
    auto pA = mpRoomDB->getArea(area);
    if (!pA || !pA->mMapLabels.contains(labelId)) {
        return;
    }

    if (!pA->mMapLabels.take(labelId).temporary) {
        setUnsaved(__func__);
    }
    emit signal_mapLabelsChanged();
}

void TMap::dropLabelScripts()
{
    emit signal_labelScriptsDropped();
    for (TArea* pArea : mpRoomDB->getAreaPtrList()) {
        for (auto it = pArea->mMapLabels.begin(); it != pArea->mMapLabels.end(); ++it) {
            it->script.reset();
        }
    }
    mLabelMenus.clear();
}

bool TMap::hasLabelWithMenu(const QString& menu) const
{
    const QList<TArea*> areas = mpRoomDB->getAreaPtrList();
    return std::any_of(areas.cbegin(), areas.cend(), [&menu](const TArea* pArea) {
        return std::any_of(pArea->mMapLabels.cbegin(), pArea->mMapLabels.cend(), [&menu](const TMapLabel& label) {
            return label.script && label.script->menu == menu;
        });
    });
}

void TMap::postMessage(const QString text)
{
    mStoredMessages.append(text);
    Host* pHost = mpHost;
    if (pHost) {
        while (!mStoredMessages.isEmpty()) {
            pHost->postMessage(mStoredMessages.takeFirst());
        }
    }
}

void TMap::appendRoomErrorMsg(const int roomId, const QString msg, const bool isToSetFileViewingRecommended)
{
    mMapAuditRoomErrors[roomId].append(msg);
    mIsFileViewingRecommended = isToSetFileViewingRecommended ? true : mIsFileViewingRecommended;
}

void TMap::appendAreaErrorMsg(const int areaId, const QString msg, const bool isToSetFileViewingRecommended)
{
    mMapAuditAreaErrors[areaId].append(msg);
    mIsFileViewingRecommended = isToSetFileViewingRecommended ? true : mIsFileViewingRecommended;
}

void TMap::appendErrorMsg(const QString msg, const bool isToSetFileViewingRecommended)
{
    mMapAuditErrors.append(msg);
    mIsFileViewingRecommended = isToSetFileViewingRecommended ? true : mIsFileViewingRecommended;
}

void TMap::appendErrorMsgWithNoLf(const QString msg, const bool isToSetFileViewingRecommended)
{
    QString text = msg;
    text.replace(QChar::LineFeed, QChar::Space);
    mMapAuditErrors.append(text);
    mIsFileViewingRecommended = isToSetFileViewingRecommended ? true : mIsFileViewingRecommended;
}

const QString TMap::createFileHeaderLine(const QString title, const QChar fillChar)
{
    QString text;
    if (title.length() <= 76) {
        text = qsl("%1 %2 %1\n").arg(QString(fillChar).repeated((78 - title.length()) / 2), title);
    } else {
        text = title;
        text.append(QChar::LineFeed);
    }
    return text;
}

void TMap::pushErrorMessagesToFile(const QString title, const bool isACleanup)
{
    Host* pHost = mpHost;
    if (!pHost) {
        qWarning() << "TMap::pushErrorMessagesToFile( ... ) ERROR: called with a NULL HOST pointer - something is wrong!";
        return;
    }

    // Replacement storage locations:
    QMap<int, QList<QString>> mapAuditRoomErrors; // Key is room number (where renumbered is the original one), Value is the errors, appended as they are found
    QMap<int, QList<QString>> mapAuditAreaErrors; // As for the Room ones but with key as the area number
    QList<QString> mapAuditErrors;                // For the whole map
    // Switch message storage locations to freeze them so we can dump them to
    // file; according to Qt documentation "Swaps XXX other with this XXX. This
    // operation is very fast and never fails."
    mapAuditErrors.swap(mMapAuditErrors);
    mapAuditAreaErrors.swap(mMapAuditAreaErrors);
    mapAuditRoomErrors.swap(mMapAuditRoomErrors);

    if (mapAuditErrors.isEmpty() && mapAuditAreaErrors.isEmpty() && mapAuditRoomErrors.isEmpty() && isACleanup) {
        mIsFileViewingRecommended = false;
        return; // Nothing to do
    }

    pHost->mErrorLogStream << createFileHeaderLine(title, QLatin1Char('#'));
    pHost->mErrorLogStream << createFileHeaderLine(tr("Map issues"), QLatin1Char('='));
    QListIterator<QString> itMapMsg(mapAuditErrors);
    while (itMapMsg.hasNext()) {
        pHost->mErrorLogStream << itMapMsg.next() << QLatin1Char('\n');
    }

    pHost->mErrorLogStream << createFileHeaderLine(tr("Area issues"), QLatin1Char('='));
    QMapIterator<int, QList<QString>> itAreasMsg(mapAuditAreaErrors);
    while (itAreasMsg.hasNext()) {
        itAreasMsg.next();
        QString titleText;
        if (!mpRoomDB->getAreaNamesMap().value(itAreasMsg.key()).isEmpty()) {
            titleText = tr(R"(Area id: %1 "%2")").arg(itAreasMsg.key()).arg(mpRoomDB->getAreaNamesMap().value(itAreasMsg.key()));
        } else {
            titleText = tr("Area id: %1").arg(itAreasMsg.key());
        }
        pHost->mErrorLogStream << createFileHeaderLine(titleText, QLatin1Char('-'));
        QListIterator<QString> itMapAreaMsg(itAreasMsg.value());
        while (itMapAreaMsg.hasNext()) {
            pHost->mErrorLogStream << itMapAreaMsg.next() << QLatin1Char('\n');
        }
    }

    pHost->mErrorLogStream << createFileHeaderLine(tr("Room issues"), QLatin1Char('='));
    QMapIterator<int, QList<QString>> itRoomsMsg(mapAuditRoomErrors);
    while (itRoomsMsg.hasNext()) {
        itRoomsMsg.next();
        QString titleText;
        TRoom* pR = mpRoomDB->getRoom(itRoomsMsg.key());
        if (pR && !pR->name.isEmpty()) {
            titleText = tr(R"(Room id: %1 "%2")").arg(itRoomsMsg.key()).arg(pR->name);
        } else {
            titleText = tr("Room id: %1").arg(itRoomsMsg.key());
        }
        pHost->mErrorLogStream << createFileHeaderLine(titleText, QLatin1Char('-'));
        QListIterator<QString> itMapRoomMsg(itRoomsMsg.value());
        while (itMapRoomMsg.hasNext()) {
            pHost->mErrorLogStream << itMapRoomMsg.next() << QLatin1Char('\n');
        }
    }

    pHost->mErrorLogStream << createFileHeaderLine(tr("End of report"), QLatin1Char('#'));
    pHost->mErrorLogStream.flush();
    mapAuditErrors.clear();
    mapAuditAreaErrors.clear();
    mapAuditRoomErrors.clear();
    if (mIsFileViewingRecommended && (!smShowMapAuditErrors)) {
        postMessage(tr("[ ALERT ] - At least one thing was detected during that last map operation\n"
                       "that it is recommended that you review the most recent report in\n"
                       "the file:\n"
                       "\"%1\"\n"
                       "- look for the (last) report with the title:\n"
                       "\"%2\".")
                            .arg(MudletApp::getMudletPath(enums::profileLogErrorsFilePath, mProfileName), title));
    } else if (mIsFileViewingRecommended && smShowMapAuditErrors) {
        postMessage(tr("[ INFO ]  - The equivalent to the above information about that last map\n"
                       "operation has been saved for review as the most recent report in\n"
                       "the file:\n"
                       "\"%1\"\n"
                       "- look for the (last) report with the title:\n"
                       "\"%2\".")
                            .arg(MudletApp::getMudletPath(enums::profileLogErrorsFilePath, mProfileName), title));
    }

    mIsFileViewingRecommended = false;
}

bool TMap::downloadMap(const QString& remoteUrl, const QString& localFileName)
{
    const MapOperationScope operationScope(this);
    Host* pHost = mpHost;
    if (!pHost) {
        return false;
    }

    // Incidentally this should address: https://bugs.launchpad.net/mudlet/+bug/852861
    if (mImportRunning) {
        const QString warnMsg = tr("[ WARN ]  - Attempt made to download an XML map when one has already been\n"
                                   "requested or is being imported from a local file - wait for that\n"
                                   "operation to complete (if it cannot be canceled) before retrying!");
        postMessage(warnMsg);
        return false;
    }

    if (mMapProgressStandalone) {
        //: Shown in the main console when a map download is refused
        const QString warnMsg = tr("[ WARN ]  - Attempt made to download an XML map while a map import or\n"
                                   "export is already in progress - wait for that operation to complete\n"
                                   "before retrying!");
        postMessage(warnMsg);
        return false;
    }
    mImportRunning = true;
    // MUST clear this flag when done under ALL circumstances
    mDownloadFailure.clear();

    QUrl url;
    if (remoteUrl.isEmpty()) {
        if (!getMmpMapLocation().isEmpty()) {
            url = mmpMapUrl(getMmpMapLocation());
            if (url.isEmpty()) {
                //: Shown in the main console when the map the game offered is not downloaded
                const QString warnMsg = tr("[ WARN ]  - The map the game offered is not at a web (http or https) address, so it was not downloaded.");
                postMessage(warnMsg);
                mImportRunning = false;
                emit signal_mapDownloadFinished(false, warnMsg);
                return true;
            }
        } else {
            url = QUrl::fromUserInput(qsl("https://www.%1/maps/map.xml").arg(pHost->mUrl));
        }
    } else {
        url = QUrl::fromUserInput(remoteUrl);
    }

    if (!url.isValid()) {
        const QString errMsg = tr("[ WARN ]  - Attempt made to download an XML from an invalid URL.  The URL was:\n"
                                  "%1\n"
                                  "and the error message (may contain technical details) was:"
                                  "\"%2\".")
                                       .arg(shownUrl(url), url.errorString());
        postMessage(errMsg);
        mImportRunning = false;
        emit signal_mapDownloadFinished(false, errMsg);
        return true;
    }

    // Check to ensure we have a map directory to save the map files to.
    const QDir toProfileDir;
    const QString toProfileDirPathString = MudletApp::getMudletPath(enums::profileMapsPath, mProfileName);
    if (!toProfileDir.mkpath(toProfileDirPathString)) {
        const QString errMsg = tr("[ ERROR ] - Unable to use or create directory to store map.\n"
                                  "Please check that you have permissions/access to:\n"
                                  "\"%1\"\n"
                                  "and there is enough space. The download operation has failed.")
                                       .arg(toProfileDirPathString);
        pHost->postMessage(errMsg);
        mImportRunning = false;
        emit signal_mapDownloadFinished(false, errMsg);
        return true;
    }

    if (localFileName.isEmpty()) {
        if (url.path().endsWith(QLatin1String("xml"), Qt::CaseInsensitive)) {
            mLocalMapFileName = MudletApp::getMudletPath(enums::profileXmlMapPathFileName, mProfileName);
        } else {
            mLocalMapFileName = MudletApp::getMudletPath(enums::profileMapPathFileName, mProfileName, qsl("map.dat"));
        }
    } else {
        mLocalMapFileName = localFileName;
    }

    QNetworkRequest request = QNetworkRequest(url);
    pHost->updateProxySettings(mpNetworkAccessManager);
    MudletApp::setNetworkRequestDefaults(url, request);

    mExpectedFileSize = 4000000;

    const QString infoMsg = tr("[ INFO ]  - Map download initiated, please wait...");
    postMessage(infoMsg);

    mpNetworkReply = mpNetworkAccessManager->get(request);
    //: %1 is the name of the current Mudlet profile
    const QString label = tr("Downloading map file for use in %1...").arg(mProfileName);
    //: This is a title of a progress window.
    createTransferProgress(tr("Map download"), label, true);

    connect(mpNetworkReply, &QNetworkReply::downloadProgress, this, &TMap::slot_setDownloadProgress);
    connect(mpNetworkReply, &QNetworkReply::errorOccurred, this, &TMap::slot_downloadError);
    return true;
}

// Called from TLuaInterpreter::loadFile() or dlgProfilePreferences's "loadMap"
// both via Host::importMapFile(...) - it is intended to prevent
// readXmlMapFile( QFile & ) from being used more than once at a time and to
// prevent the above callers from using that when a map download is in progress!
// errMsg if, non-null is for a suitable structured error message to return to
// the TLuaInterpreter::loadFile(...) usage and is also needed to suppress the
// error message to the console
bool TMap::importMap(QFile& file, QString* errMsg)
{
    if (mImportRunning) {
        if (errMsg) {
            *errMsg = tr("loadMap: unable to perform request, a map is already being downloaded or\n"
                         "imported at user request.");
        } else {
            const QString warnMsg = qsl("[ WARN ]  - Attempt made to import an XML map when one is already being\n"
                                        "downloaded or is being imported from a local file - wait for that\n"
                                        "operation to complete (if it cannot be canceled) before retrying!");
            postMessage(warnMsg);
        }
        return false;
    }

    if (mMapProgressStandalone) {
        // readXmlMapFile() would see the JSON operation's progress dialog as its
        // own, skip creating one, and then mapClear() the map out from under it:
        if (errMsg) {
            //: Error returned by the loadMap() Lua function
            *errMsg = tr("loadMap: unable to perform request, a map import or export is\n"
                         "already in progress.");
        } else {
            //: Shown in the main console when a map import is refused
            const QString warnMsg = tr("[ WARN ]  - Attempt made to import an XML map while a map import or\n"
                                       "export is already in progress - wait for that operation to complete\n"
                                       "before retrying!");
            postMessage(warnMsg);
        }
        return false;
    }
    mImportRunning = true;
    // MUST clear this flag when done under ALL circumstances

    const bool result = readXmlMapFile(file, errMsg);
    mImportRunning = false;

    return result;
}

bool TMap::readXmlMapFile(QFile& file, QString* errMsg)
{
    const MapOperationScope operationScope(this);
    Host* pHost = mpHost;
    bool isLocalImport = false;
    if (!pHost) {
        return false;
    }

    const MapFileCheck check = fileHoldsMapData(file);
    if (check.result != MapFileCheckResult::ValidMap) {
        // Both wordings are built before either is used: which one is wanted turns on what
        // was wrong with the file, and where it goes turns on who asked, and keeping those
        // two questions apart is what stops this being four near-identical branches
        QString luaMessage;
        QString consoleMessage;

        if (check.result == MapFileCheckResult::ParseError) {
            //: Error returned by the loadMap() Lua function. %1 is the path and name of the file that was read, %2 is the reason the XML parser gave
            luaMessage = tr("loadMap: the file:\n"
                            "\"%1\"\n"
                            "is damaged or unreadable (%2), so the current map has been left as it was.")
                                 .arg(file.fileName(), check.errorString);
            //: Shown in the main console. %1 is the path and name of the file that was read, %2 is the reason the XML parser gave
            consoleMessage = tr("[ ERROR ] - The file:\n"
                                "\"%1\"\n"
                                "is damaged or unreadable (%2) - so the current map has been\n"
                                "left as it was.")
                                     .arg(file.fileName(), check.errorString);
        } else {
            //: Error returned by the loadMap() Lua function. %1 is the path and name of the file that was read
            luaMessage = tr("loadMap: the file:\n"
                            "\"%1\"\n"
                            "does not contain a map, so the current map has been left as it was.")
                                 .arg(file.fileName());
            //: Shown in the main console. %1 is the path and name of the file that was read
            consoleMessage = tr("[ ERROR ] - The file:\n"
                                "\"%1\"\n"
                                "does not contain a map - a game with no map to offer can answer a\n"
                                "download with an error page instead of one - so the current map has\n"
                                "been left as it was.")
                                     .arg(file.fileName());
        }

        if (errMsg) {
            *errMsg = luaMessage;
        } else {
            postMessage(consoleMessage);
        }
        return false;
    }

    if (!hasActiveTransferProgress()) {
        isLocalImport = true;
        //: This is a title of a progress window.
        createTransferProgress(tr("Map import"), tr("Importing XML map file for use in %1...").arg(mProfileName), false);
    }

    // The file is only found to be damaged part way through, so import into a
    // room database of its own and put this one back if that fails
    std::unique_ptr<TRoomDB> previousRoomDB = std::exchange(mpRoomDB, std::make_unique<TRoomDB>(this));
    mpRoomDB->continueGenerationOf(*previousRoomDB);
    const auto previousEnvColors = mEnvColors;
    const auto previousCustomEnvColors = mCustomEnvColors;
    const auto previousRoomIdHash = mRoomIdHash;
    const auto previousUserData = mUserData;
    const int previousVersion = mVersion;
    mapClear();

    XMLimport reader(pHost);
    auto [success, message] = reader.importPackage(&file);

    if (!success) {
        areasAboutToBeDeleted();
        previousRoomDB->continueGenerationOf(*mpRoomDB);
        std::swap(mpRoomDB, previousRoomDB);
        mEnvColors = previousEnvColors;
        mCustomEnvColors = previousCustomEnvColors;
        mRoomIdHash = previousRoomIdHash;
        mUserData = previousUserData;
        mVersion = previousVersion;
        // The route and the routing graph hold ids and pointers into the rooms the import made
        clearRoutes();
        emit signal_mapCleared();
    }
    previousRoomDB.reset();

    // No need to call audit() as XMLimport::importPackage() does it!
    // audit() produces the successful ending [ OK ] message...!
    // Here, not in the import, as the import can still fail after reading the <map> element
    announceMapLoaded(success);

    if (!success && errMsg) {
        *errMsg = tr("loadMap: failure to import XML map file, further information may be available\n"
                     "in main console!");
    }

    if (isLocalImport) {
        clearTransferProgress();
    }

    requestMapperShown();

    return success;
}

void TMap::slot_setDownloadProgress(qint64 got, qint64 total)
{
    if (!hasActiveTransferProgress()) {
        return;
    }

    if (!transferProgressMaximum()) {
        // First call, range has not been set;
        updateTransferProgressRange(0, mExpectedFileSize);
    } else if (total != -1 && transferProgressMaximum() != static_cast<int>(total)) {
        // total will stick at -1 when we do not know how big the download is
        // which seems to be the case for the IRE MUDS - *sigh* - Slysven
        updateTransferProgressRange(0, static_cast<int>(total));
    }

    updateTransferProgressValue(static_cast<int>(got));
}

void TMap::slot_downloadCancel()
{
    const QString alertMsg = tr("[ ALERT ] - Map download was canceled, on user's request.");
    postMessage(alertMsg);
    mDownloadFailure = alertMsg;
    clearTransferProgress();
    if (mpNetworkReply) {
        mpNetworkReply->abort(); // Will indirectly cause error() AND replyFinished signals to be sent
    }
}

void TMap::slot_downloadError(QNetworkReply::NetworkError error)
{
    if (!mpNetworkReply) {
        return;
    }

    if (error != QNetworkReply::OperationCanceledError) {
        // No point in reporting Cancel as that is handled elsewhere
        //: %1 is the network's description of the error, naming no more of the map's URL than its scheme and host
        const QString errMsg = tr("[ ERROR ] - Map download encountered an error:\n%1").arg(withShownUrl(mpNetworkReply->errorString(), *mpNetworkReply));
        postMessage(errMsg);
        mDownloadFailure = errMsg;
    }
}

void TMap::slot_replyFinished(QNetworkReply* reply)
{
    auto finish = [this, reply](const bool loaded, const QString& reason) {
        reply->deleteLater();
        mpNetworkReply = nullptr;

        // We don't dismiss the progress display until here as we now use it to
        // inform about post-download operations
        clearTransferProgress();

        mLocalMapFileName.clear();
        mExpectedFileSize = 0;
        // We have finished with the XMLimporter so must clear the flag
        mImportRunning = false;
        mDownloadFailure.clear();
        emit signal_mapDownloadFinished(loaded, reason);
    };


    if (reply != mpNetworkReply) {
        qWarning() << "TMap::slot_replyFinished( QNetworkReply * ) ERROR - received argument was not the expected stored pointer.";
    }

    if (reply->error() != QNetworkReply::NoError) {
        // Nothing to report here: slot_downloadError(...) has already done so
        // for a failure, and slot_downloadCancel() for a cancel. Either way the
        // reply has nothing to give, and writing that over the destination file
        // and handing it to the map reader would cost the loaded map.
        finish(false, mDownloadFailure.isEmpty() ? withShownUrl(reply->errorString(), *reply) : mDownloadFailure);
        return;
    }
    if (mpHost) {
        mpHost->waitForMapAutosave();
    }
    // Separate the two kinds of files to gain QSaveFile's atomic write behavior
    QSaveFile writeFile(mLocalMapFileName);
    QFile readFile(mLocalMapFileName);
    if (!writeFile.open(QFile::WriteOnly)) {
        const QString alertMsg = tr("[ ALERT ] - Map download failed, unable to open destination file:\n%1.").arg(mLocalMapFileName);
        postMessage(alertMsg);
        finish(false, alertMsg);
        return;
    }
    // The QNetworkReply is Ok here:
    // A full disk can cut the write short with no error on the file, and commit() would put the part that landed in place
    if (const QByteArray downloaded = reply->readAll(); writeFile.write(downloaded) != downloaded.size()) {
        const QString alertMsg = tr("[ ALERT ] - Map download failed, unable to write destination file:\n%1.").arg(mLocalMapFileName);
        postMessage(alertMsg);
        finish(false, alertMsg);
        return;
    }
    if (!writeFile.commit()) {
        const QString alertMsg = tr("[ ALERT ] - Map download failed, unable to save destination file:\n%1\nreason: %2").arg(mLocalMapFileName, writeFile.errorString());
        postMessage(alertMsg);
        finish(false, alertMsg);
        return;
    }

    Host* pHost = mpHost;
    if (!pHost) {
        qWarning() << "TMap::slot_replyFinished( QNetworkReply * ) ERROR - NULL Host pointer - something is really wrong!";
        finish(false, QString());
        return;
    }

    const QString infoMsg = tr("[ INFO ]  - ... map downloaded and stored, now parsing it...");
    postMessage(infoMsg);

    // Since the download is complete but we do not offer to
    // cancel the required post-processing we should now hide
    // the cancel/abort button:
    disableTransferProgressCancel();

    bool parsingWasSuccessful;
    QString parsingFileName;
    if (!readFile.fileName().endsWith(qsl("xml"), Qt::CaseInsensitive)) {
        parsingFileName = readFile.fileName();
        parsingWasSuccessful = pHost->loadMapFile(parsingFileName);
    } else {
        parsingFileName = mLocalMapFileName;
        if (!readFile.open(QFile::OpenMode(QFile::ReadOnly | QFile::Text))) {
            const QString alertMsg = tr("[ ERROR ] - Map download problem, unable to read destination file:\n%1.").arg(parsingFileName);
            postMessage(alertMsg);
            finish(false, alertMsg);
            return;
        }

        // The action to parse the XML file has been refactored to
        // a separate method so that it can be shared with the
        // direct importation of a local copy of a map file.
        parsingWasSuccessful = readXmlMapFile(readFile);
        readFile.close();
        // The binary branch's loadMapFile() raises it itself
        if (parsingWasSuccessful) {
            raiseMapLoaded();
        }
    }

    QString failure;
    if (parsingWasSuccessful) {
        TEvent mapDownloadedEvent{};
        mapDownloadedEvent.mArgumentList.append(qsl("sysMapDownloaded"));
        mapDownloadedEvent.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
        pHost->raiseEventWithOldName(mapDownloadedEvent);
    } else {
        // Failure in parse file...
        //: %1 is the path of the file the downloaded map was saved to
        failure = tr("[ ERROR ] - Map download problem, failure in parsing destination file:\n%1.").arg(parsingFileName);
        postMessage(failure);
    }
    emit signal_mapDownloadEnded();
    finish(parsingWasSuccessful, failure);
}

void TMap::reportStringToProgressDialog(const QString text)
{
    if (hasActiveTransferProgress()) {
        updateTransferProgressLabel(text);
        // Parsing XML room data can take more than a minute, so a window that shows the text must repaint it now
        emit signal_mapProgressRepaintWanted();
    }
}

void TMap::reportProgressToProgressDialog(const int current, const int maximum)
{
    if (hasActiveTransferProgress()) {
        if (transferProgressMaximum() != maximum) {
            updateTransferProgressRange(0, maximum);
        }
        updateTransferProgressValue(current);
    }
}

void TMap::createTransferProgress(const QString& title, const QString& label, bool cancelable)
{
    if (auto* mapper = mapViewFrontend(); mapper && mapper->onScreen()) {
        mapper->showMapProgress(label, cancelable);
        return;
    }

    mMapProgressStandalone = true;
    mMapProgressIsTransfer = true;
    mMapProgressCancelRequested = false;
    mMapProgressStandaloneMaximum = 0;
    warnIfMapProgressUnwired(__func__, true);
    emit signal_mapTransferProgressStart(title, label, cancelable ? tr("Abort") : QString());
}

void TMap::updateTransferProgressLabel(const QString& text)
{
    if (mMapProgressStandalone) {
        emit signal_mapProgressSetLabel(text);
    } else if (auto* mapper = mapViewFrontend()) {
        mapper->setMapProgressLabel(text);
    }
}

void TMap::updateTransferProgressRange(int minimum, int maximum)
{
    if (mMapProgressStandalone) {
        mMapProgressStandaloneMaximum = maximum;
        emit signal_mapProgressSetRange(minimum, maximum);
    } else if (auto* mapper = mapViewFrontend()) {
        mapper->setMapProgressRange(minimum, maximum);
    }
}

void TMap::updateTransferProgressValue(int value)
{
    if (mMapProgressStandalone) {
        emit signal_mapProgressSetValue(value);
    } else if (auto* mapper = mapViewFrontend()) {
        mapper->setMapProgressValue(value);
    }
}

int TMap::transferProgressMaximum() const
{
    if (mMapProgressStandalone) {
        return mMapProgressStandaloneMaximum;
    }
    if (auto* mapper = mapViewFrontend()) {
        return mapper->mapProgressMaximum();
    }
    return 0;
}

bool TMap::hasActiveTransferProgress() const
{
    return mMapProgressStandalone || (mapViewFrontend() && mapViewFrontend()->isMapProgressVisible());
}

void TMap::disableTransferProgressCancel()
{
    if (mMapProgressStandalone) {
        emit signal_mapProgressDisableCancel();
    } else if (auto* mapper = mapViewFrontend()) {
        mapper->setMapProgressCancelable(false);
    }
}

void TMap::clearTransferProgress()
{
    // Only close a transfer-owned standalone dialog: a concurrent JSON
    // import/export owns the standalone progress state and must keep it.
    if (mMapProgressStandalone && mMapProgressIsTransfer) {
        mMapProgressStandalone = false;
        mMapProgressIsTransfer = false;
        emit signal_mapProgressClose();
        return;
    }
    if (auto* mapper = mapViewFrontend()) {
        mapper->hideMapProgress();
    }
}

void TMap::requestMapOperationAbort()
{
    if (!mMapOperationDepth || mMapOperationAbortRequested) {
        return;
    }
    mMapOperationAbortRequested = true;
    // Deliberately not slot_mapProgressDialogCancelled(): that is the user
    // pressing Abort and says so in the console, whereas this is the profile
    // going away and has no console left to say it to. What it does share is
    // the flag the JSON import and export poll at their next progress step, and
    // dropping a download that would otherwise hold the close up on the network.
    mMapProgressCancelRequested = true;
    if (mMapProgressIsTransfer && mpNetworkReply) {
        mpNetworkReply->abort();
    }
}

void TMap::slot_mapProgressDialogCancelled()
{
    // The JSON path polls mMapProgressCancelRequested in its increment loop; the
    // transfer path needs its network reply aborted here.
    mMapProgressCancelRequested = true;
    if (mMapProgressIsTransfer) {
        slot_downloadCancel();
    }
}

void TMap::warnIfMapProgressUnwired(const char* context, const bool transferPath)
{
    // The console view is what shows the dialog, so without one there is nothing to wire
    if (!mpHost || !mpHost->hasConsoleView()) {
        return;
    }
    static const QMetaMethod transferStart = QMetaMethod::fromSignal(&TMap::signal_mapTransferProgressStart);
    static const QMetaMethod jsonStart = QMetaMethod::fromSignal(&TMap::signal_mapJsonProgressStart);
    static const QMetaMethod progressClose = QMetaMethod::fromSignal(&TMap::signal_mapProgressClose);
    if (isSignalConnected(transferPath ? transferStart : jsonStart) && isSignalConnected(progressClose)) {
        return;
    }
    qWarning().nospace() << "TMap::" << context
                         << "() WARNING - no frontend is connected to show the map progress dialog; the operation will run without a visible progress dialog and cannot be canceled from one.";
}

QHash<QString, QSet<int>> TMap::roomSymbolsHash()
{
    QHash<QString, QSet<int>> results;
    QHashIterator<int, TRoom*> itRoom(mpRoomDB->getRoomMap());
    while (itRoom.hasNext()) {
        itRoom.next();
        if (itRoom.value() && !itRoom.value()->mSymbol.isEmpty()) {
            if (results.contains(itRoom.value()->mSymbol)) {
                results[itRoom.value()->mSymbol].insert(itRoom.key());
            } else {
                QSet<int> newEntry;
                newEntry << itRoom.key();
                results.insert(itRoom.value()->mSymbol, newEntry);
            }
        }
    }
    return results;
}

void TMap::setMmpMapLocation(const QString& location)
{
    if (mMmpMapLocation == location) {
        return;
    }
    mMmpMapLocation = location;

    qDebug() << "MMP map registered at" << shownUrl(QUrl(mMmpMapLocation));
    emit signal_mmpMapLocationChanged();
}

QString TMap::getMmpMapLocation() const
{
    return mMmpMapLocation;
}

// A file: or qrc: location would have the game pick a file on the player's computer, or in Mudlet, to be read as the
// profile's map. QUrl::fromUserInput(), as downloadMap() reads it, turns a bare path into a file: URL.
/*static*/ QUrl TMap::mmpMapUrl(const QString& location)
{
    const QUrl url = QUrl::fromUserInput(location);
    // QUrl gives the scheme in lower case
    if ((url.scheme() != qsl("http") && url.scheme() != qsl("https")) || url.host().isEmpty()) {
        return {};
    }
    return url;
}

bool TMap::getRoomNamesPresent()
{
    return mUserData.contains(ROOM_UI_SHOWNAME);
}

bool TMap::getRoomNamesShown()
{
    return getUserDataBool(mUserData, ROOM_UI_SHOWNAME, false);
}

void TMap::setRoomNamesShown(bool shown)
{
    setUserDataBool(mUserData, ROOM_UI_SHOWNAME, shown);
}

// The style strategy carries the rendering flags applied when the map was
// loaded, along with the NoFontMerging bit that mIsOnlyMapSymbolFontToBeUsed
// owns. A font picked from a font combo-box or named from Lua has neither, so
// carry the existing strategy (and size) over instead of taking the incoming
// font wholesale.
// Neither offers a weight either, so the one handed over was never chosen: it
// can be the Black (900) that earlier Qt 6 builds wrongly saved into maps.
bool TMap::setSymbolFont(const QFont& font)
{
    QFont wantedFont = font;
    wantedFont.setPointSize(mMapSymbolFont.pointSize());
    wantedFont.setStyleStrategy(mMapSymbolFont.styleStrategy());
    wantedFont.setWeight(QFont::Normal);
    if (mMapSymbolFont == wantedFont) {
        return false;
    }

    mMapSymbolFont = wantedFont;
    setUnsaved(__func__);
    flushSymbolCaches();
    emit signal_mapSymbolFontChanged();
    return true;
}

bool TMap::setOnlySymbolFontUsed(const bool onlyUseSelectedFont)
{
    if (mIsOnlyMapSymbolFontToBeUsed == onlyUseSelectedFont) {
        return false;
    }

    mIsOnlyMapSymbolFontToBeUsed = onlyUseSelectedFont;
    if (onlyUseSelectedFont) {
        mMapSymbolFont.setStyleStrategy(static_cast<QFont::StyleStrategy>(mMapSymbolFont.styleStrategy() | QFont::NoFontMerging));
    } else {
        mMapSymbolFont.setStyleStrategy(static_cast<QFont::StyleStrategy>(mMapSymbolFont.styleStrategy() & ~(QFont::NoFontMerging)));
    }
    setUnsaved(__func__);
    flushSymbolCaches();
    emit signal_mapSymbolFontChanged();
    return true;
}

// The bounds belong here rather than at each caller: a factor of zero or less
// blanks every room symbol, so nothing may store one whatever route it came in
// by. NaN needs saying separately because it compares false against both
// bounds, so a plain range test would pass it through.
bool TMap::setSymbolFontFudgeFactor(const qreal fudgeFactor)
{
    if (!qIsFinite(fudgeFactor) || fudgeFactor < scmMinimumSymbolFontFudgeFactor || fudgeFactor > scmMaximumSymbolFontFudgeFactor) {
        return false;
    }
    if (qFuzzyCompare(mMapSymbolFontFudgeFactor, fudgeFactor)) {
        return false;
    }

    mMapSymbolFontFudgeFactor = fudgeFactor;
    setUnsaved(__func__);
    flushSymbolCaches();
    emit signal_mapSymbolFontChanged();
    return true;
}

// The same check T2DMap::addSymbolToPixmapCache() makes before it gives up and
// draws the replacement character instead, asked of the whole map at once. The
// font is taken as it would be used, so whether font merging is on decides
// whether the fallbacks count.
QStringList TMap::symbolsNotInFont(const QFont& font)
{
    const QFontMetrics metrics(font);
    QStringList missingSymbols;
    const QHash<QString, QSet<int>> symbolsInUse = roomSymbolsHash();
    for (auto it = symbolsInUse.cbegin(), end = symbolsInUse.cend(); it != end; ++it) {
        for (const quint32 codePoint : it.key().toUcs4()) {
            if (RoomAppearance::symbolCodePointNeedsGlyph(codePoint) && !metrics.inFontUcs4(codePoint)) {
                missingSymbols << it.key();
                break;
            }
        }
    }

    // roomSymbolsHash() is a QHash, so without this the same map gives a
    // different order from one call to the next:
    missingSymbols.sort();
    return missingSymbols;
}

// Every 2D map keeps its own cache of rendered symbol pixmaps, so all of them
// have to be dropped - the main mapper and any secondary map views.
void TMap::flushSymbolCaches()
{
    emit signal_symbolCachesStale();
}

/*
 * Notes on the format version numbers in JSON files - we use this to track any
 * changes in a major.minor number format, the minor number is to be three
 * digits long.
 *
 * 0.002 was the first published draft
 * 0.003 changed the format to encapsulate the room symbol as an object
 * which contains text and a color which was added separately during the
 * development of the JSON handling code. Also refactored the storage of
 * colors to identify whether there is an alpha component or not in the
 * array of values.
 * 1.000 is identical to 0.003 - but changed to make sense from a release point
 * of view.
 *
 * Currently only version 1.000 is expected or handled
 */
std::pair<bool, QString> TMap::writeJsonMapFile(const QString& dest)
{
    const MapOperationScope operationScope(this);
    if (mpHost) {
        mpHost->waitForMapAutosave();
    }
    QString destination{dest};

    if (destination.isEmpty()) {
        const QString destFolder = MudletApp::getMudletPath(enums::profileMapsPath, mProfileName);
        const QDir destDir(destFolder);
        if (!destDir.exists()) {
            destDir.mkdir(destFolder);
        }
        destination = MudletApp::getMudletPath(enums::profileDateTimeStampedJsonMapPathFileName, mProfileName, QDateTime::currentDateTime().toString(qsl("yyyy-MM-dd#HH-mm-ss")));
    }

    if (!destination.endsWith(QLatin1String(".json"), Qt::CaseInsensitive)) {
        destination.append(QLatin1String(".json"));
    }

    if (mMapProgressStandalone) {
        return {false, qsl("import or export already in progress")};
    }

    mJsonExportInProgress = true;
    mJsonExportLostAnArea = false;
    const auto exportEnded = qScopeGuard([this]() {
        mJsonExportInProgress = false;
    });

    mProgressDialogRoomsTotal = mpRoomDB->getRoomMap().count();
    mProgressDialogAreasTotal = mpRoomDB->getAreaMap().count();
    mProgressDialogLabelsTotal = 0;
    for (const auto area : mpRoomDB->getAreaMap()) {
        if (area) {
            mProgressDialogLabelsTotal += area->getPermanentLabelIds().count();
        }
    }

    mMapProgressStandalone = true;
    mMapProgressIsTransfer = false;
    mMapProgressCancelRequested = false;
    mMapProgressStandaloneMaximum = static_cast<int>(mProgressDialogRoomsTotal);
    warnIfMapProgressUnwired(__func__, false);
    //: This is a title of a progress window.
    emit signal_mapJsonProgressStart(tr("Map JSON export"),
                                     tr("Exporting JSON map data from %1\n"
                                        "Areas: %2 of: %3   Rooms: %4 of: %5   Labels: %6 of: %7...")
                                             .arg(mProfileName,
                                                  QLatin1String("0"),
                                                  QString::number(mProgressDialogAreasTotal),
                                                  QLatin1String("0"),
                                                  QString::number(mProgressDialogRoomsTotal),
                                                  QLatin1String("0"),
                                                  QString::number(mProgressDialogLabelsTotal)),
                                     tr("Abort"),
                                     static_cast<int>(mProgressDialogRoomsTotal));
    emit signal_mapProgressSetValue(0);
    emit signal_mapProgressRepaintWanted();
    QSaveFile file(destination);
    if (!file.open(QFile::OpenMode(QFile::Text | QFile::WriteOnly))) {
        qWarning().noquote().nospace() << "TMap::writeJsonMapFile(...) WARNING - Could not open save file \"" << destination << "\".";
        emit signal_mapProgressClose();
        mMapProgressStandalone = false;
        return {false, qsl("could not open save file \"%1\", reason: %2").arg(destination, file.errorString())};
    }

    QJsonObject mapObj;
    mapObj.insert(QLatin1String("formatVersion"), static_cast<double>(1.000));

    writeJsonUserData(mapObj);

    QList<int> areaRawIdsList{mpRoomDB->getAreaMap().keys()};
    QList<int> areaNameRawIdsList{mpRoomDB->getAreaNamesMap().keys()};

    QSet<int> areaIdsSet{areaRawIdsList.begin(), areaRawIdsList.end()};
    areaIdsSet.unite(QSet<int>{areaNameRawIdsList.begin(), areaNameRawIdsList.end()});
    QList<int> areaIdsList{areaIdsSet.begin(), areaIdsSet.end()};
    if (areaIdsList.count() > 1) {
        std::sort(areaIdsList.begin(), areaIdsList.end());
    }

    mProgressDialogAreasCount = 0;
    mProgressDialogRoomsCount = 0;
    mProgressDialogLabelsCount = 0;
    mJsonProgressShown.invalidate();
    bool abort = false;
    QJsonArray areasArray;
    for (const auto area : mpRoomDB->getAreaMap()) {
        if (area) {
            area->writeJsonArea(areasArray);
        }
        ++mProgressDialogAreasCount;
        if (incrementJsonProgressDialog(true, true, 0)) {
            abort = true;
            break;
        }
    }
    if (abort) {
        file.cancelWriting();
        emit signal_mapProgressClose();
        mMapProgressStandalone = false;
        if (mJsonExportLostAnArea) {
            return {false, qsl("an area was deleted while the map was being exported")};
        }
        return {false, qsl("aborted by user")};
    }

    const QJsonValue areasValue{areasArray};
    mapObj.insert(QLatin1String("areas"), areasValue);

    // Should Qt change things so that the order in the file is not
    // alphabetically sorted but instead dependent on actually insertion order
    // then these must be precalculated and put first - as they are needed to
    // drive the progress dialogue:
    mapObj.insert(QLatin1String("areaCount"), static_cast<double>(areaIdsList.count()));
    mapObj.insert(QLatin1String("roomCount"), static_cast<double>(mProgressDialogRoomsCount));
    mapObj.insert(QLatin1String("labelCount"), static_cast<double>(mProgressDialogLabelsTotal));

    const QJsonValue defaultAreaNameValue{mDefaultAreaName};
    mapObj.insert(QLatin1String("defaultAreaName"), defaultAreaNameValue);

    const QJsonValue anonymousAreaNameValue{mUnnamedAreaName};
    mapObj.insert(QLatin1String("anonymousAreaName"), anonymousAreaNameValue);

    if (!mEnvColors.isEmpty()) {
        QJsonObject envColorObj;
        QMapIterator<int, int> itEnvColor(mEnvColors);
        while (itEnvColor.hasNext()) {
            itEnvColor.next();
            envColorObj.insert(QString::number(itEnvColor.key()), static_cast<double>(itEnvColor.value()));
        }
        const QJsonValue mEnvColorsValue{envColorObj};
        mapObj.insert(QLatin1String("envToColorMapping"), mEnvColorsValue);
    }

    QJsonObject playerRoomIdHashObj;
    QHashIterator<QString, int> itplayerRoomIdHash(mRoomIdHash);
    while (itplayerRoomIdHash.hasNext()) {
        itplayerRoomIdHash.next();
        playerRoomIdHashObj.insert(itplayerRoomIdHash.key(), static_cast<double>(itplayerRoomIdHash.value()));
    }
    const QJsonValue playerRoomIdHashsValue{playerRoomIdHashObj};
    mapObj.insert(QLatin1String("playersRoomId"), playerRoomIdHashsValue);

    QJsonArray customEnvColorArray;
    QMapIterator<int, QColor> itCustomEnvColor(mCustomEnvColors);
    while (itCustomEnvColor.hasNext()) {
        itCustomEnvColor.next();
        QJsonObject customEnvColorObj{};
        // Should insert an array value into the customEnvColorObj with the key
        // "colorRGBA"
        writeJsonColor(customEnvColorObj, itCustomEnvColor.value());
        customEnvColorObj.insert(QLatin1String("id"), QJsonValue{itCustomEnvColor.key()});
        // Convert the customEnvColorObj into a QJsonValue:
        const QJsonValue customEnvColorValue{customEnvColorObj};
        // Now append this object onto the array:
        customEnvColorArray.append(customEnvColorValue);
    }
    // Convert the array of all the mCustomEnvColors into a QJsonValue so we
    // can add it to the map object:
    const QJsonValue mCustomEnvColorsValue{customEnvColorArray};
    mapObj.insert(QLatin1String("customEnvColors"), mCustomEnvColorsValue);

    mapObj.insert(QLatin1String("mapSymbolFontDetails"), mMapSymbolFont.toString());
    mapObj.insert(QLatin1String("mapSymbolFontFudgeFactor"), static_cast<double>(mMapSymbolFontFudgeFactor));
    mapObj.insert(QLatin1String("onlyMapSymbolFontToBeUsed"), mIsOnlyMapSymbolFontToBeUsed);

    QJsonArray playerRoomColorsArray;
    QJsonObject playerRoomOuterColorObj;
    QJsonObject playerRoomInnerColorObj;
    writeJsonColor(playerRoomOuterColorObj, mPlayerRoomOuterColor);
    writeJsonColor(playerRoomInnerColorObj, mPlayerRoomInnerColor);
    const QJsonValue playerRoomOuterColorValue{playerRoomOuterColorObj};
    const QJsonValue playerRoomInnerColorValue{playerRoomInnerColorObj};
    playerRoomColorsArray.append(playerRoomOuterColorValue);
    playerRoomColorsArray.append(playerRoomInnerColorValue);
    const QJsonValue playerRoomColorsValue{playerRoomColorsArray};
    mapObj.insert(QLatin1String("playerRoomColors"), playerRoomColorsValue);
    mapObj.insert(QLatin1String("playerRoomStyle"), static_cast<double>(mPlayerRoomStyle));
    mapObj.insert(QLatin1String("playerRoomOuterDiameterPercentage"), static_cast<double>(mPlayerRoomOuterDiameterPercentage));
    mapObj.insert(QLatin1String("playerRoomInnerDiameterPercentage"), static_cast<double>(mPlayerRoomInnerDiameterPercentage));

    emit signal_mapProgressSetLabel(tr("Exporting JSON map file from %1 - writing data to file:\n"
                                       "%2 ...")
                                            .arg(mProfileName, destination));
    emit signal_mapProgressSetValue(0);
    // Hide the cancel button as we can't stop now:
    emit signal_mapProgressDisableCancel();
    const QByteArray json = QJsonDocument(mapObj).toJson(QJsonDocument::Indented);
    QString failure;
    // A full disk can cut the write short with no error on the file, and commit() would put the part that landed in place
    if (const qint64 written = file.write(json); written != json.size()) {
        failure = (written < 0 || file.error() != QFileDevice::NoError) ? file.errorString() : qsl("only %1 of %2 bytes could be written, is the disk full?").arg(written).arg(json.size());
        file.cancelWriting();
    } else if (!file.commit()) {
        failure = file.errorString();
    }

    emit signal_mapProgressClose();
    mMapProgressStandalone = false;

    if (!failure.isEmpty()) {
        qDebug().noquote() << "TMap::writeJsonMapFile: error saving JSON map to" << destination << ":" << failure;
        return {false, qsl("could not export file, reason: %1").arg(failure)};
    }
    return {true, QString()};
}

// readJsonMapFile() is also how restore() loads a JSON file, whose caller does
// the rest; an import on its own has to audit and show the map and file a report
std::pair<bool, QString> TMap::importJsonMapFile(const QString& source)
{
    //: Title of a report in the map error log file, holding anything left over from before a JSON map import.
    pushErrorMessagesToFile(tr("Pre-Map JSON importing report"), true);
    const QDateTime now(QDateTime::currentDateTime());
    auto result = readJsonMapFile(source);
    if (result.first) {
        audit();
    }
    //: Title of a report in the map error log file. %1 is the JSON map file, %2 the date and time the import started.
    pushErrorMessagesToFile(tr(R"(Importing JSON map "%1" at %2 report)").arg(source, now.toString(Qt::ISODate)), true);
    if (result.first) {
        announceMapLoaded(true);
        requestMapperShown();
        raiseMapLoaded();
    }
    return result;
}

// The translatable messages are used within this file and do not need to
// mention the file concerned whereas the untranslated messages are used by the
// Lua sub-system and do need to report the file:
std::pair<bool, QString> TMap::readJsonMapFile(const QString& source, const bool translatableTexts)
{
    const MapOperationScope operationScope(this);
    const QString oldDefaultAreaName{mDefaultAreaName};
    const QString oldUnnamedName{mUnnamedAreaName};

    if (mMapProgressStandalone) {
        return {false, (translatableTexts ? tr("import or export already in progress") : qsl("import or export already in progress"))};
    }

    QFile file(source);
    if (!file.open(QFile::ReadOnly)) {
        qWarning().noquote().nospace() << "TMap::readJsonMapFile(...) WARNING - Could not open JSON file \"" << source << "\".";
        return {false, (translatableTexts ? tr("could not open file") : qsl("could not open file \"%1\"").arg(source))};
    }

    const QByteArray mapData = file.readAll();
    file.close();
    QJsonParseError jsonErr;
    const QJsonDocument doc(QJsonDocument::fromJson(mapData, &jsonErr));
    if (jsonErr.error != QJsonParseError::NoError) {
        return {false,
                (translatableTexts ? tr("could not parse file, reason: \"%1\" at offset %2").arg(jsonErr.errorString(), QString::number(jsonErr.offset))
                                   : qsl("could not parse file \"%1\", reason: \"%2\" at offset %3").arg(source, jsonErr.errorString(), QString::number(jsonErr.offset)))};
    }

    if (doc.isEmpty()) {
        qDebug().nospace().noquote() << "TMap::readJsonMapFile(\"" << source << "\") INFO - no Json file data detected, this is not a Mudlet JSON map file.";
        return {false, (translatableTexts ? tr("empty Json file, no map data detected") : qsl("empty Json file, no map data detected"))};
    }

    // Read all the base level stuff:
    QJsonObject mapObj{doc.object()};
    double formatVersion = 0.0f;
    if (mapObj.contains(QLatin1String("formatVersion")) && mapObj[QLatin1String("formatVersion")].isDouble()) {
        formatVersion = mapObj[QLatin1String("formatVersion")].toDouble();
        if (qFuzzyCompare(1.0, formatVersion + 1.0) || formatVersion < 1.0000 || formatVersion > 1.0000) {
            // We only handle 1.000f right now (0.001f was borked, 0.002f
            // didn't include room symbol color, 0.003 is the same as 1.000
            // but the numbered was changed for release into the wild):
            qDebug().nospace().noquote() << "TMap::readJsonMapFile(\"" << source << "\") INFO - Version information \"" << formatVersion << "\" was found, and it is not okay.";
            return {false,
                    (translatableTexts ? tr("invalid format version \"%1\" detected").arg(formatVersion, 0, 'f', 3, QLatin1Char('0'))
                                       : qsl("invalid format version \"%1\" detected").arg(formatVersion, 0, 'f', 3, QLatin1Char('0')))};
        }
    } else {
        qDebug().nospace().noquote() << "TMap::readJsonMapFile(\"" << source << "\") INFO - Version information was not found. This is not likely to be a Mudlet JSON map file.";
        return {false, (translatableTexts ? tr("no format version detected") : qsl("no format version detected"))};
    }

    if (!mapObj.contains(QLatin1String("areas")) || !mapObj.value(QLatin1String("areas")).isArray()) {
        return {false, (translatableTexts ? tr("no areas detected") : qsl("no areas detected"))};
    }

    mProgressDialogAreasTotal = jsonInt(mapObj[QLatin1String("areaCount")]);
    mProgressDialogAreasCount = 0;
    mProgressDialogRoomsTotal = jsonInt(mapObj[QLatin1String("roomCount")]);
    mProgressDialogRoomsCount = 0;
    mProgressDialogLabelsTotal = jsonInt(mapObj[QLatin1String("labelCount")]);
    mProgressDialogLabelsCount = 0;
    mJsonProgressShown.invalidate();
    mMapProgressStandalone = true;
    mMapProgressIsTransfer = false;
    mMapProgressCancelRequested = false;
    mMapProgressStandaloneMaximum = static_cast<int>(mProgressDialogRoomsTotal);
    warnIfMapProgressUnwired(__func__, false);
    //: This is a title of a progress window.
    emit signal_mapJsonProgressStart(tr("Map JSON import"),
                                     tr("Importing JSON map data to %1\n"
                                        "Areas: %2 of: %3   Rooms: %4 of: %5   Labels: %6 of: %7...")
                                             .arg(mProfileName,
                                                  QLatin1String("0"),
                                                  QString::number(mProgressDialogAreasTotal),
                                                  QLatin1String("0"),
                                                  QString::number(mProgressDialogRoomsTotal),
                                                  QLatin1String("0"),
                                                  QString::number(mProgressDialogLabelsTotal)),
                                     tr("Abort"),
                                     static_cast<int>(mProgressDialogRoomsTotal));
    emit signal_mapProgressSetValue(0);
    emit signal_mapProgressRepaintWanted();

    // A file not written by Mudlet may not give these, and an empty one cannot name an area
    mDefaultAreaName = mapObj[QLatin1String("defaultAreaName")].toString();
    if (mDefaultAreaName.isEmpty()) {
        //: Name of the map's default area, the one with id -1, used when a JSON map file does not give one
        mDefaultAreaName = tr("Default Area");
    }
    mUnnamedAreaName = mapObj[QLatin1String("anonymousAreaName")].toString();
    if (mUnnamedAreaName.isEmpty()) {
        //: Name given to an area that has none, used when a JSON map file does not give one; further such areas get "_001", "_002" and so on appended to it
        mUnnamedAreaName = tr("Unnamed Area");
    }
    QMap<QString, QString> userData;
    if (mapObj.contains(QLatin1String("userData"))) {
        userData = readJsonUserData(mapObj[QLatin1String("userData")].toObject());
    }
    const QString mapSymbolFontText = mapObj[QLatin1String("mapSymbolFontDetails")].toString();
    // Not qRound(), whose int overflows on a huge factor; the 1000 keeps the
    // value to the three decimals the preferences offer
    const qreal mapSymbolFontFudgeFactor = usableSymbolFontFudgeFactor(std::round(mapObj[QLatin1String("mapSymbolFontFudgeFactor")].toDouble() * 1000.0) / 1000.0);
    const bool isOnlyMapSymbolFontToBeUsed = mapObj[QLatin1String("onlyMapSymbolFontToBeUsed")].toBool();
    const int playerRoomStyle = jsonInt(mapObj[QLatin1String("playerRoomStyle")]);
    quint8 const playerRoomOuterDiameterPercentage = jsonInt(mapObj[QLatin1String("playerRoomOuterDiameterPercentage")]);
    quint8 const playerRoomInnerDiameterPercentage = jsonInt(mapObj[QLatin1String("playerRoomInnerDiameterPercentage")]);
    QColor playerRoomOuterColor;
    QColor playerRoomInnerColor;

    if (mapObj.contains(QLatin1String("playerRoomColors")) && mapObj.value(QLatin1String("playerRoomColors")).isArray()) {
        const QJsonArray playerRoomColorArray = mapObj.value(QLatin1String("playerRoomColors")).toArray();
        if (playerRoomColorArray.size() == 2 && playerRoomColorArray.at(0).isObject() && playerRoomColorArray.at(1).isObject()) {
            playerRoomOuterColor = readJsonColor(playerRoomColorArray.at(0).toObject());
            playerRoomInnerColor = readJsonColor(playerRoomColorArray.at(1).toObject());
        }
    }

    QMap<int, int> envColors;
    if (mapObj.contains(QLatin1String("envToColorMapping")) && mapObj.value(QLatin1String("envToColorMapping")).isObject()) {
        const QJsonObject envColorObj{mapObj.value(QLatin1String("envToColorMapping")).toObject()};
        if (!envColorObj.isEmpty()) {
            for (auto& key : envColorObj.keys()) {
                bool isOk = false;
                const int index = key.toInt(&isOk);
                if (isOk && envColorObj.value(key).isDouble()) {
                    const int value = envColorObj.value(key).toInt();
                    envColors.insert(index, value);
                }
            }
        }
    }

    QMap<int, QColor> customEnvColors;
    if (mapObj.contains(QLatin1String("customEnvColors")) && mapObj.value(QLatin1String("customEnvColors")).isArray()) {
        const QJsonArray customEnvColorArray = mapObj.value(QLatin1String("customEnvColors")).toArray();
        if (!customEnvColorArray.isEmpty()) {
            for (const auto& customEnvColorValue : std::as_const(customEnvColorArray)) {
                const QJsonObject customEnvColorObj{customEnvColorValue.toObject()};
                if (customEnvColorObj.contains(QLatin1String("id"))
                    && ((customEnvColorObj.contains(QLatin1String("color32RGBA")) && customEnvColorObj.value(QLatin1String("color32RGBA")).isArray())
                        || (customEnvColorObj.contains(QLatin1String("color24RGB")) && customEnvColorObj.value(QLatin1String("color24RGB")).isArray()))
                    && customEnvColorObj.value(QLatin1String("id")).isDouble()) {
                    const int id{customEnvColorObj.value(QLatin1String("id")).toInt()};
                    const QColor color{readJsonColor(customEnvColorObj)};
                    customEnvColors.insert(id, color);
                }
            }
        }
    }

    QHash<QString, int> playersRoomId;
    if (mapObj.contains(QLatin1String("playersRoomId")) && mapObj.value(QLatin1String("playersRoomId")).isObject()) {
        const QJsonObject playersRoomIdObj{mapObj.value(QLatin1String("playersRoomId")).toObject()};
        if (!playersRoomIdObj.isEmpty()) {
            for (auto& profileName : playersRoomIdObj.keys()) {
                if (playersRoomIdObj.value(profileName).isDouble()) {
                    playersRoomId.insert(profileName, playersRoomIdObj.value(profileName).toInt());
                }
            }
        }
    }

    auto pNewRoomDB = std::make_unique<TRoomDB>(this);
    bool abort = false;
    // Named once every other area is in, so that the name given cannot be one a later area has
    std::vector<std::pair<int, std::unique_ptr<TArea>>> unnamedAreas;
    QSet<int> namedAreaIds;
    bool fileHasDefaultArea = false;
    // Held back until the new map replaces the old one, as an aborted import drops nothing:
    QStringList droppedRoomWarnings;
    for (int i = 0, total = mapObj.value(QLatin1String("areas")).toArray().count(); i < total; ++i) {
        std::unique_ptr<TArea> pArea = std::make_unique<TArea>(this, pNewRoomDB.get());
        auto [id, name] = pArea->readJsonArea(mapObj.value(QLatin1String("areas")).toArray(), i, droppedRoomWarnings);
        fileHasDefaultArea = fileHasDefaultArea || id == -1;
        ++mProgressDialogAreasCount;
        if (incrementJsonProgressDialog(false, true, 0)) {
            abort = true;
            break;
        }
        if (name.isEmpty()) {
            unnamedAreas.emplace_back(id, std::move(pArea));
            continue;
        }
        // This will populate the TRoomDB::areas and TRoomDB::areaNameMap:
        if (pNewRoomDB->addArea(pArea.get(), id, name)) {
            pArea.release();
            namedAreaIds.insert(id);
        }
    }
    if (abort) {
        for (auto& unnamedArea : unnamedAreas) {
            // Never added to pNewRoomDB, so ~TArea() must not try to remove it from there
            unnamedArea.second->mpRoomDB = nullptr;
        }
        emit signal_mapProgressClose();
        mMapProgressStandalone = false;
        mDefaultAreaName = oldDefaultAreaName;
        mUnnamedAreaName = oldUnnamedName;
        return {false, (translatableTexts ? tr("aborted by user") : qsl("aborted by user"))};
    }
    for (auto& [id, pArea] : unnamedAreas) {
        if (namedAreaIds.contains(id)) {
            // Added after every named area, it would otherwise displace the named one wherever the file lists it
            pArea->mpRoomDB = nullptr;
            //: Shown when a JSON map file has two areas with the same id, one of them with an empty name. %1 is the area's id.
            const QString dropMsg = tr("[ WARN ]  - The map file has an area with id %1 and no name as well as a named one with that id, only the named one has been kept.").arg(id);
            appendErrorMsgWithNoLf(dropMsg, false);
            postMessage(dropMsg);
            continue;
        }
        // TRoomDB::addArea() refuses a blank name, which would lose the area's user data and labels
        bool defaultAreaNameFree = false;
        if (id == -1) {
            // The new TRoomDB's own placeholder -1 already holds the default name, so only another id taking it counts
            QList<int> idsWithDefaultAreaName = pNewRoomDB->getAreaNamesMap().keys(mDefaultAreaName);
            idsWithDefaultAreaName.removeAll(-1);
            defaultAreaNameFree = idsWithDefaultAreaName.isEmpty();
        }
        const QString name = defaultAreaNameFree ? mDefaultAreaName : pNewRoomDB->unusedUnnamedAreaName();
        //: Shown when an area in a JSON map file has an empty name. %1 is the area's id, %2 the name it is given instead.
        const QString warnMsg = tr(R"([ WARN ]  - The area with id %1 has no name in the map file, so it has been called "%2".)").arg(QString::number(id), name);
        appendErrorMsgWithNoLf(warnMsg, false);
        postMessage(warnMsg);
        if (pNewRoomDB->addArea(pArea.get(), id, name)) {
            pArea.release();
        }
    }
    QMap<int, QString> fileAreaNames = pNewRoomDB->getAreaNamesMap();
    if (!fileHasDefaultArea) {
        // The new TRoomDB's placeholder, which restoreAreaNames() only puts back afterwards, so no area of the file is renamed for it
        fileAreaNames.remove(-1);
    }
    // Renames all but the lowest id of areas sharing a name, as a binary map load does
    pNewRoomDB->restoreAreaNames(fileAreaNames);

    // Not before the abort check above, so a cancelled import leaves the live map alone:
    mCustomEnvColors.swap(customEnvColors);
    // 257 to 272 belong to the profile, whatever the file says, as the binary loader also treats them
    restore16ColorSet();
    mEnvColors.swap(envColors);
    mUserData.swap(userData);
    mIsOnlyMapSymbolFontToBeUsed = isOnlyMapSymbolFontToBeUsed;
    QFont mapSymbolFont;
    mapSymbolFont.fromString(mapSymbolFontText);
    mapSymbolFont.setStyleStrategy(symbolFontStyleStrategy(isOnlyMapSymbolFontToBeUsed));

    mMapSymbolFont.swap(mapSymbolFont);
    mMapSymbolFontFudgeFactor = mapSymbolFontFudgeFactor;
    mPlayerRoomInnerColor = playerRoomInnerColor;
    mPlayerRoomInnerDiameterPercentage = playerRoomInnerDiameterPercentage;
    mPlayerRoomOuterColor = playerRoomOuterColor;
    mPlayerRoomOuterDiameterPercentage = playerRoomOuterDiameterPercentage;
    mPlayerRoomStyle = playerRoomStyle;
    mRoomIdHash = playersRoomId;
    qDebug().nospace().noquote() << "TMap::readJsonMapFile(...) INFO - parsed a file (version: " << formatVersion << ") containing " << mProgressDialogRoomsCount << " rooms.";

    // This is it - the point at which the new map gets activated:
    pNewRoomDB->repairAreaParents();
    pNewRoomDB->updateAllIsZone();
    std::unique_ptr<TRoomDB> previousRoomDB = std::exchange(mpRoomDB, std::move(pNewRoomDB));
    mpRoomDB->continueGenerationOf(*previousRoomDB);
    previousRoomDB.reset();
    ++mMapRevision;
    ++mRevision;
    for (const auto& warning : std::as_const(droppedRoomWarnings)) {
        appendErrorMsgWithNoLf(warning, true);
        if (smShowMapAuditErrors) {
            postMessage(warning);
        }
    }
    // The route and the routing graph hold ids and pointers into the rooms just
    // destroyed, and the bulk deletion skipped the per-room cleanup that flags them
    clearRoutes();
    // A JSON file has no binary format version, and audit() converts maps older than 16
    mVersion = mDefaultVersion;
    emit signal_mapCleared();
    // Need to update the master copy of these details in the Host class:
    mpHost->setPlayerRoomStyleDetails(mPlayerRoomStyle, mPlayerRoomOuterDiameterPercentage, mPlayerRoomInnerDiameterPercentage, mPlayerRoomOuterColor, mPlayerRoomInnerColor);
    // And redraw the indicator if a 2D map is being shown:
    emit signal_playerRoomStyleChanged();
    // As in restore(): the symbol settings above went straight into the members
    // so that loading does not mark the map unsaved, which leaves the rendered
    // symbol caches and any open preferences dialog to be told separately:
    flushSymbolCaches();
    emit signal_mapSymbolFontChanged();
    emit signal_mapProgressClose();
    mMapProgressStandalone = false;
    return {true, QString()};
}

void TMap::writeJsonUserData(QJsonObject& obj) const
{
    QJsonObject userDataObj;
    if (mUserData.isEmpty()) {
        // Skip creating a user data array if it will be empty:
        return;
    }
    QMapIterator<QString, QString> itDataItem(mUserData);
    while (itDataItem.hasNext()) {
        itDataItem.next();
        const QJsonValue jsonValue{itDataItem.value()};
        userDataObj.insert(itDataItem.key(), jsonValue);
    }
    const QJsonValue jsonValue{userDataObj};
    obj.insert(QLatin1String("userData"), jsonValue);
}

QMap<QString, QString> TMap::readJsonUserData(const QJsonObject& obj)
{
    QMap<QString, QString> userData;
    for (auto& key : obj.keys()) {
        if (obj.value(key).isString()) {
            userData.insert(key, obj.value(key).toString());
        }
    }
    return userData;
}

// Inserts a color as an array of 3 or 4 ints (cast to doubles) into the
// supplied object.
void TMap::writeJsonColor(QJsonObject& obj, const QColor& color)
{
    QJsonArray colorRGBAArray;
    colorRGBAArray.append(static_cast<double>(color.red()));
    colorRGBAArray.append(static_cast<double>(color.green()));
    colorRGBAArray.append(static_cast<double>(color.blue()));
    if (color.alpha() < 255) {
        colorRGBAArray.append(static_cast<double>(color.alpha()));
        const QJsonValue colorRGBAValue{colorRGBAArray};
        obj.insert(QLatin1String("color32RGBA"), colorRGBAValue);
    } else {
        const QJsonValue colorRGBAValue{colorRGBAArray};
        obj.insert(QLatin1String("color24RGB"), colorRGBAValue);
    }
}

QColor TMap::readJsonColor(const QJsonObject& obj)
{
    if (!((obj.contains(QLatin1String("color32RGBA")) && obj.value(QLatin1String("color32RGBA")).isArray())
          || (obj.contains(QLatin1String("color24RGB")) && obj.value(QLatin1String("color24RGB")).isArray()))) {
        // Return a null color if one was not found
        return QColor();
    }

    QJsonArray colorRGBAArray;
    bool hasAlpha = false;
    int red = 0;
    int green = 0;
    int blue = 0;
    int alpha = 255;
    if (obj.contains(QLatin1String("color32RGBA"))) {
        colorRGBAArray = obj.value(QLatin1String("color32RGBA")).toArray();
        hasAlpha = true;
    } else {
        colorRGBAArray = obj.value(QLatin1String("color24RGB")).toArray();
    }
    // Checked before rounding, as rounding a double beyond the range of int is undefined
    const auto component = [&colorRGBAArray](const int index) {
        const double value = colorRGBAArray.at(index).toDouble();
        return (value > -0.5 && value < 255.5) ? qRound(value) : -1;
    };
    const int size = colorRGBAArray.size();
    if ((size == 3 || size == 4) && colorRGBAArray.at(0).isDouble() && colorRGBAArray.at(1).isDouble() && colorRGBAArray.at(2).isDouble()) {
        red = component(0);
        green = component(1);
        blue = component(2);
        if (red < 0 || green < 0 || blue < 0) {
            return QColor();
        }
        if (hasAlpha && size == 4 && colorRGBAArray.at(3).isDouble()) {
            // QColor refuses the whole colour for an alpha out of range
            if (const int value = component(3); value >= 0) {
                alpha = value;
            }
        }
        return QColor(red, green, blue, alpha);
    }

    return QColor();
}


bool TMap::incrementJsonProgressDialog(const bool isExportNotImport, const bool isRoomNotLabel, const int increment)
{
    if (isRoomNotLabel) {
        mProgressDialogRoomsCount += increment;
    } else {
        mProgressDialogLabelsCount += increment;
    }

    // This is called for every ten rooms, and showing the counts - formatting the
    // label, repainting the dialog and running the event loop so it can be seen
    // and cancelled - cost several times what reading or writing them did:
    if (mJsonProgressShown.isValid() && !mJsonProgressShown.hasExpired(50)) {
        return mMapProgressCancelRequested;
    }
    mJsonProgressShown.start();

    emit signal_mapProgressSetValue(static_cast<int>(mProgressDialogRoomsCount));
    if (isExportNotImport) {
        emit signal_mapProgressSetLabel(tr("Exporting JSON map data from %1\n"
                                           "Areas: %2 of: %3   Rooms: %4 of: %5   Labels: %6 of: %7...")
                                                .arg(mProfileName,
                                                     QString::number(mProgressDialogAreasCount),
                                                     QString::number(mProgressDialogAreasTotal),
                                                     QString::number(mProgressDialogRoomsCount),
                                                     QString::number(mProgressDialogRoomsTotal),
                                                     QString::number(mProgressDialogLabelsCount),
                                                     QString::number(mProgressDialogLabelsTotal)));
    } else {
        emit signal_mapProgressSetLabel(tr("Importing JSON map data to %1\n"
                                           "Areas: %2 of: %3   Rooms: %4 of: %5   Labels: %6 of: %7...")
                                                .arg(mProfileName,
                                                     QString::number(mProgressDialogAreasCount),
                                                     QString::number(mProgressDialogAreasTotal),
                                                     QString::number(mProgressDialogRoomsCount),
                                                     QString::number(mProgressDialogRoomsTotal),
                                                     QString::number(mProgressDialogLabelsCount),
                                                     QString::number(mProgressDialogLabelsTotal)));
    }
    // Where the progress dialog's Abort reaches the operation, in the GUI
    emit signal_mapProgressRepaintWanted();
    return mMapProgressCancelRequested;
}

void TMap::areasAboutToBeDeleted()
{
    // The export walks the live areas and, in the GUI, pumps the event loop as it
    // goes, so a script can delete the one it is writing; it stops at its next progress step
    if (mJsonExportInProgress) {
        mJsonExportLostAnArea = true;
        mMapProgressCancelRequested = true;
    }
}

void TMap::announceMapLoaded(const bool showPlayerArea)
{
    ++mRevision;
    emit signal_mapLoaded(showPlayerArea);
}

void TMap::raiseMapLoaded()
{
    Host* pHost = mpHost;
    if (!pHost) {
        return;
    }
    TEvent event{};
    event.mArgumentList.append(qsl("sysMapLoaded"));
    event.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
    pHost->raiseEvent(event);
}

void TMap::requestMapperShown()
{
    emit signal_mapperShowRequested();
}

void TMap::announceAreaListChanged()
{
    if (std::exchange(mAreaListChangePending, true)) {
        return;
    }
    QTimer::singleShot(0, this, &TMap::deliverAreaListChange);
}

void TMap::deliverAreaListChange()
{
    if (std::exchange(mAreaListChangePending, false)) {
        emit signal_areaListChanged();
    }
}

void TMap::announceAreaRenamed(const QString& oldName, const QString& newName)
{
    emit signal_areaRenamed(oldName, newName);
}

void TMap::requestPlayerAreaShown()
{
    emit signal_playerAreaShowRequested();
}

std::optional<int> TMap::playerAreaId() const
{
    if (const TRoom* pPlayerRoom = mpRoomDB->getRoom(mRoomIdHash.value(mProfileName))) {
        return pPlayerRoom->getArea();
    }
    return std::nullopt;
}

void TMap::announceDefaultAreaVisibilitySet(const bool wasShown)
{
    emit signal_defaultAreaVisibilitySet(wasShown);
}

void TMap::announceMapInfoContributorsChanged()
{
    emit signal_mapInfoContributorsChanged();
}

QString TMap::exportImageFormat(const QString& filePath)
{
    const QString suffix = QFileInfo(filePath).suffix();
    return suffix.isEmpty() ? qsl("png") : suffix.toLower();
}

namespace {
// The image is written on another thread, too late for the caller to hear of a
// failure, so the likely causes are checked first; others (a full disk, a name
// the file system refuses) still only show on the console. A name template for
// every z level is never written itself, so only what its level files share is
// checked against it. Returns an empty string when nothing is wrong.
QString exportTargetProblem(const QString& filePath, const bool nameTemplate)
{
    if (filePath.isEmpty()) {
        return qsl("No file name given");
    }
    const QFileInfo targetFileInfo(filePath);
    if (targetFileInfo.isDir() && (!nameTemplate || targetFileInfo.fileName().isEmpty())) {
        return qsl("%1 is a directory").arg(targetFileInfo.absoluteFilePath());
    }
    const QString directory = targetFileInfo.absolutePath();
    const QFileInfo directoryInfo(directory);
    if (!directoryInfo.exists()) {
        return qsl("Directory %1 does not exist").arg(directory);
    }
    if (!directoryInfo.isDir()) {
        return qsl("%1 is not a directory").arg(directory);
    }
    if (targetFileInfo.fileName().isEmpty()) {
        return qsl("No file name given");
    }
    if (!nameTemplate) {
        if (targetFileInfo.exists() && !targetFileInfo.isWritable()) {
            return qsl("File %1 is not writable").arg(targetFileInfo.absoluteFilePath());
        }
#if !defined(Q_OS_WIN)
        // Not on Windows: there isWritable() reads a directory's read-only attribute,
        // which shell folders such as Documents carry and which does not stop a write
        if (!targetFileInfo.exists() && !directoryInfo.isWritable()) {
            return qsl("Directory %1 is not writable").arg(directory);
        }
#endif
    }
    const QString format = TMap::exportImageFormat(filePath);
    if (!QImageWriter::supportedImageFormats().contains(format.toLatin1())) {
        return qsl("Image format \"%1\" is not supported").arg(format);
    }
    return {};
}
} // namespace

QString TMap::areaExportProblem(const int areaId, const QString& filePath, const qreal zoom, const bool exportAllZLevels, QList<std::pair<int, QString>>& levelExports) const
{
    if (zoom <= 0.0 || zoom > 10.0) {
        return qsl("Zoom must be between 0.1 and 10.0");
    }
    if (const QString problem = exportTargetProblem(filePath, exportAllZLevels); !problem.isEmpty()) {
        return problem;
    }
    TArea* pArea = mpRoomDB->getArea(areaId);
    if (!pArea) {
        return qsl("Area %1 not found").arg(areaId);
    }
    if (pArea->rooms.isEmpty()) {
        return qsl("Area %1 contains no rooms").arg(areaId);
    }
    if (!exportAllZLevels) {
        return {};
    }
    if (pArea->zLevels.isEmpty()) {
        return qsl("Area %1 has no Z levels").arg(areaId);
    }
    const QFileInfo fileInfo(filePath);
    const QString baseFileName = fileInfo.completeBaseName();
    const QString extension = fileInfo.suffix();
    const QString basePath = fileInfo.absolutePath();
    // Collected before any export runs: each export's calcSpan() replaces
    // zLevels, which would free the list under a loop over it
    for (const int zLevel : std::as_const(pArea->zLevels)) {
        const QString levelFileName = qsl("%1/%2_level_%3.%4").arg(basePath, baseFileName, QString::number(zLevel), extension.isEmpty() ? qsl("png") : extension);
        // Every level is checked before any is queued, so a refusal leaves nothing written
        if (const QString problem = exportTargetProblem(levelFileName, false); !problem.isEmpty()) {
            return qsl("Failed to export Z level %1: %2").arg(zLevel).arg(problem);
        }
        levelExports.append({zLevel, levelFileName});
    }
    return {};
}

QString TMap::zoomError(const qreal zoom)
{
    if (!qIsFinite(zoom)) {
        return qsl("zoom %1 is invalid, it must be a finite number").arg(QString::number(zoom));
    }
    if (zoom < scmMinXYZoom) {
        // 16 digits, as the default precision shows 2.999999 as 3 and the
        // message would read "zoom 3 is invalid, it must be at least 3"
        return qsl("zoom %1 is invalid, it must be at least %2").arg(QString::number(zoom, 'g', 16), QString::number(scmMinXYZoom, 'g', 16));
    }
    return QString();
}

void TMap::requestMapRepaint()
{
    // Asked for when a mapper setting changes, which what a view keeps between frames may be made from
    ++mRevision;
    emit signal_mapRepaintRequested();
}

void TMap::announceMapperSettingChanged(const MapperSetting setting)
{
    emit signal_mapperSettingChanged(setting);
}

void TMap::updateArea(int areaId)
{
    ++mAppearanceRevision;
    ++mRevision;
    updatePlayerArea(areaId);
}

void TMap::refreshArea(int areaId)
{
    ++mAppearanceRevision;
    updatePlayerArea(areaId);
}

void TMap::updatePlayerArea(int areaId)
{
    if (mPendingAreaId) {
        // One announcement stands for all made before it goes out, so it names every area if they differ
        if (*mPendingAreaId != areaId) {
            mPendingAreaId = -1;
        }
        return;
    }
    mPendingAreaId = areaId;
    QTimer::singleShot(0ms, this, [this]() {
        const int pendingAreaId = mPendingAreaId.value_or(-1);
        mPendingAreaId.reset();
        emit signal_areaChanged(pendingAreaId);
    });
}

QColor TMap::getColor(int id)
{
    QColor color;

    TRoom* room = mpRoomDB->getRoom(id);
    if (!room) {
        return color;
    }

    int env = room->environment;
    if (mEnvColors.contains(env)) {
        env = mEnvColors.value(env);
    } else if (!mCustomEnvColors.contains(env)) {
        return mpHost->mapperDefaultRoomColor();
    }
    switch (env) {
    case 1:
        color = mpHost->mRed_2;
        break;
    case 2:
        color = mpHost->mGreen_2;
        break;
    case 3:
        color = mpHost->mYellow_2;
        break;
    case 4:
        color = mpHost->mBlue_2;
        break;
    case 5:
        color = mpHost->mMagenta_2;
        break;
    case 6:
        color = mpHost->mCyan_2;
        break;
    case 7:
        color = mpHost->mWhite_2;
        break;
    case 8:
        color = mpHost->mBlack_2;
        break;
    case 9:
        color = mpHost->mLightRed_2;
        break;
    case 10:
        color = mpHost->mLightGreen_2;
        break;
    case 11:
        color = mpHost->mLightYellow_2;
        break;
    case 12:
        color = mpHost->mLightBlue_2;
        break;
    case 13:
        color = mpHost->mLightMagenta_2;
        break;
    case 14:
        color = mpHost->mLightCyan_2;
        break;
    case 15:
        color = mpHost->mLightWhite_2;
        break;
    case 16:
        color = mpHost->mLightBlack_2;
        break;
    default: //user defined room color
        if (!mCustomEnvColors.contains(env)) {
            if (16 < env && env < 232) {
                quint8 const base = env - 16;
                quint8 r = base / 36;
                quint8 g = (base - (r * 36)) / 6;
                quint8 b = (base - (r * 36)) - (g * 6);

                r = r == 0 ? 0 : (r - 1) * 40 + 95;
                g = g == 0 ? 0 : (g - 1) * 40 + 95;
                b = b == 0 ? 0 : (b - 1) * 40 + 95;
                color = QColor(r, g, b, 255);
            } else if (231 < env && env < 256) {
                quint8 const k = ((env - 232) * 10) + 8;
                color = QColor(k, k, k, 255);
            }
            break;
        }
        color = mCustomEnvColors.value(env);
    }
    return color;
}

void TMap::restore16ColorSet()
{
    ++mRevision;
    mCustomEnvColors[257] = mpHost->mRed_2;
    mCustomEnvColors[258] = mpHost->mGreen_2;
    mCustomEnvColors[259] = mpHost->mYellow_2;
    mCustomEnvColors[260] = mpHost->mBlue_2;
    mCustomEnvColors[261] = mpHost->mMagenta_2;
    mCustomEnvColors[262] = mpHost->mCyan_2;
    mCustomEnvColors[263] = mpHost->mWhite_2;
    mCustomEnvColors[264] = mpHost->mBlack_2;
    mCustomEnvColors[265] = mpHost->mLightRed_2;
    mCustomEnvColors[266] = mpHost->mLightGreen_2;
    mCustomEnvColors[267] = mpHost->mLightYellow_2;
    mCustomEnvColors[268] = mpHost->mLightBlue_2;
    mCustomEnvColors[269] = mpHost->mLightMagenta_2;
    mCustomEnvColors[270] = mpHost->mLightCyan_2;
    mCustomEnvColors[271] = mpHost->mLightWhite_2;
    mCustomEnvColors[272] = mpHost->mLightBlack_2;
}

void TMap::setUnsaved(const char* fromWhere)
{
    setUnsavedKeepingRevisions(fromWhere);
    ++mMapRevision;
    ++mRevision;
}

void TMap::setUnsavedKeepingRevisions(const char* fromWhere)
{
#if !defined(DEBUG_MAPAUTOSAVE)
    Q_UNUSED(fromWhere)
#else
    QString nowString = QDateTime::currentDateTimeUtc().toString("HH:mm:ss.zzz");
    qDebug().nospace().noquote() << "TMap::setUnsaved(...) INFO - called at: " << nowString << " from: " << fromWhere << ".";
#endif
    mUnsavedMap = true;
}

void TMap::setSaveError(bool state)
{
    if (mSaveError != state) {
        mSaveError = state;
        emit signal_saveErrorChanged(state);
    }
}

void TMap::setDefaultAreaShown(bool state)
{
    if (mShowDefaultArea != state) {
        mShowDefaultArea = state;
        emit signal_areaListChanged();
    }
}

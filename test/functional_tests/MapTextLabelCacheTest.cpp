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
 * A scaled map label is rendered into a cached pixmap at the size it is drawn
 * at. An image label, or a text one below the size its font can still be read
 * at, is cached as a scaled copy of the label's own pixmap instead.
 *
 * Why not a spec: the cache is private to the widget and nothing in the Lua
 * API reports what a label was drawn from.
 *
 * Run with: ctest -R MapTextLabelCacheTest -V
 */

#include <QBuffer>
#include <QDataStream>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QPixmap>
#include <QTemporaryDir>
#include <QtTest/QtTest>

#include "Host.h"
#include "HostManager.h"
#include "MudletInstanceCoordinator.h"
#include "MudletApp.h"
#include "PortableModeTestHelper.h"
#include "T2DMap.h"
#include "TArea.h"
#include "TMap.h"
#include "TMapLabel.h"
#include "TRoom.h"
#include "TRoomDB.h"
#include "mudlet.h"

#include "GroupedTest.h"

class MapTextLabelCacheTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;
    Host* mpHost = nullptr;
    T2DMap* mp2dMap = nullptr;
    const QString mProfileName = qsl("MapTextLabelCache-Test");

    void deleteProfileDirectory() const
    {
        QDir dir(MudletApp::getMudletPath(enums::profileHomePath, mProfileName));
        if (dir.exists()) {
            dir.removeRecursively();
        }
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

        // The two things dlgMapper's constructor sets that this path needs; the
        // dialog itself is not needed for it
        mp2dMap = new T2DMap();
        mp2dMap->mpMap = mpHost->mpMap.data();
        mp2dMap->mpHost = mpHost;
    }

    void cleanupTestCase()
    {
        delete mp2dMap;
        mp2dMap = nullptr;
        mpHost = nullptr;
        if (mudlet::self()) {
            deleteProfileDirectory();
            delete mudlet::self();
        }
        mSavedXdg.isNull() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", mSavedXdg);
    }

    // The fall-back must not free a pixmap a painter is still working on.
    void aLabelTooSmallToReadIsScaledWithoutFreeingThePixmapUnderThePainter()
    {
        QTest::failOnWarning(QRegularExpression(qsl("Cannot destroy paint device")));
        QTest::failOnWarning(QRegularExpression(qsl("Text Label Pixmap cache is full")));

        TMapLabel label;
        label.text = qsl("a map label with a good many words in it");
        label.font = QFont(qsl("Bitstream Vera Sans"), 10);
        label.pix = QPixmap(200, 40);
        label.pix.fill(Qt::red);
        label.bgColor = Qt::black;
        label.fgColor = Qt::white;
        label.outlineColor = Qt::white;

        // An empty text or font takes the same scaled-pixmap path, so the red
        // below would not show that the too-small check ran
        QVERIFY(!label.text.isEmpty());
        QVERIFY(!label.font.family().isEmpty());

        QPixmap target(16, 16);
        target.fill(Qt::blue);
        QPainter painter(&target);
        mp2dMap->flushTextLabelPixmapCache();
        mp2dMap->drawScaledLabel(painter, QPointF(0, 0), label, 1, QRectF(0, 0, 4, 4));
        painter.end();

        // The label's own pixmap, scaled - which is what says the too-small
        // branch ran rather than the one that renders the text.
        QCOMPARE(target.toImage().pixelColor(1, 1), QColor(Qt::red));
    }

    // The font is fitted to the box, so every line of a multi-line label has to
    // be measured or the outer lines are drawn outside the box and cut off (#10990).
    void everyLineOfAMultiLineLabelFitsInsideTheBox()
    {
        TMapLabel label;
        label.text = qsl("HH\nHH\nHH");
        label.font = QFont(qsl("Bitstream Vera Sans"), 10);
        label.pix = QPixmap(400, 60);
        label.pix.fill(Qt::red);
        label.bgColor = Qt::black;
        label.fgColor = Qt::white;
        label.outlineColor = Qt::white;

        QPixmap target(400, 60);
        target.fill(Qt::blue);
        QPainter painter(&target);
        mp2dMap->flushTextLabelPixmapCache();
        mp2dMap->drawScaledLabel(painter, QPointF(0, 0), label, 2, QRectF(0, 0, 400, 60));
        painter.end();

        const QImage image = target.toImage();
        QCOMPARE(image.pixelColor(0, 0), QColor(Qt::black));
        auto rowHasText = [&image](int y) {
            for (int x = 0; x < image.width(); ++x) {
                if (image.pixelColor(x, y).lightness() > 128) {
                    return true;
                }
            }
            return false;
        };
        int bands = 0;
        bool inBand = false;
        for (int y = 0; y < image.height(); ++y) {
            const bool hasText = rowHasText(y);
            if (hasText && !inBand) {
                ++bands;
            }
            inBand = hasText;
        }
        QVERIFY2(!rowHasText(0), "text is cut off at the top of the label");
        QVERIFY2(!rowHasText(image.height() - 1), "text is cut off at the bottom of the label");
        QCOMPARE(bands, 3);
    }

    // Image labels are cached at their drawn size too, so a replaced image has
    // to be drawn afresh rather than served from the cache.
    void aReplacedLabelImageIsNotServedFromTheCache()
    {
        TMapLabel label;
        label.pix = QPixmap(20, 10);
        label.pix.fill(Qt::red);

        QPixmap target(8, 8);
        QPainter painter(&target);
        mp2dMap->flushTextLabelPixmapCache();
        mp2dMap->drawScaledLabel(painter, QPointF(0, 0), label, 3, QRectF(0, 0, 8, 8));
        QCOMPARE(target.toImage().pixelColor(4, 4), QColor(Qt::red));
        QCOMPARE(mp2dMap->textLabelPixmapCacheCount(), 1);

        label.pix = QPixmap(20, 10);
        label.pix.fill(Qt::green);
        mp2dMap->drawScaledLabel(painter, QPointF(0, 0), label, 3, QRectF(0, 0, 8, 8));
        painter.end();
        QCOMPARE(target.toImage().pixelColor(4, 4), QColor(Qt::green));
    }

    void anEditedLabelColourIsNotServedFromTheCache()
    {
        TMapLabel label;
        label.text = qsl("HH");
        label.font = QFont(qsl("Bitstream Vera Sans"), 10);
        // Red would mean the text was not rendered at all
        label.pix = QPixmap(100, 40);
        label.pix.fill(Qt::red);
        label.bgColor = Qt::black;
        label.fgColor = Qt::white;
        label.outlineColor = Qt::white;

        QPixmap target(100, 40);
        QPainter painter(&target);
        mp2dMap->flushTextLabelPixmapCache();
        mp2dMap->drawScaledLabel(painter, QPointF(0, 0), label, 4, QRectF(0, 0, 100, 40));
        QCOMPARE(target.toImage().pixelColor(0, 0), QColor(Qt::black));
        QCOMPARE(mp2dMap->textLabelPixmapCacheCount(), 1);

        label.bgColor = Qt::blue;
        mp2dMap->drawScaledLabel(painter, QPointF(0, 0), label, 4, QRectF(0, 0, 100, 40));
        painter.end();
        QCOMPARE(target.toImage().pixelColor(0, 0), QColor(Qt::blue));
    }

    // A label drawn without the screen's pixel density is scaled up to it, which
    // blurs its text (#5992). Upscaling copies each pixel into a whole square of
    // them, so text drawn at the screen's density is told by squares that differ.
    // Drawn at 1x first, as on a window moved to another screen afterwards.
    void aLabelIsRenderedAtThePixelDensityItIsDrawnAt()
    {
        TMapLabel label;
        label.text = qsl("HH");
        label.font = QFont(qsl("Bitstream Vera Sans"), 10);
        // Red would mean the text was not rendered at all
        label.pix = QPixmap(100, 40);
        label.pix.fill(Qt::red);
        label.bgColor = Qt::black;
        label.fgColor = Qt::white;
        label.outlineColor = Qt::white;

        // Larger than the label, so a pixmap drawn at the wrong size shows past it
        auto drawAt = [this, &label](const int ratio) {
            QPixmap target(QSize(120, 50) * ratio);
            target.setDevicePixelRatio(ratio);
            target.fill(Qt::blue);
            QPainter painter(&target);
            mp2dMap->drawScaledLabel(painter, QPointF(0, 0), label, 5, QRectF(0, 0, 100, 40));
            painter.end();
            return target.toImage();
        };
        mp2dMap->flushTextLabelPixmapCache();
        drawAt(1);
        const QImage image = drawAt(2);

        QCOMPARE(image.pixelColor(0, 0), QColor(Qt::black));
        QCOMPARE(image.pixelColor(199, 79), QColor(Qt::black));
        QCOMPARE(image.pixelColor(200, 80), QColor(Qt::blue));
        int squaresThatDiffer = 0;
        for (int y = 0; y < 80; y += 2) {
            for (int x = 0; x < 200; x += 2) {
                const QRgb topLeft = image.pixel(x, y);
                if (image.pixel(x + 1, y) != topLeft || image.pixel(x, y + 1) != topLeft || image.pixel(x + 1, y + 1) != topLeft) {
                    ++squaresThatDiffer;
                }
            }
        }
        QVERIFY2(squaresThatDiffer > 0, "the label was drawn at half the screen's density and scaled up to it");
    }

    // A label that does not fit under the ceiling is drawn without the cache:
    // caching it would evict one still on screen, which would evict another
    // in turn on every frame. A dense display makes each label cost more.
    void labelsPastTheCeilingDoNotEvictOnesOnScreen()
    {
        mp2dMap->setTextLabelPixmapBudgetKiB(1024);
        mp2dMap->setTextLabelPixmapCeilingKiB(1024);
        QPixmap target(QSize(128, 128) * 2);
        target.setDevicePixelRatio(2);
        QPainter painter(&target);
        QList<TMapLabel> labels(6);
        for (TMapLabel& label : labels) {
            label.pix = QPixmap(4, 4);
            label.pix.fill(Qt::red);
        }
        const QSize size(128, 128);
        // 256 KiB each at twice the density, so four fill the ceiling
        auto drawFrame = [this, &painter, &labels, &size] {
            mp2dMap->startTextLabelFrame();
            for (int id = 1; id <= 5; ++id) {
                mp2dMap->drawScaledLabel(painter, QPointF(0, 0), labels[id], id, QRectF(QPointF(0, 0), size));
            }
        };
        drawFrame();
        QList<qint64> firstFrame;
        for (int id = 1; id <= 5; ++id) {
            firstFrame << mp2dMap->textLabelPixmapCacheKey(id, size);
        }
        drawFrame();
        QList<qint64> secondFrame;
        for (int id = 1; id <= 5; ++id) {
            secondFrame << mp2dMap->textLabelPixmapCacheKey(id, size);
        }
        painter.end();
        mp2dMap->setTextLabelPixmapCeilingKiB(T2DMap::scmTextLabelPixmapCeilingKiB);
        mp2dMap->setTextLabelPixmapBudgetKiB(T2DMap::scmTextLabelPixmapBudgetKiB);

        QCOMPARE(firstFrame.count(0), 1);
        QCOMPARE(secondFrame, firstFrame);
    }

    // The labels on screen are in both the last frame's total and this one's,
    // so adding the two would count them twice and refuse, on every frame, a
    // label that fits: one panned into view, or one edited in place.
    void aLabelThatFitsUnderTheCeilingIsCachedInTheEnd()
    {
        mp2dMap->setTextLabelPixmapBudgetKiB(1024);
        mp2dMap->setTextLabelPixmapCeilingKiB(1024);
        QPixmap target(QSize(128, 128) * 2);
        target.setDevicePixelRatio(2);
        QPainter painter(&target);
        QList<TMapLabel> labels(5);
        for (TMapLabel& label : labels) {
            label.pix = QPixmap(4, 4);
            label.pix.fill(Qt::red);
        }
        const QSize size(128, 128);
        // 256 KiB each at twice the density, so the three on screen take 768 KiB
        auto drawFrames = [this, &painter, &labels, &size](const QList<int>& ids) {
            for (int frame = 0; frame < 3; ++frame) {
                mp2dMap->startTextLabelFrame();
                for (const int id : ids) {
                    mp2dMap->drawScaledLabel(painter, QPointF(0, 0), labels[id], id, QRectF(QPointF(0, 0), size));
                }
            }
        };
        mp2dMap->flushTextLabelPixmapCache();
        drawFrames({1, 2, 3});
        drawFrames({1, 2, 4});
        const qint64 pannedIn = mp2dMap->textLabelPixmapCacheKey(4, size);
        const qint64 beforeTheEdit = mp2dMap->textLabelPixmapCacheKey(2, size);
        labels[2].pix.fill(Qt::green);
        drawFrames({1, 2, 4});
        const qint64 afterTheEdit = mp2dMap->textLabelPixmapCacheKey(2, size);
        painter.end();
        mp2dMap->setTextLabelPixmapCeilingKiB(T2DMap::scmTextLabelPixmapCeilingKiB);
        mp2dMap->setTextLabelPixmapBudgetKiB(T2DMap::scmTextLabelPixmapBudgetKiB);

        QVERIFY2(pannedIn != 0, "a label panned into view was never cached");
        QVERIFY2(afterTheEdit != 0 && afterTheEdit != beforeTheEdit, "an edited label was never cached again");
    }

    // A label drawn at another ratio, as when the window moves to another
    // screen, that no longer fits under the ceiling must not stay in the cache:
    // nothing counts it, so trimming the cache to the frame evicts a label on
    // screen in its place, which is then drawn again, on every frame.
    void aLabelRefusedTheCacheDoesNotLeaveItsOldPixmapThere()
    {
        mp2dMap->setTextLabelPixmapBudgetKiB(128);
        mp2dMap->setTextLabelPixmapCeilingKiB(600);
        QList<TMapLabel> labels(3);
        for (TMapLabel& label : labels) {
            label.pix = QPixmap(4, 4);
            label.pix.fill(Qt::red);
        }
        // 64 and 128 KiB at 1x, 256 and 512 KiB at twice the density
        const QSize small(128, 128);
        const QSize big(128, 256);
        auto drawFrame = [this, &labels, &small, &big](const int ratio) {
            QPixmap target(QSize(128, 256) * ratio);
            target.setDevicePixelRatio(ratio);
            QPainter painter(&target);
            mp2dMap->startTextLabelFrame();
            mp2dMap->drawScaledLabel(painter, QPointF(0, 0), labels[1], 1, QRectF(QPointF(0, 0), small));
            mp2dMap->drawScaledLabel(painter, QPointF(0, 0), labels[2], 2, QRectF(QPointF(0, 0), big));
            painter.end();
            // Both asked for in the order drawn, as asking moves a label up the cache's order
            const qint64 key = mp2dMap->textLabelPixmapCacheKey(1, small);
            mp2dMap->textLabelPixmapCacheKey(2, big);
            return key;
        };
        mp2dMap->flushTextLabelPixmapCache();
        drawFrame(1);
        drawFrame(2);
        const qint64 firstFrame = drawFrame(2);
        const qint64 secondFrame = drawFrame(2);
        mp2dMap->setTextLabelPixmapCeilingKiB(T2DMap::scmTextLabelPixmapCeilingKiB);
        mp2dMap->setTextLabelPixmapBudgetKiB(T2DMap::scmTextLabelPixmapBudgetKiB);

        QVERIFY(firstFrame != 0);
        QCOMPARE(secondFrame, firstFrame);
    }

    // Zooming draws every label at a new size, so none of what the last frame
    // cached is on screen: counted as if it were, a scene that fits would be
    // refused the cache on every other frame, and drawn blurred on those.
    void labelsThatFitStayCachedThroughAZoom()
    {
        mp2dMap->setTextLabelPixmapBudgetKiB(1024);
        mp2dMap->setTextLabelPixmapCeilingKiB(1024);
        QPixmap target(QSize(160, 160) * 2);
        target.setDevicePixelRatio(2);
        QPainter painter(&target);
        QList<TMapLabel> labels(5);
        for (TMapLabel& label : labels) {
            label.pix = QPixmap(4, 4);
            label.pix.fill(Qt::red);
        }
        mp2dMap->flushTextLabelPixmapCache();
        // Four labels growing a step each frame, to 256 KiB each at twice the density
        QList<int> cachedEachFrame;
        for (int side = 112; side <= 128; side += 4) {
            const QSize size(side, side);
            mp2dMap->startTextLabelFrame();
            for (int id = 1; id <= 4; ++id) {
                mp2dMap->drawScaledLabel(painter, QPointF(0, 0), labels[id], id, QRectF(QPointF(0, 0), size));
            }
            int cached = 0;
            for (int id = 1; id <= 4; ++id) {
                cached += mp2dMap->textLabelPixmapCacheKey(id, size) != 0;
            }
            cachedEachFrame << cached;
        }
        painter.end();
        mp2dMap->setTextLabelPixmapCeilingKiB(T2DMap::scmTextLabelPixmapCeilingKiB);
        mp2dMap->setTextLabelPixmapBudgetKiB(T2DMap::scmTextLabelPixmapBudgetKiB);

        QCOMPARE(cachedEachFrame, QList<int>(cachedEachFrame.size(), 4));
    }

    // A zoomed-out area can have hundreds of labels on screen; if they do not
    // all stay cached, every frame renders every one of them again.
    void manySmallLabelsOnScreenAllStayCached()
    {
        constexpr int labelCount = 300;
        QPixmap target(40, 20);
        QPainter painter(&target);
        mp2dMap->flushTextLabelPixmapCache();
        for (int id = 1; id <= labelCount; ++id) {
            TMapLabel label;
            label.text = qsl("Label %1").arg(id);
            label.font = QFont(qsl("Bitstream Vera Sans"), 10);
            label.pix = QPixmap(40, 20);
            label.pix.fill(Qt::red);
            label.bgColor = Qt::black;
            label.fgColor = Qt::white;
            label.outlineColor = Qt::white;
            mp2dMap->drawScaledLabel(painter, QPointF(0, 0), label, id, QRectF(0, 0, 40, 20));
        }
        painter.end();
        QCOMPARE(mp2dMap->textLabelPixmapCacheCount(), labelCount);
    }

    // Left half red, right half blue
    static QByteArray splitSvg()
    {
        return QByteArrayLiteral(R"(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 10 10">)"
                                 R"(<rect width="5" height="10" fill="#f00"/><rect x="5" width="5" height="10" fill="#00f"/></svg>)");
    }

    // An SVG label is drawn from its SVG at the size it is drawn at, cached or too large for the cache, rather
    // than from the small picture made of it when it was created, which would blur the edge between its halves.
    void anSvgLabelIsDrawnSharpAtEverySize()
    {
        TMapLabel label;
        label.svg = splitSvg();
        label.pix = TMapLabel::renderSvg(label.svg, QSize(4, 4));
        QVERIFY(!label.pix.isNull());

        QPixmap target(100, 100);
        target.fill(Qt::black);
        QPainter painter(&target);
        mp2dMap->flushTextLabelPixmapCache();
        mp2dMap->drawScaledLabel(painter, QPointF(0, 0), label, 6, QRectF(0, 0, 100, 100));
        painter.end();
        QImage image = target.toImage();
        QCOMPARE(image.pixelColor(49, 50), QColor(Qt::red));
        QCOMPARE(image.pixelColor(50, 50), QColor(Qt::blue));

        // Past the cache's pixel limit, drawn straight onto the map: the edge is then at x = 2500
        target.fill(Qt::black);
        painter.begin(&target);
        mp2dMap->drawScaledLabel(painter, QPointF(-2450, 0), label, 7, QRectF(0, 0, 5000, 5000));
        painter.end();
        image = target.toImage();
        QCOMPARE(image.pixelColor(49, 50), QColor(Qt::red));
        QCOMPARE(image.pixelColor(50, 50), QColor(Qt::blue));
    }

    // createMapImageLabel() keeps an SVG file's document, which a save in either format and a load bring back
    void anSvgImageLabelKeepsItsSvgThroughSaveAndLoad()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString svgPath = dir.filePath(qsl("split.svg"));
        QFile svgFile(svgPath);
        QVERIFY(svgFile.open(QIODevice::WriteOnly));
        svgFile.write(splitSvg());
        svgFile.close();

        TMap* map = mpHost->mpMap.data();
        const int areaId = map->mpRoomDB->addArea(qsl("svg labels"));
        QVERIFY(areaId > 0);
        // A room, or a save leaves the area out
        const int roomId = map->createNewRoomID();
        QVERIFY(map->addRoom(roomId));
        QVERIFY(map->mpRoomDB->getRoom(roomId)->setArea(areaId));
        const int labelId = map->createMapImageLabel(areaId, svgPath, 0, 0, 0, 2, 2, 10, false, false);
        QVERIFY(labelId >= 0);
        QCOMPARE(map->mpRoomDB->getArea(areaId)->mMapLabels.value(labelId).svg, splitSvg());

        const QString datPath = dir.filePath(qsl("map.dat"));
        QVERIFY(mpHost->saveMapFile(datPath));
        const QString jsonPath = dir.filePath(qsl("map.json"));
        QVERIFY(map->writeJsonMapFile(jsonPath).first);

        QVERIFY(map->restore(datPath));
        QCOMPARE(map->mpRoomDB->getArea(areaId)->mMapLabels.value(labelId).svg, splitSvg());
        QVERIFY2(!map->mpRoomDB->getArea(areaId)->mUserData.contains(qsl("system.labelSvg_%1").arg(labelId)), "the saved SVG was left in the area's user data");

        QVERIFY(map->readJsonMapFile(jsonPath).first);
        QCOMPARE(map->mpRoomDB->getArea(areaId)->mMapLabels.value(labelId).svg, splitSvg());
    }

    // A picture an SVG links to is found next to the file, so such a label is drawn from the file as it was read
    void anSvgImageLabelShowsAPictureItLinksTo()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QPixmap tile(8, 8);
        tile.fill(Qt::red);
        QVERIFY(tile.save(dir.filePath(qsl("tile.png"))));
        const QString svgPath = dir.filePath(qsl("linked.svg"));
        QFile svgFile(svgPath);
        QVERIFY(svgFile.open(QIODevice::WriteOnly));
        svgFile.write("<svg xmlns='http://www.w3.org/2000/svg' xmlns:xlink='http://www.w3.org/1999/xlink' width='8' height='8'><image width='8' height='8' xlink:href='tile.png'/></svg>");
        svgFile.close();

        TMap* map = mpHost->mpMap.data();
        const int areaId = map->mpRoomDB->addArea(qsl("linked svg labels"));
        QVERIFY(areaId > 0);
        const int labelId = map->createMapImageLabel(areaId, svgPath, 0, 0, 0, 2, 2, 10, false, true);
        QVERIFY(labelId >= 0);
        const TMapLabel label = map->mpRoomDB->getArea(areaId)->mMapLabels.value(labelId);
        QVERIFY(label.svg.isEmpty());
        QCOMPARE(label.pix.toImage().pixelColor(10, 10), QColor(Qt::red));
    }

    // The renderer opens any file a document names, so one in a map from elsewhere must not name any
    void onlyAnSvgThatNamesNoFileIsKept_data()
    {
        QTest::addColumn<QByteArray>("svg");
        QTest::addColumn<bool>("kept");
        QByteArray png;
        QBuffer buffer(&png);
        QPixmap dot(2, 2);
        dot.fill(Qt::red);
        QVERIFY(dot.save(&buffer, "PNG"));
        const QByteArray linked = "<svg xmlns='http://www.w3.org/2000/svg'><image href='C:/x.png'/></svg>";
        QTest::newRow("shapes") << splitSvg() << true;
        QTest::newRow("a hyperlink") << QByteArray("<svg><a href='http://x'><rect/></a><use href='#r'/></svg>") << true;
        QTest::newRow("an embedded picture") << QByteArray("<svg><image href='data:image/png;base64," + png.toBase64() + "'/></svg>") << true;
        QTest::newRow("a full path") << linked << false;
        QTest::newRow("after a > in another attribute") << QByteArray("<svg><image id='a>b' xlink:href='//host/x.png'/></svg>") << false;
        QTest::newRow("through an entity") << QByteArray("<!DOCTYPE svg [<!ENTITY e \"<&#105;mage href='C:/x.png'/>\">]><svg>&e;</svg>") << false;
        QTest::newRow("in an embedded SVG") << QByteArray("<svg><image href='data:image/png;base64," + linked.toBase64() + "'/></svg>") << false;
        QTest::newRow("a stylesheet") << QByteArray("<?xml version='1.0'?><?xml-stylesheet href='C:/x.css'?><svg><rect/></svg>") << false;
        QTest::newRow("another instruction") << QByteArray("<?xpacket begin='x'?><svg><rect/></svg>") << true;
        QTest::newRow("gzipped") << QByteArray("\x1f\x8b\x08") << false;
    }

    void onlyAnSvgThatNamesNoFileIsKept()
    {
        QFETCH(QByteArray, svg);
        QFETCH(bool, kept);
        QCOMPARE(TMapLabel::standsAlone(svg), kept);
    }

    // Both ways a map is loaded leave such a document out and keep the picture saved with the label
    void aLoadedLabelsSvgMayNotNameAFile()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        TMap* map = mpHost->mpMap.data();
        const int areaId = map->mpRoomDB->addArea(qsl("linking labels"));
        QVERIFY(areaId > 0);
        const int roomId = map->createNewRoomID();
        QVERIFY(map->addRoom(roomId));
        QVERIFY(map->mpRoomDB->getRoom(roomId)->setArea(areaId));
        TMapLabel label;
        label.size = QSizeF(2, 2);
        label.pix = QPixmap(4, 4);
        label.pix.fill(Qt::red);
        label.svg = "<svg xmlns='http://www.w3.org/2000/svg' width='8' height='8'><image width='8' height='8' href='C:/x.png'/></svg>";
        map->mpRoomDB->getArea(areaId)->mMapLabels.insert(0, label);
        const QString datPath = dir.filePath(qsl("map.dat"));
        QVERIFY(mpHost->saveMapFile(datPath));
        const QString jsonPath = dir.filePath(qsl("map.json"));
        QVERIFY(map->writeJsonMapFile(jsonPath).first);

        QVERIFY(map->restore(datPath));
        QVERIFY(map->mpRoomDB->getArea(areaId)->mMapLabels.value(0).svg.isEmpty());
        QVERIFY(!map->mpRoomDB->getArea(areaId)->mMapLabels.value(0).pix.isNull());
        QVERIFY(map->readJsonMapFile(jsonPath).first);
        QVERIFY(map->mpRoomDB->getArea(areaId)->mMapLabels.value(0).svg.isEmpty());
        QVERIFY(!map->mpRoomDB->getArea(areaId)->mMapLabels.value(0).pix.isNull());
    }

    // An older version deletes a label but keeps what it does not know of it, and gives its id to the next one
    void anotherLabelsSvgAndNameAreNotTaken_data()
    {
        QTest::addColumn<bool>("replaced");
        QTest::newRow("the same picture") << false;
        QTest::newRow("another picture") << true;
    }

    void anotherLabelsSvgAndNameAreNotTaken()
    {
        QFETCH(bool, replaced);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        TMap* map = mpHost->mpMap.data();
        const int areaId = map->mpRoomDB->addArea(replaced ? qsl("reused label ids") : qsl("kept label ids"));
        QVERIFY(areaId > 0);
        const int roomId = map->createNewRoomID();
        QVERIFY(map->addRoom(roomId));
        QVERIFY(map->mpRoomDB->getRoom(roomId)->setArea(areaId));
        TMapLabel label;
        label.size = QSizeF(2, 2);
        label.pix = QPixmap(5, 3);
        label.pix.fill(QColor(200, 30, 10, 90));
        label.svg = splitSvg();
        label.name = qsl("gate");
        map->mpRoomDB->getArea(areaId)->mMapLabels.insert(0, label);
        const QString datPath = dir.filePath(qsl("map.dat"));
        QVERIFY(mpHost->saveMapFile(datPath));

        if (replaced) {
            auto saved = [](const QPixmap& pix) {
                QByteArray bytes;
                QDataStream stream(&bytes, QIODevice::WriteOnly);
                stream.setVersion(QDataStream::Qt_5_12);
                stream << pix;
                return bytes;
            };
            QPixmap other(5, 3);
            other.fill(QColor(200, 30, 60, 90));
            QFile file(datPath);
            QVERIFY(file.open(QIODevice::ReadOnly));
            QByteArray bytes = file.readAll();
            file.close();
            QVERIFY(bytes.contains(saved(label.pix)));
            bytes.replace(saved(label.pix), saved(other));
            QVERIFY(file.open(QIODevice::WriteOnly));
            QCOMPARE(file.write(bytes), bytes.size());
            file.close();
        }

        QVERIFY(map->restore(datPath));
        const TArea* area = map->mpRoomDB->getArea(areaId);
        QVERIFY(area->mMapLabels.contains(0));
        QCOMPARE(area->mMapLabels.value(0).svg, replaced ? QByteArray() : splitSvg());
        QCOMPARE(area->mMapLabels.value(0).name, replaced ? QString() : qsl("gate"));
        for (const QString& key : {qsl("system.labelSvg_0"), qsl("system.labelName_0"), qsl("system.labelPicture_0")}) {
            QVERIFY2(!area->mUserData.contains(key), qPrintable(key));
        }
    }

    // A map from elsewhere may hold a document of a few lines that takes minutes to draw
    void onlyAnSvgThatDrawsQuicklyIsKept_data()
    {
        QTest::addColumn<QByteArray>("svg");
        QTest::addColumn<bool>("kept");
        auto document = [](const QByteArray& content) {
            return QByteArray("<svg xmlns='http://www.w3.org/2000/svg' xmlns:xlink='http://www.w3.org/1999/xlink' xmlns:s='http://www.w3.org/2000/svg' width='8' height='8'>" + content + "</svg>");
        };
        auto nestedUse = [](const int levels) {
            QByteArray content = "<g id='l0'><rect width='8' height='8'/></g>";
            for (int level = 1; level <= levels; ++level) {
                content += "<g id='l" + QByteArray::number(level) + "'>" + QByteArray("<use xlink:href='#l" + QByteArray::number(level - 1) + "'/>").repeated(10) + "</g>";
            }
            return content;
        };
        QTest::newRow("shapes") << splitSvg() << true;
        QTest::newRow("a symbol used often") << document("<defs><path id='t' d='M0 0L8 8'/></defs>" + QByteArray("<use xlink:href='#t'/>").repeated(200)) << true;
        QTest::newRow("a use of nothing") << document("<use href='#gone'/>") << true;
        QTest::newRow("shallow nesting") << document(nestedUse(2)) << true;
        QTest::newRow("deep nesting") << document(nestedUse(7)) << false;
        QTest::newRow("deep nesting by xml:id") << document(nestedUse(7).replace("<g id=", "<g xml:id=")) << false;
        QTest::newRow("deep nesting by padded links") << document(nestedUse(7).replace("'/>", " '/>")) << false;
        QTest::newRow("deep nesting by the first of two links") << document(nestedUse(7).replace("<use ", "<use href='#gone' ")) << false;
        QTest::newRow("deep nesting by the last of two links") << document(nestedUse(7).replace("'/>", "' href='#gone'/>")) << false;
        QTest::newRow("a long stylesheet over nested groups") << document("<style>" + QByteArray("z g{}").repeated(2000) + "</style>" + QByteArray("<g>").repeated(300)
                                                                          + QByteArray("</g>").repeated(300))
                                                              << false;
        QTest::newRow("a short stylesheet") << document("<style>.a{fill:red}</style>" + QByteArray("<g><path class='a' d='M0 0L8 8'/></g>").repeated(200)) << true;
        QTest::newRow("a use of itself") << document("<g id='a'><use href='#a'/></g>") << false;
        QTest::newRow("a filter") << document("<filter id='f'/><rect filter='url(#f)' width='8' height='8'/>") << false;
        QTest::newRow("a filter under a prefix") << document("<s:filter id='f'/>") << false;
        QTest::newRow("a mask") << document("<mask id='m'/>") << false;
        QTest::newRow("a pattern") << document("<pattern id='p'/>") << false;
        QTest::newRow("a marker") << document("<marker id='m'/>") << false;
        QTest::newRow("dashes") << document("<path stroke-dasharray='.01' d='M0 0L8 8'/>") << false;
        QTest::newRow("dashes in a style") << document("<path style='stroke:red;stroke-dasharray:.01' d='M0 0L8 8'/>") << false;
        QTest::newRow("dashes in a stylesheet") << document("<style>path{stroke-dasharray:.01}</style>") << false;
        QTest::newRow("dashes spelled with an escape") << document("<style>path{stroke-d\\61sharray:.01}</style>") << false;
        QTest::newRow("no dashes, as Inkscape writes it") << document("<path style='stroke:red;stroke-dasharray:none;stroke-opacity:1' stroke-dasharray='none' d='M0 0L8 8'/>") << true;
    }

    void onlyAnSvgThatDrawsQuicklyIsKept()
    {
        QFETCH(QByteArray, svg);
        QFETCH(bool, kept);
        QVERIFY(TMapLabel::standsAlone(svg));
        QCOMPARE(TMapLabel::drawsQuickly(svg), kept);
        QCOMPARE(TMapLabel::usableSvg(svg), kept);
    }

    void aLoadedLabelsSvgMayNotBeSlowToDraw()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        TMap* map = mpHost->mpMap.data();
        const int areaId = map->mpRoomDB->addArea(qsl("slow labels"));
        QVERIFY(areaId > 0);
        const int roomId = map->createNewRoomID();
        QVERIFY(map->addRoom(roomId));
        QVERIFY(map->mpRoomDB->getRoom(roomId)->setArea(areaId));
        TMapLabel label;
        label.size = QSizeF(2, 2);
        label.pix = QPixmap(4, 4);
        label.pix.fill(Qt::red);
        label.svg = "<svg xmlns='http://www.w3.org/2000/svg' width='8' height='8'><filter id='f'/><rect width='8' height='8'/></svg>";
        label.name = qsl("slow");
        map->mpRoomDB->getArea(areaId)->mMapLabels.insert(0, label);
        const QString datPath = dir.filePath(qsl("map.dat"));
        QVERIFY(mpHost->saveMapFile(datPath));
        const QString jsonPath = dir.filePath(qsl("map.json"));
        QVERIFY(map->writeJsonMapFile(jsonPath).first);

        auto check = [&](const char* format) {
            const TMapLabel loaded = map->mpRoomDB->getArea(areaId)->mMapLabels.value(0);
            QVERIFY2(loaded.svg.isEmpty(), format);
            QVERIFY2(!loaded.pix.isNull(), format);
            QCOMPARE(loaded.name, qsl("slow"));
        };
        QVERIFY(map->restore(datPath));
        check("binary");
        QVERIFY(map->readJsonMapFile(jsonPath).first);
        check("JSON");
    }

    void aLoadedLabelsPictureMayNotBeAnSvg()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        TMap* map = mpHost->mpMap.data();
        const int areaId = map->mpRoomDB->addArea(qsl("SVG as a picture"));
        QVERIFY(areaId > 0);
        const int roomId = map->createNewRoomID();
        QVERIFY(map->addRoom(roomId));
        QVERIFY(map->mpRoomDB->getRoom(roomId)->setArea(areaId));
        TMapLabel label;
        label.size = QSizeF(2, 2);
        label.pix = QPixmap(7, 9);
        label.pix.fill(QColor(1, 2, 3));
        map->mpRoomDB->getArea(areaId)->mMapLabels.insert(0, label);
        const QString jsonPath = dir.filePath(qsl("map.json"));
        QVERIFY(map->writeJsonMapFile(jsonPath).first);

        QFile file(jsonPath);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QJsonObject saved = QJsonDocument::fromJson(file.readAll()).object();
        file.close();
        QJsonArray areas = saved.value(qsl("areas")).toArray();
        bool found = false;
        for (qsizetype i = 0; i < areas.size(); ++i) {
            QJsonObject area = areas.at(i).toObject();
            if (area.value(qsl("id")).toInt() != areaId) {
                continue;
            }
            QJsonArray labels = area.value(qsl("labels")).toArray();
            QJsonObject saidToBePng = labels.at(0).toObject();
            QVERIFY(saidToBePng.contains(qsl("image")));
            saidToBePng.insert(qsl("image"), QJsonArray{QString::fromLatin1(splitSvg().toBase64())});
            labels.replace(0, saidToBePng);
            area.insert(qsl("labels"), labels);
            areas.replace(i, area);
            found = true;
        }
        QVERIFY(found);
        saved.insert(qsl("areas"), areas);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(QJsonDocument(saved).toJson());
        file.close();

        QVERIFY(map->readJsonMapFile(jsonPath).first);
        QVERIFY(map->mpRoomDB->getArea(areaId)->mMapLabels.contains(0));
        QVERIFY(map->mpRoomDB->getArea(areaId)->mMapLabels.value(0).pix.isNull());
    }

    // Zoomed in, a few labels on screen can together outgrow the cache's
    // budget; evicting one still on screen would redraw it every frame.
    void labelsOnScreenStayCachedPastTheBudget()
    {
        mp2dMap->setTextLabelPixmapBudgetKiB(1024);
        QPixmap target(8, 8);
        QPainter painter(&target);
        QList<TMapLabel> labels(8);
        for (TMapLabel& label : labels) {
            label.pix = QPixmap(4, 4);
            label.pix.fill(Qt::red);
        }
        auto drawLabel = [this, &painter, &labels](int id) {
            // 256 KiB each
            mp2dMap->drawScaledLabel(painter, QPointF(0, 0), labels[id], id, QRectF(0, 0, 256, 256));
        };
        mp2dMap->startTextLabelFrame();
        for (int id = 2; id <= 7; ++id) {
            drawLabel(id);
        }
        const qsizetype firstFrame = mp2dMap->textLabelPixmapCacheCount();
        // The next frame pans label 1 into view and label 7 out; nothing it
        // draws should have been evicted to make room for label 1
        mp2dMap->startTextLabelFrame();
        for (int id = 1; id <= 6; ++id) {
            drawLabel(id);
        }
        painter.end();
        const qsizetype secondFrame = mp2dMap->textLabelPixmapCacheCount();
        mp2dMap->setTextLabelPixmapBudgetKiB(T2DMap::scmTextLabelPixmapBudgetKiB);
        QCOMPARE(firstFrame, 6);
        QCOMPARE(secondFrame, 7);
    }
};

#include "MapTextLabelCacheTest.moc"
MUDLET_GROUPED_TEST_MAIN(MapTextLabelCacheTest)

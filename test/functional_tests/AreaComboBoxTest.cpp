/***************************************************************************
 *   Copyright (C) 2026 by Jens Wegener - code@jenswegener.net             *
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
 * The mapper's area selector lists nested areas under the area they are in, and
 * still holds plain area names, as everything that picks an area by name needs.
 */

#include <QImage>
#include <QListView>
#include <QPainter>
#include <QProxyStyle>
#include <QScreen>
#include <QStyleFactory>
#include <QTemporaryDir>
#include <QtTest/QtTest>

#include "AreaComboBox.h"
#include "Host.h"
#include "HostManager.h"
#include "MudletApp.h"
#include "MudletInstanceCoordinator.h"
#include "PortableModeTestHelper.h"
#include "SettingsTestHelper.h"
#include "TArea.h"
#include "TLuaInterpreter.h"
#include "TMap.h"
#include "TRoomDB.h"
#include "mudlet.h"

#include "GroupedTest.h"

namespace {
// Pads every list row, as the macOS style does, and counts the row backgrounds drawn
class PaddedRowStyle : public QProxyStyle
{
public:
    static constexpr int scmPadding = 40;
    mutable int mRowBackgrounds = 0;

    QSize sizeFromContents(ContentsType type, const QStyleOption* option, const QSize& size, const QWidget* widget) const override
    {
        QSize result = QProxyStyle::sizeFromContents(type, option, size, widget);
        if (type == CT_ItemViewItem) {
            result.rwidth() += scmPadding;
        }
        return result;
    }

    void drawControl(ControlElement element, const QStyleOption* option, QPainter* painter, const QWidget* widget) const override
    {
        if (element == CE_ItemViewItem) {
            ++mRowBackgrounds;
        }
        QProxyStyle::drawControl(element, option, painter, widget);
    }
};
} // namespace

class AreaComboBoxTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;
    Host* mpHost = nullptr;
    const QString mProfileName = qsl("AreaComboBox-Test");
    int mAlpha = 0;
    int mZeta = 0;
    int mBeta = 0;
    int mGamma = 0;
    int mDelta = 0;

    TRoomDB* roomDB() const { return mpHost->mpMap->mpRoomDB.get(); }

    // Alpha and zeta at the top; beta and Gamma in zeta, delta in beta
    void buildAreas()
    {
        mAlpha = roomDB()->addArea(qsl("Alpha"));
        mZeta = roomDB()->addArea(qsl("zeta"));
        mBeta = roomDB()->addArea(qsl("beta"));
        mGamma = roomDB()->addArea(qsl("Gamma"));
        mDelta = roomDB()->addArea(qsl("delta"));
        QCOMPARE(roomDB()->setAreaParent(mBeta, mZeta), TRoomDB::AreaParentResult::Changed);
        QCOMPARE(roomDB()->setAreaParent(mGamma, mZeta), TRoomDB::AreaParentResult::Changed);
        QCOMPARE(roomDB()->setAreaParent(mDelta, mBeta), TRoomDB::AreaParentResult::Changed);
    }

    static QString delegateOf(const QComboBox& comboBox) { return QString::fromLatin1(comboBox.itemDelegate()->metaObject()->className()); }

    static QStringList listed(const AreaComboBox& comboBox)
    {
        QStringList names;
        for (int row = 0; row < comboBox.count(); ++row) {
            names << comboBox.itemText(row);
        }
        return names;
    }

    // The names the open list shows, folded and filtered rows left out
    static QStringList shown(const AreaComboBox& comboBox)
    {
        auto* pView = qobject_cast<QListView*>(comboBox.view());
        QStringList names;
        for (int row = 0; row < comboBox.count(); ++row) {
            if (!pView->isRowHidden(row)) {
                names << comboBox.itemText(row);
            }
        }
        return names;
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
        TestSettings::deleteProfileDirectory(mProfileName);

        auto* hostManager = HostManager::self();
        QVERIFY2(hostManager->addHost(mProfileName, qsl("23"), QString(), QString()), "failed to create the Host");
        mpHost = hostManager->getHost(mProfileName);
        QVERIFY(mpHost);
    }

    void cleanupTestCase()
    {
        if (mudlet::self()) {
            TestSettings::deleteProfileDirectory(mProfileName);
        }
        mSavedXdg.isNull() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", mSavedXdg);
    }

    void init() { buildAreas(); }

    void cleanup()
    {
        for (const int id : roomDB()->getAreaNamesMap().keys()) {
            if (id > 0) {
                roomDB()->removeArea(id);
            }
        }
    }

    void nestedAreasFollowTheirParentAndEachLevelIsSortedByName()
    {
        AreaComboBox comboBox;
        comboBox.setAreas(*roomDB(), false);

        QCOMPARE(listed(comboBox), (QStringList{qsl("Alpha"), qsl("zeta"), qsl("beta"), qsl("delta"), qsl("Gamma")}));
        QCOMPARE(comboBox.itemData(2, AreaComboBox::scmDepthRole).toInt(), 1);
        QCOMPARE(comboBox.itemData(3, AreaComboBox::scmDepthRole).toInt(), 2);
        QCOMPARE(comboBox.itemData(4, AreaComboBox::scmDepthRole).toInt(), 1);
        QVERIFY(comboBox.isNested());
    }

    void theDefaultAreaIsListedOnlyWhenItIsShown()
    {
        const QString defaultName = roomDB()->getAreaNamesMap().value(-1);
        QVERIFY(!defaultName.isEmpty());
        AreaComboBox comboBox;

        comboBox.setAreas(*roomDB(), false);
        QVERIFY(!listed(comboBox).contains(defaultName));
        comboBox.setAreas(*roomDB(), true);
        QVERIFY(listed(comboBox).contains(defaultName));
    }

    void aMapThatNestsNothingKeepsThePlainList()
    {
        for (const int areaId : {mBeta, mGamma, mDelta}) {
            QCOMPARE(roomDB()->setAreaParent(areaId, std::nullopt), TRoomDB::AreaParentResult::Changed);
        }
        AreaComboBox comboBox;
        comboBox.setAreas(*roomDB(), false);
        comboBox.show();
        comboBox.showPopup();

        QVERIFY(!comboBox.isNested());
        QCOMPARE(shown(comboBox), (QStringList{qsl("Alpha"), qsl("beta"), qsl("delta"), qsl("Gamma"), qsl("zeta")}));
        comboBox.hidePopup();
    }

    void openingTheListOpensOnlyTheBranchOfTheAreaOnShow()
    {
        AreaComboBox comboBox;
        comboBox.setAreas(*roomDB(), false);
        comboBox.show();

        comboBox.setCurrentText(qsl("delta"));
        comboBox.showPopup();
        QCOMPARE(shown(comboBox), (QStringList{qsl("Alpha"), qsl("zeta"), qsl("beta"), qsl("delta"), qsl("Gamma")}));
        comboBox.hidePopup();

        // What was open the last time is not kept
        comboBox.setCurrentText(qsl("Alpha"));
        comboBox.showPopup();
        QCOMPARE(shown(comboBox), (QStringList{qsl("Alpha"), qsl("zeta")}));
        comboBox.hidePopup();
    }

    void clickingTheArrowOpensTheBranchWithoutPickingTheArea()
    {
        AreaComboBox comboBox;
        comboBox.setAreas(*roomDB(), false);
        comboBox.setCurrentText(qsl("Alpha"));
        comboBox.show();
        comboBox.showPopup();
        QVERIFY(comboBox.view()->isVisible());
        QSignalSpy activatedSpy(&comboBox, &QComboBox::activated);

        const QRect zetaRect = comboBox.view()->visualRect(comboBox.model()->index(comboBox.findText(qsl("zeta")), 0));
        const QPoint arrow(zetaRect.left() + AreaComboBox::scmBranchWidth / 2, zetaRect.center().y());
        QTest::mouseClick(comboBox.view()->viewport(), Qt::LeftButton, {}, arrow);

        QVERIFY(comboBox.isAreaExpanded(mZeta));
        QCOMPARE(shown(comboBox), (QStringList{qsl("Alpha"), qsl("zeta"), qsl("beta"), qsl("Gamma")}));
        QCOMPARE(activatedSpy.count(), 0);
        QCOMPARE(comboBox.currentText(), qsl("Alpha"));
        QVERIFY(comboBox.view()->isVisible());
        comboBox.hidePopup();
    }

    void typingFindsAnAreaInAClosedBranchAndOpensIt()
    {
        AreaComboBox comboBox;
        comboBox.setAreas(*roomDB(), false);
        comboBox.setCurrentText(qsl("Alpha"));
        comboBox.show();
        comboBox.showPopup();

        QTest::keyClicks(comboBox.view(), qsl("del"));

        QCOMPARE(comboBox.view()->currentIndex().row(), comboBox.findText(qsl("delta")));
        QVERIFY(comboBox.isAreaExpanded(mZeta));
        QVERIFY(comboBox.isAreaExpanded(mBeta));
        QVERIFY(shown(comboBox).contains(qsl("delta")));
        comboBox.hidePopup();
    }

    void typingOpensEveryClosedBranchAboveTheMatch()
    {
        AreaComboBox comboBox;
        comboBox.setAreas(*roomDB(), false);
        comboBox.setCurrentText(qsl("Alpha"));
        comboBox.show();
        comboBox.showPopup();
        // beta stays open inside zeta when zeta is closed
        comboBox.setAreaExpanded(mZeta, true);
        comboBox.setAreaExpanded(mBeta, true);
        comboBox.setAreaExpanded(mZeta, false);

        QTest::keyClicks(comboBox.view(), qsl("del"));

        QCOMPARE(comboBox.view()->currentIndex().row(), comboBox.findText(qsl("delta")));
        QVERIFY(comboBox.isAreaExpanded(mZeta));
        QVERIFY(shown(comboBox).contains(qsl("delta")));
        comboBox.hidePopup();
    }

    void aSpaceContinuesASearchForSeveralWords()
    {
        for (const QString& name : {qsl("Dark Forest North"), qsl("Dark Forest South")}) {
            QCOMPARE(roomDB()->setAreaParent(roomDB()->addArea(name), mGamma), TRoomDB::AreaParentResult::Changed);
        }
        AreaComboBox comboBox;
        comboBox.setAreas(*roomDB(), false);
        comboBox.setCurrentText(qsl("Alpha"));
        comboBox.show();
        comboBox.showPopup();

        QTest::keyClicks(comboBox.view(), qsl("dark forest s"));

        QCOMPARE(comboBox.view()->currentIndex().row(), comboBox.findText(qsl("Dark Forest South")));
        comboBox.hidePopup();
    }

    void typingFindsANameThatHasTheTextInsideWhenNoneStartsWithIt()
    {
        AreaComboBox comboBox;
        comboBox.setAreas(*roomDB(), false);
        comboBox.setCurrentText(qsl("Alpha"));
        comboBox.show();
        comboBox.showPopup();

        QTest::keyClicks(comboBox.view(), qsl("amm"));

        QCOMPARE(comboBox.view()->currentIndex().row(), comboBox.findText(qsl("Gamma")));
        QVERIFY(comboBox.isAreaExpanded(mZeta));
        comboBox.hidePopup();
    }

    void theArrowKeysMoveThroughTheTree()
    {
        AreaComboBox comboBox;
        comboBox.setAreas(*roomDB(), false);
        comboBox.setCurrentText(qsl("zeta"));
        comboBox.show();
        comboBox.showPopup();
        const auto currentName = [&comboBox]() {
            return comboBox.itemText(comboBox.view()->currentIndex().row());
        };
        QCOMPARE(currentName(), qsl("zeta"));
        // Opening on zeta opens nothing, as zeta is at the top level
        QVERIFY(!comboBox.isAreaExpanded(mZeta));

        QTest::keyClick(comboBox.view(), Qt::Key_Right);
        QVERIFY(comboBox.isAreaExpanded(mZeta));
        QCOMPARE(currentName(), qsl("zeta"));

        QTest::keyClick(comboBox.view(), Qt::Key_Right);
        QCOMPARE(currentName(), qsl("beta"));

        // beta is closed, so left moves out to its parent
        QTest::keyClick(comboBox.view(), Qt::Key_Left);
        QCOMPARE(currentName(), qsl("zeta"));

        QTest::keyClick(comboBox.view(), Qt::Key_Left);
        QVERIFY(!comboBox.isAreaExpanded(mZeta));
        QCOMPARE(shown(comboBox), (QStringList{qsl("Alpha"), qsl("zeta")}));
        QVERIFY(comboBox.view()->isVisible());
        comboBox.hidePopup();
    }

    void theListIsWiderThanTheBoxWhenTheNamesNeedItAndKeepsItsWidth()
    {
        const int longId = roomDB()->addArea(qsl("A rather long name for an area nested deep down"));
        QCOMPARE(roomDB()->setAreaParent(longId, mDelta), TRoomDB::AreaParentResult::Changed);
        AreaComboBox comboBox;
        comboBox.setAreas(*roomDB(), false);
        comboBox.setFixedWidth(80);
        comboBox.setCurrentText(qsl("Alpha"));
        comboBox.show();
        comboBox.showPopup();
        QWidget* pList = comboBox.view()->parentWidget();
        QVERIFY(pList);

        const int openedWidth = pList->width();
        QVERIFY2(openedWidth > comboBox.width(), qPrintable(qsl("list %1, box %2").arg(openedWidth).arg(comboBox.width())));
        QCOMPARE(openedWidth, std::min(comboBox.popupWidthHint(), pList->screen()->availableGeometry().width()));

        comboBox.setAreaExpanded(mZeta, true);
        comboBox.setAreaExpanded(mBeta, true);
        QCOMPARE(pList->width(), openedWidth);
        comboBox.hidePopup();
    }

    void theListGrowsAndShrinksWithTheBranchesItOpensAndCloses()
    {
        AreaComboBox comboBox;
        comboBox.setAreas(*roomDB(), false);
        comboBox.setCurrentText(qsl("Alpha"));
        comboBox.show();
        comboBox.showPopup();
        QWidget* pList = comboBox.view()->parentWidget();
        QVERIFY(pList);
        const int closedHeight = pList->height();
        const int rowHeight = comboBox.view()->sizeHintForRow(0);
        QVERIFY(rowHeight > 0);

        // zeta's two children, beta and Gamma, come into sight
        comboBox.setAreaExpanded(mZeta, true);
        QCOMPARE(pList->height(), closedHeight + 2 * rowHeight);

        comboBox.setAreaExpanded(mZeta, false);
        QCOMPARE(pList->height(), closedHeight);
        comboBox.hidePopup();
    }

    void theBoxShowsThePathOfTheAreaOnShowAndKeepsItsName()
    {
        AreaComboBox comboBox;
        comboBox.setAreas(*roomDB(), false);
        comboBox.setFixedWidth(600);
        comboBox.setCurrentText(qsl("delta"));

        const QString path = qsl("zeta › beta › delta");
        QCOMPARE(comboBox.displayedText(), path);
        QCOMPARE(comboBox.toolTip(), path);
        QCOMPARE(comboBox.currentText(), qsl("delta"));

        // An area at the top level has no path to show
        comboBox.setCurrentText(qsl("Alpha"));
        QCOMPARE(comboBox.displayedText(), qsl("Alpha"));
        QVERIFY(comboBox.toolTip().isEmpty());
    }

    // Either the whole path or the name alone, with "… › " in front as the sign that it is nested; a name too long
    // even for that is cut at its end, as its start is what tells it from the others
    void aPathThatDoesNotFitShowsTheNameAfterAnEllipsis()
    {
        AreaComboBox comboBox;
        comboBox.setAreas(*roomDB(), false);
        comboBox.setCurrentText(qsl("delta"));
        const QFontMetrics metrics = comboBox.fontMetrics();
        const QString prefix = qsl("… › ");
        // Room for all but the outermost area: still only the name
        comboBox.setFixedWidth(comboBox.width() - comboBox.displayedTextWidth() + metrics.horizontalAdvance(qsl("… › beta › delta")) + 2);

        QCOMPARE(comboBox.displayedText(), qsl("… › delta"));
        QCOMPARE(comboBox.toolTip(), qsl("zeta › beta › delta"));

        comboBox.setFixedWidth(comboBox.width() - comboBox.displayedTextWidth() + metrics.horizontalAdvance(qsl("… › delta")) - 1);
        const int available = comboBox.displayedTextWidth();
        QCOMPARE(comboBox.displayedText(), prefix + metrics.elidedText(qsl("delta"), Qt::ElideRight, available - metrics.horizontalAdvance(prefix)));
        QVERIFY(comboBox.displayedText().startsWith(qsl("… › d")));
    }

    void aTopLevelNameTooLongIsCutAtItsEnd()
    {
        const QString name = qsl("A rather long name at the top level");
        roomDB()->addArea(name);
        AreaComboBox comboBox;
        comboBox.setAreas(*roomDB(), false);
        comboBox.setCurrentText(name);
        comboBox.setFixedWidth(comboBox.width() - comboBox.displayedTextWidth() + comboBox.fontMetrics().horizontalAdvance(qsl("A rather long")));

        QCOMPARE(comboBox.displayedText(), comboBox.fontMetrics().elidedText(name, Qt::ElideRight, comboBox.displayedTextWidth()));
        QVERIFY(comboBox.displayedText().startsWith(qsl("A rather")));
    }

    void aNameWithTheSeparatorInItIsNotTakenForAPath()
    {
        const QString name = qsl("North › Gate");
        QCOMPARE(roomDB()->setAreaParent(roomDB()->addArea(name), mZeta), TRoomDB::AreaParentResult::Changed);
        AreaComboBox comboBox;
        comboBox.setAreas(*roomDB(), false);
        comboBox.setCurrentText(name);
        const QFontMetrics metrics = comboBox.fontMetrics();
        const QString prefix = qsl("… › ");
        // Too narrow for "… › " and the name as a whole
        comboBox.setFixedWidth(comboBox.width() - comboBox.displayedTextWidth() + metrics.horizontalAdvance(prefix + name) - 1);
        const int available = comboBox.displayedTextWidth();

        QCOMPARE(comboBox.displayedText(), prefix + metrics.elidedText(name, Qt::ElideRight, available - metrics.horizontalAdvance(prefix)));
        QVERIFY(comboBox.displayedText().startsWith(qsl("… › North")));
    }

    void theTooltipFollowsTheNesting()
    {
        AreaComboBox comboBox;
        comboBox.setAreas(*roomDB(), false);
        comboBox.setCurrentText(qsl("beta"));
        QCOMPARE(comboBox.toolTip(), qsl("zeta › beta"));

        QCOMPARE(roomDB()->setAreaParent(mBeta, std::nullopt), TRoomDB::AreaParentResult::Changed);
        comboBox.setAreas(*roomDB(), false);
        comboBox.setCurrentText(qsl("beta"));
        QVERIFY(comboBox.toolTip().isEmpty());
    }

    void aLongNestedListShowsTwentyRowsAtTheBoxWithTheAreaOnShowInView()
    {
        QList<int> ids;
        for (int number = 1; number <= 300; ++number) {
            ids << roomDB()->addArea(qsl("Region %1").arg(number, 3, 10, QLatin1Char('0')));
        }
        // The last region holds the first five, so its branch is far down the list
        for (int child = 0; child < 5; ++child) {
            QCOMPARE(roomDB()->setAreaParent(ids.at(child), ids.constLast()), TRoomDB::AreaParentResult::Changed);
        }
        AreaComboBox comboBox;
        comboBox.setAreas(*roomDB(), false);
        comboBox.setCurrentText(qsl("Region 003"));
        comboBox.show();
        comboBox.showPopup();
        QWidget* pList = comboBox.view()->parentWidget();
        QVERIFY(pList);
        const int rowHeight = comboBox.view()->sizeHintForRow(0);
        const int openedHeight = pList->height();
        const QRect box(comboBox.mapToGlobal(QPoint(0, 0)), comboBox.size());
        const auto checkPlacement = [&]() {
            // One rule for the height: the same before and after a branch opens, about twenty rows, less the scroll
            // arrows that some styles show at either end
            QCOMPARE(pList->height(), openedHeight);
            const int rows = comboBox.view()->viewport()->height() / rowHeight;
            QVERIFY2(rows >= AreaComboBox::scmMaxShownRows - 2 && rows <= AreaComboBox::scmMaxShownRows, qPrintable(QString::number(rows)));
            QVERIFY2(pList->geometry().top() == box.bottom() + 1 || pList->geometry().bottom() == box.top() - 1,
                     qPrintable(qsl("list %1..%2, box %3..%4").arg(pList->geometry().top()).arg(pList->geometry().bottom()).arg(box.top()).arg(box.bottom())));
            QVERIFY(comboBox.view()->viewport()->rect().contains(comboBox.view()->visualRect(comboBox.view()->currentIndex())));
        };
        checkPlacement();

        comboBox.setAreaExpanded(ids.at(250), true);
        comboBox.setAreaExpanded(ids.constLast(), false);
        checkPlacement();
        comboBox.hidePopup();
    }

    void clickingABranchArrowLeavesItsRowWhereItWas_data()
    {
        QTest::addColumn<bool>("hovered");
        // The list makes the row under the mouse its current one
        QTest::newRow("hovered") << true;
        QTest::newRow("not hovered") << false;
    }

    void clickingABranchArrowLeavesItsRowWhereItWas()
    {
        QFETCH(bool, hovered);
        QList<int> ids;
        for (int number = 1; number <= 300; ++number) {
            ids << roomDB()->addArea(qsl("Region %1").arg(number, 3, 10, QLatin1Char('0')));
        }
        // A branch far below the area on show
        for (int child = 0; child < 5; ++child) {
            QCOMPARE(roomDB()->setAreaParent(ids.at(child), ids.at(200)), TRoomDB::AreaParentResult::Changed);
        }
        AreaComboBox comboBox;
        comboBox.setAreas(*roomDB(), false);
        comboBox.setCurrentText(qsl("Region 050"));
        comboBox.show();
        comboBox.showPopup();
        QAbstractItemView* pView = comboBox.view();
        const QModelIndex branch = comboBox.model()->index(comboBox.findText(qsl("Region 201")), 0);
        pView->scrollTo(branch, QAbstractItemView::PositionAtTop);
        if (hovered) {
            QTest::mouseMove(pView->viewport(), pView->visualRect(branch).center());
            QCOMPARE(pView->currentIndex(), branch);
        }
        const QRect before = pView->visualRect(branch);
        QVERIFY(pView->viewport()->rect().contains(before));

        QTest::mouseClick(pView->viewport(), Qt::LeftButton, {}, QPoint(before.left() + AreaComboBox::scmBranchWidth / 2, before.center().y()));

        QVERIFY(comboBox.isAreaExpanded(ids.at(200)));
        QCOMPARE(pView->visualRect(branch).top(), before.top());
        comboBox.hidePopup();
    }

    void theWidenedListFitsTheLongestNameWhateverTheStylePadsARowWith()
    {
        PaddedRowStyle style;
        const int longId = roomDB()->addArea(qsl("The Great Underground Caverns of the Forgotten Dwarven Kingdom"));
        QCOMPARE(roomDB()->setAreaParent(longId, mDelta), TRoomDB::AreaParentResult::Changed);
        AreaComboBox comboBox;
        comboBox.view()->setStyle(&style);
        comboBox.setAreas(*roomDB(), false);
        comboBox.setFixedWidth(80);
        comboBox.setCurrentText(qsl("Alpha"));
        comboBox.show();
        comboBox.showPopup();

        QStyleOptionViewItem option;
        option.initFrom(comboBox.view());
        option.widget = comboBox.view();
        const QModelIndex longest = comboBox.model()->index(comboBox.findText(qsl("The Great Underground Caverns of the Forgotten Dwarven Kingdom")), 0);
        const int needed = comboBox.itemDelegate()->sizeHint(option, longest).width();
        const int room = comboBox.view()->viewport()->width();
        QVERIFY2(needed <= room, qPrintable(qsl("row needs %1, list has %2").arg(needed).arg(room)));
        comboBox.hidePopup();
    }

    void theSelectedRowGetsOneBackground()
    {
        PaddedRowStyle style;
        AreaComboBox comboBox;
        comboBox.view()->setStyle(&style);
        comboBox.setAreas(*roomDB(), false);
        QStyleOptionViewItem option;
        option.initFrom(comboBox.view());
        option.widget = comboBox.view();
        option.rect = QRect(0, 0, 200, 20);
        option.state |= QStyle::State_Selected;
        QImage image(option.rect.size(), QImage::Format_ARGB32);
        QPainter painter(&image);

        comboBox.itemDelegate()->paint(&painter, option, comboBox.model()->index(comboBox.findText(qsl("beta")), 0));
        QCOMPARE(style.mRowBackgrounds, 1);
    }

    void anAreaLoopFromAMapFileStillListsEveryAreaOnce()
    {
        // setAreaParent() refuses this, so only a map file can bring it
        roomDB()->getArea(mAlpha)->zoneAreaRef = mGamma;
        roomDB()->getArea(mGamma)->zoneAreaRef = mAlpha;
        AreaComboBox comboBox;
        comboBox.setAreas(*roomDB(), false);

        QStringList names = listed(comboBox);
        names.sort(Qt::CaseInsensitive);
        QCOMPARE(names, (QStringList{qsl("Alpha"), qsl("beta"), qsl("delta"), qsl("Gamma"), qsl("zeta")}));
    }

    void nestingFromLuaRefreshesTheAreaSelectors()
    {
        QSignalSpy areaListSpy(mpHost->mpMap.data(), &TMap::signal_areaListChanged);

        QVERIFY(mpHost->getLuaInterpreter()->compileAndExecuteScript(qsl("setAreaParent(%1, %2)").arg(mAlpha).arg(mZeta)));
        QCoreApplication::processEvents();
        QCOMPARE(areaListSpy.count(), 1);

        // Nothing changes, so nothing is redrawn
        QVERIFY(mpHost->getLuaInterpreter()->compileAndExecuteScript(qsl("setAreaParent(%1, %2)").arg(mAlpha).arg(mZeta)));
        QCoreApplication::processEvents();
        QCOMPARE(areaListSpy.count(), 1);
    }

    // Rebuilt once a script has run rather than on every call: on a large map, one rebuild a call froze the client
    void aScriptThatNestsManyAreasRefreshesTheAreaSelectorsOnce()
    {
        QSignalSpy areaListSpy(mpHost->mpMap.data(), &TMap::signal_areaListChanged);

        QVERIFY(mpHost->getLuaInterpreter()->compileAndExecuteScript(qsl("local parent = addAreaName('Batch') for i = 1, 50 do setAreaParent(addAreaName('Batch ' .. i), parent) end")));
        QCoreApplication::processEvents();

        QCOMPARE(areaListSpy.count(), 1);
    }

    void aMapThatNestsNothingKeepsTheStylesOwnRows_data()
    {
        QTest::addColumn<QString>("styleName");
        // Fusion lists the areas as a menu, Windows as a plain list
        QTest::newRow("Fusion") << qsl("Fusion");
        QTest::newRow("Windows") << qsl("Windows");
    }

    void aMapThatNestsNothingKeepsTheStylesOwnRows()
    {
        QFETCH(QString, styleName);
        for (const int areaId : {mBeta, mGamma, mDelta}) {
            QCOMPARE(roomDB()->setAreaParent(areaId, std::nullopt), TRoomDB::AreaParentResult::Changed);
        }
        const std::unique_ptr<QStyle> style(QStyleFactory::create(styleName));
        QVERIFY(style);
        AreaComboBox comboBox;
        comboBox.setStyle(style.get());
        comboBox.setAreas(*roomDB(), false);
        QComboBox plain;
        plain.setStyle(style.get());
        plain.addItems(listed(comboBox));

        QCOMPARE(delegateOf(comboBox), delegateOf(plain));
        QCOMPARE(comboBox.view()->sizeHintForRow(0), plain.view()->sizeHintForRow(0));
    }

    void theTreeRowsComeAndGoWithTheNestingInTheStyleOfTheDay()
    {
        const std::unique_ptr<QStyle> fusion(QStyleFactory::create(qsl("Fusion")));
        const std::unique_ptr<QStyle> windows(QStyleFactory::create(qsl("Windows")));
        AreaComboBox comboBox;
        comboBox.setStyle(fusion.get());
        comboBox.setAreas(*roomDB(), false);
        QComboBox plain;
        plain.setStyle(fusion.get());
        QVERIFY(comboBox.isNested());
        QVERIFY(delegateOf(comboBox) != delegateOf(plain));

        comboBox.setStyle(windows.get());
        plain.setStyle(windows.get());
        for (const int areaId : {mBeta, mGamma, mDelta}) {
            QCOMPARE(roomDB()->setAreaParent(areaId, std::nullopt), TRoomDB::AreaParentResult::Changed);
        }
        comboBox.setAreas(*roomDB(), false);
        QVERIFY(!comboBox.isNested());
        QCOMPARE(delegateOf(comboBox), delegateOf(plain));

        QCOMPARE(roomDB()->setAreaParent(mBeta, mZeta), TRoomDB::AreaParentResult::Changed);
        comboBox.setAreas(*roomDB(), false);
        QVERIFY(delegateOf(comboBox) != delegateOf(plain));
    }
};

#include "AreaComboBoxTest.moc"
MUDLET_GROUPED_TEST_MAIN(AreaComboBoxTest)

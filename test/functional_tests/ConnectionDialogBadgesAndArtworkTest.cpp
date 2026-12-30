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
 * Guards Proposal #02 (muted theme-aware monogram badges with WCAG AA >= 4.5:1
 * contrast) and Proposal #03 (aspect-safe center-cropped banner thumbnails,
 * 1px hairline border framing, explicit plain-text labels, and full-width
 * inspector banner preview).
 *
 * Run with: ctest -R ConnectionDialogBadgesAndArtworkTest -V
 */

#include "ChipRow.h"
#include "HostManager.h"
#include "MudletApp.h"
#include "PixelTestHelper.h"
#include "ProfileSessionTestHelper.h"
#include "TCommandPalette.h"
#include "TGameDetails.h"
#include "dlgConnectionProfiles.h"
#include "mudlet.h"
#include "uiDesign.h"

#include <QtTest/QtTest>

#include <QCheckBox>
#include <QColor>
#include <QFontDatabase>
#include <QComboBox>
#include <QDateTime>
#include <QDir>
#include <QDragEnterEvent>
#include <QDragLeaveEvent>
#include <QFileInfo>
#include <QFrame>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMimeData>
#include <QPainter>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QProcess>
#include <QProcessEnvironment>
#include <QPushButton>
#include <QSet>
#include <QSettings>
#include <QShortcut>
#include <QSpinBox>
#include <QSplitter>
#include <QTabBar>
#include <QTcpServer>
#include <QTemporaryDir>
#include <QToolBar>
#include <QToolButton>
#include <QToolTip>
#include <QUrl>

#include <zip.h>

#include "GroupedTest.h"

class ConnectionDialogBadgesAndArtworkTest : public QObject
{
    Q_OBJECT

private:
    TestProfile::Session mSession;
    const QString mProfile = qsl("Aardwolf - Main");

    dlgConnectionProfiles* dialog() const { return mudlet::self()->mpConnectionDialog.data(); }

private slots:
    void initTestCase()
    {
        if (TestProfile::Session::configCannotBeRedirected()) {
            QSKIP(TestProfile::Session::configCannotBeRedirectedReason());
        }

        QVERIFY2(mSession.startMudlet({mProfile}), qPrintable(mSession.why()));
        mudlet::self()->startAutoLogin({});
        QVERIFY(QTest::qWaitFor(
                []() {
                    return mudlet::self()->mpConnectionDialog && mudlet::self()->mpConnectionDialog->isVisible();
                },
                5000));
    }

    void cleanupTestCase() { mSession.stop(); }

    void test_monogramExtraction()
    {
        QCOMPARE(dlgConnectionProfiles::monogramForProfile(qsl("DarkMists")), qsl("DM"));
        QCOMPARE(dlgConnectionProfiles::monogramForProfile(qsl("Aardwolf")), qsl("AA"));
        QCOMPARE(dlgConnectionProfiles::monogramForProfile(qsl("Reinos de Leyenda")), qsl("RD"));
        QCOMPARE(dlgConnectionProfiles::monogramForProfile(qsl("3Kingdoms")), qsl("3K"));
        QCOMPARE(dlgConnectionProfiles::monogramForProfile(qsl("Achaea - Main")), qsl("AM"));
        QCOMPARE(dlgConnectionProfiles::monogramForProfile(qsl("StickMUD")), qsl("SM"));
        QCOMPARE(dlgConnectionProfiles::monogramForProfile(qsl("   ")), qsl("?"));
    }

    void test_allMonogramBadgesMeetWcagAaInBothAppearances()
    {
        const QStringList sampleNames{qsl("Aardwolf"),       qsl("DarkMists Alt"), qsl("Achaea - Main"), qsl("Federation 2"), qsl("StickMUD"),  qsl("Mapper Lab"), qsl("Reinos de Leyenda"),
                                      qsl("Carrion Fields"), qsl("Avalon.de"),     qsl("MorgenGrauen"),  qsl("ClamberMUD"),   qsl("Fablerift"), qsl("Alpha"),      qsl("Beta"),
                                      qsl("Gamma"),          qsl("Delta"),         qsl("Epsilon"),       qsl("Zeta"),         qsl("Eta"),       qsl("Theta")};

        // Include the historic worst-case neon custom colors that failed HSL lightness() > 127
        const QList<std::optional<QColor>> customColors{std::nullopt,
                                                        QColor(0x00, 0x00, 0xff),
                                                        QColor(0xff, 0x00, 0x00),
                                                        QColor(0x00, 0xff, 0x00),
                                                        QColor(0xff, 0xff, 0x00),
                                                        QColor(0x00, 0xff, 0xff),
                                                        QColor(0xff, 0x00, 0xff),
                                                        QColor(0x00, 0x00, 0x00),
                                                        QColor(0xff, 0xff, 0xff),
                                                        QColor(0x80, 0x80, 0x80)};

        const bool wasDark = MudletApp::darkMode();
        for (const auto appearance : {enums::Appearance::dark, enums::Appearance::light}) {
            TestPixels::setAppearanceAndWait(appearance);
            const uiDesign::ThemeTokens tokens = uiDesign::themeTokens();
            for (const QString& name : sampleNames) {
                for (const auto& custom : customColors) {
                    const QColor bg = dlgConnectionProfiles::badgeBackgroundFor(name, custom, tokens);
                    const QColor fg = dlgConnectionProfiles::badgeForegroundFor(bg, custom, tokens);
                    const qreal ratio = uiDesign::contrastRatio(bg, fg);
                    QVERIFY2(ratio >= uiDesign::scmTextMinimumRatio,
                             qPrintable(qsl("Badge for '%1' failed WCAG AA (%2:1 < 4.5:1) with bg=%3 fg=%4").arg(name, QString::number(ratio, 'f', 2), bg.name(), fg.name())));
                }
            }
        }
        TestPixels::setAppearanceAndWait(wasDark ? enums::Appearance::dark : enums::Appearance::light);
    }

    void test_framedBannerCenterCropsNonFourToOneArtworkWithHairlineBorder()
    {
        // Build a 160x160 square source image: top/bottom quarters are bright blue,
        // middle horizontal band (y in [40, 120)) is bright green.
        // Center-cropping to 120x30 (4:1) keeps ONLY the middle band (y in [60, 100)),
        // whereas Qt::IgnoreAspectRatio would squash all three bands into 30px height.
        QImage source(160, 160, QImage::Format_ARGB32);
        const QColor outerBand(0x10, 0x30, 0xc0);
        const QColor centerBand(0x20, 0xb0, 0x40);
        source.fill(outerBand);
        for (int y = 40; y < 120; ++y) {
            for (int x = 0; x < 160; ++x) {
                source.setPixelColor(x, y, centerBand);
            }
        }

        const uiDesign::ThemeTokens tokens = uiDesign::themeTokens();
        const QImage framed = dlgConnectionProfiles::framedBannerPixmap(QPixmap::fromImage(source), QSize(120, 30), 1.0, tokens.border).toImage().convertToFormat(QImage::Format_ARGB32);
        QCOMPARE(framed.size(), QSize(120, 30));

        // Rounded corner stays transparent
        QCOMPARE(QColor::fromRgba(framed.pixel(0, 0)).alpha(), 0);

        // Top interior pixel (y=2, away from 1px border) must come from centerBand, not squashed outerBand
        const QColor topInterior = framed.pixelColor(60, 2);
        QVERIFY2(TestPixels::distance(topInterior, centerBand) < 12,
                 qPrintable(qsl("Expected center-cropped middle band %1 at y=2, got %2 (image was stretched)").arg(centerBand.name(), topInterior.name())));

        // 1px hairline border drawn along top edge midpoint in tokens.border
        const QColor topEdge = framed.pixelColor(60, 0);
        QVERIFY2(TestPixels::distance(topEdge, tokens.border) <= 24, qPrintable(qsl("Expected 1px border hairline %1 at (60, 0), got %2").arg(tokens.border.name(), topEdge.name())));
    }

    void test_catalogItemsCarryExplicitTextAndShowInspectorBanner()
    {
        auto* pDialog = dialog();
        QVERIFY(pDialog);
        auto* pTabs = pDialog->findChild<QTabBar*>(qsl("gamesTabBar"));
        QVERIFY(pTabs);
        pTabs->setCurrentIndex(1);
        QCoreApplication::processEvents();

        auto* pList = pDialog->listWidget_profiles;
        QVERIFY(pList->count() > 10);

        // Every catalog game carries explicit plain text in Qt::DisplayRole
        const auto items = pDialog->findData(*pList, qsl("Achaea"), dlgConnectionProfiles::csmNameRole);
        QVERIFY(!items.isEmpty());
        QCOMPARE(items.first()->text(), qsl("Achaea"));
        QVERIFY(!items.first()->data(dlgConnectionProfiles::csmIconPathRole).toString().isEmpty());

        pList->setCurrentItem(items.first());
        QCoreApplication::processEvents();

        auto* pBanner = pDialog->findChild<QLabel*>(qsl("connectionInspectorBanner"));
        QVERIFY2(pBanner, "Inspector banner header label is missing");
        QVERIFY2(pBanner->isVisible(), "Selecting a catalog game with artwork did not display the inspector banner");
        QVERIFY2(!pBanner->pixmap(Qt::ReturnByValue).isNull(), "Inspector banner has no pixmap");

        // Widening the dialog to ultra-wide (1800px) must keep 120x30 game artwork crisp and uncropped
        // over an edge-matched backdrop rather than zoom-cropping into an 11:1 sliver.
        const QSize origSize = pDialog->size();
        const auto lotjItems = pDialog->findData(*pList, qsl("Legends of the Jedi"), dlgConnectionProfiles::csmNameRole);
        if (!lotjItems.isEmpty()) {
            pDialog->resize(1800, 900);
            pList->setCurrentItem(lotjItems.first());
            QCoreApplication::processEvents();
            const QImage wideImg = pBanner->pixmap(Qt::ReturnByValue).toImage().convertToFormat(QImage::Format_ARGB32);
            QVERIFY(!wideImg.isNull());
            QVERIFY(wideImg.width() > 400);
            // The outer left/right wings must hold the smooth dark edge backdrop (not zoomed-in text cut off at x=4)
            const QColor leftWing = wideImg.pixelColor(16, wideImg.height() / 2);
            const QColor rightWing = wideImg.pixelColor(wideImg.width() - 16, wideImg.height() / 2);
            QVERIFY2(TestPixels::distance(leftWing, rightWing) < 18,
                     qPrintable(qsl("Expected symmetric edge-matched backdrop wings on wide banner (%1 vs %2)").arg(leftWing.name(), rightWing.name())));
            pDialog->resize(origSize);
            QCoreApplication::processEvents();
        }

        // Verify Sort combo fits "Sort: Last played" without truncating the label
        auto* pSort = pDialog->findChild<QComboBox*>(qsl("connectionSortCombo"));
        QVERIFY(pSort);
        QCOMPARE(pSort->sizeAdjustPolicy(), QComboBox::AdjustToContents);

        pTabs->setCurrentIndex(0);
        QCoreApplication::processEvents();
    }

    void test_relativeTimestampFormatting()
    {
        const QDateTime now(QDate(2026, 5, 20), QTime(14, 30, 0));
        QCOMPARE(dlgConnectionProfiles::formatRelativeTimestamp(QDateTime(), now), QString());
        QCOMPARE(dlgConnectionProfiles::formatRelativeTimestamp(now.addSecs(-20), now), qsl("Just now"));
        QCOMPARE(dlgConnectionProfiles::formatRelativeTimestamp(now.addSecs(-14 * 60), now), qsl("14m ago"));
        QCOMPARE(dlgConnectionProfiles::formatRelativeTimestamp(now.addSecs(-3 * 3600), now), qsl("3h ago"));
        QCOMPARE(dlgConnectionProfiles::formatRelativeTimestamp(now.addDays(-1), now), qsl("Yesterday"));
        QCOMPARE(dlgConnectionProfiles::formatRelativeTimestamp(now.addDays(-4), now), qsl("4d ago"));
        QCOMPARE(dlgConnectionProfiles::formatRelativeTimestamp(now.addDays(-14), now), qsl("2w ago"));
        QVERIFY(!dlgConnectionProfiles::formatRelativeTimestamp(now.addDays(-90), now).isEmpty());
    }

    void test_naturalSortingAndPerTabPersistence()
    {
        auto* pDialog = dialog();
        QVERIFY(pDialog);
        auto* pTabs = pDialog->findChild<QTabBar*>(qsl("gamesTabBar"));
        auto* pSort = pDialog->findChild<QComboBox*>(qsl("connectionSortCombo"));
        QVERIFY(pTabs && pSort);

        // Create profiles testing case-insensitive natural numeric collation ("Profile 2" before "Profile 10", "aardvark" before "Zebra")
        const QStringList extras{qsl("Profile 10"), qsl("Profile 2"), qsl("aardvark"), qsl("Zebra")};
        for (const QString& name : extras) {
            QVERIFY(QDir().mkpath(MudletApp::getMudletPath(enums::profileHomePath, name)));
        }

        // Discover games defaults to natural A-Z (3Kingdoms before 3Scapes before Aardwolf before Abandoned Realms)
        pTabs->setCurrentIndex(1);
        QCoreApplication::processEvents();
        QCOMPARE(pSort->currentData().toInt(), static_cast<int>(dlgConnectionProfiles::DiscoverSortMode::NameAsc));

        auto indexOfName = [pDialog](const QString& name) {
            for (int i = 0; i < pDialog->listWidget_profiles->count(); ++i) {
                if (pDialog->listWidget_profiles->item(i)->data(dlgConnectionProfiles::csmNameRole).toString() == name) {
                    return i;
                }
            }
            return -1;
        };
        QVERIFY(indexOfName(qsl("3Kingdoms")) >= 0);
        QVERIFY(indexOfName(qsl("3Kingdoms")) < indexOfName(qsl("Aardwolf")));
        QVERIFY(indexOfName(qsl("Aardwolf")) < indexOfName(qsl("Abandoned Realms")));
        QVERIFY(indexOfName(qsl("Abandoned Realms")) < indexOfName(qsl("Achaea")));

        // Switch Discover sort to TLS-enabled first and verify it persists independently of My profiles
        const int tlsIdx = pSort->findData(static_cast<int>(dlgConnectionProfiles::DiscoverSortMode::TlsFirst));
        QVERIFY(tlsIdx >= 0);
        pSort->setCurrentIndex(tlsIdx);
        QCoreApplication::processEvents();
        QVERIFY(pDialog->listWidget_profiles->item(0)->data(dlgConnectionProfiles::csmTlsRole).toBool());

        // Switch back to My profiles: default is LastPlayed, never-played fallback uses natural collation
        pTabs->setCurrentIndex(0);
        QCoreApplication::processEvents();
        QCOMPARE(pSort->currentData().toInt(), static_cast<int>(dlgConnectionProfiles::MySortMode::LastPlayed));
        QVERIFY(indexOfName(qsl("aardvark")) < indexOfName(qsl("Zebra")));
        QVERIFY(indexOfName(qsl("Profile 2")) < indexOfName(qsl("Profile 10")));

        // Mark Zebra as played most recently -> rises to row 0 under LastPlayed
        auto* pSettings = MudletApp::getQSettings();
        pSettings->beginGroup(qsl("connectionDialogLastPlayed"));
        pSettings->setValue(qsl("Zebra"), QDateTime::currentSecsSinceEpoch());
        pSettings->endGroup();
        pDialog->fillout_form();
        QCoreApplication::processEvents();
        QCOMPARE(pDialog->listWidget_profiles->item(0)->data(dlgConnectionProfiles::csmNameRole).toString(), qsl("Zebra"));

        // Switch back to Discover -> TLS-enabled first is still remembered!
        pTabs->setCurrentIndex(1);
        QCoreApplication::processEvents();
        QCOMPARE(pSort->currentData().toInt(), static_cast<int>(dlgConnectionProfiles::DiscoverSortMode::TlsFirst));

        // Reset Discover sort & clean up test profiles
        pSort->setCurrentIndex(0);
        pTabs->setCurrentIndex(0);
        pSettings->beginGroup(qsl("connectionDialogLastPlayed"));
        pSettings->remove(qsl("Zebra"));
        pSettings->endGroup();
        for (const QString& name : extras) {
            QDir(MudletApp::getMudletPath(enums::profileHomePath, name)).removeRecursively();
        }
        pDialog->fillout_form();
        QCoreApplication::processEvents();
    }

    void test_pinnedProfilesSortFirstReorderAndFilter()
    {
        auto* pDialog = dialog();
        QVERIFY(pDialog);
        auto* pTabs = pDialog->findChild<QTabBar*>(qsl("gamesTabBar"));
        auto* pPinnedChip = pDialog->findChild<QToolButton*>(qsl("connectionPinnedFilterChip"));
        QVERIFY(pTabs && pPinnedChip);

        const QStringList extras{qsl("PinAlpha"), qsl("PinBeta")};
        for (const QString& name : extras) {
            QVERIFY(QDir().mkpath(MudletApp::getMudletPath(enums::profileHomePath, name)));
        }
        pTabs->setCurrentIndex(0);
        pDialog->fillout_form();
        QCoreApplication::processEvents();

        // Pin PinBeta first, then PinAlpha -> PINNED (2) header at row 0, PinBeta at row 1, PinAlpha at row 2
        pDialog->togglePinProfile(qsl("PinBeta"));
        pDialog->togglePinProfile(qsl("PinAlpha"));
        QCoreApplication::processEvents();

        QCOMPARE(pDialog->listWidget_profiles->item(0)->data(dlgConnectionProfiles::csmRowKindRole).toInt(), static_cast<int>(dlgConnectionProfiles::RowKind::SectionHeader));
        QCOMPARE(pDialog->listWidget_profiles->item(1)->data(dlgConnectionProfiles::csmNameRole).toString(), qsl("PinBeta"));
        QCOMPARE(pDialog->listWidget_profiles->item(2)->data(dlgConnectionProfiles::csmNameRole).toString(), qsl("PinAlpha"));
        QCOMPARE(pDialog->listWidget_profiles->item(3)->data(dlgConnectionProfiles::csmRowKindRole).toInt(), static_cast<int>(dlgConnectionProfiles::RowKind::SectionHeader));
        QVERIFY(pPinnedChip->isVisible());

        // Move PinAlpha up -> PinAlpha becomes row 1, PinBeta becomes row 2
        pDialog->movePinnedProfile(qsl("PinAlpha"), -1);
        QCoreApplication::processEvents();
        QCOMPARE(pDialog->listWidget_profiles->item(1)->data(dlgConnectionProfiles::csmNameRole).toString(), qsl("PinAlpha"));
        QCOMPARE(pDialog->listWidget_profiles->item(2)->data(dlgConnectionProfiles::csmNameRole).toString(), qsl("PinBeta"));

        // Toggle Pinned filter chip -> hides unpinned profiles AND hides the RECENT section header
        pPinnedChip->setChecked(true);
        QCoreApplication::processEvents();
        const auto mainItems = pDialog->findData(*pDialog->listWidget_profiles, mProfile, dlgConnectionProfiles::csmNameRole);
        QVERIFY(!mainItems.isEmpty());
        QVERIFY(mainItems.first()->isHidden());
        QVERIFY(!pDialog->listWidget_profiles->item(1)->isHidden());
        QVERIFY(pDialog->listWidget_profiles->item(3)->isHidden());

        // Clean up
        pPinnedChip->setChecked(false);
        pDialog->togglePinProfile(qsl("PinAlpha"));
        pDialog->togglePinProfile(qsl("PinBeta"));
        for (const QString& name : extras) {
            QDir(MudletApp::getMudletPath(enums::profileHomePath, name)).removeRecursively();
        }
        pDialog->fillout_form();
        QCoreApplication::processEvents();
    }

    void test_liveFilterUnicodeEmptyStateAndKeyboardNav()
    {
        auto* pDialog = dialog();
        QVERIFY(pDialog);
        auto* pTabs = pDialog->findChild<QTabBar*>(qsl("gamesTabBar"));
        auto* pSearch = pDialog->findChild<QLineEdit*>(qsl("connectionSearchInput"));
        auto* pCountLabel = pDialog->findChild<QLabel*>(qsl("connectionSearchCountLabel"));
        auto* pEmptyFrame = pDialog->findChild<QFrame*>(qsl("connectionEmptyFilterState"));
        auto* pClearBtn = pDialog->findChild<QPushButton*>(qsl("connectionClearFiltersButton"));
        auto* pCreateBtn = pDialog->findChild<QPushButton*>(qsl("connectionCreateFromSearchButton"));
        QVERIFY(pTabs && pSearch && pCountLabel && pEmptyFrame && pClearBtn && pCreateBtn);

        // Live counts in tab labels
        QVERIFY2(pTabs->tabText(0).contains(qsl("(")), qPrintable(qsl("Expected live count in tab 0: %1").arg(pTabs->tabText(0))));
        QVERIFY2(pTabs->tabText(1).contains(qsl("(")), qPrintable(qsl("Expected live count in tab 1: %1").arg(pTabs->tabText(1))));

        // Discover games: substring search across host & description & Unicode
        pTabs->setCurrentIndex(1);
        QCoreApplication::processEvents();

        pSearch->setText(qsl("achaea.com"));
        QCoreApplication::processEvents();
        QVERIFY(pCountLabel->isVisible());
        const auto achaeaItems = pDialog->findData(*pDialog->listWidget_profiles, qsl("Achaea"), dlgConnectionProfiles::csmNameRole);
        QVERIFY(!achaeaItems.isEmpty() && !achaeaItems.first()->isHidden());
        const auto aardwolfItems = pDialog->findData(*pDialog->listWidget_profiles, qsl("Aardwolf"), dlgConnectionProfiles::csmNameRole);
        QVERIFY(!aardwolfItems.isEmpty() && aardwolfItems.first()->isHidden());

        // Unicode search matches Spanish catalog descriptions (e.g. "Español" / "Leyenda")
        pSearch->setText(qsl("Leyenda"));
        QCoreApplication::processEvents();
        const auto reinosItems = pDialog->findData(*pDialog->listWidget_profiles, qsl("Reinos de Leyenda"), dlgConnectionProfiles::csmNameRole);
        QVERIFY(!reinosItems.isEmpty() && !reinosItems.first()->isHidden());

        // Up/Down inside search input steps through visible rows without leaving the search input
        pSearch->setText(qsl("a"));
        QCoreApplication::processEvents();
        pSearch->setFocus();
        const QString firstSelected = pDialog->listWidget_profiles->currentItem()->data(dlgConnectionProfiles::csmNameRole).toString();
        QTest::keyClick(pSearch, Qt::Key_Down);
        QCoreApplication::processEvents();
        const QString secondSelected = pDialog->listWidget_profiles->currentItem()->data(dlgConnectionProfiles::csmNameRole).toString();
        QVERIFY2(secondSelected != firstSelected, "Key_Down in the search bar did not step selection to the next visible game");

        // Zero matches shows helpful empty state with Clear & Create shortcuts
        pSearch->setText(qsl("NoSuchMudWorld987"));
        QCoreApplication::processEvents();
        QVERIFY2(pEmptyFrame->isVisible(), "Zero-match search did not display the empty-filter state");
        QVERIFY(pClearBtn->isVisible());
        QVERIFY(pCreateBtn->isVisible());
        QVERIFY(pCreateBtn->text().contains(qsl("NoSuchMudWorld987")));

        pClearBtn->click();
        QCoreApplication::processEvents();
        QVERIFY(!pEmptyFrame->isVisible());
        QVERIFY(!pDialog->hasActiveFilters());

        pTabs->setCurrentIndex(0);
        QCoreApplication::processEvents();
    }

    void test_savedCrossRefAndOpenProfileSwitchToTabAndAccessibleText()
    {
        auto* pDialog = dialog();
        QVERIFY(pDialog);
        auto* pTabs = pDialog->findChild<QTabBar*>(qsl("gamesTabBar"));
        auto* pConnectBtn = pDialog->findChild<QPushButton*>(qsl("connectButton"));
        auto* pSavedBanner = pDialog->findChild<QFrame*>(qsl("connectionSavedBanner"));
        auto* pOpenChip = pDialog->findChild<QToolButton*>(qsl("connectionOpenFilterChip"));
        QVERIFY(pTabs && pConnectBtn && pSavedBanner && pOpenChip);

        // Configure mProfile to point to achaea.com:23 so Discover cross-references it under Achaea
        QVERIFY(MudletApp::writeProfileData(mProfile, qsl("url"), qsl("achaea.com")).first);
        QVERIFY(MudletApp::writeProfileData(mProfile, qsl("port"), qsl("23")).first);
        QVERIFY(MudletApp::writeProfileData(mProfile, qsl("login"), qsl("Kaelen")).first);

        pTabs->setCurrentIndex(1);
        pDialog->fillout_form();
        QCoreApplication::processEvents();

        // Achaea in Discover shows savedCount == 1 and displays the Jump to my profiles banner
        const auto achaeaItems = pDialog->findData(*pDialog->listWidget_profiles, qsl("Achaea"), dlgConnectionProfiles::csmNameRole);
        QVERIFY(!achaeaItems.isEmpty());
        QCOMPARE(achaeaItems.first()->data(dlgConnectionProfiles::csmSavedCountRole).toInt(), 1);
        pDialog->listWidget_profiles->setCurrentItem(achaeaItems.first());
        QCoreApplication::processEvents();
        QVERIFY2(pSavedBanner->isVisible(), "Saved cross-reference banner did not show for a Discover game with an existing profile");

        // Unsaved Discover game labels Connect button as "Add & Connect"
        const auto aardwolfItems = pDialog->findData(*pDialog->listWidget_profiles, qsl("Aardwolf"), dlgConnectionProfiles::csmNameRole);
        QVERIFY(!aardwolfItems.isEmpty());
        pDialog->listWidget_profiles->setCurrentItem(aardwolfItems.first());
        QCoreApplication::processEvents();
        QCOMPARE(pConnectBtn->text(), qsl("Add & Connect"));

        // Mark mProfile as currently open -> My profiles shows Open chip, rich AccessibleTextRole, and active "Switch to tab" button
        QVERIFY(HostManager::self()->addHost(mProfile, QString(), QString(), QString()));
        pTabs->setCurrentIndex(0);
        pDialog->fillout_form();
        QCoreApplication::processEvents();

        QVERIFY2(pOpenChip->isVisible(), "Open filter chip did not appear when a profile is running");
        const auto openItems = pDialog->findData(*pDialog->listWidget_profiles, mProfile, dlgConnectionProfiles::csmNameRole);
        QVERIFY(!openItems.isEmpty());
        const QString spoken = openItems.first()->data(Qt::AccessibleTextRole).toString();
        QVERIFY2(spoken.contains(mProfile) && spoken.contains(qsl("currently open")) && spoken.contains(qsl("achaea.com")) && spoken.contains(qsl("Kaelen")),
                 qPrintable(qsl("Accessible text missing rich metadata: %1").arg(spoken)));

        pDialog->listWidget_profiles->setCurrentItem(openItems.first());
        QCoreApplication::processEvents();
        QVERIFY2(pConnectBtn->isEnabled(), "Connect button should stay enabled as 'Switch to tab' for an open profile");
        QCOMPARE(pConnectBtn->text(), qsl("Switch to tab"));

        HostManager::self()->deleteHost(mProfile);
        pDialog->fillout_form();
        QCoreApplication::processEvents();
    }

    void test_collapsibleServerGroupingMergesAlternateHostsAndAutoExpandsOnSearch()
    {
        auto* pDialog = dialog();
        QVERIFY(pDialog);
        auto* pTabs = pDialog->findChild<QTabBar*>(qsl("gamesTabBar"));
        auto* pGroupChip = pDialog->findChild<QToolButton*>(qsl("connectionGroupByServerChip"));
        auto* pSearch = pDialog->findChild<QLineEdit*>(qsl("connectionSearchInput"));
        QVERIFY(pTabs && pGroupChip && pSearch);

        // Two MorgenGrauen alts using different alternate hostnames (mg.mud.de & mud.morgengrauen.info),
        // three Coffeemud profiles spanning ports 23, 2323, and blank,
        // two Sundering Shadows alts sharing a prefix across ports 8080 and 4016,
        // two loopback servers on distinct ports (must stay ungrouped),
        // and two no-URL profiles (must stay ungrouped).
        const QString alt1 = qsl("MG-Warrior");
        const QString alt2 = qsl("MG-Mage");
        const QString cmMaster = qsl("Coffeemud");
        const QString cmAlt1 = qsl("cfm.Arty");
        const QString cmAlt2 = qsl("CM Aello");
        const QString ssAlt1 = qsl("Sundering Shadows Cleric");
        const QString ssAlt2 = qsl("Sundering Shadows Mage");
        const QString apoc1 = qsl("Apoc6");
        const QString apoc2 = qsl("Apoc6 Cleric");
        const QString apocHost = qsl("Apocalypse6.com");
        const QString leuNamed = qsl("Lumen Et Umbra");
        const QString leuHost = qsl("new-leu.leu.it");
        const QString local1 = qsl("LocalTest4000");
        const QString local2 = qsl("LocalTest4242");
        const QString offline1 = qsl("OfflineSoloOne");
        const QString offline2 = qsl("OfflineSoloTwo");
        const QStringList created{alt1, alt2, cmMaster, cmAlt1, cmAlt2, ssAlt1, ssAlt2, apoc1, apoc2, apocHost, leuNamed, leuHost, local1, local2, offline1, offline2};
        const auto cleanup = qScopeGuard([&]() {
            MudletApp::getQSettings()->remove(qsl("connectionDialogExpandedServers"));
            MudletApp::getQSettings()->remove(qsl("connectionDialogGroupByServer"));
            for (const QString& name : created) {
                QDir(MudletApp::getMudletPath(enums::profileHomePath, name)).removeRecursively();
            }
            pDialog->clearAllFilters();
            pDialog->fillout_form();
            QCoreApplication::processEvents();
        });

        for (const QString& name : created) {
            QVERIFY(QDir().mkpath(MudletApp::getMudletPath(enums::profileHomePath, name)));
        }
        QVERIFY(MudletApp::writeProfileData(alt1, qsl("url"), qsl("mg.mud.de")).first);
        QVERIFY(MudletApp::writeProfileData(alt1, qsl("port"), qsl("4712")).first);
        QVERIFY(MudletApp::writeProfileData(alt1, qsl("login"), qsl("Balthazar")).first);
        QVERIFY(MudletApp::writeProfileData(alt2, qsl("url"), qsl("mud.morgengrauen.info")).first);
        QVERIFY(MudletApp::writeProfileData(alt2, qsl("port"), qsl("4712")).first);
        QVERIFY(MudletApp::writeProfileData(alt2, qsl("login"), qsl("Elara")).first);

        QVERIFY(MudletApp::writeProfileData(cmMaster, qsl("url"), qsl("coffeemud.net")).first);
        QVERIFY(MudletApp::writeProfileData(cmAlt1, qsl("url"), qsl("coffeemud.net")).first);
        QVERIFY(MudletApp::writeProfileData(cmAlt1, qsl("port"), qsl("23")).first);
        QVERIFY(MudletApp::writeProfileData(cmAlt2, qsl("url"), qsl("coffeemud.net")).first);
        QVERIFY(MudletApp::writeProfileData(cmAlt2, qsl("port"), qsl("2323")).first);

        QVERIFY(MudletApp::writeProfileData(ssAlt1, qsl("url"), qsl("sunderingshadows.com")).first);
        QVERIFY(MudletApp::writeProfileData(ssAlt1, qsl("port"), qsl("8080")).first);
        QVERIFY(MudletApp::writeProfileData(ssAlt2, qsl("url"), qsl("sunderingshadows.com")).first);
        QVERIFY(MudletApp::writeProfileData(ssAlt2, qsl("port"), qsl("4016")).first);

        QVERIFY(MudletApp::writeProfileData(apoc1, qsl("url"), qsl("apocalypse6.com")).first);
        QVERIFY(MudletApp::writeProfileData(apoc1, qsl("port"), qsl("6000")).first);
        QVERIFY(MudletApp::writeProfileData(apoc2, qsl("url"), qsl("apocalypse6.com")).first);
        QVERIFY(MudletApp::writeProfileData(apoc2, qsl("port"), qsl("6000")).first);
        QVERIFY(MudletApp::writeProfileData(apocHost, qsl("url"), qsl("apocalypse6.com")).first);
        QVERIFY(MudletApp::writeProfileData(apocHost, qsl("port"), qsl("6000")).first);

        QVERIFY(MudletApp::writeProfileData(leuNamed, qsl("url"), qsl("new-leu.leu.it")).first);
        QVERIFY(MudletApp::writeProfileData(leuNamed, qsl("port"), qsl("6000")).first);
        QVERIFY(MudletApp::writeProfileData(leuHost, qsl("url"), qsl("new-leu.leu.it")).first);
        QVERIFY(MudletApp::writeProfileData(leuHost, qsl("port"), qsl("7000")).first);

        QVERIFY(MudletApp::writeProfileData(local1, qsl("url"), qsl("localhost")).first);
        QVERIFY(MudletApp::writeProfileData(local1, qsl("port"), qsl("4000")).first);
        QVERIFY(MudletApp::writeProfileData(local2, qsl("url"), qsl("localhost")).first);
        QVERIFY(MudletApp::writeProfileData(local2, qsl("port"), qsl("4242")).first);

        pTabs->setCurrentIndex(0);
        pDialog->fillout_form();
        QCoreApplication::processEvents();

        QVERIFY2(pGroupChip->isVisible(), "Group by server chip should be visible when multiple profiles exist");
        QVERIFY2(pGroupChip->isChecked(), "Group by server should be enabled by default");

        auto findHeader = [pDialog](const QString& title) -> QListWidgetItem* {
            for (int i = 0; i < pDialog->listWidget_profiles->count(); ++i) {
                auto* pItem = pDialog->listWidget_profiles->item(i);
                if (pItem->data(dlgConnectionProfiles::csmRowKindRole).toInt() == static_cast<int>(dlgConnectionProfiles::RowKind::ServerGroupHeader) && pItem->text() == title) {
                    return pItem;
                }
            }
            return nullptr;
        };

        // Catalog alternate hosts cluster under MorgenGrauen and start collapsed by default
        QListWidgetItem* pMgHeader = findHeader(qsl("MorgenGrauen"));
        QVERIFY2(pMgHeader, "Alternate hosts mg.mud.de and mud.morgengrauen.info did not cluster under one MorgenGrauen server header");
        QCOMPARE(pMgHeader->data(dlgConnectionProfiles::csmGroupCountRole).toInt(), 2);
        QVERIFY2(pMgHeader->data(dlgConnectionProfiles::csmGroupCollapsedRole).toBool(), "Server groups should start collapsed by default");

        const auto alt1Items = pDialog->findData(*pDialog->listWidget_profiles, alt1, dlgConnectionProfiles::csmNameRole);
        const auto alt2Items = pDialog->findData(*pDialog->listWidget_profiles, alt2, dlgConnectionProfiles::csmNameRole);
        QVERIFY(!alt1Items.isEmpty() && !alt2Items.isEmpty());
        QVERIFY(alt1Items.first()->data(dlgConnectionProfiles::csmIndentedChildRole).toBool());
        QVERIFY(alt2Items.first()->data(dlgConnectionProfiles::csmIndentedChildRole).toBool());
        QVERIFY(alt1Items.first()->isHidden());
        QVERIFY(alt2Items.first()->isHidden());

        // Remote non-catalog hosts merge across ports (23, 2323, blank) and infer clean master titles
        QListWidgetItem* pCmHeader = findHeader(qsl("Coffeemud"));
        QVERIFY2(pCmHeader, "coffeemud.net profiles across ports 23, 2323, and blank did not cluster under master 'Coffeemud'");
        QCOMPARE(pCmHeader->data(dlgConnectionProfiles::csmGroupCountRole).toInt(), 3);
        QCOMPARE(pCmHeader->data(dlgConnectionProfiles::csmHostRole).toString(), qsl("coffeemud.net"));
        QVERIFY(pCmHeader->data(dlgConnectionProfiles::csmGroupCollapsedRole).toBool());

        QListWidgetItem* pSsHeader = findHeader(qsl("Sundering Shadows"));
        QVERIFY2(pSsHeader, "sunderingshadows.com alts did not infer master title 'Sundering Shadows'");
        QCOMPARE(pSsHeader->data(dlgConnectionProfiles::csmGroupCountRole).toInt(), 2);

        QListWidgetItem* pApocHeader = findHeader(qsl("Apoc6"));
        QVERIFY2(pApocHeader, "apocalypse6.com alts did not infer master title 'Apoc6'");
        QCOMPARE(pApocHeader->data(dlgConnectionProfiles::csmGroupCountRole).toInt(), 3);

        QListWidgetItem* pLeuHeader = findHeader(qsl("Lumen Et Umbra"));
        QVERIFY2(pLeuHeader, "Single human-named profile paired with raw hostname did not infer master title 'Lumen Et Umbra'");
        QCOMPARE(pLeuHeader->data(dlgConnectionProfiles::csmGroupCountRole).toInt(), 2);

        // Loopback entries on distinct ports and no-URL entries stay ungrouped
        const auto local1Items = pDialog->findData(*pDialog->listWidget_profiles, local1, dlgConnectionProfiles::csmNameRole);
        const auto local2Items = pDialog->findData(*pDialog->listWidget_profiles, local2, dlgConnectionProfiles::csmNameRole);
        const auto offline1Items = pDialog->findData(*pDialog->listWidget_profiles, offline1, dlgConnectionProfiles::csmNameRole);
        const auto offline2Items = pDialog->findData(*pDialog->listWidget_profiles, offline2, dlgConnectionProfiles::csmNameRole);
        QVERIFY(!local1Items.isEmpty() && !local2Items.isEmpty() && !offline1Items.isEmpty() && !offline2Items.isEmpty());
        QVERIFY2(!local1Items.first()->data(dlgConnectionProfiles::csmIndentedChildRole).toBool(), "localhost:4000 must not merge with localhost:4242");
        QVERIFY2(!local2Items.first()->data(dlgConnectionProfiles::csmIndentedChildRole).toBool(), "localhost:4242 must not merge with localhost:4000");
        QVERIFY2(!offline1Items.first()->data(dlgConnectionProfiles::csmIndentedChildRole).toBool(), "No-URL profiles must stay standalone");
        QVERIFY2(!offline2Items.first()->data(dlgConnectionProfiles::csmIndentedChildRole).toBool(), "No-URL profiles must stay standalone");

        // Clicking a collapsed header expands it; clicking again collapses it
        emit pDialog->listWidget_profiles->itemClicked(pMgHeader);
        QCoreApplication::processEvents();
        QVERIFY(!pMgHeader->data(dlgConnectionProfiles::csmGroupCollapsedRole).toBool());
        QVERIFY(!alt1Items.first()->isHidden());
        QVERIFY(!alt2Items.first()->isHidden());

        emit pDialog->listWidget_profiles->itemClicked(pMgHeader);
        QCoreApplication::processEvents();
        QVERIFY(pMgHeader->data(dlgConnectionProfiles::csmGroupCollapsedRole).toBool());
        QVERIFY(alt1Items.first()->isHidden());
        QVERIFY(alt2Items.first()->isHidden());

        // Searching for "Elara" auto-expands the collapsed stack so the matching alt is visible
        pSearch->setText(qsl("Elara"));
        QCoreApplication::processEvents();
        QVERIFY(!pMgHeader->isHidden());
        QVERIFY(!alt2Items.first()->isHidden());
        QVERIFY(alt1Items.first()->isHidden());

        // Searching for the master header title "MorgenGrauen" matches all alts in that group
        pSearch->setText(qsl("MorgenGrauen"));
        QCoreApplication::processEvents();
        QVERIFY(!pMgHeader->isHidden());
        QVERIFY(!alt1Items.first()->isHidden());
        QVERIFY(!alt2Items.first()->isHidden());

        // Clearing search restores the collapsed state
        pDialog->clearAllFilters();
        QCoreApplication::processEvents();
        QVERIFY(alt1Items.first()->isHidden());
        QVERIFY(alt2Items.first()->isHidden());
    }

    void test_discoverCatalogFacetFiltersComposeAndReset()
    {
        auto* pDialog = dialog();
        QVERIFY(pDialog);
        auto* pTabs = pDialog->findChild<QTabBar*>(qsl("gamesTabBar"));
        auto* pFacetsBar = pDialog->findChild<QWidget*>(qsl("connectionDiscoverFacetsBar"));
        auto* pLangDe = pDialog->findChild<QToolButton*>(qsl("connectionFacetLang_de"));
        auto* pLangEn = pDialog->findChild<QToolButton*>(qsl("connectionFacetLang_en"));
        auto* pOwnUi = pDialog->findChild<QToolButton*>(qsl("connectionFacetOwnUi"));
        auto* pTls = pDialog->findChild<QToolButton*>(qsl("connectionFacetTls"));
        auto* pScreenReader = pDialog->findChild<QToolButton*>(qsl("connectionFacetScreenReader"));
        auto* pSciFi = pDialog->findChild<QToolButton*>(qsl("connectionFacetGenre_SciFi"));
        auto* pReset = pDialog->findChild<QToolButton*>(qsl("connectionResetFacetsButton"));
        QVERIFY(pTabs && pFacetsBar && pLangDe && pLangEn && pOwnUi && pTls && pScreenReader && pSciFi && pReset);

        // Hidden on My profiles, visible on Discover games
        pTabs->setCurrentIndex(0);
        QCoreApplication::processEvents();
        QVERIFY(!pFacetsBar->isVisible());

        pTabs->setCurrentIndex(1);
        QCoreApplication::processEvents();
        QVERIFY(pFacetsBar->isVisible());
        QVERIFY(!pReset->isVisible());

        const auto visibleNames = [pDialog]() {
            QStringList names;
            for (int i = 0; i < pDialog->listWidget_profiles->count(); ++i) {
                const auto* pItem = pDialog->listWidget_profiles->item(i);
                if (!pItem->isHidden()) {
                    const QString name = pItem->data(dlgConnectionProfiles::csmNameRole).toString();
                    if (!name.isEmpty()) {
                        names << name;
                    }
                }
            }
            return names;
        };

        // Language filter: Deutsch -> MorgenGrauen only
        pLangDe->setChecked(true);
        QCoreApplication::processEvents();
        QVERIFY(pReset->isVisible());
        const QStringList deGames = visibleNames();
        QVERIFY(deGames.contains(qsl("MorgenGrauen")));
        QVERIFY(!deGames.contains(qsl("Achaea")));

        // Multiple languages compose with OR: English + Deutsch includes both
        pLangEn->setChecked(true);
        QCoreApplication::processEvents();
        const QStringList enOrDeGames = visibleNames();
        QVERIFY(enOrDeGames.contains(qsl("MorgenGrauen")));
        QVERIFY(enOrDeGames.contains(qsl("Achaea")));

        // Feature/accessibility facets compose with AND: English + Custom Mudlet UI + TLS + Screen-reader
        pLangDe->setChecked(false);
        pOwnUi->setChecked(true);
        pTls->setChecked(true);
        pScreenReader->setChecked(true);
        QCoreApplication::processEvents();
        const QStringList srTlsGuiGames = visibleNames();
        QVERIFY2(srTlsGuiGames.contains(qsl("StickMUD")), qPrintable(qsl("Expected StickMUD in: %1").arg(srTlsGuiGames.join(qsl(", ")))));
        QVERIFY2(srTlsGuiGames.contains(qsl("Fablerift")), qPrintable(qsl("Expected Fablerift in: %1").arg(srTlsGuiGames.join(qsl(", ")))));
        QVERIFY(!srTlsGuiGames.contains(qsl("Achaea")));
        QVERIFY(!srTlsGuiGames.contains(qsl("MorgenGrauen")));

        // Reset restores all catalog entries and hides Reset filters
        pReset->click();
        QCoreApplication::processEvents();
        QVERIFY(!pReset->isVisible());
        QVERIFY(!pDialog->hasActiveFilters());
        QVERIFY(visibleNames().size() >= 45);

        // Genre facet: Sci-Fi
        pSciFi->setChecked(true);
        QCoreApplication::processEvents();
        const QStringList scifiGames = visibleNames();
        QVERIFY(scifiGames.contains(qsl("Starmourn")));
        QVERIFY(scifiGames.contains(qsl("Legends of the Jedi")));
        QVERIFY(!scifiGames.contains(qsl("MorgenGrauen")));

        // Clean up back to My profiles
        pReset->click();
        pTabs->setCurrentIndex(0);
        QCoreApplication::processEvents();
    }

    void test_smartPasteEndpointAndQuickConnectStrip()
    {
        auto* pDialog = dialog();
        QVERIFY(pDialog);
        auto* pTabs = pDialog->findChild<QTabBar*>(qsl("gamesTabBar"));
        auto* pQcInput = pDialog->findChild<QLineEdit*>(qsl("connectionQuickConnectInput"));
        auto* pQcGo = pDialog->findChild<QPushButton*>(qsl("connectionQuickConnectButton"));
        auto* pQcSave = pDialog->findChild<QCheckBox*>(qsl("connectionQuickConnectSave"));
        auto* pQcDup = pDialog->findChild<QToolButton*>(qsl("connectionQuickConnectDuplicateChip"));
        QVERIFY(pTabs && pQcInput && pQcGo && pQcSave && pQcDup);

        pTabs->setCurrentIndex(0);
        const auto items = pDialog->findData(*pDialog->listWidget_profiles, mProfile, dlgConnectionProfiles::csmNameRole);
        QVERIFY(!items.isEmpty());
        pDialog->listWidget_profiles->setCurrentItem(items.first());
        QCoreApplication::processEvents();

        // 1. Smart paste parsing on host_name_entry: host:port, host port, telnets://, telnet://, tls://, [ipv6]:port
        pDialog->host_name_entry->setText(qsl("aardmud.org:4000"));
        QCoreApplication::processEvents();
        QCOMPARE(pDialog->host_name_entry->text(), qsl("aardmud.org"));
        QCOMPARE(pDialog->port_entry->text(), qsl("4000"));

        pDialog->host_name_entry->setText(qsl("mud.example.net 7777"));
        QCoreApplication::processEvents();
        QCOMPARE(pDialog->host_name_entry->text(), qsl("mud.example.net"));
        QCOMPARE(pDialog->port_entry->text(), qsl("7777"));

        pDialog->host_name_entry->setText(qsl("telnets://mud.fablerift.net:4443"));
        QCoreApplication::processEvents();
        QCOMPARE(pDialog->host_name_entry->text(), qsl("mud.fablerift.net"));
        QCOMPARE(pDialog->port_entry->text(), qsl("4443"));
#if !defined(QT_NO_SSL)
        QVERIFY(pDialog->port_ssl_tsl->isChecked());
#endif

        pDialog->host_name_entry->setText(qsl("telnet://achaea.com:23"));
        QCoreApplication::processEvents();
        QCOMPARE(pDialog->host_name_entry->text(), qsl("achaea.com"));
        QCOMPARE(pDialog->port_entry->text(), qsl("23"));
#if !defined(QT_NO_SSL)
        QVERIFY(!pDialog->port_ssl_tsl->isChecked());
#endif

        pDialog->host_name_entry->setText(qsl("tls://stickmud.com:7670"));
        QCoreApplication::processEvents();
        QCOMPARE(pDialog->host_name_entry->text(), qsl("stickmud.com"));
        QCOMPARE(pDialog->port_entry->text(), qsl("7670"));
#if !defined(QT_NO_SSL)
        QVERIFY(pDialog->port_ssl_tsl->isChecked());
#endif

        pDialog->host_name_entry->setText(qsl("[::1]:4000"));
        QCoreApplication::processEvents();
        QCOMPARE(pDialog->host_name_entry->text(), qsl("::1"));
        QCOMPARE(pDialog->port_entry->text(), qsl("4000"));

        // Raw IPv6 address must not be split
        pDialog->host_name_entry->setText(qsl("::1"));
        QCoreApplication::processEvents();
        QCOMPARE(pDialog->host_name_entry->text(), qsl("::1"));

        // 2. Quick Connect strip validation & duplicate-server hint chip
        QVERIFY(!pQcSave->isChecked());
        pQcInput->setText(qsl("not a valid address!!"));
        QCoreApplication::processEvents();
        QVERIFY(!pQcGo->isEnabled());
        QVERIFY(!pQcDup->isVisible());

        // Set mProfile to achaea.com:23 and verify Quick Connect detects it as an existing profile
        pDialog->host_name_entry->setText(qsl("achaea.com:23"));
        QCoreApplication::processEvents();
        pQcInput->setText(qsl("telnet://achaea.com:23"));
        QCoreApplication::processEvents();
        QVERIFY(pQcGo->isEnabled());
        QVERIFY2(pQcDup->isVisible(), "Quick Connect did not show duplicate-server hint chip for an existing profile");
        QVERIFY(pQcDup->text().contains(mProfile));

        // Unmatched server hides the duplicate chip while keeping Go enabled
        pQcInput->setText(qsl("telnets://mud.fablerift.net:4443"));
        QCoreApplication::processEvents();
        QVERIFY(pQcGo->isEnabled());
        QVERIFY(!pQcDup->isVisible());

        // 3. One-off temporary Quick Connect profile cleanup when closed without XML saves
        const QString tempProf = qsl("QuickTempCleanupTest");
        QVERIFY(MudletApp::writeProfileData(tempProf, qsl("url"), qsl("example.org")).first);
        QVERIFY(MudletApp::writeProfileData(tempProf, qsl("port"), qsl("4000")).first);
        MudletApp::getQSettings()->setValue(qsl("connectionDialogTemporaryProfiles"), QStringList{tempProf});
        pDialog->fillout_form();
        QCoreApplication::processEvents();
        QVERIFY2(!QDir(MudletApp::getMudletPath(enums::profileHomePath, tempProf)).exists(), "Closed one-off temporary Quick Connect profile was not cleaned up on dialog refresh");

        // 4. Quick Connect with "Save to My profiles" unchecked must NOT delete its temp profile before launching
        {
            QTcpServer qcServer;
            QVERIFY(qcServer.listen(QHostAddress::LocalHost, 0));
            const quint16 qcPort = qcServer.serverPort();
            pQcSave->setChecked(false);
            pQcInput->setText(qsl("127.0.0.1:%1").arg(qcPort));
            QCoreApplication::processEvents();
            QSignalSpy loadSpy(pDialog, &dlgConnectionProfiles::signal_load_profile);
            pQcGo->click();
            QCoreApplication::processEvents();
            QVERIFY2(loadSpy.count() >= 1, "Quick Connect with Save unchecked failed to launch (temp profile was deleted prematurely)");
            const QString launchedName = loadSpy.first().at(0).toString();
            QVERIFY2(HostManager::self() && HostManager::self()->getHost(launchedName) != nullptr, "Quick Connect did not open a Host for the temporary profile");
            mudlet::self()->requestProfileClose(launchedName);
            QCoreApplication::processEvents();
            QDir(MudletApp::getMudletPath(enums::profileHomePath, launchedName)).removeRecursively();
            MudletApp::getQSettings()->remove(qsl("connectionDialogTemporaryProfiles"));
            mudlet::self()->slot_showConnectionDialog();
            QCoreApplication::processEvents();
            pDialog = dialog();
            QVERIFY(pDialog);
            pQcInput = pDialog->findChild<QLineEdit*>(qsl("connectionQuickConnectInput"));
            QVERIFY(pQcInput);
            pDialog->fillout_form();
            QCoreApplication::processEvents();
        }

        pQcInput->clear();
        QCoreApplication::processEvents();
    }

    void test_singleScrollInspectorSeparatesCatalogAboutAndPersonalNotes()
    {
        auto* pDialog = dialog();
        QVERIFY(pDialog);
        auto* pTabs = pDialog->findChild<QTabBar*>(qsl("gamesTabBar"));
        auto* pInspector = pDialog->findChild<QWidget*>(qsl("connectionInspectorScroll"));
        auto* pDisclosure = pDialog->findChild<QToolButton*>(qsl("connectionStartupDisclosure"));
        auto* pStartupBody = pDialog->findChild<QWidget*>(qsl("connectionStartupBody"));
        auto* pAboutCard = pDialog->findChild<QFrame*>(qsl("connectionAboutGameCard"));
        auto* pAboutText = pDialog->findChild<QLabel*>(qsl("connectionAboutGameText"));
        auto* pKeychainBadge = pDialog->findChild<QLabel*>(qsl("connectionKeychainBadge"));
        QVERIFY(pTabs && pInspector && pDisclosure && pStartupBody && pAboutCard && pAboutText && pKeychainBadge);

        // Credentials, sign-in fields, and startup auto-open/reconnect checkboxes are immediately visible without expanding anything
        QVERIFY(pInspector->isVisible());
        QVERIFY(pDialog->host_name_entry->isVisibleTo(pDialog));
        QVERIFY(pDialog->login_entry->isVisibleTo(pDialog));
        QVERIFY(pDialog->character_password_entry->isVisibleTo(pDialog));
        QVERIFY(pDialog->autologin_checkBox->isVisibleTo(pDialog));
        QVERIFY(pDialog->auto_reconnect->isVisibleTo(pDialog));
        QVERIFY(!pKeychainBadge->text().isEmpty());

        // Restore saved history starts collapsed and reveals the history dropdown on toggle
        QVERIFY(!pDisclosure->isChecked());
        QVERIFY(!pStartupBody->isVisible());
        pDisclosure->setChecked(true);
        QCoreApplication::processEvents();
        QVERIFY(pStartupBody->isVisible());
        QVERIFY(pDialog->profile_history->isVisibleTo(pDialog));
        pDisclosure->setChecked(false);
        QCoreApplication::processEvents();
        QVERIFY(!pStartupBody->isVisible());

#if !defined(Q_OS_WIN) && !defined(Q_OS_MACOS)
        // On case-sensitive filesystems (Linux), a local folder whose name differs only in case
        // from an official catalog game (e.g. "clambermud" vs "ClamberMUD") must stay visible in My profiles.
        const QString lowerProfile = qsl("clambermud");
        QVERIFY(MudletApp::writeProfileData(lowerProfile, qsl("url"), qsl("clambermud.com")).first);
        QVERIFY(MudletApp::writeProfileData(lowerProfile, qsl("port"), qsl("4445")).first);
        pTabs->setCurrentIndex(0);
        pDialog->fillout_form();
        QCoreApplication::processEvents();
        const auto lowerItems = pDialog->findData(*pDialog->listWidget_profiles, lowerProfile, dlgConnectionProfiles::csmNameRole);
        QVERIFY2(!lowerItems.isEmpty(), "Expected lowercase local profile 'clambermud' to stay visible alongside catalog game 'ClamberMUD'");
        QVERIFY(!lowerItems.first()->isHidden());
        QDir(MudletApp::getMudletPath(enums::profileHomePath, lowerProfile)).removeRecursively();
        pDialog->fillout_form();
        QCoreApplication::processEvents();
#endif

        // On a catalog game (StickMUD), official lore lives read-only in About this game while
        // mud_description_textedit stays an empty personal scratchpad
        pTabs->setCurrentIndex(1);
        QCoreApplication::processEvents();
        const auto stickItems = pDialog->findData(*pDialog->listWidget_profiles, qsl("StickMUD"), dlgConnectionProfiles::csmNameRole);
        QVERIFY(!stickItems.isEmpty());
        pDialog->listWidget_profiles->setCurrentItem(stickItems.first());
        QCoreApplication::processEvents();
        QVERIFY2(pAboutCard->isVisible(), "About this game card should be visible for a catalog game");
        QVERIFY(pAboutText->text().contains(qsl("StickMUD")));
        QVERIFY2(pDialog->mud_description_textedit->toPlainText().isEmpty(), "Personal notes scratchpad should not be polluted with catalog marketing prose");

        // On a custom non-catalog profile with no website, About this game hides cleanly
        pTabs->setCurrentIndex(0);
        QCoreApplication::processEvents();
        const auto customItems = pDialog->findData(*pDialog->listWidget_profiles, mProfile, dlgConnectionProfiles::csmNameRole);
        QVERIFY(!customItems.isEmpty());
        pDialog->listWidget_profiles->setCurrentItem(customItems.first());
        QCoreApplication::processEvents();
        QVERIFY(!pAboutCard->isVisible());
    }

    void test_viewDensitySwitcherPersistsPerTabAndReflowsCards()
    {
        auto* pDialog = dialog();
        QVERIFY(pDialog);
        auto* pTabs = pDialog->findChild<QTabBar*>(qsl("gamesTabBar"));
        auto* pListBtn = pDialog->findChild<QToolButton*>(qsl("connectionDensityList"));
        auto* pCompactBtn = pDialog->findChild<QToolButton*>(qsl("connectionDensityCompact"));
        auto* pCardsBtn = pDialog->findChild<QToolButton*>(qsl("connectionDensityCards"));
        QVERIFY(pTabs && pListBtn && pCompactBtn && pCardsBtn);

        // My profiles: switch to Compact -> single-line rows shorter than List rows, persisted under connectionDialogViewModeMy
        pTabs->setCurrentIndex(0);
        QCoreApplication::processEvents();
        pListBtn->click();
        QCoreApplication::processEvents();
        const QModelIndex firstIdx = pDialog->listWidget_profiles->model()->index(0, 0);
        const int listRowH = pDialog->listWidget_profiles->visualRect(firstIdx).height();

        pCompactBtn->click();
        QCoreApplication::processEvents();
        QCOMPARE(pDialog->listWidget_profiles->viewMode(), QListView::ListMode);
        QCOMPARE(MudletApp::getQSettings()->value(qsl("connectionDialogViewModeMy")).toInt(), 1);
        const int compactRowH = pDialog->listWidget_profiles->visualRect(firstIdx).height();
        QVERIFY2(compactRowH < listRowH, qPrintable(qsl("Expected Compact row (%1px) to be shorter than List row (%2px)").arg(compactRowH).arg(listRowH)));

        // Discover games: switch to Cards -> IconMode with wrapping cards persisted independently under connectionDialogViewModeAll
        pTabs->setCurrentIndex(1);
        QCoreApplication::processEvents();
        QVERIFY(pListBtn->isChecked());
        pCardsBtn->click();
        QCoreApplication::processEvents();
        QCOMPARE(pDialog->listWidget_profiles->viewMode(), QListView::IconMode);
        QVERIFY(pDialog->listWidget_profiles->isWrapping());
        QCOMPARE(MudletApp::getQSettings()->value(qsl("connectionDialogViewModeAll")).toInt(), 2);

        // Verify Cards view lays out multiple columns side by side when wide enough
        const QRect card0 = pDialog->listWidget_profiles->visualRect(pDialog->listWidget_profiles->model()->index(0, 0));
        const QRect card1 = pDialog->listWidget_profiles->visualRect(pDialog->listWidget_profiles->model()->index(1, 0));
        QVERIFY2(card0.width() >= 148 && card0.height() >= 90, qPrintable(qsl("Unexpected card geometry: %1x%2").arg(card0.width()).arg(card0.height())));
        QVERIFY2(card1.left() > card0.left() || card1.top() > card0.top(), "Cards did not flow cleanly");

        // Switching back to My profiles restores Compact without disturbing Discover's Cards setting
        pTabs->setCurrentIndex(0);
        QCoreApplication::processEvents();
        QVERIFY(pCompactBtn->isChecked());
        QCOMPARE(pDialog->listWidget_profiles->viewMode(), QListView::ListMode);

        // Clean up back to default List on both tabs
        pListBtn->click();
        pTabs->setCurrentIndex(1);
        QCoreApplication::processEvents();
        QVERIFY(pCardsBtn->isChecked());
        pListBtn->click();
        pTabs->setCurrentIndex(0);
        QCoreApplication::processEvents();
    }

    void test_gripSplitterUnlocksInspectorWidthAndExcludesGhostSelfTest()
    {
        auto* pDialog = dialog();
        QVERIFY(pDialog);
        auto* pSplitter = pDialog->findChild<QSplitter*>(qsl("connectionSplitter"));
        QVERIFY2(pSplitter, "Expected resizable GripSplitter named connectionSplitter");
        QCOMPARE(pSplitter->count(), 2);
        QVERIFY(!pSplitter->childrenCollapsible());
        QVERIFY2(pDialog->widget_topRight->maximumWidth() > 328, "Inspector width should no longer be clamped at 328px");

        // Widen dialog & split pane cleanly -> inspector grows beyond the legacy 328px cap
        const QSize originalSize = pDialog->size();
        pDialog->resize(1100, 680);
        pSplitter->setSizes({620, 460});
        QCoreApplication::processEvents();
        QVERIFY2(pDialog->widget_topRight->width() > 380, qPrintable(qsl("Expected inspector width > 380px after resize, got %1px").arg(pDialog->widget_topRight->width())));

        // Featured Games is titled accordingly, excludes the ghost Mudlet self-test entry by default,
        // and lists only built-in shipped profiles (never user-created custom profiles)
        const QString customOnly = qsl("CustomOnlyExcludedFromFeatured");
        QVERIFY(MudletApp::writeProfileData(customOnly, qsl("url"), qsl("custom.example.org")).first);
        QVERIFY(MudletApp::writeProfileData(customOnly, qsl("port"), qsl("4000")).first);

        auto* pTabs = pDialog->findChild<QTabBar*>(qsl("gamesTabBar"));
        QVERIFY(pTabs);
        pTabs->setCurrentIndex(1);
        QCoreApplication::processEvents();
        QVERIFY2(pTabs->tabText(1).startsWith(qsl("Featured Games")), qPrintable(pTabs->tabText(1)));
        QVERIFY(pDialog->findData(*pDialog->listWidget_profiles, dlgConnectionProfiles::scmSelfTestProfile, dlgConnectionProfiles::csmNameRole).isEmpty());
        QVERIFY2(pDialog->findData(*pDialog->listWidget_profiles, customOnly, dlgConnectionProfiles::csmNameRole).isEmpty(), "Featured Games must only list Mudlet's shipped profiles");

        int featuredListed = 0;
        for (int i = 0, total = pDialog->listWidget_profiles->count(); i < total; ++i) {
            const QListWidgetItem* pRow = pDialog->listWidget_profiles->item(i);
            const QString name = pRow->data(dlgConnectionProfiles::csmNameRole).toString();
            const auto gameIt = TGameDetails::findGame(name);
            QVERIFY2(gameIt != TGameDetails::scmDefaultGames.end(), qPrintable(qsl("Non-showcase profile '%1' appeared on Featured Games").arg(name)));
            QVERIFY2(!gameIt->icon.isEmpty() && QFileInfo::exists(gameIt->icon), qPrintable(qsl("Showcase game '%1' on Featured Games lacks shipped card art").arg(name)));
            const QString iconPath = pRow->data(dlgConnectionProfiles::csmIconPathRole).toString();
            QVERIFY2(!iconPath.isEmpty() && !QPixmap(iconPath).isNull(), qPrintable(qsl("Featured Games entry '%1' did not load card art").arg(name)));
            ++featuredListed;
        }
        QCOMPARE(pTabs->tabText(1), qsl("Featured Games (%1)").arg(featuredListed));

        // Renaming a profile while on Featured Games moves the renamed custom profile to My profiles
        const QString renamedFromFeatured = qsl("Clessidra-RenamedFromFeatured");
        const auto clessItems = pDialog->findData(*pDialog->listWidget_profiles, qsl("Clessidra"), dlgConnectionProfiles::csmNameRole);
        QVERIFY(!clessItems.isEmpty());
        pDialog->listWidget_profiles->setCurrentItem(clessItems.first());
        QCoreApplication::processEvents();
        pDialog->profile_name_entry->setText(renamedFromFeatured);
        pDialog->slot_saveName();
        QCoreApplication::processEvents();
        QCOMPARE(pTabs->currentIndex(), 0);
        QVERIFY2(!pDialog->findData(*pDialog->listWidget_profiles, renamedFromFeatured, dlgConnectionProfiles::csmNameRole).isEmpty(), "Renamed profile should appear on My profiles");

        pTabs->setCurrentIndex(1);
        QCoreApplication::processEvents();
        QVERIFY2(pDialog->findData(*pDialog->listWidget_profiles, renamedFromFeatured, dlgConnectionProfiles::csmNameRole).isEmpty(), "Renamed custom profile must not remain on Featured Games");
        QVERIFY2(!pDialog->findData(*pDialog->listWidget_profiles, qsl("Clessidra"), dlgConnectionProfiles::csmNameRole).isEmpty(), "Shipped showcase game should stay available on Featured Games");

        pTabs->setCurrentIndex(0);
        QCoreApplication::processEvents();
        QVERIFY2(!pDialog->findData(*pDialog->listWidget_profiles, customOnly, dlgConnectionProfiles::csmNameRole).isEmpty(), "Custom profile should still appear in My profiles");

        QDir(MudletApp::getMudletPath(enums::profileHomePath, customOnly)).removeRecursively();
        QDir(MudletApp::getMudletPath(enums::profileHomePath, renamedFromFeatured)).removeRecursively();
        pDialog->fillout_form();
        pDialog->resize(originalSize);
        QCoreApplication::processEvents();
    }

    void test_personalProfileTagsViaChipRowAndAutoFilterBar()
    {
        auto* pDialog = dialog();
        QVERIFY(pDialog);
        auto* pTabs = pDialog->findChild<QTabBar*>(qsl("gamesTabBar"));
        auto* pTagsBar = pDialog->findChild<QWidget*>(qsl("connectionMyTagsFilterBar"));
        auto* pTagsCard = pDialog->findChild<QFrame*>(qsl("connectionTagsCard"));
        auto* pChipRow = pDialog->findChild<uiDesign::ChipRow*>(qsl("connectionTagsChipRow"));
        auto* pSearch = pDialog->findChild<QLineEdit*>(qsl("connectionSearchInput"));
        QVERIFY(pTabs && pTagsBar && pTagsCard && pChipRow && pSearch);

        // Zero clutter when no profiles carry personal tags
        pTabs->setCurrentIndex(0);
        QCoreApplication::processEvents();
        QVERIFY2(!pTagsBar->isVisible(), "Personal tag filter bar should stay hidden when no tags are used");

        const QString taggedProf = qsl("TaggedDevProfile");
        const QString otherProf = qsl("UntaggedMainProfile");
        QVERIFY(MudletApp::writeProfileData(taggedProf, qsl("url"), qsl("dev.mud.example")).first);
        QVERIFY(MudletApp::writeProfileData(taggedProf, qsl("port"), qsl("4000")).first);
        QVERIFY(MudletApp::writeProfileData(taggedProf, qsl("tags"), qsl("Lua Dev\nActive")).first);
        QVERIFY(MudletApp::writeProfileData(otherProf, qsl("url"), qsl("main.mud.example")).first);
        QVERIFY(MudletApp::writeProfileData(otherProf, qsl("port"), qsl("4000")).first);

        pDialog->fillout_form();
        QCoreApplication::processEvents();

        // Filter bar auto-surfaces with clickable #Lua Dev (1) and #Active (1) chips
        QVERIFY2(pTagsBar->isVisible(), "Personal tag filter bar should appear once tags exist");
        auto* pLuaChip = pDialog->findChild<QToolButton*>(qsl("connectionTagFilterChip_lua dev"));
        QVERIFY2(pLuaChip, "Expected auto-surfaced #Lua Dev filter chip");
        QCOMPARE(pLuaChip->text(), qsl("#Lua Dev (1)"));

        // Selecting the tagged profile loads its tags into the inspector's ChipRow
        const auto taggedItems = pDialog->findData(*pDialog->listWidget_profiles, taggedProf, dlgConnectionProfiles::csmNameRole);
        const auto otherItems = pDialog->findData(*pDialog->listWidget_profiles, otherProf, dlgConnectionProfiles::csmNameRole);
        QVERIFY(!taggedItems.isEmpty() && !otherItems.isEmpty());
        pDialog->listWidget_profiles->setCurrentItem(taggedItems.first());
        QCoreApplication::processEvents();
        QVERIFY(pTagsCard->isVisible());
        QCOMPARE(pChipRow->items(), (QStringList{qsl("Lua Dev"), qsl("Active")}));

        // Clicking #Lua Dev hides untagged profiles and keeps tagged profiles visible
        pLuaChip->setChecked(true);
        QCoreApplication::processEvents();
        QVERIFY(!taggedItems.first()->isHidden());
        QVERIFY(otherItems.first()->isHidden());
        pLuaChip->setChecked(false);
        QCoreApplication::processEvents();

        // Search input also matches personal tags
        pSearch->setText(qsl("Lua Dev"));
        QCoreApplication::processEvents();
        QVERIFY(!taggedItems.first()->isHidden());
        QVERIFY(otherItems.first()->isHidden());
        pDialog->clearAllFilters();

        // Clean up
        QDir(MudletApp::getMudletPath(enums::profileHomePath, taggedProf)).removeRecursively();
        QDir(MudletApp::getMudletPath(enums::profileHomePath, otherProf)).removeRecursively();
        pDialog->fillout_form();
        QCoreApplication::processEvents();
        QVERIFY(!pTagsBar->isVisible());
    }

    void test_archiveProfileAndHideCatalogGameWithUndo()
    {
        auto* pDialog = dialog();
        QVERIFY(pDialog);
        auto* pTabs = pDialog->findChild<QTabBar*>(qsl("gamesTabBar"));
        auto* pArchiveBtn = pDialog->findChild<QToolButton*>(qsl("connectionArchiveButton"));
        auto* pUndoBtn = pDialog->findChild<QPushButton*>(qsl("connectionNoticeUndoButton"));
        auto* pHiddenBar = pDialog->findChild<QFrame*>(qsl("connectionHiddenGamesFooter"));
        auto* pRestoreHiddenBtn = pDialog->findChild<QToolButton*>(qsl("connectionRestoreHiddenGamesButton"));
        auto* pSearch = pDialog->findChild<QLineEdit*>(qsl("connectionSearchInput"));
        QVERIFY(pTabs && pArchiveBtn && pUndoBtn && pHiddenBar && pRestoreHiddenBtn && pSearch);

        // 1. Archive a retired personal profile: moves into collapsed Archived section while keeping disk files intact
        const QString retired = qsl("RetiredPriest2023");
        QVERIFY(MudletApp::writeProfileData(retired, qsl("url"), qsl("retired.mud.example")).first);
        QVERIFY(MudletApp::writeProfileData(retired, qsl("port"), qsl("4000")).first);
        pTabs->setCurrentIndex(0);
        pDialog->fillout_form();
        QCoreApplication::processEvents();

        const auto retiredItems = pDialog->findData(*pDialog->listWidget_profiles, retired, dlgConnectionProfiles::csmNameRole);
        QVERIFY(!retiredItems.isEmpty());
        pDialog->listWidget_profiles->setCurrentItem(retiredItems.first());
        QCoreApplication::processEvents();
        QVERIFY(pArchiveBtn->isVisible() && pArchiveBtn->isEnabled());
        pArchiveBtn->click();
        QCoreApplication::processEvents();

        // Disk folder is untouched, Undo button is shown, and profile is tucked inside collapsed Archived section
        QVERIFY2(QDir(MudletApp::getMudletPath(enums::profileHomePath, retired)).exists(), "Archiving must never delete profile files on disk");
        QVERIFY2(pUndoBtn->isVisible(), "Undo notice button should appear immediately after archiving");
        const auto afterArch = pDialog->findData(*pDialog->listWidget_profiles, retired, dlgConnectionProfiles::csmNameRole);
        QVERIFY(!afterArch.isEmpty());
        QVERIFY(afterArch.first()->data(dlgConnectionProfiles::csmArchivedRole).toBool());
        QVERIFY2(afterArch.first()->isHidden(), "Archived profile should be hidden while Archived section is collapsed");

        // Searching finds archived profiles automatically
        pSearch->setText(qsl("RetiredPriest"));
        QCoreApplication::processEvents();
        QVERIFY2(!afterArch.first()->isHidden(), "Live search should auto-expand Archived section for matches");
        pDialog->clearAllFilters();
        QCoreApplication::processEvents();
        QVERIFY(afterArch.first()->isHidden());

        // Clicking the Archived section header expands it
        QListWidgetItem* pArchHeader = nullptr;
        for (int i = 0; i < pDialog->listWidget_profiles->count(); ++i) {
            auto* pItem = pDialog->listWidget_profiles->item(i);
            if (static_cast<dlgConnectionProfiles::RowKind>(pItem->data(dlgConnectionProfiles::csmRowKindRole).toInt()) == dlgConnectionProfiles::RowKind::ArchivedHeader) {
                pArchHeader = pItem;
                break;
            }
        }
        QVERIFY2(pArchHeader != nullptr, "Expected collapsible Archived profiles header row");
        emit pDialog->listWidget_profiles->itemClicked(pArchHeader);
        QCoreApplication::processEvents();
        QVERIFY(!afterArch.first()->isHidden());

        // Unarchive via Undo or button -> back in active list
        pDialog->listWidget_profiles->setCurrentItem(afterArch.first());
        QCoreApplication::processEvents();
        pArchiveBtn->click();
        QCoreApplication::processEvents();
        QVERIFY(!pDialog->findData(*pDialog->listWidget_profiles, retired, dlgConnectionProfiles::csmNameRole).first()->data(dlgConnectionProfiles::csmArchivedRole).toBool());

        // 2. Hide a catalog game on Discover games -> quiet footer shows count, Undo & Restore work
        pTabs->setCurrentIndex(1);
        QCoreApplication::processEvents();
        const auto clessItems = pDialog->findData(*pDialog->listWidget_profiles, qsl("Clessidra"), dlgConnectionProfiles::csmNameRole);
        QVERIFY(!clessItems.isEmpty());
        pDialog->listWidget_profiles->setCurrentItem(clessItems.first());
        QCoreApplication::processEvents();
        pArchiveBtn->click();
        QCoreApplication::processEvents();
        QVERIFY2(clessItems.first()->isHidden(), "Hidden catalog game should disappear from Discover games");
        QVERIFY2(pHiddenBar->isVisible(), "Hidden catalog footer bar should appear when games are hidden");
        QVERIFY2(pUndoBtn->isVisible(), "Undo notice button should appear after hiding a catalog game");

        // Undo immediately restores Clessidra
        pUndoBtn->click();
        QCoreApplication::processEvents();
        QVERIFY(!clessItems.first()->isHidden());
        QVERIFY(!pHiddenBar->isVisible());

        // Hide again and restore via Restore all button
        pDialog->listWidget_profiles->setCurrentItem(clessItems.first());
        QCoreApplication::processEvents();
        pArchiveBtn->click();
        QCoreApplication::processEvents();
        QVERIFY(clessItems.first()->isHidden() && pHiddenBar->isVisible());
        pRestoreHiddenBtn->click();
        QCoreApplication::processEvents();
        QVERIFY(!clessItems.first()->isHidden() && !pHiddenBar->isVisible());

        // Clean up
        QDir(MudletApp::getMudletPath(enums::profileHomePath, retired)).removeRecursively();
        MudletApp::getQSettings()->remove(qsl("connectionDialogArchivedProfiles"));
        MudletApp::getQSettings()->remove(qsl("connectionDialogHiddenCatalogGames"));
        pTabs->setCurrentIndex(0);
        pDialog->fillout_form();
        QCoreApplication::processEvents();
    }

    void test_contextMenuNewProfileSheetImportAndDropHighlight()
    {
        auto* pDialog = dialog();
        QVERIFY(pDialog);
        auto* pTabs = pDialog->findChild<QTabBar*>(qsl("gamesTabBar"));
        auto* pImportBtn = pDialog->findChild<QPushButton*>(qsl("connectionImportButton"));
        auto* pDropHint = pDialog->findChild<QLabel*>(qsl("connectionDropHintBanner"));
        auto* pNewBanner = pDialog->findChild<QFrame*>(qsl("connectionNewProfileBanner"));
        auto* pTemplateCombo = pDialog->findChild<QComboBox*>(qsl("connectionNewProfileTemplateCombo"));
        auto* pCreateBtn = pDialog->findChild<QPushButton*>(qsl("connectionCreateProfileButton"));
        auto* pCancelBtn = pDialog->findChild<QPushButton*>(qsl("connectionCancelNewProfileButton"));
        QVERIFY(pTabs && pImportBtn && pDropHint && pNewBanner && pTemplateCombo && pCreateBtn && pCancelBtn);

        // 1. Visible Import .zip button sits alongside New without removing New's menu actions
        QVERIFY2(pImportBtn->isVisibleTo(pDialog), "Visible Import .zip button should be shown in profileAdminArea");
        QVERIFY(pDialog->new_profile_button->menu() && pDialog->new_profile_button->menu()->actions().size() == 2);

        // 2. Drag-drop highlight activates on local .zip drag enter and clears on drag leave
        QTemporaryDir dropDir;
        QVERIFY(dropDir.isValid());
        const QString fakeZipPath = dropDir.filePath(qsl("sample.zip"));
        {
            QFile f(fakeZipPath);
            QVERIFY(f.open(QIODevice::WriteOnly));
        }
        QMimeData mime;
        mime.setUrls({QUrl::fromLocalFile(fakeZipPath)});
        QDragEnterEvent enterEv(QPoint(20, 20), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(pDialog, &enterEv);
        QVERIFY(enterEv.isAccepted());
        QVERIFY(pDialog->listWidget_profiles->property("connectionDropActive").toBool());
        QVERIFY(pDropHint->isVisible());

        QDragLeaveEvent leaveEv;
        QCoreApplication::sendEvent(pDialog, &leaveEv);
        QVERIFY(!pDialog->listWidget_profiles->property("connectionDropActive").toBool());
        QVERIFY(!pDropHint->isVisible());

        // 3. Clean New Profile creation flow: no initial red flash, supports template & Cancel, commits cleanly
        const QString tplSource = qsl("TemplateSource-3E");
        const QString createdName = qsl("CreatedFromTemplate-3E");
        QVERIFY(QDir().mkpath(MudletApp::getMudletPath(enums::profileHomePath, tplSource)));
        QVERIFY(MudletApp::writeProfileData(tplSource, qsl("url"), qsl("template.example.org")).first);
        QVERIFY(MudletApp::writeProfileData(tplSource, qsl("port"), qsl("4321")).first);
        QVERIFY(MudletApp::writeProfileData(tplSource, qsl("tags"), qsl("TemplateTag")).first);
        QVERIFY(MudletApp::writeProfileData(tplSource, qsl("password"), qsl("supersecret")).first);
        QVERIFY(MudletApp::writeProfileData(tplSource, qsl("encryption_key"), qsl("secretkey")).first);
        QVERIFY(QDir().mkpath(qsl("%1/passwords").arg(MudletApp::getMudletPath(enums::profileHomePath, tplSource))));
        {
            QFile pwFile(qsl("%1/passwords/nested").arg(MudletApp::getMudletPath(enums::profileHomePath, tplSource)));
            QVERIFY(pwFile.open(QIODevice::WriteOnly));
            pwFile.write("topsecret");
        }
        QVERIFY(QDir().mkpath(qsl("%1/current").arg(MudletApp::getMudletPath(enums::profileHomePath, tplSource))));
        {
            const QString legacyXmlPath = qsl("%1/current/01-01-2020#12-00-00.xml").arg(MudletApp::getMudletPath(enums::profileHomePath, tplSource));
            QFile xmlFile(legacyXmlPath);
            QVERIFY(xmlFile.open(QIODevice::WriteOnly));
            xmlFile.write(
                    R"(<?xml version="1.0" encoding="UTF-8"?><!DOCTYPE MudletPackage><MudletPackage version="1.001"><HostPackage><Host mProxyPassword="legacy-proxy-secret"/></HostPackage></MudletPackage>)");
            xmlFile.flush();
            QVERIFY(xmlFile.setFileTime(QDateTime::fromSecsSinceEpoch(1577880000), QFileDevice::FileModificationTime));
            xmlFile.close();

            const QString newerXmlPath = qsl("%1/current/24-12-2026#18-00-00.xml").arg(MudletApp::getMudletPath(enums::profileHomePath, tplSource));
            QFile newerXmlFile(newerXmlPath);
            QVERIFY(newerXmlFile.open(QIODevice::WriteOnly));
            newerXmlFile.write(R"(<?xml version="1.0" encoding="UTF-8"?><!DOCTYPE MudletPackage><MudletPackage version="1.001"><HostPackage><Host mProxyPassword=""/></HostPackage></MudletPackage>)");
            newerXmlFile.flush();
            QVERIFY(newerXmlFile.setFileTime(QDateTime::fromSecsSinceEpoch(1798135200), QFileDevice::FileModificationTime));
            newerXmlFile.close();
        }

        pTabs->setCurrentIndex(0);
        pDialog->fillout_form();
        QCoreApplication::processEvents();

        pDialog->slot_addProfile();
        QCoreApplication::processEvents();
        QVERIFY2(pNewBanner->isVisible(), "New profile creation banner should appear on slot_addProfile()");
        QVERIFY2(!pDialog->notificationArea->isVisible(), "Opening New profile should not immediately pop a validation warning");
        QVERIFY2(pDialog->host_name_entry->property("connectionFieldState").toString().isEmpty(), "Host field should not flash red before user edits");

        // Cancel cleanly removes the unsaved draft and hides the banner
        pCancelBtn->click();
        QCoreApplication::processEvents();
        QVERIFY(!pNewBanner->isVisible());
        QVERIFY(pDialog->findData(*pDialog->listWidget_profiles, dlgConnectionProfiles::tr("new profile name"), dlgConnectionProfiles::csmNameRole).isEmpty());

        // Create from template pre-fills host/port and copies tags (never secrets) on Create profile;
        // losing focus on profile_name_entry while in draft mode MUST NOT prematurely commit the draft
        pDialog->slot_addProfile();
        QCoreApplication::processEvents();
        pDialog->profile_name_entry->setText(createdName);
        emit pDialog->profile_name_entry->editingFinished();
        QCoreApplication::processEvents();
        QVERIFY2(pNewBanner->isVisible(), "Focus loss during new-profile draft must not commit or hide Create/Cancel banner");
        QVERIFY2(!QDir(MudletApp::getMudletPath(enums::profileHomePath, createdName)).exists(), "Draft profile folder must not be created before clicking Create");

        const int tplIdx = pTemplateCombo->findData(tplSource);
        QVERIFY2(tplIdx > 0, "Saved profile should appear in the Start from template dropdown");
        pTemplateCombo->setCurrentIndex(tplIdx);
        QCoreApplication::processEvents();
        QCOMPARE(pDialog->host_name_entry->text(), qsl("template.example.org"));
        QCOMPARE(pDialog->port_entry->text(), qsl("4321"));

        pCreateBtn->click();
        QCoreApplication::processEvents();
        QVERIFY(!pNewBanner->isVisible());
        QVERIFY(QDir(MudletApp::getMudletPath(enums::profileHomePath, createdName)).exists());
        QCOMPARE(pDialog->readProfileData(createdName, qsl("url")), qsl("template.example.org"));
        QCOMPARE(pDialog->readProfileData(createdName, qsl("port")), qsl("4321"));
        QCOMPARE(pDialog->readProfileData(createdName, qsl("tags")), qsl("TemplateTag"));
        QVERIFY(pDialog->readProfileData(createdName, qsl("password")).isEmpty());

        // 4. Full-featured context menu includes desktop-grade actions & exports .zip excluding secrets
        const auto tplItems = pDialog->findData(*pDialog->listWidget_profiles, tplSource, dlgConnectionProfiles::csmNameRole);
        QVERIFY(!tplItems.isEmpty());
        pDialog->listWidget_profiles->setCurrentItem(tplItems.first());
        QCoreApplication::processEvents();

        const QString exportedZip = dropDir.filePath(qsl("exported-profile.zip"));
        pDialog->setProperty("connectionExportArchiveTarget", exportedZip);
        QStringList menuObjNames;
        QTimer::singleShot(50, pDialog, [&menuObjNames]() {
            if (auto* pMenu = qobject_cast<QMenu*>(QApplication::activePopupWidget())) {
                QAction* pExportAction = nullptr;
                for (QAction* pAct : pMenu->actions()) {
                    if (!pAct->objectName().isEmpty()) {
                        menuObjNames << pAct->objectName();
                    }
                    if (pAct->objectName() == qsl("connectionMenuExportZip")) {
                        pExportAction = pAct;
                    }
                }
                if (pExportAction) {
                    pExportAction->trigger();
                }
                pMenu->close();
            }
        });
        const QPoint itemPt = pDialog->listWidget_profiles->visualItemRect(tplItems.first()).center();
        emit pDialog->listWidget_profiles->customContextMenuRequested(itemPt);
        QCoreApplication::processEvents();
        pDialog->setProperty("connectionExportArchiveTarget", QVariant());

        for (const QString& expected : {qsl("connectionMenuConnect"),
                                        qsl("connectionMenuOffline"),
                                        qsl("connectionMenuPin"),
                                        qsl("connectionMenuRename"),
                                        qsl("connectionMenuDuplicate"),
                                        qsl("connectionMenuCopySettings"),
                                        qsl("connectionMenuExportZip"),
                                        qsl("connectionMenuOpenFolder"),
                                        qsl("connectionMenuArchive"),
                                        qsl("connectionMenuDelete")}) {
            QVERIFY2(menuObjNames.contains(expected), qPrintable(qsl("Missing context menu action %1; got: %2").arg(expected, menuObjNames.join(qsl(", ")))));
        }

        // Verify exported .zip exists, contains url/port/tags, and strictly excludes all secrets
        QVERIFY2(QFileInfo::exists(exportedZip), "Export profile (.zip) did not create the archive file");
        int zipErr = 0;
        zip* pZip = zip_open(exportedZip.toUtf8().constData(), ZIP_RDONLY, &zipErr);
        QVERIFY2(pZip != nullptr, "Exported profile .zip could not be opened by libzip");
        QStringList zipEntries;
        QByteArray exportedXmlBytes;
        time_t legacyArchiveMtime = 0;
        time_t newerArchiveMtime = 0;
        const zip_int64_t count = zip_get_num_entries(pZip, 0);
        for (zip_int64_t i = 0; i < count; ++i) {
            if (const char* name = zip_get_name(pZip, static_cast<zip_uint64_t>(i), 0)) {
                const QString entryName = QString::fromUtf8(name);
                zipEntries << entryName;
                zip_stat_t st;
                if (zip_stat_index(pZip, static_cast<zip_uint64_t>(i), 0, &st) == 0 && (st.valid & ZIP_STAT_MTIME)) {
                    if (entryName == qsl("%1/current/01-01-2020#12-00-00.xml").arg(tplSource)) {
                        legacyArchiveMtime = st.mtime;
                    } else if (entryName == qsl("%1/current/24-12-2026#18-00-00.xml").arg(tplSource)) {
                        newerArchiveMtime = st.mtime;
                    }
                }
                if (entryName == qsl("%1/current/01-01-2020#12-00-00.xml").arg(tplSource)) {
                    if (zip_file* zf = zip_fopen_index(pZip, static_cast<zip_uint64_t>(i), 0)) {
                        char buf[4096];
                        zip_int64_t n = 0;
                        while ((n = zip_fread(zf, buf, sizeof(buf))) > 0) {
                            exportedXmlBytes.append(buf, static_cast<qsizetype>(n));
                        }
                        zip_fclose(zf);
                    }
                }
            }
        }
        zip_close(pZip);

        QVERIFY2(zipEntries.contains(qsl("%1/url").arg(tplSource)), qPrintable(zipEntries.join(qsl(", "))));
        QVERIFY2(zipEntries.contains(qsl("%1/port").arg(tplSource)), qPrintable(zipEntries.join(qsl(", "))));
        QVERIFY2(zipEntries.contains(qsl("%1/tags").arg(tplSource)), qPrintable(zipEntries.join(qsl(", "))));
        QVERIFY2(zipEntries.contains(qsl("%1/current/01-01-2020#12-00-00.xml").arg(tplSource)), qPrintable(zipEntries.join(qsl(", "))));
        QVERIFY2(zipEntries.contains(qsl("%1/current/24-12-2026#18-00-00.xml").arg(tplSource)), qPrintable(zipEntries.join(qsl(", "))));
        QVERIFY2(legacyArchiveMtime > 0 && newerArchiveMtime > legacyArchiveMtime,
                 qPrintable(qsl("Sanitized older XML save must preserve its earlier mtime (%1 < %2)").arg(static_cast<qint64>(legacyArchiveMtime)).arg(static_cast<qint64>(newerArchiveMtime))));
        QVERIFY2(!exportedXmlBytes.contains("legacy-proxy-secret"), "Exported XML MUST strip legacy mProxyPassword secrets!");
        QVERIFY2(exportedXmlBytes.contains(R"(mProxyPassword="")"), "Expected sanitized empty mProxyPassword attribute in exported XML");
        QVERIFY2(!zipEntries.contains(qsl("%1/password").arg(tplSource)), "Exported .zip MUST NOT include password!");
        QVERIFY2(!zipEntries.contains(qsl("%1/encryption_key").arg(tplSource)), "Exported .zip MUST NOT include encryption_key!");
        QVERIFY2(!zipEntries.contains(qsl("%1/passwords/nested").arg(tplSource)), "Exported .zip MUST NOT include passwords/ directory!");

        // Clean up
        QDir(MudletApp::getMudletPath(enums::profileHomePath, tplSource)).removeRecursively();
        QDir(MudletApp::getMudletPath(enums::profileHomePath, createdName)).removeRecursively();
        pDialog->fillout_form();
        QCoreApplication::processEvents();
    }

    void test_threeToneDepthFontScalingAndZeroShiftInlineValidation()
    {
        auto* pDialog = dialog();
        QVERIFY(pDialog);
        auto* pTabs = pDialog->findChild<QTabBar*>(qsl("gamesTabBar"));
        auto* pNameErr = pDialog->findChild<QLabel*>(qsl("connectionNameErrorLabel"));
        auto* pHostErr = pDialog->findChild<QLabel*>(qsl("connectionHostErrorLabel"));
        auto* pPortErr = pDialog->findChild<QLabel*>(qsl("connectionPortErrorLabel"));
        auto* pStartupCard = pDialog->findChild<QFrame*>(qsl("connectionCardStartup"));
        QVERIFY(pTabs && pNameErr && pHostErr && pPortErr && pStartupCard);

        // 1. Three tones of depth: left profile column carries `pane`, right inspector carries `page`
        const uiDesign::ThemeTokens tokens = uiDesign::themeTokens();
        QCOMPARE(pDialog->widget_topLeft->property(uiDesign::scmProp_paneTone).value<QColor>(), tokens.pane);
        QCOMPARE(pDialog->widget_topRight->property(uiDesign::scmProp_paneTone).value<QColor>(), tokens.page);
        QVERIFY(pDialog->widget_topLeft->autoFillBackground());
        QCOMPARE(pDialog->widget_topLeft->palette().color(QPalette::Window), tokens.pane);

        // 2. Zero-shift inline validation captions under name, host, and port
        pTabs->setCurrentIndex(0);
        QCoreApplication::processEvents();
        const auto items = pDialog->findData(*pDialog->listWidget_profiles, mProfile, dlgConnectionProfiles::csmNameRole);
        QVERIFY(!items.isEmpty());
        pDialog->listWidget_profiles->setCurrentItem(items.first());
        QCoreApplication::processEvents();

        pDialog->host_name_entry->setText(qsl("mudlet.org"));
        pDialog->port_entry->setText(qsl("4000"));
        QCoreApplication::processEvents();
        QVERIFY(!pNameErr->isVisible());
        QVERIFY(!pHostErr->isVisible());
        QVERIFY(!pPortErr->isVisible());
        QVERIFY(pNameErr->sizePolicy().retainSizeWhenHidden());
        QVERIFY(pHostErr->sizePolicy().retainSizeWhenHidden());
        QVERIFY(pPortErr->sizePolicy().retainSizeWhenHidden());

        const QRect hostGeomBefore = pDialog->host_name_entry->geometry();
        const QRect portGeomBefore = pDialog->port_entry->geometry();
        const QRect loginGeomBefore = pDialog->login_entry->geometry();
        const QRect passGeomBefore = pDialog->character_password_entry->geometry();
        const QRect startupGeomBefore = pStartupCard->geometry();

        // Trigger port overflow & empty host errors -> inline captions appear with ZERO geometry shift
        pDialog->port_entry->setText(qsl("99999"));
        pDialog->host_name_entry->setText(qsl(" "));
        QCoreApplication::processEvents();
        QVERIFY2(pPortErr->isVisible() && pPortErr->text().contains(qsl("65535")), qPrintable(pPortErr->text()));
        QVERIFY2(pHostErr->isVisible() && !pHostErr->text().isEmpty(), "Expected inline host error caption");
        QCOMPARE(pDialog->host_name_entry->geometry(), hostGeomBefore);
        QCOMPARE(pDialog->port_entry->geometry(), portGeomBefore);
        QCOMPARE(pDialog->login_entry->geometry(), loginGeomBefore);
        QCOMPARE(pDialog->character_password_entry->geometry(), passGeomBefore);
        QCOMPARE(pStartupCard->geometry(), startupGeomBefore);

        // Clearing errors hides captions cleanly with ZERO geometry shift
        pDialog->host_name_entry->setText(qsl("mudlet.org"));
        pDialog->port_entry->setText(qsl("4000"));
        QCoreApplication::processEvents();
        QVERIFY(!pHostErr->isVisible());
        QVERIFY(!pPortErr->isVisible());
        QCOMPARE(pDialog->host_name_entry->geometry(), hostGeomBefore);
        QCOMPARE(pDialog->port_entry->geometry(), portGeomBefore);
        QCOMPARE(pDialog->login_entry->geometry(), loginGeomBefore);
        QCOMPARE(pDialog->character_password_entry->geometry(), passGeomBefore);
        QCOMPARE(pStartupCard->geometry(), startupGeomBefore);

        // 3. Dynamic font-metric scaling (~175% font size) grows list rows cleanly with zero vertical clipping
        const QFont baseFont = pDialog->font();
        const QModelIndex firstIdx = pDialog->listWidget_profiles->model()->index(0, 0);
        const int baseRowH = pDialog->listWidget_profiles->visualRect(firstIdx).height();

        QFont largeFont = baseFont;
        largeFont.setPointSize(qMax(16, qRound(baseFont.pointSizeF() * 1.75)));
        pDialog->setFont(largeFont);
        pDialog->listWidget_profiles->setFont(largeFont);
        QCoreApplication::processEvents();
        QTest::qWait(50);

        const int scaledRowH = pDialog->listWidget_profiles->visualRect(firstIdx).height();
        const int scaledLineH = QFontMetrics(largeFont).height();
        QVERIFY2(scaledRowH > baseRowH, qPrintable(qsl("Expected row height to grow under enlarged font (%1px -> %2px)").arg(baseRowH).arg(scaledRowH)));
        QVERIFY2(scaledRowH >= scaledLineH * 2, qPrintable(qsl("Scaled 2-line row (%1px) is too tight for 2 lines at %2px font height").arg(scaledRowH).arg(scaledLineH)));

        // Restore original font cleanly
        pDialog->setFont(baseFont);
        pDialog->listWidget_profiles->setFont(baseFont);
        QCoreApplication::processEvents();
    }


    void test_profileShortcutsMoreMenuAndCustomAccentSwatch()
    {
        auto* pDialog = dialog();
        QVERIFY(pDialog);
        pDialog->show();
        QCoreApplication::processEvents();

        // 6, 7, 8 & 9. Profile Manager: Ctrl+1/Ctrl+2 shortcuts, inspector More menu button, custom color banner swatch
        {
            auto* pTabs = pDialog->findChild<QTabBar*>(qsl("gamesTabBar"));
            auto* pMoreBtn = pDialog->findChild<QToolButton*>(qsl("connectionProfileActionsButton"));
            QVERIFY(pTabs && pMoreBtn);

            // Verify Ctrl+1 and Ctrl+2 shortcuts exist and switch between My profiles and Featured Games
            QShortcut* pTab1 = nullptr;
            QShortcut* pTab2 = nullptr;
            for (QShortcut* pSc : pDialog->findChildren<QShortcut*>()) {
                if (pSc->key() == QKeySequence(Qt::CTRL | Qt::Key_1)) {
                    pTab1 = pSc;
                } else if (pSc->key() == QKeySequence(Qt::CTRL | Qt::Key_2)) {
                    pTab2 = pSc;
                }
            }
            QVERIFY2(pTab1 != nullptr && pTab2 != nullptr, "Expected Ctrl+1 and Ctrl+2 tab switching shortcuts");
            pTabs->setCurrentIndex(0);
            emit pTab2->activated();
            QCoreApplication::processEvents();
            QCOMPARE(pTabs->currentIndex(), 1);
            emit pTab1->activated();
            QCoreApplication::processEvents();
            QCOMPARE(pTabs->currentIndex(), 0);

            // Saved personal profile shows More button and renders custom accent color swatch in inspector banner
            const QString themedProf = qsl("CustomTintProfile");
            QVERIFY(MudletApp::writeProfileData(themedProf, qsl("url"), qsl("tint.example.org")).first);
            QVERIFY(MudletApp::writeProfileData(themedProf, qsl("port"), qsl("4000")).first);
            const QColor accentTint = QColor::fromHsl(210, 150, 115);
            QFile colorFile(MudletApp::getMudletPath(enums::profileDataItemPath, themedProf, qsl("profilecolor")));
            QVERIFY(colorFile.open(QIODevice::WriteOnly | QIODevice::Text));
            colorFile.write(accentTint.name().toUtf8());
            colorFile.close();

            pDialog->fillout_form();
            QCoreApplication::processEvents();
            const auto found = pDialog->findData(*pDialog->listWidget_profiles, themedProf, dlgConnectionProfiles::csmNameRole);
            QVERIFY(!found.isEmpty());
            pDialog->listWidget_profiles->setCurrentItem(found.first());
            pDialog->slot_itemClicked(found.first());
            QCoreApplication::processEvents();
            QVERIFY2(pMoreBtn->isVisible() && pMoreBtn->isEnabled(), "Expected More appearance/backup menu button for saved profile");
            auto* pBanner = pDialog->findChild<QLabel*>(qsl("connectionInspectorBanner"));
            QVERIFY2(pBanner && pBanner->isVisible(), "Expected custom accent color swatch in inspector banner");

            QDir(MudletApp::getMudletPath(enums::profileHomePath, themedProf)).removeRecursively();
            pDialog->fillout_form();
            QCoreApplication::processEvents();
        }
    }


    void test_characterAltServerProbeClickableNotesAndEmptyMainWindow()
    {
        auto* pDialog = dialog();
        QVERIFY(pDialog);
        pDialog->show();
        QCoreApplication::processEvents();

        // Pure static helpers for Features 1, 2, 4, 5, and 7
        {
            QCOMPARE(dlgConnectionProfiles::suggestAltProfileName(qsl("Achaea"), qsl("Gandalf"), {}), qsl("Achaea - Gandalf"));
            QCOMPARE(dlgConnectionProfiles::suggestAltProfileName(qsl("Achaea"), qsl("Gandalf"), {qsl("Achaea - Gandalf")}), qsl("Achaea - Gandalf 2"));

            const QStringList extracted = dlgConnectionProfiles::extractNoteUrls(
                    qsl("Wiki: https://wiki.mudlet.org/w/Main_Page. Join (https://discord.gg/mudlet) or http://example.org/map?z=1! Dup: https://discord.gg/mudlet"));
            QCOMPARE(extracted, (QStringList{qsl("https://wiki.mudlet.org/w/Main_Page"), qsl("https://discord.gg/mudlet"), qsl("http://example.org/map?z=1")}));
        }


        // Feature 5: 1-click Add character / alt for catalog and saved games
        {
            const QString altOne = qsl("Achaea - Gandalf");
            const QString altTwo = qsl("Achaea - Saruman");
            QDir(MudletApp::getMudletPath(enums::profileHomePath, altOne)).removeRecursively();
            QDir(MudletApp::getMudletPath(enums::profileHomePath, altTwo)).removeRecursively();

            auto* pTabs = pDialog->findChild<QTabBar*>(qsl("gamesTabBar"));
            auto* pMoreBtn = pDialog->findChild<QToolButton*>(qsl("connectionProfileActionsButton"));
            QVERIFY(pTabs && pMoreBtn);
            pTabs->setCurrentIndex(1);
            QCoreApplication::processEvents();
            const auto achaeaItems = pDialog->findData(*pDialog->listWidget_profiles, qsl("Achaea"), dlgConnectionProfiles::csmNameRole);
            QVERIFY(!achaeaItems.isEmpty());
            pDialog->listWidget_profiles->setCurrentItem(achaeaItems.first());
            pDialog->slot_itemClicked(achaeaItems.first());
            QCoreApplication::processEvents();
            QVERIFY2(pMoreBtn->isVisible() && pMoreBtn->isEnabled(), "More menu must be available for Featured Games catalog entries so Add character / alt is reachable");

            QString altErr;
            QVERIFY2(!pDialog->createCharacterAltProfile(qsl("Achaea"), qsl("."), qsl("Dot"), false, &altErr), "Dot name '.' must be rejected by alt creation");
            QVERIFY2(!pDialog->createCharacterAltProfile(qsl("Achaea"), qsl(".."), qsl("DotDot"), false, &altErr), "Parent dot name '..' must be rejected by alt creation");
            QVERIFY2(pDialog->createCharacterAltProfile(qsl("Achaea"), altOne, qsl("Gandalf"), true, &altErr), qPrintable(altErr));
            QCOMPARE(pTabs->currentIndex(), 0);
            QCOMPARE(pDialog->readProfileData(altOne, qsl("login")), qsl("Gandalf"));
            QCOMPARE(pDialog->readProfileData(altOne, qsl("url")), qsl("achaea.com"));
            QCOMPARE(pDialog->readProfileData(altOne, qsl("port")), qsl("23"));

            // Populate source altOne with saved triggers/scripts XML (including a legacy proxy secret),
            // an installed package asset, and a character password so altTwo verifies full non-secret copying
            QVERIFY(MudletApp::writeProfileData(altOne, qsl("password"), qsl("main-only-pass")).first);
            QVERIFY(QDir().mkpath(qsl("%1/current").arg(MudletApp::getMudletPath(enums::profileHomePath, altOne))));
            {
                QFile xmlFile(qsl("%1/current/24-12-2026#19-00-00.xml").arg(MudletApp::getMudletPath(enums::profileHomePath, altOne)));
                QVERIFY(xmlFile.open(QIODevice::WriteOnly));
                xmlFile.write(
                        R"(<?xml version="1.0" encoding="UTF-8"?><!DOCTYPE MudletPackage><MudletPackage version="1.001"><HostPackage><Host mProxyPassword="alt-proxy-secret"/></HostPackage><TriggerPackage><Trigger><name>CombatAlert</name></Trigger></TriggerPackage><ScriptPackage><Script><name>AutoHeal</name></Script></ScriptPackage></MudletPackage>)");
            }
            QVERIFY(QDir().mkpath(qsl("%1/GuildPkg").arg(MudletApp::getMudletPath(enums::profileHomePath, altOne))));
            {
                QFile luaFile(qsl("%1/GuildPkg/init.lua").arg(MudletApp::getMudletPath(enums::profileHomePath, altOne)));
                QVERIFY(luaFile.open(QIODevice::WriteOnly));
                luaFile.write("return true\n");
            }

            // Open Add character / alt dialog for saved profile and create a second alt
            pDialog->showAddCharacterAltDialog(altOne);
            QCoreApplication::processEvents();
            auto* pAltDlg = pDialog->findChild<QDialog*>(qsl("connectionAddAltDialog"));
            QVERIFY2(pAltDlg != nullptr, "Expected Add character / alt dialog to open");
            auto* pCharEdit = pAltDlg->findChild<QLineEdit*>(qsl("connectionAddAltCharacterEdit"));
            auto* pProfEdit = pAltDlg->findChild<QLineEdit*>(qsl("connectionAddAltProfileEdit"));
            auto* pCopyCheck = pAltDlg->findChild<QCheckBox*>(qsl("connectionAddAltCopySettingsCheck"));
            auto* pCreateBtn = pAltDlg->findChild<QPushButton*>(qsl("connectionAddAltCreateBtn"));
            QVERIFY(pCharEdit && pProfEdit && pCopyCheck && pCreateBtn);
            QVERIFY(pCopyCheck->isChecked());
            pCharEdit->setText(qsl("Saruman"));
            QCoreApplication::processEvents();
            QVERIFY(pProfEdit->text().contains(qsl("Saruman")));
            pProfEdit->setText(altTwo);
            pCreateBtn->click();
            QCoreApplication::processEvents();
            QCOMPARE(pDialog->readProfileData(altTwo, qsl("login")), qsl("Saruman"));
            QCOMPARE(pDialog->readProfileData(altTwo, qsl("url")), qsl("achaea.com"));
            QVERIFY2(pDialog->readProfileData(altTwo, qsl("password")).isEmpty(), "Alt profile must never copy character password");
            const QString altTwoXmlPath = qsl("%1/current/24-12-2026#19-00-00.xml").arg(MudletApp::getMudletPath(enums::profileHomePath, altTwo));
            QVERIFY2(QFileInfo::exists(altTwoXmlPath), "Alt profile with Copy triggers/scripts checked must copy latest saved XML");
            {
                QFile copiedXml(altTwoXmlPath);
                QVERIFY(copiedXml.open(QIODevice::ReadOnly));
                const QByteArray xmlBytes = copiedXml.readAll();
                QVERIFY(xmlBytes.contains("CombatAlert"));
                QVERIFY(xmlBytes.contains("AutoHeal"));
                QVERIFY2(!xmlBytes.contains("alt-proxy-secret"), "Alt XML copy must strip legacy mProxyPassword");
            }
            QVERIFY2(QFileInfo::exists(qsl("%1/GuildPkg/init.lua").arg(MudletApp::getMudletPath(enums::profileHomePath, altTwo))),
                     "Alt profile with Copy triggers/scripts checked must copy installed package folders");

            QDir(MudletApp::getMudletPath(enums::profileHomePath, altOne)).removeRecursively();
            QDir(MudletApp::getMudletPath(enums::profileHomePath, altTwo)).removeRecursively();
            pDialog->fillout_form();
            QCoreApplication::processEvents();
        }

        // Feature 6: On-demand server reachability / latency check in inspector
        {
            const QString probeProf = qsl("ServerProbeProfile");
            QDir(MudletApp::getMudletPath(enums::profileHomePath, probeProf)).removeRecursively();
            QTcpServer localServer;
            QVERIFY(localServer.listen(QHostAddress::LocalHost, 0));
            const quint16 openPort = localServer.serverPort();

            QVERIFY(MudletApp::writeProfileData(probeProf, qsl("url"), qsl("127.0.0.1")).first);
            QVERIFY(MudletApp::writeProfileData(probeProf, qsl("port"), QString::number(openPort)).first);
            QVERIFY(MudletApp::writeProfileData(probeProf, qsl("ssl_tsl"), QString::number(Qt::Unchecked)).first);

            pDialog->fillout_form();
            QCoreApplication::processEvents();
            const auto found = pDialog->findData(*pDialog->listWidget_profiles, probeProf, dlgConnectionProfiles::csmNameRole);
            QVERIFY(!found.isEmpty());
            pDialog->listWidget_profiles->setCurrentItem(found.first());
            pDialog->slot_itemClicked(found.first());
            QCoreApplication::processEvents();

            auto* pCheckBtn = pDialog->findChild<QToolButton*>(qsl("connectionCheckServerButton"));
            auto* pStatusLbl = pDialog->findChild<QLabel*>(qsl("connectionServerStatusLabel"));
            QVERIFY(pCheckBtn && pStatusLbl);
            pCheckBtn->click();
            QVERIFY2(QTest::qWaitFor(
                             [&]() {
                                 return pStatusLbl->isVisible() && pStatusLbl->property("serverCheckState").toString() == qsl("online");
                             },
                             4000),
                     qPrintable(qsl("Expected Online status for local TCP server; got '%1'").arg(pStatusLbl->text())));
            QVERIFY(pStatusLbl->text().contains(qsl("Online")));
            QVERIFY(pStatusLbl->text().contains(qsl("ms")));

            // Close server so the same port refuses connections -> reports Unreachable
            // Windows Winsock retries TCP SYN to a closed loopback port longer than 4s before ECONNREFUSED.
            localServer.close();
            pCheckBtn->click();
            QVERIFY2(QTest::qWaitFor(
                             [&]() {
                                 return pStatusLbl->isVisible() && pStatusLbl->property("serverCheckState").toString() == qsl("error");
                             },
                             10000),
                     qPrintable(qsl("Expected Unreachable status after closing local server; got '%1'").arg(pStatusLbl->text())));
            QVERIFY(pStatusLbl->text().contains(qsl("Unreachable")));

            // Feature 7: Clickable links in Personal Notes
            auto* pLinksBar = pDialog->findChild<QWidget*>(qsl("connectionNoteLinksBar"));
            QVERIFY(pLinksBar);
            QVERIFY(!pLinksBar->isVisible());
            pDialog->mud_description_textedit->setPlainText(qsl("Guild wiki: https://wiki.mudlet.org/w/Main_Page\nDiscord: https://discord.gg/mudlet"));
            QCoreApplication::processEvents();
            QVERIFY2(pLinksBar->isVisible(), "Expected clickable links bar to appear when Personal notes contains URLs");
            auto* pLink0 = pLinksBar->findChild<QToolButton*>(qsl("connectionNoteLink_0"));
            auto* pLink1 = pLinksBar->findChild<QToolButton*>(qsl("connectionNoteLink_1"));
            QVERIFY(pLink0 && pLink1);
            QCOMPARE(pLink0->property("noteLinkUrl").toString(), qsl("https://wiki.mudlet.org/w/Main_Page"));
            QCOMPARE(pLink1->property("noteLinkUrl").toString(), qsl("https://discord.gg/mudlet"));
            pDialog->mud_description_textedit->clear();
            QCoreApplication::processEvents();
            QVERIFY2(!pLinksBar->isVisible(), "Expected clickable links bar to hide when Personal notes has no URLs");

            QDir(MudletApp::getMudletPath(enums::profileHomePath, probeProf)).removeRecursively();
            pDialog->fillout_form();
            QCoreApplication::processEvents();
        }

        // Feature 8: Polished empty Main Window state behind Profile Manager
        {
            auto* pEmptyState = mudlet::self()->findChild<QWidget*>(qsl("mainWindowEmptyState"));
            auto* pEmblem = mudlet::self()->findChild<QLabel*>(qsl("mainWindowEmptyEmblem"));
            auto* pOpenBtn = mudlet::self()->findChild<QPushButton*>(qsl("mainEmptyOpenProfilesBtn"));
            auto* pQcBtn = mudlet::self()->findChild<QPushButton*>(qsl("mainEmptyQuickConnectBtn"));
            auto* pHints = mudlet::self()->findChild<QLabel*>(qsl("mainWindowEmptyHints"));
            QVERIFY2(pEmptyState && pEmblem && pOpenBtn && pQcBtn && pHints, "Expected polished empty main window state widgets");
            QVERIFY2(pEmptyState->isVisibleTo(mudlet::self()), "Empty main window state should be visible when zero profiles are open");
            QVERIFY(!pEmblem->pixmap().isNull());
            QCOMPARE(pOpenBtn->property(uiDesign::scmProp_primaryButton).toBool(), true);
            QVERIFY(!pHints->text().isEmpty());

            pQcBtn->click();
            QCoreApplication::processEvents();
            QTest::qWait(50);
            auto* pQcInput = pDialog->findChild<QLineEdit*>(qsl("connectionQuickConnectInput"));
            QVERIFY(pQcInput);
            QVERIFY(pQcInput->isVisible());
        }
    }

    void test_profileManagerSmartFiltersLiveStatusBackupAndRecents()
    {
        auto* pDialog = dialog();
        auto* pMain = mudlet::self();
        QVERIFY(pDialog && pMain);
        pDialog->show();
        QCoreApplication::processEvents();

        // Section 2: Profile Manager — Smart quick-filter chips (Has notes, Saved password, This week),
        // opt-in live server status probe, timestamped .zip backup snapshot, and Empty Main Window recents strip.
        {
            const QString richProf = qsl("RoadmapRichProfile");
            const QString bareProf = qsl("RoadmapBareProfile");
            const QString spaceProf = qsl("Backup A B");
            const QString underProf = qsl("Backup A_B");
            const QString shortProf = qsl("Backup A");
            const QString dashProf = qsl("Backup A-B");
            const auto cleanupProfiles = qScopeGuard([&]() {
                for (const QString& prof : {richProf, bareProf, spaceProf, underProf, shortProf, dashProf}) {
                    QDir(MudletApp::getMudletPath(enums::profileHomePath, prof)).removeRecursively();
                    for (const QString& snap : pDialog->listProfileBackupSnapshots(prof)) {
                        QFile::remove(snap);
                    }
                }
                pDialog->setLiveServerStatusEnabled(false);
                pDialog->fillout_form();
                QCoreApplication::processEvents();
            });

            QTcpServer localServer;
            QVERIFY(localServer.listen(QHostAddress::LocalHost, 0));

            QVERIFY(MudletApp::writeProfileData(richProf, qsl("url"), qsl("127.0.0.1")).first);
            QVERIFY(MudletApp::writeProfileData(richProf, qsl("port"), QString::number(localServer.serverPort())).first);
            QVERIFY(MudletApp::writeProfileData(richProf, qsl("description"), qsl("Main healer notes")).first);
            QVERIFY(MudletApp::writeProfileData(richProf, qsl("password"), qsl("demo-secret")).first);
            QVERIFY(QDir().mkpath(qsl("%1/current").arg(MudletApp::getMudletPath(enums::profileHomePath, richProf))));
            {
                QFile xmlFile(qsl("%1/current/24-12-2026#20-00-00.xml").arg(MudletApp::getMudletPath(enums::profileHomePath, richProf)));
                QVERIFY(xmlFile.open(QIODevice::WriteOnly));
                xmlFile.write(
                        R"(<?xml version="1.0" encoding="UTF-8"?><!DOCTYPE MudletPackage><MudletPackage version="1.001"><HostPackage><Host mProxyPassword="backup-proxy-secret"/></HostPackage></MudletPackage>)");
            }
            QVERIFY(MudletApp::writeProfileData(bareProf, qsl("url"), qsl("bare.example.org")).first);
            QVERIFY(MudletApp::writeProfileData(bareProf, qsl("port"), qsl("4000")).first);

            pDialog->fillout_form();
            auto* pTabs = pDialog->findChild<QTabBar*>(qsl("gamesTabBar"));
            QVERIFY(pTabs);
            pTabs->setCurrentIndex(0);
            QCoreApplication::processEvents();

            auto* pWeekChip = pDialog->findChild<QToolButton*>(qsl("connectionFilterRecentWeekChip"));
            auto* pLiveChip = pDialog->findChild<QToolButton*>(qsl("connectionLiveStatusChip"));
            QVERIFY(pWeekChip && pLiveChip);
            QVERIFY2(pDialog->findChild<QToolButton*>(qsl("connectionFilterNotesChip")) == nullptr, "Has notes chip should be removed");
            QVERIFY2(pDialog->findChild<QToolButton*>(qsl("connectionFilterPasswordChip")) == nullptr, "Saved password chip should be removed");

            const auto isProfileVisible = [pDialog](const QString& name) {
                const auto found = pDialog->findData(*pDialog->listWidget_profiles, name, dlgConnectionProfiles::csmNameRole);
                return !found.isEmpty() && !found.first()->isHidden();
            };

            QVERIFY(isProfileVisible(richProf));
            QVERIFY(isProfileVisible(bareProf));

            // Opt-in live server status probe reaches our localhost TCP listener and reports online latency
            // without colliding with draft role flags, and automatically resumes when switching back from Featured Games
            QVERIFY(!pDialog->liveServerStatusEnabled());
            pDialog->setLiveServerStatusEnabled(true);
            QVERIFY(pDialog->liveServerStatusEnabled());
            QVERIFY2(QTest::qWaitFor(
                             [&]() {
                                 const auto found = pDialog->findData(*pDialog->listWidget_profiles, richProf, dlgConnectionProfiles::csmNameRole);
                                 return !found.isEmpty() && found.first()->data(dlgConnectionProfiles::csmLiveReachStateRole).toInt() == 1;
                             },
                             4000),
                     "Expected localhost TCP probe to mark profile online");
            {
                const auto found = pDialog->findData(*pDialog->listWidget_profiles, richProf, dlgConnectionProfiles::csmNameRole);
                QVERIFY(!found.isEmpty());
                QVERIFY(found.first()->data(dlgConnectionProfiles::csmLiveLatencyMsRole).toInt() > 0);
                // Switching Featured Games -> My profiles with Live status saved ON must restore online probe state
                pTabs->setCurrentIndex(1);
                QCoreApplication::processEvents();
                pTabs->setCurrentIndex(0);
                QCoreApplication::processEvents();
                QVERIFY2(QTest::qWaitFor(
                                 [&]() {
                                     const auto refound = pDialog->findData(*pDialog->listWidget_profiles, richProf, dlgConnectionProfiles::csmNameRole);
                                     return !refound.isEmpty() && refound.first()->data(dlgConnectionProfiles::csmLiveReachStateRole).toInt() == 1;
                                 },
                                 4000),
                         "Expected switching back to My profiles with Live status ON to probe/apply live status");
            }
            pDialog->setLiveServerStatusEnabled(false);
            QVERIFY(!pDialog->liveServerStatusEnabled());

            // Connection-only profile (no current/*.xml) must fail backup cleanly rather than creating an unrestorable .zip
            QString bareBackupPath;
            QString bareBackupErr;
            QVERIFY2(!pDialog->createProfileBackupSnapshot(bareProf, &bareBackupPath, &bareBackupErr), "Backup must refuse connection-only profiles with no current/*.xml");
            QVERIFY2(!bareBackupErr.isEmpty(), "Expected explanatory error when refusing connection-only backup");

            // One-click timestamped .zip backup snapshot creates distinct non-overwriting archives,
            // strips legacy mProxyPassword, and isolates similarly named profiles (A B vs A_B, A vs A-B)
            QString backupZipPath;
            QString backupZipPath2;
            QString backupErr;
            QVERIFY2(pDialog->createProfileBackupSnapshot(richProf, &backupZipPath, &backupErr), qPrintable(backupErr));
            QVERIFY2(pDialog->createProfileBackupSnapshot(richProf, &backupZipPath2, &backupErr), qPrintable(backupErr));
            QVERIFY(QFileInfo::exists(backupZipPath));
            QVERIFY(QFileInfo::exists(backupZipPath2));
            QVERIFY2(backupZipPath != backupZipPath2, "Back-to-back backup snapshots must not overwrite each other");
            const QStringList snaps = pDialog->listProfileBackupSnapshots(richProf);
            QVERIFY2(snaps.contains(backupZipPath) && snaps.contains(backupZipPath2), qPrintable(snaps.join(qsl(", "))));

            for (const QString& prof : {spaceProf, underProf, shortProf, dashProf}) {
                QVERIFY(MudletApp::writeProfileData(prof, qsl("url"), qsl("iso.example.org")).first);
                QVERIFY(MudletApp::writeProfileData(prof, qsl("port"), qsl("4000")).first);
                QVERIFY(QDir().mkpath(qsl("%1/current").arg(MudletApp::getMudletPath(enums::profileHomePath, prof))));
                QFile xf(qsl("%1/current/save.xml").arg(MudletApp::getMudletPath(enums::profileHomePath, prof)));
                QVERIFY(xf.open(QIODevice::WriteOnly));
                xf.write(R"(<?xml version="1.0" encoding="UTF-8"?><!DOCTYPE MudletPackage><MudletPackage version="1.001"/>)");
            }
            QString spPath, unPath, shPath, daPath;
            QVERIFY(pDialog->createProfileBackupSnapshot(spaceProf, &spPath, &backupErr));
            QVERIFY(pDialog->createProfileBackupSnapshot(underProf, &unPath, &backupErr));
            QVERIFY(pDialog->createProfileBackupSnapshot(shortProf, &shPath, &backupErr));
            QVERIFY(pDialog->createProfileBackupSnapshot(dashProf, &daPath, &backupErr));
            QCOMPARE(pDialog->listProfileBackupSnapshots(spaceProf), QStringList{spPath});
            QCOMPARE(pDialog->listProfileBackupSnapshots(underProf), QStringList{unPath});
            QCOMPARE(pDialog->listProfileBackupSnapshots(shortProf), QStringList{shPath});
            QCOMPARE(pDialog->listProfileBackupSnapshots(dashProf), QStringList{daPath});

            // Empty Main Window "Continue playing" recents strip displays our saved profiles
            // and clicking a recent button actually opens a closed saved profile via openProfile()
            pMain->refreshEmptyMainWindowRecents();
            QCoreApplication::processEvents();
            auto* pRecentsSec = pMain->findChild<QWidget*>(qsl("mainEmptyRecentsSection"));
            auto* pRecentBtn0 = pMain->findChild<QToolButton*>(qsl("mainEmptyRecentBtn_0"));
            QVERIFY2(pRecentsSec && pRecentsSec->isVisibleTo(pMain), "Expected Continue playing recents strip on empty main window");
            QVERIFY2(pRecentBtn0 != nullptr && !pRecentBtn0->property("recentProfileName").toString().isEmpty(), "Expected at least one quick-launch recent profile button");
            const QString recentTarget = pRecentBtn0->property("recentProfileName").toString();
            QVERIFY(!HostManager::self()->getHost(recentTarget));
            pRecentBtn0->click();
            QCoreApplication::processEvents();
            QVERIFY2(HostManager::self()->getHost(recentTarget) != nullptr, qPrintable(qsl("Clicking Continue playing recent button did not open closed profile '%1'").arg(recentTarget)));
            pMain->requestProfileClose(recentTarget);
            QCoreApplication::processEvents();
        }
    }

    void test_mainToolBarFitCustomizerAndCommandPalette()
    {
        auto* pMain = mudlet::self();
        QVERIFY(pMain && pMain->mpMainToolBar);
        QToolBar* pBar = pMain->mpMainToolBar;
        auto* pMore = pBar->findChild<QToolButton*>(qsl("qt_toolbar_ext_button"), Qt::FindDirectChildrenOnly);
        QVERIFY(pMore);

        const QFont savedToolBtnFont = QApplication::font("QToolButton");
        const QFont savedAppFont = QApplication::font();
        const QSize savedMainSize = pMain->size();
        const int savedIconSize = pMain->mToolbarIconSize;
        const bool wasVisible = pBar->isVisible();
        const auto savedDensity = pMain->mainToolBarDensity();
        const QStringList savedHidden = pMain->mainToolBarHiddenButtons();
        const auto restore = qScopeGuard([&]() {
            pMain->resetMainToolBarButtons();
            for (const QString& name : savedHidden) {
                pMain->setMainToolBarButtonHidden(name, true);
            }
            pMain->setMainToolBarDensity(savedDensity);
            QApplication::setFont(savedAppFont);
            QApplication::setFont(savedToolBtnFont, "QToolButton");
            pMain->setToolBarIconSize(savedIconSize);
            pMain->restyleMainToolBar();
            pMain->resize(savedMainSize);
            pBar->setVisible(wasVisible);
            QCoreApplication::processEvents();
        });

        pMain->setToolBarVisibility(enums::visibleAlways);
        pMain->setToolBarIconSize(3);
        pMain->show();
        QVERIFY(QTest::qWaitForWindowExposed(pMain));

        QFont wideMono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
        wideMono.setPointSize(13);
        wideMono.setWeight(QFont::DemiBold);
        QApplication::setFont(wideMono);
        QApplication::setFont(wideMono, "QToolButton");
        pMain->restyleMainToolBar();

        const auto countHiddenVisibleActions = [pBar]() {
            int hidden = 0;
            for (QAction* pAction : pBar->actions()) {
                const QWidget* pW = pBar->widgetForAction(pAction);
                if (pW && pAction->isVisible() && !pAction->isSeparator() && pW->isHidden()) {
                    ++hidden;
                }
            }
            return hidden;
        };

        // Adaptive toolbar fit keeps all 20 buttons visible without overflow on wide desktop and 1600px widths
        pMain->resize(2048, 800);
        QCoreApplication::sendPostedEvents();
        QCoreApplication::processEvents();
        QTRY_COMPARE(countHiddenVisibleActions(), 0);
        QVERIFY2(!pMore->isVisible(), qPrintable(qsl("Expected zero overflow at 2048px with 13pt mono font; overflow text='%1'").arg(pMore->text())));

        pMain->resize(1600, 800);
        QCoreApplication::sendPostedEvents();
        QCoreApplication::processEvents();
        QTRY_COMPARE(countHiddenVisibleActions(), 0);
        QVERIFY2(!pMore->isVisible(), qPrintable(qsl("Expected adaptive fit to keep zero overflow at 1600px; overflow text='%1'").arg(pMore->text())));

        // Main Toolbar customizer (density presets + hide/reset)
        pMain->setMainToolBarDensity(mudlet::MainToolBarDensity::IconOnly);
        QCOMPARE(pMain->mainToolBarDensity(), mudlet::MainToolBarDensity::IconOnly);
        QCOMPARE(pBar->toolButtonStyle(), Qt::ToolButtonIconOnly);

        pMain->setMainToolBarDensity(mudlet::MainToolBarDensity::Standard);
        QCOMPARE(pMain->mainToolBarDensity(), mudlet::MainToolBarDensity::Standard);
        QCOMPARE(pBar->toolButtonStyle(), Qt::ToolButtonTextUnderIcon);

        pMain->setMainToolBarButtonHidden(qsl("mainToolBar_irc"), true);
        QVERIFY(pMain->mainToolBarHiddenButtons().contains(qsl("mainToolBar_irc")));
        pMain->resetMainToolBarButtons();
        QVERIFY(pMain->mainToolBarHiddenButtons().isEmpty());

        // Global Command Palette fuzzy scorer + interactive filter dialog
        QVERIFY(TCommandPalette::fuzzyMatchScore(qsl("pref"), qsl("Preferences")) > TCommandPalette::fuzzyMatchScore(qsl("pref"), qsl("Open Profile References")));
        QCOMPARE(TCommandPalette::fuzzyMatchScore(qsl("zzz"), qsl("Preferences")), -1);

        pMain->showCommandPalette();
        QCoreApplication::processEvents();
        TCommandPalette* pPalette = pMain->commandPalette();
        QVERIFY(pPalette && pPalette->isVisible());
        QVERIFY(pPalette->visibleResultCount() >= 5);
        pPalette->searchInput()->setText(qsl("toolbar"));
        QCoreApplication::processEvents();
        QVERIFY2(pPalette->visibleResultCount() >= 3, "Expected toolbar density actions in Command Palette");
        pPalette->close();
    }

    void test_groupedLiveStatusAndGroupContextMenu()
    {
        auto* pDialog = dialog();
        QVERIFY(pDialog);
        pDialog->show();
        QCoreApplication::processEvents();

        const QString onlineAlt1 = qsl("LiveGrpOnline1");
        const QString onlineAlt2 = qsl("LiveGrpOnline2");
        const QString offlineAlt1 = qsl("LiveGrpOffline1");
        const QString offlineAlt2 = qsl("LiveGrpOffline2");
        const QStringList created{onlineAlt1, onlineAlt2, offlineAlt1, offlineAlt2};

        const auto cleanup = qScopeGuard([&]() {
            pDialog->setLiveServerStatusEnabled(false);
            pDialog->clearAllFilters();
            for (const QString& name : created) {
                QDir(MudletApp::getMudletPath(enums::profileHomePath, name)).removeRecursively();
            }
            if (auto* pSettings = MudletApp::getQSettings()) {
                pSettings->remove(qsl("connectionDialogExpandedServers"));
                pSettings->remove(qsl("connectionDialogGroupByServer"));
            }
            pDialog->fillout_form();
            QCoreApplication::processEvents();
        });

        QTcpServer onlineServer;
        QVERIFY(onlineServer.listen(QHostAddress::LocalHost, 0));
        const quint16 onlinePort = onlineServer.serverPort();

        quint16 closedPort = 0;
        {
            QTcpServer tempServer;
            QVERIFY(tempServer.listen(QHostAddress::LocalHost, 0));
            closedPort = tempServer.serverPort();
        }

        for (const QString& name : created) {
            QVERIFY(QDir().mkpath(MudletApp::getMudletPath(enums::profileHomePath, name)));
        }
        for (const QString& name : {onlineAlt1, onlineAlt2}) {
            QVERIFY(MudletApp::writeProfileData(name, qsl("url"), qsl("127.0.0.1")).first);
            QVERIFY(MudletApp::writeProfileData(name, qsl("port"), QString::number(onlinePort)).first);
            QVERIFY(MudletApp::writeProfileData(name, qsl("ssl_tsl"), QString::number(Qt::Unchecked)).first);
        }
        for (const QString& name : {offlineAlt1, offlineAlt2}) {
            QVERIFY(MudletApp::writeProfileData(name, qsl("url"), qsl("127.0.0.1")).first);
            QVERIFY(MudletApp::writeProfileData(name, qsl("port"), QString::number(closedPort)).first);
            QVERIFY(MudletApp::writeProfileData(name, qsl("ssl_tsl"), QString::number(Qt::Unchecked)).first);
        }

        auto* pTabs = pDialog->findChild<QTabBar*>(qsl("gamesTabBar"));
        auto* pSearch = pDialog->findChild<QLineEdit*>(qsl("connectionSearchInput"));
        QVERIFY(pTabs && pSearch);
        pTabs->setCurrentIndex(0);
        pDialog->fillout_form();
        QCoreApplication::processEvents();

        auto findGroupHeaderByKey = [pDialog](const QString& groupKey) -> QListWidgetItem* {
            for (int i = 0; i < pDialog->listWidget_profiles->count(); ++i) {
                auto* pItem = pDialog->listWidget_profiles->item(i);
                if (pItem->data(dlgConnectionProfiles::csmRowKindRole).toInt() == static_cast<int>(dlgConnectionProfiles::RowKind::ServerGroupHeader)
                    && pItem->data(dlgConnectionProfiles::csmGroupKeyRole).toString() == groupKey) {
                    return pItem;
                }
            }
            return nullptr;
        };
        const auto isProfileVisible = [pDialog](const QString& name) {
            const auto found = pDialog->findData(*pDialog->listWidget_profiles, name, dlgConnectionProfiles::csmNameRole);
            return !found.isEmpty() && !found.first()->isHidden();
        };

        const QString onlineGroupKey = qsl("127.0.0.1:%1").arg(onlinePort);
        const QString offlineGroupKey = qsl("127.0.0.1:%1").arg(closedPort);
        QListWidgetItem* pOnlineHeader = findGroupHeaderByKey(onlineGroupKey);
        QListWidgetItem* pOfflineHeader = findGroupHeaderByKey(offlineGroupKey);
        QVERIFY2(pOnlineHeader, "Expected two alts on localhost onlinePort to form a collapsed server group");
        QVERIFY2(pOfflineHeader, "Expected two alts on localhost closedPort to form a collapsed server group");
        QVERIFY(pOnlineHeader->data(dlgConnectionProfiles::csmGroupCollapsedRole).toBool());

        // 1. ServerGroupHeader right-click menu exposes Expand/Collapse, Expand/Collapse all, Add alt, and Show/Refresh live status
        {
            QMenu menu;
            pDialog->populateServerGroupContextMenu(menu, pOnlineHeader);
            auto* pToggleAct = menu.findChild<QAction*>(qsl("connectionGroupMenuToggle"));
            auto* pExpandAllAct = menu.findChild<QAction*>(qsl("connectionGroupMenuExpandAll"));
            auto* pCollapseAllAct = menu.findChild<QAction*>(qsl("connectionGroupMenuCollapseAll"));
            auto* pAddAltAct = menu.findChild<QAction*>(qsl("connectionGroupMenuAddAlt"));
            auto* pLiveAct = menu.findChild<QAction*>(qsl("connectionGroupMenuLiveStatus"));
            QVERIFY(pToggleAct && pExpandAllAct && pCollapseAllAct && pAddAltAct && pLiveAct);
            QCOMPARE(pToggleAct->text(), qsl("Expand group"));
            QVERIFY(pExpandAllAct->isEnabled());
            QVERIFY(!pCollapseAllAct->isEnabled());
            QCOMPARE(pLiveAct->text(), qsl("Show live status"));

            // Expand group via menu action
            pToggleAct->trigger();
            QCoreApplication::processEvents();
            QVERIFY(!pOnlineHeader->data(dlgConnectionProfiles::csmGroupCollapsedRole).toBool());
            QVERIFY(isProfileVisible(onlineAlt1));
            QVERIFY(pOfflineHeader->data(dlgConnectionProfiles::csmGroupCollapsedRole).toBool());

            // Expand all groups via menu action
            pExpandAllAct->trigger();
            QCoreApplication::processEvents();
            QVERIFY(!pOfflineHeader->data(dlgConnectionProfiles::csmGroupCollapsedRole).toBool());
            QVERIFY(isProfileVisible(offlineAlt1));

            // Collapse all groups via menu action
            QMenu menu2;
            pDialog->populateServerGroupContextMenu(menu2, pOnlineHeader);
            auto* pToggleAct2 = menu2.findChild<QAction*>(qsl("connectionGroupMenuToggle"));
            auto* pCollapseAllAct2 = menu2.findChild<QAction*>(qsl("connectionGroupMenuCollapseAll"));
            QVERIFY(pToggleAct2 && pCollapseAllAct2);
            QCOMPARE(pToggleAct2->text(), qsl("Collapse group"));
            QVERIFY(pCollapseAllAct2->isEnabled());
            pCollapseAllAct2->trigger();
            QCoreApplication::processEvents();
            QVERIFY(pOnlineHeader->data(dlgConnectionProfiles::csmGroupCollapsedRole).toBool());
            QVERIFY(pOfflineHeader->data(dlgConnectionProfiles::csmGroupCollapsedRole).toBool());

            // Enable live status via menu action
            pLiveAct->trigger();
            QCoreApplication::processEvents();
            QVERIFY(pDialog->liveServerStatusEnabled());
        }

        // 2. Live status rolls up online latency and offline state onto collapsed ServerGroupHeader rows
        QVERIFY2(QTest::qWaitFor(
                         [&]() {
                             auto* hdr = findGroupHeaderByKey(onlineGroupKey);
                             return hdr && hdr->data(dlgConnectionProfiles::csmLiveReachStateRole).toInt() == 1 && hdr->data(dlgConnectionProfiles::csmLiveLatencyMsRole).toInt() > 0;
                         },
                         5000),
                 "Expected collapsed ServerGroupHeader to inherit online reachability and positive ping ms");
        QVERIFY2(QTest::qWaitFor(
                         [&]() {
                             auto* hdr = findGroupHeaderByKey(offlineGroupKey);
                             return hdr && hdr->data(dlgConnectionProfiles::csmLiveReachStateRole).toInt() == -1;
                         },
                         6000),
                 "Expected collapsed ServerGroupHeader for closed port to inherit offline reachability");

        // Context menu switches to "Refresh live status" while Live status is active
        {
            QMenu liveMenu;
            pDialog->populateServerGroupContextMenu(liveMenu, pOnlineHeader);
            auto* pRefreshAct = liveMenu.findChild<QAction*>(qsl("connectionGroupMenuLiveStatus"));
            QVERIFY(pRefreshAct);
            QCOMPARE(pRefreshAct->text(), qsl("Refresh live status"));
        }

        // Switching Featured Games -> My profiles preserves rolled-up group live status
        pTabs->setCurrentIndex(1);
        QCoreApplication::processEvents();
        pTabs->setCurrentIndex(0);
        QCoreApplication::processEvents();
        QVERIFY2(QTest::qWaitFor(
                         [&]() {
                             auto* hdr = findGroupHeaderByKey(onlineGroupKey);
                             return hdr && hdr->data(dlgConnectionProfiles::csmLiveReachStateRole).toInt() == 1;
                         },
                         4000),
                 "Expected ServerGroupHeader to preserve live status after switching tabs");

        // Disabling Live status clears ServerGroupHeader reachability
        pDialog->setLiveServerStatusEnabled(false);
        pOnlineHeader = findGroupHeaderByKey(onlineGroupKey);
        QVERIFY(pOnlineHeader);
        QCOMPARE(pOnlineHeader->data(dlgConnectionProfiles::csmLiveReachStateRole).toInt(), 0);
        QCOMPARE(pOnlineHeader->data(dlgConnectionProfiles::csmLiveLatencyMsRole).toInt(), 0);

        // 3. ServerGroupHeader count reflects matching profiles while filtered (1) and stays collapsible while filtered
        pSearch->setText(onlineAlt1);
        QCoreApplication::processEvents();
        pOnlineHeader = findGroupHeaderByKey(onlineGroupKey);
        QVERIFY(pOnlineHeader && !pOnlineHeader->isHidden());
        QCOMPARE(pOnlineHeader->data(dlgConnectionProfiles::csmGroupCountRole).toInt(), 1);
        QVERIFY(!pOnlineHeader->data(dlgConnectionProfiles::csmGroupCollapsedRole).toBool());
        QVERIFY(isProfileVisible(onlineAlt1));
        QVERIFY(!isProfileVisible(onlineAlt2));

        emit pDialog->listWidget_profiles->itemClicked(pOnlineHeader);
        QCoreApplication::processEvents();
        QVERIFY2(pOnlineHeader->data(dlgConnectionProfiles::csmGroupCollapsedRole).toBool(), "ServerGroupHeader must be collapsible while a filter is active");
        QVERIFY2(!isProfileVisible(onlineAlt1), "Collapsing a ServerGroupHeader while filtered must hide its child rows");

        emit pDialog->listWidget_profiles->itemClicked(pOnlineHeader);
        QCoreApplication::processEvents();
        QVERIFY2(!pOnlineHeader->data(dlgConnectionProfiles::csmGroupCollapsedRole).toBool(), "Clicking a collapsed ServerGroupHeader while filtered must re-expand it");
        QVERIFY2(isProfileVisible(onlineAlt1), "Re-expanding a ServerGroupHeader while filtered must reveal matching children");

        pDialog->clearAllFilters();
        QCoreApplication::processEvents();
        pOnlineHeader = findGroupHeaderByKey(onlineGroupKey);
        QVERIFY(pOnlineHeader);
        QCOMPARE(pOnlineHeader->data(dlgConnectionProfiles::csmGroupCountRole).toInt(), 2);
    }
};

MUDLET_GROUPED_TEST_MAIN(ConnectionDialogBadgesAndArtworkTest)
#include "ConnectionDialogBadgesAndArtworkTest.moc"

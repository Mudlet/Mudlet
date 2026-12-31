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
#ifdef INCLUDE_DEV_FEEDBACK_TOOLS
#include "DevFeedbackTools.h"
#endif
#include "HostManager.h"
#include "MudletApp.h"
#include "PixelTestHelper.h"
#include "ProfileSessionTestHelper.h"
#include "TCommandPalette.h"
#include "TGameDetails.h"
#ifdef INCLUDE_MCPSERVER
#include "TMCPServer.h"
#endif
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
#ifdef INCLUDE_MCPSERVER
#include <QHttpHeaders>
#endif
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

#ifdef INCLUDE_DEV_FEEDBACK_TOOLS
    void test_devFeedbackOverlayInspectorAndMcpTools()
    {
        auto* pDialog = dialog();
        QVERIFY(pDialog);
        pDialog->show();
        QCoreApplication::processEvents();

        // 1. Widget inspector must strictly redact password fields while exposing normal fields
        pDialog->host_name_entry->setText(qsl("aardmud.org"));
        pDialog->character_password_entry->setEchoMode(QLineEdit::Password);
        pDialog->character_password_entry->setText(qsl("TopSecretPassword99"));
        QCoreApplication::processEvents();

        const QJsonObject passHit = DevUiInspector::inspectWidget(pDialog, pDialog->character_password_entry);
        QCOMPARE(passHit.value(qsl("objectName")).toString(), qsl("character_password_entry"));
        QCOMPARE(passHit.value(qsl("text")).toString(), qsl("[redacted]"));
        QCOMPARE(passHit.value(qsl("passwordRedacted")).toBool(), true);
        QVERIFY(!passHit.value(qsl("parentChain")).toArray().isEmpty());

        const QJsonObject hostHit = DevUiInspector::inspectWidget(pDialog, pDialog->host_name_entry);
        QCOMPARE(hostHit.value(qsl("objectName")).toString(), qsl("host_name_entry"));
        QCOMPARE(hostHit.value(qsl("text")).toString(), qsl("aardmud.org"));
        QVERIFY(!hostHit.contains(qsl("passwordRedacted")));

        // Clear typed test password right away
        pDialog->character_password_entry->clear();

        // 2. Real mouse drawing (Box drag) + Select-mode widget click + Pin on dlgConnectionProfiles,
        // plus verifying findTargetWindow prefers Profile Manager over empty main window.
        if (mudlet::self()) {
            mudlet::self()->show();
            QCoreApplication::processEvents();
        }
        QCOMPARE(DevUiInspector::findTargetWindow(QString(), {}, mudlet::self()), static_cast<QWidget*>(pDialog));

        const QRect hostRect(pDialog->host_name_entry->mapTo(pDialog, QPoint(0, 0)), pDialog->host_name_entry->size());
        QVERIFY(hostRect.isValid() && !hostRect.isEmpty());

        QImage cleanImg;
        QImage annotatedImg;
        QJsonArray annotationsJson;
        QJsonObject widgetsDump;
        {
            DevAnnotationOverlay overlay(pDialog);
            overlay.show();
            QCoreApplication::processEvents();
            QVERIFY(!overlay.testAttribute(Qt::WA_TranslucentBackground));

            // 2a. Real mouse drag with Box tool directly on dlgConnectionProfiles
            overlay.setActiveTool(DevAnnotationTool::Box);
            const QPoint dragStart = hostRect.topLeft() + QPoint(2, 2);
            const QPoint dragEnd = hostRect.bottomRight() - QPoint(2, 2);
            QTest::mousePress(&overlay, Qt::LeftButton, Qt::NoModifier, dragStart);
            QTest::mouseMove(&overlay, dragEnd);
            QTest::mouseRelease(&overlay, Qt::LeftButton, Qt::NoModifier, dragEnd);
            QCoreApplication::processEvents();
            QCOMPARE(overlay.shapes().size(), 1);
            QCOMPARE(overlay.shapes().at(0).tool, DevAnnotationTool::Box);
            QCOMPARE(overlay.shapes().at(0).widgetHit.value(qsl("objectName")).toString(), qsl("host_name_entry"));

            // 2b. Real mouse click with Select (Inspect) tool selects & outlines the hovered widget
            overlay.setActiveTool(DevAnnotationTool::Inspect);
            QTest::mouseMove(&overlay, hostRect.center());
            QTest::mousePress(&overlay, Qt::LeftButton, Qt::NoModifier, hostRect.center());
            QTest::mouseRelease(&overlay, Qt::LeftButton, Qt::NoModifier, hostRect.center());
            QCoreApplication::processEvents();
            QCOMPARE(overlay.shapes().size(), 2);
            QCOMPARE(overlay.shapes().at(1).widgetHit.value(qsl("objectName")).toString(), qsl("host_name_entry"));
            QVERIFY(overlay.shapes().at(1).note.contains(qsl("host_name_entry")));

            // 2c. Pin with custom note
            DevAnnotationShape pin;
            pin.tool = DevAnnotationTool::Pin;
            pin.colorSlot = 2;
            pin.points = {QPointF(hostRect.center())};
            pin.note = qsl("Tighten spacing here");
            overlay.addAnnotationShape(pin);
            QCOMPARE(overlay.shapes().size(), 3);

            QVERIFY(overlay.buildCapture(cleanImg, annotatedImg, annotationsJson, widgetsDump));
            QVERIFY(!cleanImg.isNull());
            QVERIFY(!annotatedImg.isNull());
            QCOMPARE(cleanImg.size(), annotatedImg.size());
            QVERIFY2(cleanImg != annotatedImg, "Annotated screenshot must differ visually from the clean capture");
            QCOMPARE(annotationsJson.size(), 3);
            QCOMPARE(annotationsJson.at(2).toObject().value(qsl("note")).toString(), qsl("Tighten spacing here"));
            QVERIFY(widgetsDump.value(qsl("count")).toInt() > 5);
        }
        QCoreApplication::processEvents();

        // 3. Persistent feedback store + DevChatPanel staging & disk round-trip
        QTemporaryDir tempInbox;
        QVERIFY(tempInbox.isValid());
        DevFeedbackController controller(tempInbox.path());
        DevFeedbackStore* pStore = controller.store();
        QVERIFY(pStore);

        controller.showChatPanel();
        QVERIFY(controller.chatPanel());
        auto* pTargetCombo = controller.chatPanel()->findChild<QComboBox*>(qsl("devChatTargetWindowCombo"));
        QVERIFY(pTargetCombo);
        QVERIFY(pTargetCombo->count() >= 1);
        QCOMPARE(controller.chatPanel()->selectedTargetWindow(), static_cast<QWidget*>(pDialog));

        controller.startAnnotation(nullptr);
        QVERIFY(controller.activeOverlay());
        QCOMPARE(controller.activeOverlay()->targetWindow(), static_cast<QWidget*>(pDialog));
        controller.stopAnnotation();

        controller.chatPanel()->stageCapture(pDialog, cleanImg, annotatedImg, annotationsJson, widgetsDump);
        QCoreApplication::processEvents();
        auto* pComposer = controller.chatPanel()->findChild<QPlainTextEdit*>(qsl("devChatComposer"));
        auto* pSendBtn = controller.chatPanel()->findChild<QPushButton*>(qsl("devChatSendBtn"));
        QVERIFY(pComposer && pSendBtn);
        pComposer->setPlainText(qsl("Host field padding feels slightly tight on narrow widths"));
        pSendBtn->click();
        QCoreApplication::processEvents();

        const QList<DevFeedbackMessage> stored = pStore->messages(qsl("open"));
        QCOMPARE(stored.size(), 1);
        const DevFeedbackMessage& firstMsg = stored.first();
        QCOMPARE(firstMsg.role, qsl("user"));
        QCOMPARE(firstMsg.status, qsl("open"));
        QCOMPARE(firstMsg.deliveryState, qsl("saved"));
        QVERIFY(QFileInfo::exists(firstMsg.cleanImagePath));
        QVERIFY(QFileInfo::exists(firstMsg.annotatedImagePath));
        QVERIFY(QFileInfo::exists(firstMsg.widgetsJsonPath));

        // Reload into a separate store instance to confirm chat.json atomic persistence
        DevFeedbackStore reloadedStore(tempInbox.path());
        QCOMPARE(reloadedStore.messages(qsl("all")).size(), 1);
        QCOMPARE(reloadedStore.messageById(firstMsg.id).text, firstMsg.text);

#ifdef INCLUDE_MCPSERVER
        // 4. End-to-end MCP server integration for all 6 dev feedback tools
        TMCPServer mcpServer;
        controller.attachToMCPServer(&mcpServer);
        const QString version = QString::fromLatin1(TMCPServer::MCP_PROTOCOL_VERSION);

        auto makeHeaders = [&](const QString& method, const QString& toolName = QString()) {
            QHttpHeaders headers;
            headers.append("MCP-Protocol-Version", version);
            headers.append("Mcp-Method", method);
            if (!toolName.isEmpty()) {
                headers.append("Mcp-Name", toolName);
            }
            headers.append("Authorization", qsl("Bearer %1").arg(mcpServer.authToken()).toUtf8());
            return headers;
        };
        auto callTool = [&](const QString& toolName, const QJsonObject& args) {
            QJsonObject meta;
            meta[QString::fromLatin1(TMCPServer::META_PROTOCOL_VERSION)] = version;
            meta[QString::fromLatin1(TMCPServer::META_CLIENT_CAPABILITIES)] = QJsonObject();
            QJsonObject params{{qsl("name"), toolName}, {qsl("arguments"), args}, {qsl("_meta"), meta}};
            QJsonObject req{{qsl("jsonrpc"), qsl("2.0")}, {qsl("id"), 1}, {qsl("method"), qsl("tools/call")}, {qsl("params"), params}};
            return mcpServer.handleMessage(QJsonDocument(req).toJson(QJsonDocument::Compact), makeHeaders(qsl("tools/call"), toolName));
        };

        // 4a. tools/list exposes all 6 dev tools
        {
            QJsonObject meta{{QString::fromLatin1(TMCPServer::META_PROTOCOL_VERSION), version}, {QString::fromLatin1(TMCPServer::META_CLIENT_CAPABILITIES), QJsonObject()}};
            QJsonObject req{{qsl("jsonrpc"), qsl("2.0")}, {qsl("id"), 1}, {qsl("method"), qsl("tools/list")}, {qsl("params"), QJsonObject{{qsl("_meta"), meta}}}};
            const MCPReply reply = mcpServer.handleMessage(QJsonDocument(req).toJson(QJsonDocument::Compact), makeHeaders(qsl("tools/list")));
            QCOMPARE(reply.status, QHttpServerResponse::StatusCode::Ok);
            const QJsonArray listed = reply.body.value(qsl("result")).toObject().value(qsl("tools")).toArray();
            QStringList names;
            for (const QJsonValue& v : listed) {
                names.append(v.toObject().value(qsl("name")).toString());
            }
            QVERIFY(names.contains(qsl("dev_chat_list")));
            QVERIFY(names.contains(qsl("dev_annotation_get")));
            QVERIFY(names.contains(qsl("dev_chat_reply")));
            QVERIFY(names.contains(qsl("ui_screenshot")));
            QVERIFY(names.contains(qsl("ui_inspect_widgets")));
            QVERIFY(names.contains(qsl("dev_annotations_trigger")));
        }

        // 4b. dev_chat_list returns the open user message and marks it 'seen' live in Dev Chat
        {
            const MCPReply reply = callTool(qsl("dev_chat_list"), QJsonObject{{qsl("status"), qsl("open")}});
            QCOMPARE(reply.status, QHttpServerResponse::StatusCode::Ok);
            const QJsonObject res = reply.body.value(qsl("result")).toObject();
            QCOMPARE(res.value(qsl("isError")).toBool(), false);
            const QJsonObject payload = QJsonDocument::fromJson(res.value(qsl("content")).toArray().at(0).toObject().value(qsl("text")).toString().toUtf8()).object();
            QCOMPARE(payload.value(qsl("totalMatching")).toInt(), 1);
            QCOMPARE(payload.value(qsl("messages")).toArray().at(0).toObject().value(qsl("id")).toString(), firstMsg.id);
            QCOMPARE(pStore->messageById(firstMsg.id).deliveryState, qsl("seen"));
            auto* pClientStatus = controller.chatPanel()->findChild<QLabel*>(qsl("devChatMcpClientStatus"));
            QVERIFY(pClientStatus && pClientStatus->text().contains(qsl("dev_chat_list")));
        }

        // 4c. dev_annotation_get returns JSON metadata + decodable base64 PNG image
        {
            const MCPReply reply = callTool(qsl("dev_annotation_get"), QJsonObject{{qsl("id"), firstMsg.id}, {qsl("include_clean"), true}});
            QCOMPARE(reply.status, QHttpServerResponse::StatusCode::Ok);
            const QJsonArray content = reply.body.value(qsl("result")).toObject().value(qsl("content")).toArray();
            QCOMPARE(content.size(), 3);
            QCOMPARE(content.at(0).toObject().value(qsl("type")).toString(), qsl("text"));
            QCOMPARE(content.at(1).toObject().value(qsl("type")).toString(), qsl("image"));
            QCOMPARE(content.at(1).toObject().value(qsl("mimeType")).toString(), qsl("image/png"));
            QImage decoded;
            QVERIFY(decoded.loadFromData(QByteArray::fromBase64(content.at(1).toObject().value(qsl("data")).toString().toLatin1()), "PNG"));
            QCOMPARE(decoded.size(), annotatedImg.size());
        }

        // 4d. dev_chat_reply posts live into Dev Chat and marks the original feedback resolved
        {
            const MCPReply reply =
                    callTool(qsl("dev_chat_reply"), QJsonObject{{qsl("text"), qsl("Widened the host field margin by 4px.")}, {qsl("in_reply_to"), firstMsg.id}, {qsl("mark_resolved"), true}});
            QCOMPARE(reply.status, QHttpServerResponse::StatusCode::Ok);
            QCOMPARE(reply.body.value(qsl("result")).toObject().value(qsl("isError")).toBool(), false);
            QCOMPARE(pStore->messageById(firstMsg.id).status, qsl("resolved"));
            QCOMPARE(pStore->messageById(firstMsg.id).deliveryState, qsl("replied"));
            QCOMPARE(pStore->messages(qsl("all")).size(), 2);
        }

        // 4e. ui_screenshot grabs the live connection dialog as an MCP image block
        {
            const MCPReply reply = callTool(qsl("ui_screenshot"), QJsonObject{{qsl("window"), qsl("connection")}});
            QCOMPARE(reply.status, QHttpServerResponse::StatusCode::Ok);
            const QJsonArray content = reply.body.value(qsl("result")).toObject().value(qsl("content")).toArray();
            QCOMPARE(content.size(), 2);
            QCOMPARE(content.at(1).toObject().value(qsl("type")).toString(), qsl("image"));
            QImage liveShot;
            QVERIFY(liveShot.loadFromData(QByteArray::fromBase64(content.at(1).toObject().value(qsl("data")).toString().toLatin1()), "PNG"));
            QVERIFY(!liveShot.isNull());
        }

        // 4f. ui_inspect_widgets supports both filtered tree and x/y point hit-testing
        {
            const MCPReply treeReply = callTool(qsl("ui_inspect_widgets"), QJsonObject{{qsl("window"), qsl("connection")}, {qsl("filter"), qsl("host_name")}});
            QCOMPARE(treeReply.status, QHttpServerResponse::StatusCode::Ok);
            const QString treeText = treeReply.body.value(qsl("result")).toObject().value(qsl("content")).toArray().at(0).toObject().value(qsl("text")).toString();
            QVERIFY(treeText.contains(qsl("host_name_entry")));

            const MCPReply hitReply = callTool(qsl("ui_inspect_widgets"), QJsonObject{{qsl("window"), qsl("connection")}, {qsl("x"), hostRect.center().x()}, {qsl("y"), hostRect.center().y()}});
            QCOMPARE(hitReply.status, QHttpServerResponse::StatusCode::Ok);
            const QJsonObject hitObj =
                    QJsonDocument::fromJson(hitReply.body.value(qsl("result")).toObject().value(qsl("content")).toArray().at(0).toObject().value(qsl("text")).toString().toUtf8()).object();
            QCOMPARE(hitObj.value(qsl("objectName")).toString(), qsl("host_name_entry"));
        }

        // 4g. dev_annotations_trigger drives spotlight and start/stop overlay remotely
        {
            const MCPReply spotReply = callTool(qsl("dev_annotations_trigger"),
                                                QJsonObject{{qsl("action"), qsl("spotlight")},
                                                            {qsl("window"), qsl("connection")},
                                                            {qsl("object_name"), qsl("host_name_entry")},
                                                            {qsl("label"), qsl("Check padding")},
                                                            {qsl("duration_ms"), 500}});
            QCOMPARE(spotReply.status, QHttpServerResponse::StatusCode::Ok);
            QCOMPARE(spotReply.body.value(qsl("result")).toObject().value(qsl("isError")).toBool(), false);

            const MCPReply startReply = callTool(qsl("dev_annotations_trigger"), QJsonObject{{qsl("action"), qsl("start")}, {qsl("window"), qsl("connection")}});
            QCOMPARE(startReply.status, QHttpServerResponse::StatusCode::Ok);
            QVERIFY(controller.activeOverlay() != nullptr);

            const MCPReply stopReply = callTool(qsl("dev_annotations_trigger"), QJsonObject{{qsl("action"), qsl("stop")}});
            QCOMPARE(stopReply.status, QHttpServerResponse::StatusCode::Ok);
            QVERIFY(controller.activeOverlay() == nullptr);
        }

        mcpServer.unregisterToolProvider(&controller);

        // 4h. Clicking Start MCP in DevChatPanel automatically steps to a free port when the requested port is busy
        {
            QTcpServer blocker;
            QVERIFY(blocker.listen(QHostAddress::LocalHost, 0));
            const quint16 busyPort = blocker.serverPort();
            auto* pPortSpin = controller.chatPanel()->findChild<QSpinBox*>(qsl("devChatMcpPortSpin"));
            auto* pToggleBtn = controller.chatPanel()->findChild<QPushButton*>(qsl("devChatMcpToggle"));
            auto* pNoticeLbl = controller.chatPanel()->findChild<QLabel*>(qsl("devChatMcpNotice"));
            QVERIFY(pPortSpin && pToggleBtn && pNoticeLbl);

            // Ensure MCP starts from off
            QString stopErr;
            mudlet::self()->setMCPEnabled(false, busyPort, stopErr);
            controller.chatPanel()->refreshMcpStatus();
            pPortSpin->setValue(busyPort);
            pToggleBtn->click();
            QCoreApplication::processEvents();

            QVERIFY2(!mudlet::self()->mcpEndpoint().isEmpty(), qPrintable(qsl("Expected MCP to start via fallback port when %1 was busy; notice: %2").arg(busyPort).arg(pNoticeLbl->text())));
            QVERIFY(mudlet::self()->mcpServerPort() != busyPort);
            QVERIFY(pNoticeLbl->isVisible());
            QVERIFY(pNoticeLbl->text().contains(QString::number(busyPort)));

            // Stop MCP cleanly
            pToggleBtn->click();
            QCoreApplication::processEvents();
            QVERIFY(mudlet::self()->mcpEndpoint().isEmpty());

            // Calling ensureMcpRunning() after explicit Stop respects suppression until reset,
            // and auto-starts cleanly on a fresh controller.
            QVERIFY(!controller.ensureMcpRunning());
            DevFeedbackController freshController(tempInbox.path());
            QVERIFY(freshController.ensureMcpRunning());
            QVERIFY(!mudlet::self()->mcpEndpoint().isEmpty());
            mudlet::self()->setMCPEnabled(false, busyPort, stopErr);
        }
#endif
        controller.chatPanel()->close();
        QCoreApplication::processEvents();
    }

    void test_devChatMultiProviderDropdownAndAllDispatch()
    {
        // 1. AppImage environment sanitization removes APPDIR pollution while keeping host paths
        {
            QTemporaryDir fakeHome;
            QVERIFY(fakeHome.isValid());
            QVERIFY(QDir(fakeHome.path()).mkpath(qsl(".local/bin")));

            QProcessEnvironment dirty;
            dirty.insert(qsl("HOME"), fakeHome.path());
            dirty.insert(qsl("APPDIR"), qsl("/tmp/.mount_MudletXYZ"));
            dirty.insert(qsl("APPIMAGE"), qsl("/opt/Mudlet.AppImage"));
            dirty.insert(qsl("PYTHONHOME"), qsl("/tmp/.mount_MudletXYZ/usr"));
            dirty.insert(qsl("LD_LIBRARY_PATH"), qsl("/tmp/.mount_MudletXYZ/lib%1/usr/local/lib").arg(QDir::listSeparator()));
            dirty.insert(qsl("QT_PLUGIN_PATH"), qsl("/tmp/.mount_MudletXYZ/plugins"));
            dirty.insert(qsl("PATH"), qsl("/usr/bin:/bin"));

            const QProcessEnvironment clean = DevAiDispatcher::sanitizedHostEnvironment(dirty, fakeHome.path());
            QVERIFY(!clean.contains(qsl("APPDIR")));
            QVERIFY(!clean.contains(qsl("APPIMAGE")));
            QVERIFY(!clean.contains(qsl("PYTHONHOME")));
            QVERIFY(!clean.contains(qsl("QT_PLUGIN_PATH")));
            QCOMPARE(clean.value(qsl("LD_LIBRARY_PATH")), qsl("/usr/local/lib"));
            QVERIFY(clean.value(qsl("PATH")).contains(QDir(fakeHome.path()).filePath(qsl(".local/bin"))));
        }

        // 2. Workspace detection locates sibling mudlet/ repo next to an AppImage binary
        {
            QTemporaryDir root;
            QVERIFY(root.isValid());
            QVERIFY(QDir(root.path()).mkpath(qsl("mudlet/src")));
            {
                QFile cmakeFile(QDir(root.path()).filePath(qsl("mudlet/CMakeLists.txt")));
                QVERIFY(cmakeFile.open(QIODevice::WriteOnly));
                cmakeFile.write("cmake_minimum_required(VERSION 3.25)\n");
            }
            const QString fakeAppImage = QDir(root.path()).filePath(qsl("Mudlet-profile-ux.AppImage"));
            QCOMPARE(DevAiDispatcher::detectWorkspaceDirectory(fakeAppImage, QDir::tempPath()), QDir(root.path()).filePath(qsl("mudlet")));
        }

        // 3. Output parsers handle Antigravity JSON, Claude v2.1 array JSON, and Codex JSONL + -o fallback
        {
            const QByteArray agyRaw = "I1219 19:50:00 server.go:1] log line\n{\"conversation_id\":\"conv-agy-42\",\"status\":\"SUCCESS\",\"response\":\"Tighten padding by 4px.\\n\"}\n";
            const auto [agyText, agySess] = DevAiDispatcher::parseProviderOutput(qsl("antigravity"), agyRaw);
            QCOMPARE(agyText, qsl("Tighten padding by 4px."));
            QCOMPARE(agySess, qsl("conv-agy-42"));

            const QByteArray claudeArr =
                    "[{\"type\":\"system\",\"session_id\":\"sess-claude-7\"},{\"type\":\"assistant\",\"message\":{\"content\":[{\"type\":\"text\",\"text\":\"Draft\"}]}},{\"type\":\"result\","
                    "\"session_id\":\"sess-claude-7\",\"result\":\"Use QFontMetricsF ceiling.\"}]";
            const auto [claudeText, claudeSess] = DevAiDispatcher::parseProviderOutput(qsl("claude"), claudeArr);
            QCOMPARE(claudeText, qsl("Use QFontMetricsF ceiling."));
            QCOMPARE(claudeSess, qsl("sess-claude-7"));

            const QByteArray codexJsonl = "{\"type\":\"thread.started\",\"thread_id\":\"thr-codex-99\"}\n"
                                          "{\"type\":\"item.completed\",\"item\":{\"id\":\"item_1\",\"type\":\"agent_message\",\"text\":\"JSONL reply\"}}\n";
            const auto [codexTextFile, codexSess] = DevAiDispatcher::parseProviderOutput(qsl("chatgpt"), codexJsonl, qsl("Final file reply"));
            QCOMPARE(codexTextFile, qsl("Final file reply"));
            QCOMPARE(codexSess, qsl("thr-codex-99"));
            const auto [codexTextStream, codexSess2] = DevAiDispatcher::parseProviderOutput(qsl("chatgpt"), codexJsonl);
            QCOMPARE(codexTextStream, qsl("JSONL reply"));
            QCOMPARE(codexSess2, qsl("thr-codex-99"));

            const QByteArray agyStreamRaw = "{\"event\":\"init\",\"conversation_id\":\"conv-stream-7\"}\n"
                                            "{\"event\":\"step_update\",\"step_update\":{\"conversation_id\":\"conv-stream-7\",\"step_index\":1,\"state\":\"ACTIVE\",\"step_type\":\"agent_response\","
                                            "\"text_delta\":\"Streamed \"}}\n"
                                            "{\"event\":\"result\",\"result\":{\"conversation_id\":\"conv-stream-7\",\"status\":\"SUCCESS\",\"response\":\"Streamed reply.\"}}\n";
            const DevAiParsedOutput agyStream = DevAiDispatcher::parseProviderResult(qsl("antigravity"), agyStreamRaw);
            QVERIFY(agyStream.structured && !agyStream.hasError);
            QCOMPARE(agyStream.sessionId, qsl("conv-stream-7"));
            QCOMPARE(agyStream.replyText, qsl("Streamed reply."));

            // Structured empty-response / denied-action JSON must NEVER leak raw JSON into Dev Chat
            const QByteArray agyDeniedRaw = "{\"conversation_id\":\"7c3f7d0b\",\"status\":\"SUCCESS\",\"response\":\"\",\"denied_actions\":[{\"action\":\"command\",\"display_name\":\"Bash\"}]}";
            const DevAiParsedOutput agyDenied = DevAiDispatcher::parseProviderResult(qsl("antigravity"), agyDeniedRaw);
            QVERIFY(agyDenied.structured);
            QVERIFY(agyDenied.hasError);
            QVERIFY(agyDenied.replyText.isEmpty());
            QVERIFY(agyDenied.errorMessage.contains(qsl("Bash")));
            QVERIFY(!agyDenied.errorMessage.contains(qsl("conversation_id")));

            const QByteArray claudeDeniedRaw = "[{\"type\":\"result\",\"session_id\":\"s-1\",\"is_error\":false,\"result\":\"\",\"permission_denials\":[{\"tool_name\":\"Bash\"}]}]";
            const DevAiParsedOutput claudeDenied = DevAiDispatcher::parseProviderResult(qsl("claude"), claudeDeniedRaw);
            QVERIFY(claudeDenied.structured);
            QVERIFY(claudeDenied.hasError);
            QVERIFY(claudeDenied.errorMessage.contains(qsl("Bash")));
            QVERIFY(!claudeDenied.errorMessage.contains(qsl("permission_denials")));

            // Live stream activity parsing extracts human-readable tool + file names and tracks edited files
            QStringList edited;
            const QJsonObject agyRead =
                    QJsonDocument::fromJson("{\"event\":\"step_update\",\"step_update\":{\"step_index\":2,\"state\":\"ACTIVE\",\"step_type\":\"tool\","
                                            "\"tool_name\":\"read_file\",\"tool_info\":{\"name\":\"read_file\",\"parameters\":{\"Path\":\"/repo/src/dlgConnectionProfiles.cpp\"}}}}")
                            .object();
            QCOMPARE(DevAiDispatcher::describeStreamActivity(qsl("antigravity"), agyRead, &edited), qsl("reading dlgConnectionProfiles.cpp"));
            QVERIFY(edited.isEmpty());

            const QJsonObject agyEdit =
                    QJsonDocument::fromJson("{\"event\":\"step_update\",\"step_update\":{\"step_index\":4,\"state\":\"ACTIVE\",\"step_type\":\"tool\","
                                            "\"tool_name\":\"edit_file\",\"tool_info\":{\"name\":\"edit_file\",\"parameters\":{\"Path\":\"/repo/src/dlgConnectionProfiles.cpp\"}}}}")
                            .object();
            QCOMPARE(DevAiDispatcher::describeStreamActivity(qsl("antigravity"), agyEdit, &edited), qsl("editing dlgConnectionProfiles.cpp"));
            QCOMPARE(edited, QStringList{qsl("dlgConnectionProfiles.cpp")});

            const QJsonObject agyCmd =
                    QJsonDocument::fromJson("{\"event\":\"step_update\",\"step_update\":{\"step_index\":5,\"state\":\"ACTIVE\",\"step_type\":\"tool\","
                                            "\"tool_name\":\"run_command\",\"tool_info\":{\"name\":\"run_command\",\"parameters\":{\"toolSummary\":\"Search for Discover games\"}}}}")
                            .object();
            QVERIFY(DevAiDispatcher::describeStreamActivity(qsl("antigravity"), agyCmd, &edited).contains(qsl("Search for Discover games")));

            const QJsonObject codexEdit = QJsonDocument::fromJson("{\"type\":\"item.completed\",\"item\":{\"type\":\"file_change\",\"changes\":[{\"path\":\"src/DevFeedbackTools.cpp\"}]}}").object();
            QCOMPARE(DevAiDispatcher::describeStreamActivity(qsl("chatgpt"), codexEdit, &edited), qsl("editing DevFeedbackTools.cpp"));
            QVERIFY(edited.contains(qsl("DevFeedbackTools.cpp")));

            DevFeedbackMessage sampleMsg;
            sampleMsg.id = qsl("fb-prompt-test");
            sampleMsg.text = qsl("Rename button");
            const QString editPrompt = DevAiDispatcher::buildPrompt(sampleMsg, false, true);
            QVERIFY(editPrompt.contains(qsl("rebuilt")));
        }

        // 4. End-to-end provider dropdown, parallel All dispatch, session resume, error+Retry, and Cancel
        // POSIX #!/bin/sh stub scripts cannot be invoked directly via QProcess on Windows.
#ifndef Q_OS_WIN
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        const QString inboxDir = tempDir.filePath(qsl("inbox"));
        const QString binDir = tempDir.filePath(qsl("mock-bin"));
        const QString logDir = tempDir.filePath(qsl("logs"));
        QVERIFY(QDir().mkpath(binDir));
        QVERIFY(QDir().mkpath(logDir));

        auto writeMockScript = [&](const QString& name, const QString& body) {
            const QString path = QDir(binDir).filePath(name);
            QFile f(path);
            if (!f.open(QIODevice::WriteOnly)) {
                return QString();
            }
            f.write("#!/bin/sh\n");
            f.write(body.toUtf8());
            f.close();
            QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
            return path;
        };

        const QString agyMock = writeMockScript(qsl("mock-agy"),
                                                qsl("printf '%s\\n' \"$@\" > \"%1/agy.args\"\n"
                                                    "printf '{\"conversation_id\":\"agy-sess-1\",\"status\":\"SUCCESS\",\"response\":\"Antigravity saw the screenshot.\"}\\n'\n")
                                                        .arg(logDir));
        const QString claudeMock = writeMockScript(qsl("mock-claude"),
                                                   qsl("cat > \"%1/claude.stdin\"\n"
                                                       "printf '%s\\n' \"$@\" > \"%1/claude.args\"\n"
                                                       "printf '[{\"type\":\"result\",\"session_id\":\"claude-sess-1\",\"result\":\"Claude recommends 8px margin.\"}]\\n'\n")
                                                           .arg(logDir));
        const QString codexMock = writeMockScript(qsl("mock-codex"),
                                                  qsl("cat > \"%1/codex.stdin\"\n"
                                                      "printf '%s\\n' \"$@\" > \"%1/codex.args\"\n"
                                                      "OUTFILE=\"\"\n"
                                                      "PREV=\"\"\n"
                                                      "for arg in \"$@\"; do\n"
                                                      "  if [ \"$PREV\" = \"-o\" ]; then OUTFILE=\"$arg\"; fi\n"
                                                      "  PREV=\"$arg\"\n"
                                                      "done\n"
                                                      "if [ -n \"$OUTFILE\" ]; then printf 'ChatGPT inspected the image.' > \"$OUTFILE\"; fi\n"
                                                      "printf '{\"type\":\"thread.started\",\"thread_id\":\"codex-thr-1\"}\\n'\n"
                                                      "printf '{\"type\":\"item.completed\",\"item\":{\"type\":\"agent_message\",\"text\":\"ChatGPT inspected the image.\"}}\\n'\n")
                                                          .arg(logDir));
        QVERIFY(!agyMock.isEmpty() && !claudeMock.isEmpty() && !codexMock.isEmpty());

        DevFeedbackController controller(inboxDir);
        DevAiDispatcher* pDisp = controller.aiDispatcher();
        QVERIFY(pDisp);
        pDisp->setProviderExecutableOverrideForTesting(qsl("antigravity"), agyMock);
        pDisp->setProviderExecutableOverrideForTesting(qsl("claude"), claudeMock);
        pDisp->setProviderExecutableOverrideForTesting(qsl("chatgpt"), codexMock);
        pDisp->setProviderExecutableOverrideForTesting(qsl("gemini"), QString());
        pDisp->setProviderExecutableOverrideForTesting(qsl("amp"), QString());
        pDisp->setProviderIncludedInAll(qsl("antigravity"), true);
        pDisp->setProviderIncludedInAll(qsl("claude"), true);
        pDisp->setProviderIncludedInAll(qsl("chatgpt"), true);
        pDisp->setWorkspaceDirectory(tempDir.path());
        pDisp->discoverProviders();

        controller.showChatPanel();
        auto* pPanel = controller.chatPanel();
        QVERIFY(pPanel);
        auto* pProviderCombo = pPanel->findChild<QComboBox*>(qsl("devChatProviderCombo"));
        auto* pComposer = pPanel->findChild<QPlainTextEdit*>(qsl("devChatComposer"));
        auto* pSendBtn = pPanel->findChild<QPushButton*>(qsl("devChatSendBtn"));
        auto* pCancelBtn = pPanel->findChild<QPushButton*>(qsl("devChatCancelAiBtn"));
        QVERIFY(pProviderCombo && pComposer && pSendBtn && pCancelBtn);

        // Dropdown exposes All Providers + each detected harness + manual inbox
        const int allIdx = pProviderCombo->findData(QString::fromLatin1(DevAiDispatcher::scmProviderKeyAll));
        QVERIFY2(allIdx >= 0, "Expected 'All Providers' entry in Dev Chat provider dropdown");
        QVERIFY(pProviderCombo->findData(qsl("antigravity")) >= 0);
        QVERIFY(pProviderCombo->findData(qsl("claude")) >= 0);
        QVERIFY(pProviderCombo->findData(qsl("chatgpt")) >= 0);
        QVERIFY(pProviderCombo->findData(QString::fromLatin1(DevAiDispatcher::scmProviderKeyManual)) >= 0);

        // Select All Providers, stage a test screenshot, and send -> all 3 reply in parallel
        pProviderCombo->setCurrentIndex(allIdx);
        QCoreApplication::processEvents();
        QImage shot(64, 48, QImage::Format_ARGB32);
        shot.fill(Qt::darkGray);
        pPanel->stageCapture(dialog(), shot, shot, QJsonArray(), QJsonObject());
        pComposer->setPlainText(qsl("Check spacing on this dialog"));
        pSendBtn->click();

        QVERIFY2(QTest::qWaitFor(
                         [&]() {
                             return !pDisp->busy() && controller.store()->messages(qsl("all")).size() >= 4;
                         },
                         8000),
                 "Timed out waiting for all 3 providers to reply in All Providers mode");

        const QList<DevFeedbackMessage> afterAll = controller.store()->messages(qsl("all"));
        QCOMPARE(afterAll.size(), 4);
        QCOMPARE(afterAll.first().role, qsl("user"));
        QCOMPARE(afterAll.first().deliveryState, qsl("replied"));
        QSet<QString> responderIds;
        for (int i = 1; i < afterAll.size(); ++i) {
            QCOMPARE(afterAll.at(i).role, qsl("assistant"));
            QCOMPARE(afterAll.at(i).errorReply, false);
            QCOMPARE(afterAll.at(i).inReplyTo, afterAll.first().id);
            responderIds.insert(afterAll.at(i).providerId);
        }
        QCOMPARE(responderIds, (QSet<QString>{qsl("antigravity"), qsl("claude"), qsl("chatgpt")}));
        QCOMPARE(pDisp->sessionIdForProvider(qsl("antigravity")), qsl("agy-sess-1"));
        QCOMPARE(pDisp->sessionIdForProvider(qsl("claude")), qsl("claude-sess-1"));
        QCOMPARE(pDisp->sessionIdForProvider(qsl("chatgpt")), qsl("codex-thr-1"));

        // Verify Antigravity received --effort medium, --sandbox, --mode auto, and port spinbox fits 5-digit ports without clipping
        {
            QFile agyArgsFile(QDir(logDir).filePath(qsl("agy.args")));
            QVERIFY(agyArgsFile.open(QIODevice::ReadOnly));
            const QStringList agyArgs = QString::fromUtf8(agyArgsFile.readAll()).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
            QVERIFY(agyArgs.contains(qsl("--effort")));
            QVERIFY(agyArgs.contains(qsl("medium")));
            QVERIFY(agyArgs.contains(qsl("--sandbox")));
            QVERIFY(agyArgs.contains(qsl("--mode")));
            QVERIFY(agyArgs.contains(qsl("auto")));

            auto* pPortSpin = pPanel->findChild<QSpinBox*>(qsl("devChatMcpPortSpin"));
            QVERIFY(pPortSpin);
            QVERIFY2(pPortSpin->width() >= 98, qPrintable(qsl("Port spinbox too narrow (%1px) for 5-digit port").arg(pPortSpin->width())));
        }

        // Follow-up message to ChatGPT alone uses `exec resume codex-thr-1` without illegal `-s`/`-C` flags
        const int chatGptIdx = pProviderCombo->findData(qsl("chatgpt"));
        QVERIFY(chatGptIdx >= 0);
        pProviderCombo->setCurrentIndex(chatGptIdx);
        QCoreApplication::processEvents();
        pComposer->setPlainText(qsl("Follow-up question"));
        pSendBtn->click();

        QVERIFY2(QTest::qWaitFor(
                         [&]() {
                             return !pDisp->busy() && controller.store()->messages(qsl("all")).size() >= 6;
                         },
                         8000),
                 "Timed out waiting for ChatGPT follow-up reply");

        {
            QFile argsFile(QDir(logDir).filePath(qsl("codex.args")));
            QVERIFY(argsFile.open(QIODevice::ReadOnly));
            const QStringList codexArgs = QString::fromUtf8(argsFile.readAll()).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
            QVERIFY(codexArgs.contains(qsl("resume")));
            QVERIFY(codexArgs.contains(qsl("codex-thr-1")));
            QVERIFY(!codexArgs.contains(qsl("-s")));
            QVERIFY(!codexArgs.contains(qsl("-C")));
        }

        // Error + Retry button flow on a single provider
        const QString failMarker = tempDir.filePath(qsl("fail-once"));
        {
            QFile f(failMarker);
            QVERIFY(f.open(QIODevice::WriteOnly));
        }
        const QString flakyClaude = writeMockScript(qsl("mock-claude-flaky"),
                                                    qsl("cat >/dev/null\n"
                                                        "if [ -f \"%1\" ]; then\n"
                                                        "  rm -f \"%1\"\n"
                                                        "  echo 'Simulated auth error' >&2\n"
                                                        "  exit 1\n"
                                                        "fi\n"
                                                        "printf '[{\"type\":\"result\",\"session_id\":\"claude-sess-2\",\"result\":\"Recovered after retry.\"}]\\n'\n")
                                                            .arg(failMarker));
        pDisp->setProviderExecutableOverrideForTesting(qsl("claude"), flakyClaude);
        pDisp->discoverProviders();
        const int claudeIdx = pProviderCombo->findData(qsl("claude"));
        QVERIFY(claudeIdx >= 0);
        pProviderCombo->setCurrentIndex(claudeIdx);
        QCoreApplication::processEvents();
        pComposer->setPlainText(qsl("Trigger error then retry"));
        pSendBtn->click();

        QVERIFY2(QTest::qWaitFor(
                         [&]() {
                             return !pDisp->busy() && controller.store()->messages(qsl("all")).size() >= 8;
                         },
                         8000),
                 "Timed out waiting for flaky provider error card");
        const DevFeedbackMessage errCard = controller.store()->messages(qsl("all")).last();
        QCOMPARE(errCard.errorReply, true);
        QVERIFY(errCard.text.contains(qsl("Simulated auth error")));
        QVERIFY(pDisp->sessionIdForProvider(qsl("claude")).isEmpty());

        auto* pRetryBtn = pPanel->findChild<QToolButton*>(qsl("devChatRetry_%1").arg(errCard.id));
        QVERIFY2(pRetryBtn != nullptr, "Expected Retry button on failed provider card");
        pRetryBtn->click();
        // Clicking Retry removes the stale error card and posts the successful reply in its place
        QVERIFY2(QTest::qWaitFor(
                         [&]() {
                             const auto list = controller.store()->messages(qsl("all"));
                             return !pDisp->busy() && !list.isEmpty() && !list.last().errorReply && list.last().text == qsl("Recovered after retry.");
                         },
                         8000),
                 "Timed out waiting for Retry response");
        const DevFeedbackMessage retryReply = controller.store()->messages(qsl("all")).last();
        QCOMPARE(retryReply.errorReply, false);
        QCOMPARE(retryReply.text, qsl("Recovered after retry."));
        QVERIFY(controller.store()->messageById(errCard.id).id.isEmpty());

        // Cancel stops a slow provider cleanly, resets dispatching back to saved, and lets user click Retry on the user card
        const QString slowMock = writeMockScript(qsl("mock-slow"), qsl("sleep 10\nprintf '{\"response\":\"late\"}\\n'\n"));
        pDisp->setProviderExecutableOverrideForTesting(qsl("antigravity"), slowMock);
        pDisp->discoverProviders();
        const int agyIdx = pProviderCombo->findData(qsl("antigravity"));
        QVERIFY(agyIdx >= 0);
        pProviderCombo->setCurrentIndex(agyIdx);
        QCoreApplication::processEvents();
        const int countBeforeCancel = controller.store()->messages(qsl("all")).size();
        pComposer->setPlainText(qsl("Slow task to cancel"));
        pSendBtn->click();
        QVERIFY(QTest::qWaitFor(
                [&]() {
                    return pDisp->busy() && pCancelBtn->isVisible();
                },
                2000));
        pCancelBtn->click();
        QVERIFY(QTest::qWaitFor(
                [&]() {
                    return !pDisp->busy() && !pCancelBtn->isVisible();
                },
                4000));
        // Only the user message was added; cancelling resets deliveryState back to saved
        QCOMPARE(controller.store()->messages(qsl("all")).size(), countBeforeCancel + 1);
        const DevFeedbackMessage cancelledUserMsg = controller.store()->messages(qsl("all")).last();
        QCOMPARE(cancelledUserMsg.deliveryState, qsl("saved"));

        // Clicking Retry (Resend) on that cancelled user card dispatches cleanly to the selected provider
        pProviderCombo->setCurrentIndex(claudeIdx);
        QCoreApplication::processEvents();
        auto* pResendBtn = pPanel->findChild<QToolButton*>(qsl("devChatResend_%1").arg(cancelledUserMsg.id));
        QVERIFY2(pResendBtn != nullptr, "Expected Retry chip on cancelled user message card");
        pResendBtn->click();
        QVERIFY2(QTest::qWaitFor(
                         [&]() {
                             return !pDisp->busy() && controller.store()->messages(qsl("all")).size() == countBeforeCancel + 2;
                         },
                         8000),
                 "Timed out waiting for user-card Retry reply");
        QCOMPARE(controller.store()->messages(qsl("all")).last().text, qsl("Recovered after retry."));

        // Orphaned error cards show Dismiss (never a dead Retry button) and clearResolved() drops replies whose parent was cleared
        const DevFeedbackMessage orphan = controller.store()->appendAssistantReply(qsl("Stale error"), qsl("fb-deleted-parent"), false, qsl("antigravity"), qsl("Antigravity"), true);
        QCoreApplication::processEvents();
        QVERIFY2(pPanel->findChild<QToolButton*>(qsl("devChatRetry_%1").arg(orphan.id)) == nullptr, "Orphaned error card must not show a broken Retry button");
        auto* pDismissBtn = pPanel->findChild<QToolButton*>(qsl("devChatDismiss_%1").arg(orphan.id));
        QVERIFY2(pDismissBtn != nullptr, "Expected Dismiss button on orphaned error card");
        pDismissBtn->click();
        QCoreApplication::processEvents();
        QVERIFY(controller.store()->messageById(orphan.id).id.isEmpty());

        // clearResolved() removes both a resolved user message and its still-open assistant reply
        const QString resolvedUserId = cancelledUserMsg.id;
        QVERIFY(controller.store()->setMessageStatus(resolvedUserId, qsl("resolved")));
        QVERIFY(controller.store()->clearResolved() >= 2);
        QVERIFY(controller.store()->messageById(resolvedUserId).id.isEmpty());
        for (const DevFeedbackMessage& remaining : controller.store()->messages(qsl("all"))) {
            QVERIFY2(remaining.inReplyTo != resolvedUserId, "clearResolved() left behind an orphaned assistant reply");
        }

        // Streaming Antigravity progress updates both the header and the dispatching card footer live
        const QString streamGate = tempDir.filePath(qsl("stream-release"));
        const QString streamingAgy =
                writeMockScript(qsl("mock-agy-stream"),
                                qsl("printf '{\"event\":\"init\",\"conversation_id\":\"agy-stream-9\"}\\n'\n"
                                    "printf '{\"event\":\"step_update\",\"step_update\":{\"step_index\":2,\"state\":\"ACTIVE\",\"step_type\":\"tool\","
                                    "\"tool_name\":\"edit_file\",\"tool_info\":{\"name\":\"edit_file\",\"parameters\":{\"Path\":\"/repo/src/dlgConnectionProfiles.cpp\"}}}}\\n'\n"
                                    "i=0\n"
                                    "while [ ! -f \"%1\" ] && [ $i -lt 80 ]; do sleep 0.05; i=$((i+1)); done\n"
                                    "printf '{\"event\":\"result\",\"result\":{\"conversation_id\":\"agy-stream-9\",\"status\":\"SUCCESS\",\"response\":\"Edited dlgConnectionProfiles.cpp.\"}}\\n'\n")
                                        .arg(streamGate));
        pDisp->setProviderExecutableOverrideForTesting(qsl("antigravity"), streamingAgy);
        pDisp->discoverProviders();
        pProviderCombo->setCurrentIndex(agyIdx);
        QCoreApplication::processEvents();
        pComposer->setPlainText(qsl("Stream live file activity"));
        pSendBtn->click();
        const QString streamMsgId = controller.store()->messages(qsl("all")).last().id;
        QVERIFY2(QTest::qWaitFor(
                         [&]() {
                             auto* pDeliv = pPanel->findChild<QLabel*>(qsl("devChatDelivery_%1").arg(streamMsgId));
                             return pDeliv && pDeliv->text().contains(qsl("editing dlgConnectionProfiles.cpp"));
                         },
                         4000),
                 "Expected live dispatching card footer to display human-readable file edit activity");
        {
            QFile gateFile(streamGate);
            QVERIFY(gateFile.open(QIODevice::WriteOnly));
        }
        QVERIFY2(QTest::qWaitFor(
                         [&]() {
                             return !pDisp->busy() && controller.store()->messages(qsl("all")).last().text == qsl("Edited dlgConnectionProfiles.cpp.");
                         },
                         5000),
                 "Timed out waiting for streaming Antigravity mock to finish");

        pPanel->close();
        QCoreApplication::processEvents();
#endif // !Q_OS_WIN
    }

    void test_floatingDevFeedbackPillStaysOnTopOfActiveDialogAndSurvivesClose()
    {
        auto* pDialog = dialog();
        QVERIFY(pDialog);
        pDialog->show();
        QCoreApplication::processEvents();

        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        DevFeedbackController controller(tempDir.filePath(qsl("pill-inbox")));
        controller.ensureLauncherPill();
        QCoreApplication::processEvents();

        QPointer<DevFeedbackPill> pPill = controller.launcherPill();
        QVERIFY2(pPill != nullptr, "Expected DevFeedbackPill to be created by ensureLauncherPill()");
        QVERIFY2(!pPill->isWindow(), "DevFeedbackPill must be an in-window overlay widget so Wayland/KWin cannot bury it behind the Profile Manager");
        QCOMPARE(pPill->hostWindow(), static_cast<QWidget*>(pDialog));
        QCOMPARE(pPill->parentWidget(), static_cast<QWidget*>(pDialog));
        QVERIFY(pPill->isVisible());
        QVERIFY2(pDialog->rect().contains(pPill->geometry()), "Floating pill should sit completely inside the Profile Manager window");
        QCOMPARE(pDialog->children().constLast(), static_cast<QObject*>(pPill.data()));

        // Widget inspection and hit-testing ignore the floating pill so captures and annotations stay clean
        const QJsonObject dump = DevUiInspector::inspectWindowWidgets(pDialog, qsl("devFeedbackLauncherPill"), true, 6);
        QCOMPARE(dump.value(qsl("count")).toInt(), 0);
        const QJsonObject hitUnderPill = DevUiInspector::inspectWidgetAt(pDialog, pPill->geometry().center());
        QVERIFY2(hitUnderPill.value(qsl("className")).toString() != qsl("DevFeedbackPill"), "Hit-testing must look through DevFeedbackPill to underlying UI");

        // Starting annotation hides the pill during drawing and restores it on top afterwards
        controller.startAnnotation(pDialog);
        QCoreApplication::processEvents();
        QVERIFY(!pPill->isVisible());
        controller.stopAnnotation();
        QCoreApplication::processEvents();
        QVERIFY(pPill->isVisible());
        QCOMPARE(pPill->hostWindow(), static_cast<QWidget*>(pDialog));

        // Opening another dialog moves the pill on top of it, and closing that WA_DeleteOnClose dialog
        // detaches the pill safely back to the Profile Manager without destroying the pill
        auto* pSubDlg = new QDialog(pDialog);
        pSubDlg->setAttribute(Qt::WA_DeleteOnClose, true);
        pSubDlg->resize(500, 320);
        pSubDlg->show();
        QCoreApplication::processEvents();
        QVERIFY2(QTest::qWaitFor(
                         [&]() {
                             return pPill && pPill->hostWindow() == pSubDlg;
                         },
                         2000),
                 "Expected floating pill to move onto the newly shown dialog");
        QVERIFY(pPill->isVisible());
        QCOMPARE(pPill->parentWidget(), static_cast<QWidget*>(pSubDlg));

        pSubDlg->close();
        QCoreApplication::processEvents();
        QVERIFY2(pPill != nullptr, "Closing a WA_DeleteOnClose host dialog must not destroy DevFeedbackPill");
        QCOMPARE(pPill->hostWindow(), static_cast<QWidget*>(pDialog));
        QVERIFY(pPill->isVisible());

        // Regression test: hovering the main toolbar overflow arrow (or any styled widget) shows a QTipLabel
        // popup; DevFeedbackPill must never reparent into QTipLabel or any transient tooltip/popup window,
        // or hovering a pill button creates a QTipLabel -> _q_stylesheet_parent -> QTipLabel infinite loop.
        QWidget* pTipAnchor = pDialog;
        if (auto* pMain = mudlet::self(); pMain && pMain->mpMainToolBar) {
            if (auto* pExtBtn = pMain->mpMainToolBar->findChild<QToolButton*>(qsl("qt_toolbar_ext_button"), Qt::FindDirectChildrenOnly)) {
                pTipAnchor = pExtBtn;
            }
        }
        QToolTip::showText(pTipAnchor->mapToGlobal(QPoint(4, 4)), qsl("The window is too narrow for 2 of this toolbar's buttons."), pTipAnchor);
        QCoreApplication::processEvents();
        QTest::qWait(50);
        QCOMPARE(pPill->hostWindow(), static_cast<QWidget*>(pDialog));
        QCOMPARE(pPill->parentWidget(), static_cast<QWidget*>(pDialog));
        for (QWidget* pTarget : DevUiInspector::listTargetWindows({pPill.data()})) {
            QVERIFY2(!pTarget->inherits("QTipLabel"), "QTipLabel must never appear in DevUiInspector target windows");
            QVERIFY2(pTarget->windowType() == Qt::Window || pTarget->windowType() == Qt::Dialog, "Only top-level windows/dialogs may be target windows");
        }
        if (auto* pPillBtn = pPill->findChild<QToolButton*>(qsl("devPillAnnotateBtn"))) {
            QToolTip::showText(pPillBtn->mapToGlobal(QPoint(4, 4)), qsl("Annotate tooltip"), pPillBtn);
            QCoreApplication::processEvents();
        }
        QToolTip::hideText();
        QCoreApplication::processEvents();
        QCOMPARE(pPill->hostWindow(), static_cast<QWidget*>(pDialog));
    }
#endif // INCLUDE_DEV_FEEDBACK_TOOLS

    void test_allNineUxFeaturesAndShortcuts()
    {
        auto* pDialog = dialog();
        QVERIFY(pDialog);
        pDialog->show();
        QCoreApplication::processEvents();

#ifdef INCLUDE_DEV_FEEDBACK_TOOLS
        // 1. Git porcelain parsing + dirty-files Build & Relaunch bar in Dev Chat
        {
            const DevWorkspaceDirtyStatus cppDirty = DevAiDispatcher::parseGitPorcelain(" M src/dlgConnectionProfiles.cpp\n?? docs/note.md\n");
            QCOMPARE(cppDirty.modifiedFiles, (QStringList{qsl("src/dlgConnectionProfiles.cpp"), qsl("docs/note.md")}));
            QVERIFY(cppDirty.hasCompiledSourceChanges);

            const DevWorkspaceDirtyStatus docsOnly = DevAiDispatcher::parseGitPorcelain(" M docs/README.md\n");
            QCOMPARE(docsOnly.modifiedFiles, (QStringList{qsl("docs/README.md")}));
            QVERIFY(!docsOnly.hasCompiledSourceChanges);

            // 2. Markdown rendering converts bold, inline code, lists, and clickable file:// links without raw syntax
            const QString richHtml = DevChatPanel::markdownToRichHtml(qsl("Updated **Featured Games** in `dlgConnectionProfiles.cpp`:\n\n- Check [file](file:///tmp/demo.cpp)\n"));
            QVERIFY(!richHtml.contains(qsl("**")));
            QVERIFY(!richHtml.contains(QLatin1Char('`')));
            QVERIFY(richHtml.contains(qsl("href=\"file:///tmp/demo.cpp\"")));
            QVERIFY(richHtml.contains(qsl("dlgConnectionProfiles.cpp")));
        }

        // 3 & 4. Effort setting (Fast/Balanced/Deep), Markdown body cards, dirty bar, and "Apply" plan flow
        {
            QTemporaryDir tempDir;
            QVERIFY(tempDir.isValid());
            const QString binDir = tempDir.filePath(qsl("mock-bin"));
            const QString logDir = tempDir.filePath(qsl("logs"));
            QVERIFY(QDir().mkpath(binDir));
            QVERIFY(QDir().mkpath(logDir));

            auto writeMock = [&](const QString& name, const QString& body) {
                const QString path = QDir(binDir).filePath(name);
                QFile f(path);
                if (!f.open(QIODevice::WriteOnly)) {
                    return QString();
                }
                f.write("#!/bin/sh\n");
                f.write(body.toUtf8());
                f.close();
                QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
                return path;
            };

            const QString agyMock = writeMock(qsl("mock-agy-eff"),
                                              qsl("printf '%s\\n' \"$@\" > \"%1/agy.args\"\n"
                                                  "printf '{\"conversation_id\":\"agy-eff-1\",\"status\":\"SUCCESS\",\"response\":\"Plan: rename **tab** in `dlgConnectionProfiles.cpp`.\"}\\n'\n")
                                                      .arg(logDir));
            const QString claudeMock = writeMock(qsl("mock-claude-eff"),
                                                 qsl("cat > \"%1/claude.stdin\"\n"
                                                     "printf '%s\\n' \"$@\" > \"%1/claude.args\"\n"
                                                     "printf '[{\"type\":\"result\",\"session_id\":\"cl-eff-1\",\"result\":\"Applied plan cleanly.\"}]\\n'\n")
                                                         .arg(logDir));
            QVERIFY(!agyMock.isEmpty() && !claudeMock.isEmpty());

            DevFeedbackController controller(tempDir.filePath(qsl("ux-inbox")));
            DevAiDispatcher* pDisp = controller.aiDispatcher();
            pDisp->setProviderExecutableOverrideForTesting(qsl("antigravity"), agyMock);
            pDisp->setProviderExecutableOverrideForTesting(qsl("claude"), claudeMock);
            pDisp->setProviderExecutableOverrideForTesting(qsl("chatgpt"), QString());
            pDisp->setProviderExecutableOverrideForTesting(qsl("gemini"), QString());
            pDisp->setProviderExecutableOverrideForTesting(qsl("amp"), QString());
            pDisp->setProviderIncludedInAll(qsl("antigravity"), true);
            pDisp->setProviderIncludedInAll(qsl("claude"), true);
            pDisp->setAllowCodeEdits(false);
            pDisp->setReasoningEffort(DevAiEffort::Deep);
            pDisp->setWorkspaceDirectory(tempDir.path());
            pDisp->discoverProviders();

            controller.showChatPanel();
            auto* pPanel = controller.chatPanel();
            QVERIFY(pPanel);

            // Dirty bar hides when clean and surfaces Rebuild & Relaunch (primary) + View diff when C++ changes exist
            auto* pBuildBar = pPanel->findChild<QFrame*>(qsl("devChatBuildBar"));
            auto* pRebuildBtn = pPanel->findChild<QPushButton*>(qsl("devChatRebuildBtn"));
            auto* pDiffBtn = pPanel->findChild<QPushButton*>(qsl("devChatViewDiffBtn"));
            QVERIFY(pBuildBar && pRebuildBtn && pDiffBtn);
            pPanel->setWorkspaceDirtyStatusForTesting({});
            QVERIFY(!pBuildBar->isVisible());
            pPanel->setWorkspaceDirtyStatusForTesting({{qsl("src/dlgConnectionProfiles.cpp")}, true});
            QVERIFY(pBuildBar->isVisible());
            QVERIFY(pRebuildBtn->isVisible() && pDiffBtn->isVisible());
            QCOMPARE(pRebuildBtn->property(uiDesign::scmProp_primaryButton).toBool(), true);

            // Dispatch in All Providers mode with Deep effort -> both reply, Markdown renders, and Apply chip appears
#ifndef Q_OS_WIN
            auto* pCombo = pPanel->findChild<QComboBox*>(qsl("devChatProviderCombo"));
            auto* pComposer = pPanel->findChild<QPlainTextEdit*>(qsl("devChatComposer"));
            auto* pSendBtn = pPanel->findChild<QPushButton*>(qsl("devChatSendBtn"));
            QVERIFY(pCombo && pComposer && pSendBtn);
            pCombo->setCurrentIndex(pCombo->findData(QString::fromLatin1(DevAiDispatcher::scmProviderKeyAll)));
            QCoreApplication::processEvents();
            pComposer->setPlainText(qsl("Compare tab rename plans"));
            pSendBtn->click();

            QVERIFY2(QTest::qWaitFor(
                             [&]() {
                                 return !pDisp->busy() && controller.store()->messages(qsl("all")).size() >= 3;
                             },
                             8000),
                     "Timed out waiting for All Providers replies");

            // Verify Deep effort passed --effort high to both agy and claude
            {
                QFile agyArgsFile(QDir(logDir).filePath(qsl("agy.args")));
                QVERIFY(agyArgsFile.open(QIODevice::ReadOnly));
                const QStringList agyArgs = QString::fromUtf8(agyArgsFile.readAll()).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
                const qsizetype effIdx = agyArgs.indexOf(qsl("--effort"));
                QVERIFY(effIdx >= 0 && effIdx + 1 < agyArgs.size() && agyArgs.at(effIdx + 1) == qsl("high"));

                QFile clArgsFile(QDir(logDir).filePath(qsl("claude.args")));
                QVERIFY(clArgsFile.open(QIODevice::ReadOnly));
                const QStringList clArgs = QString::fromUtf8(clArgsFile.readAll()).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
                const qsizetype clEffIdx = clArgs.indexOf(qsl("--effort"));
                QVERIFY(clEffIdx >= 0 && clEffIdx + 1 < clArgs.size() && clArgs.at(clEffIdx + 1) == qsl("high"));
                QVERIFY(clArgs.contains(qsl("plan")));
            }

            // Locate Claude's reply card, check RichText Markdown rendering, and click Apply -> switches Claude to acceptEdits
            QString claudeReplyId;
            QString agyReplyId;
            for (const DevFeedbackMessage& m : controller.store()->messages(qsl("all"))) {
                if (m.role == qsl("assistant") && m.providerId == qsl("claude")) {
                    claudeReplyId = m.id;
                } else if (m.role == qsl("assistant") && m.providerId == qsl("antigravity")) {
                    agyReplyId = m.id;
                }
            }
            QVERIFY(!claudeReplyId.isEmpty() && !agyReplyId.isEmpty());
            auto* pAgyBody = pPanel->findChild<QLabel*>(qsl("devChatBody_%1").arg(agyReplyId));
            QVERIFY(pAgyBody);
            QCOMPARE(pAgyBody->textFormat(), Qt::RichText);
            QVERIFY(!pAgyBody->text().contains(qsl("**")));

            auto* pApplyClaudeBtn = pPanel->findChild<QToolButton*>(qsl("devChatApply_%1").arg(claudeReplyId));
            QVERIFY2(pApplyClaudeBtn != nullptr, "Expected Apply chip on All Providers reply card");
            pApplyClaudeBtn->click();

            QVERIFY2(QTest::qWaitFor(
                             [&]() {
                                 return !pDisp->busy() && controller.store()->messages(qsl("all")).size() >= 5;
                             },
                             8000),
                     "Timed out waiting for Apply plan edit-mode run");

            {
                QFile clArgsFile(QDir(logDir).filePath(qsl("claude.args")));
                QVERIFY(clArgsFile.open(QIODevice::ReadOnly));
                const QStringList clArgs = QString::fromUtf8(clArgsFile.readAll()).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
                QVERIFY2(clArgs.contains(qsl("acceptEdits")), "Clicking Apply on a read-only plan must invoke that provider with edit permission");
            }
#endif // !Q_OS_WIN
            pPanel->close();
        }

        // 5. Inline text labels & merged Pin tool on DevAnnotationOverlay
        {
            DevAnnotationOverlay overlay(pDialog);
            overlay.setGeometry(pDialog->rect());
            overlay.show();
            QCoreApplication::processEvents();

            auto* pPinBtn = overlay.findChild<QToolButton*>(qsl("devAnnotToolPin"));
            QVERIFY2(pPinBtn != nullptr, "Expected Pin callout tool button on annotation overlay");
            QVERIFY2(overlay.findChild<QToolButton*>(qsl("devAnnotToolText")) == nullptr, "Text tool should be merged into Pin");
            overlay.setActiveTool(DevAnnotationTool::Pin);
            QCOMPARE(overlay.activeTool(), DevAnnotationTool::Pin);

            DevAnnotationShape box;
            box.tool = DevAnnotationTool::Box;
            box.points = {QPointF(40, 80), QPointF(180, 140)};
            overlay.addAnnotationShape(box);
            overlay.beginEditingShapeNote(0);
            QVERIFY(overlay.inlineNoteEdit() && overlay.inlineNoteEdit()->isVisible());
            overlay.inlineNoteEdit()->setText(qsl("Make this tab bold"));
            overlay.commitInlineNote();
            QVERIFY(!overlay.inlineNoteEdit()->isVisible());
            QCOMPARE(overlay.shapes().first().note, qsl("Make this tab bold"));

            QImage cleanImg;
            QImage annotatedImg;
            QJsonArray annots;
            QJsonObject dump;
            QVERIFY(overlay.buildCapture(cleanImg, annotatedImg, annots, dump));
            QCOMPARE(annots.first().toObject().value(qsl("note")).toString(), qsl("Make this tab bold"));
            overlay.close();
        }
#endif // INCLUDE_DEV_FEEDBACK_TOOLS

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

    void test_nextEightUxFeatures()
    {
        auto* pDialog = dialog();
        QVERIFY(pDialog);
        pDialog->show();
        QCoreApplication::processEvents();

        // Pure static helpers for Features 1, 2, 4, 5, and 7
        {
#ifdef INCLUDE_DEV_FEEDBACK_TOOLS
            const DevWorkspaceDirtyStatus dirty = DevAiDispatcher::parseGitPorcelain(" M src/dlgConnectionProfiles.cpp\n?? scratch_temp.txt\n");
            QCOMPARE(dirty.modifiedFiles, (QStringList{qsl("src/dlgConnectionProfiles.cpp"), qsl("scratch_temp.txt")}));
            QCOMPARE(dirty.untrackedFiles, (QStringList{qsl("scratch_temp.txt")}));
            QVERIFY(dirty.hasCompiledSourceChanges);

            const DevTargetedTestPlan plan = DevAiDispatcher::targetedTestsForModifiedFiles({qsl("src/dlgConnectionProfiles.cpp"), qsl("src/mudlet.cpp")});
            QVERIFY(plan.buildTargets.contains(qsl("DesignColourLiteralTest")));
            QVERIFY(plan.buildTargets.contains(qsl("functional_profile_tests")));
            QVERIFY(plan.buildTargets.contains(qsl("functional_window_tests")));
            QVERIFY(plan.ctestRegex.contains(qsl("DesignColourLiteralTest")));
            QVERIFY(plan.ctestRegex.contains(qsl("CMakeListsConsistencyTest")));
            QVERIFY(plan.ctestRegex.contains(qsl("ConnectionDialogBadgesAndArtworkTest")));
            QVERIFY(plan.ctestRegex.contains(qsl("MainWindowTitleTest")));

            const QString withTrailer = DevAiDispatcher::formatCommitMessageWithTrailer(qsl("Polish inspector notes"));
            QVERIFY(withTrailer.endsWith(qsl("\n\nAssisted-by: Antigravity:Gemini")));
            QVERIFY(!withTrailer.contains(qsl("Signed-off-by"), Qt::CaseInsensitive));
            QCOMPARE(DevAiDispatcher::formatCommitMessageWithTrailer(withTrailer), withTrailer);
#endif

            QCOMPARE(dlgConnectionProfiles::suggestAltProfileName(qsl("Achaea"), qsl("Gandalf"), {}), qsl("Achaea - Gandalf"));
            QCOMPARE(dlgConnectionProfiles::suggestAltProfileName(qsl("Achaea"), qsl("Gandalf"), {qsl("Achaea - Gandalf")}), qsl("Achaea - Gandalf 2"));

            const QStringList extracted = dlgConnectionProfiles::extractNoteUrls(
                    qsl("Wiki: https://wiki.mudlet.org/w/Main_Page. Join (https://discord.gg/mudlet) or http://example.org/map?z=1! Dup: https://discord.gg/mudlet"));
            QCOMPARE(extracted, (QStringList{qsl("https://wiki.mudlet.org/w/Main_Page"), qsl("https://discord.gg/mudlet"), qsl("http://example.org/map?z=1")}));
        }

#ifdef INCLUDE_DEV_FEEDBACK_TOOLS
        // Features 1, 2, 3 & 4: Dev Chat safety loop (Revert, Build log + Send error to AI, Test chip, Before/After Compare, Quick Commit, Auto-reopen)
        {
            QTemporaryDir tempDir;
            QVERIFY(tempDir.isValid());
            const QString repoDir = tempDir.filePath(qsl("demo-repo"));
            const QString binDir = tempDir.filePath(qsl("mock-bin"));
            const QString logDir = tempDir.filePath(qsl("logs"));
            QVERIFY(QDir().mkpath(QDir(repoDir).filePath(qsl("src"))));
            QVERIFY(QDir().mkpath(binDir));
            QVERIFY(QDir().mkpath(logDir));

            const QString gitBin = DevAiDispatcher::findHarnessExecutable(qsl("git"));
            QVERIFY2(!gitBin.isEmpty(), "git executable is required for Dev Chat Revert/Commit tests");

            auto runGit = [&](const QStringList& args) -> QString {
                QProcess p;
                p.setWorkingDirectory(repoDir);
                p.start(gitBin, args);
                if (!p.waitForFinished(5000) || p.exitCode() != 0) {
                    return QString();
                }
                return QString::fromUtf8(p.readAllStandardOutput());
            };
            const QString trackedFile = QDir(repoDir).filePath(qsl("src/demo.cpp"));
            {
                QFile f(trackedFile);
                QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Text));
                f.write("// original\n");
            }
            QVERIFY(!runGit({qsl("init")}).isNull());
            runGit({qsl("config"), qsl("user.name"), qsl("Test Bot")});
            runGit({qsl("config"), qsl("user.email"), qsl("test@example.org")});
            runGit({qsl("add"), qsl("src/demo.cpp")});
            runGit({qsl("commit"), qsl("-m"), qsl("Initial commit")});

            const QString claudeMock = QDir(binDir).filePath(qsl("mock-claude-fix"));
            {
                QFile f(claudeMock);
                QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Text));
                f.write("#!/bin/sh\n");
                f.write(qsl("cat > \"%1/fix.stdin\"\n"
                            "printf '%s\\n' \"$@\" > \"%1/fix.args\"\n"
                            "printf '[{\"type\":\"result\",\"session_id\":\"fix-sess-1\",\"result\":\"Fixed error in src/demo.cpp.\"}]\\n'\n")
                                .arg(logDir)
                                .toUtf8());
            }
            QFile::setPermissions(claudeMock, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);

            DevFeedbackController controller(tempDir.filePath(qsl("next8-inbox")));
            DevAiDispatcher* pDisp = controller.aiDispatcher();
            pDisp->setProviderExecutableOverrideForTesting(qsl("antigravity"), QString());
            pDisp->setProviderExecutableOverrideForTesting(qsl("claude"), claudeMock);
            pDisp->setProviderExecutableOverrideForTesting(qsl("chatgpt"), QString());
            pDisp->setProviderExecutableOverrideForTesting(qsl("gemini"), QString());
            pDisp->setProviderExecutableOverrideForTesting(qsl("amp"), QString());
            pDisp->setWorkspaceDirectory(repoDir);
            pDisp->discoverProviders();
            pDisp->setSelectedProviderKey(qsl("claude"));

            controller.showChatPanel();
            auto* pPanel = controller.chatPanel();
            QVERIFY(pPanel);

            // Modify tracked file + create untracked file -> test Revert (tracked only, then with untracked cleanup)
            {
                QFile f(trackedFile);
                QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Text));
                f.write("// edited\n");
            }
            const QString untrackedFile = QDir(repoDir).filePath(qsl("extra_untracked.txt"));
            {
                QFile f(untrackedFile);
                QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Text));
                f.write("temp\n");
            }
            pPanel->refreshWorkspaceDirtyStatus(true);
            auto* pBuildBar = pPanel->findChild<QFrame*>(qsl("devChatBuildBar"));
            auto* pRevertBtn = pPanel->findChild<QPushButton*>(qsl("devChatRevertBtn"));
            auto* pCommitBtn = pPanel->findChild<QPushButton*>(qsl("devChatCommitBtn"));
            auto* pTestBtn = pPanel->findChild<QPushButton*>(qsl("devChatRunTestsBtn"));
            auto* pBuildLogBtn = pPanel->findChild<QPushButton*>(qsl("devChatBuildLogBtn"));
            auto* pFixTestBtn = pPanel->findChild<QPushButton*>(qsl("devChatFixTestFailureBtn"));
            auto* pBuildStatus = pPanel->findChild<QLabel*>(qsl("devChatBuildStatus"));
            QVERIFY(pBuildBar && pRevertBtn && pCommitBtn && pTestBtn && pBuildLogBtn && pFixTestBtn && pBuildStatus);

            QVERIFY2(QTest::qWaitFor(
                             [&]() {
                                 return pBuildBar->isVisible() && pRevertBtn->isVisible() && pCommitBtn->isVisible() && pTestBtn->isVisible();
                             },
                             3000),
                     "Expected dirty-files bar with Revert, Commit, and Test buttons");

            // Revert tracked only -> src/demo.cpp restored, untracked file preserved
            pPanel->revertWorkspaceChanges(false);
            QVERIFY2(QTest::qWaitFor(
                             [&]() {
                                 QFile f(trackedFile);
                                 return !pPanel->gitActionRunning() && f.open(QIODevice::ReadOnly) && f.readAll().contains("// original");
                             },
                             4000),
                     "Revert did not restore tracked file");
            QVERIFY2(QFileInfo::exists(untrackedFile), "Untracked file must stay intact unless confirmed for cleanup");

            // Revert with untracked cleanup -> removes untracked file and hides build bar
            pPanel->revertWorkspaceChanges(true);
            auto* pNoticeLbl = pPanel->findChild<QLabel*>(qsl("devChatMcpNotice"));
            QVERIFY2(QTest::qWaitFor(
                             [&]() {
                                 return !pPanel->gitActionRunning() && !QFileInfo::exists(untrackedFile) && !pBuildBar->isVisible();
                             },
                             4000),
                     qPrintable(qsl("Revert with untracked cleanup did not clean workspace: gitRunning=%1 untrackedExists=%2 buildBarVis=%3 status='%4' notice='%5'")
                                        .arg(pPanel->gitActionRunning())
                                        .arg(QFileInfo::exists(untrackedFile))
                                        .arg(pBuildBar->isVisible())
                                        .arg(pBuildStatus->text(), pNoticeLbl ? pNoticeLbl->text() : QString())));

            // Feature 1 & 2: Build log dialog + Send error to AI + One-click /bin/sh Test chip
#ifndef Q_OS_WIN
            pPanel->setBuildFailureForTesting(qsl("src/demo.cpp:42: error: expected ';' before '}' token\n"));
            QCoreApplication::processEvents();
            QVERIFY(pBuildBar->isVisible());
            QVERIFY(pBuildLogBtn->isVisible());
            pBuildLogBtn->click();
            QCoreApplication::processEvents();
            auto* pLogDlg = pPanel->findChild<QDialog*>(qsl("devChatBuildLogDialog"));
            QVERIFY2(pLogDlg != nullptr, "Expected Build log dialog to open");
            auto* pLogView = pLogDlg->findChild<QPlainTextEdit*>(qsl("devChatBuildLogText"));
            auto* pSendErrBtn = pLogDlg->findChild<QPushButton*>(qsl("devChatSendBuildErrorBtn"));
            QVERIFY(pLogView && pSendErrBtn);
            QVERIFY(pLogView->toPlainText().contains(qsl("expected ';'")));
            const int msgsBeforeErrFix = controller.store()->messages(qsl("all")).size();
            pSendErrBtn->click();
            QVERIFY2(QTest::qWaitFor(
                             [&]() {
                                 return !pDisp->busy() && controller.store()->messages(qsl("all")).size() >= msgsBeforeErrFix + 2;
                             },
                             6000),
                     "Expected Send error to AI to dispatch and receive a reply");
            {
                QFile argsFile(QDir(logDir).filePath(qsl("fix.args")));
                QVERIFY(argsFile.open(QIODevice::ReadOnly));
                QVERIFY(QString::fromUtf8(argsFile.readAll()).contains(qsl("acceptEdits")));
                QFile stdinFile(QDir(logDir).filePath(qsl("fix.stdin")));
                QVERIFY(stdinFile.open(QIODevice::ReadOnly));
                QVERIFY(QString::fromUtf8(stdinFile.readAll()).contains(qsl("expected ';'")));
            }

            // Feature 2: One-click Test chip (pass then fail + Fix failure with AI)
            pPanel->setWorkspaceDirtyStatusForTesting({{qsl("src/demo.cpp")}, true});
            pPanel->setTestCommandOverrideForTesting(qsl("echo '100% tests passed, 0 tests failed out of 3'"));
            pTestBtn->click();
            QVERIFY2(QTest::qWaitFor(
                             [&]() {
                                 return !pPanel->runningTests() && pBuildStatus->property("buildState").toString() == qsl("ok");
                             },
                             4000),
                     "Expected green summary when targeted tests pass");
            QVERIFY(pBuildStatus->text().contains(qsl("3/3")));

            pPanel->setTestCommandOverrideForTesting(qsl("echo 'FAIL! ConnectionDialog::test_foo'; echo '50% tests passed, 1 tests failed out of 2'; exit 1"));
            pTestBtn->click();
            QVERIFY2(QTest::qWaitFor(
                             [&]() {
                                 return !pPanel->runningTests() && pBuildStatus->property("buildState").toString() == qsl("error");
                             },
                             4000),
                     "Expected red summary when targeted tests fail");
            QVERIFY(pBuildLogBtn->isVisible());
            QVERIFY(pFixTestBtn->isVisible());
            const int msgsBeforeTestFix = controller.store()->messages(qsl("all")).size();
            pFixTestBtn->click();
            QVERIFY2(QTest::qWaitFor(
                             [&]() {
                                 return !pDisp->busy() && controller.store()->messages(qsl("all")).size() >= msgsBeforeTestFix + 2;
                             },
                             6000),
                     "Expected Fix failure with AI to dispatch the test log");
#endif // !Q_OS_WIN

            // Feature 3: Before / After visual diff capture & Attach After to Dev Chat
            QImage beforeShot(160, 100, QImage::Format_ARGB32);
            beforeShot.fill(Qt::darkGray);
            const DevFeedbackMessage shotMsg = controller.store()->appendUserMessage(qsl("Check spacing"),
                                                                                     pDialog->windowTitle(),
                                                                                     QString::fromLatin1(pDialog->metaObject()->className()),
                                                                                     pDialog->objectName(),
                                                                                     pDialog->size(),
                                                                                     qsl("dark"),
                                                                                     beforeShot,
                                                                                     beforeShot,
                                                                                     QJsonArray(),
                                                                                     QJsonObject());
            QCoreApplication::processEvents();
            auto* pCompareBtn = pPanel->findChild<QToolButton*>(qsl("devChatCompare_%1").arg(shotMsg.id));
            QVERIFY2(pCompareBtn != nullptr, "Expected Compare chip on user message with saved screenshot");
            pCompareBtn->click();
            QCoreApplication::processEvents();
            auto* pCompareDlg = pPanel->findChild<QDialog*>(qsl("devChatCompareDialog"));
            QVERIFY2(pCompareDlg != nullptr, "Expected Before / After visual compare dialog to open");
            auto* pSideBtn = pCompareDlg->findChild<QToolButton*>(qsl("devChatCompareSideBySideBtn"));
            auto* pToggleBtn = pCompareDlg->findChild<QToolButton*>(qsl("devChatCompareToggleBtn"));
            auto* pFlipBtn = pCompareDlg->findChild<QPushButton*>(qsl("devChatCompareFlipBtn"));
            auto* pAttachBtn = pCompareDlg->findChild<QPushButton*>(qsl("devChatCompareAttachBtn"));
            QVERIFY(pSideBtn && pToggleBtn && pFlipBtn && pAttachBtn);
            QVERIFY(pSideBtn->isChecked());
            pToggleBtn->click();
            QCoreApplication::processEvents();
            QVERIFY(pFlipBtn->isVisible());
            QVERIFY(pFlipBtn->text().contains(qsl("After")));
            pFlipBtn->click();
            QCoreApplication::processEvents();
            QVERIFY(pFlipBtn->text().contains(qsl("Before")));
            pAttachBtn->click();
            QCoreApplication::processEvents();
            auto* pStagedBar = pPanel->findChild<QFrame*>(qsl("devChatStagedBar"));
            QVERIFY2(pStagedBar && pStagedBar->isVisible(), "Attach After to Dev Chat should stage the fresh screenshot");

            // Feature 4: Quick Commit dialog + automatic Assisted-by trailer (never Signed-off-by)
            {
                QFile f(trackedFile);
                QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Text));
                f.write("// committed change\n");
            }
            pPanel->refreshWorkspaceDirtyStatus(true);
            QVERIFY(QTest::qWaitFor(
                    [&]() {
                        return pBuildBar->isVisible() && pCommitBtn->isVisible();
                    },
                    3000));
            pCommitBtn->click();
            QCoreApplication::processEvents();
            auto* pCommitDlg = pPanel->findChild<QDialog*>(qsl("devChatCommitDialog"));
            QVERIFY2(pCommitDlg != nullptr, "Expected Quick Commit dialog to open");
            auto* pCommitMsgEdit = pCommitDlg->findChild<QPlainTextEdit*>(qsl("devChatCommitMessageEdit"));
            auto* pCommitSubmitBtn = pCommitDlg->findChild<QPushButton*>(qsl("devChatCommitSubmitBtn"));
            QVERIFY(pCommitMsgEdit && pCommitSubmitBtn);
            QVERIFY(!pCommitSubmitBtn->isEnabled());
            pCommitMsgEdit->setPlainText(qsl("Update demo implementation"));
            QCoreApplication::processEvents();
            QVERIFY(pCommitSubmitBtn->isEnabled());
            pCommitSubmitBtn->click();
            QVERIFY2(QTest::qWaitFor(
                             [&]() {
                                 return !pPanel->gitActionRunning() && !pBuildBar->isVisible();
                             },
                             5000),
                     "Expected Quick Commit to commit and return dirty-files bar to clean");
            const QString lastCommitBody = runGit({qsl("log"), qsl("-1"), qsl("--pretty=%B")});
            QVERIFY(lastCommitBody.contains(qsl("Update demo implementation")));
            QVERIFY(lastCommitBody.contains(qsl("Assisted-by: Antigravity:Gemini")));
            QVERIFY(!lastCommitBody.contains(qsl("Signed-off-by"), Qt::CaseInsensitive));

            // Feature 1c: MUDLET_REOPEN_DEV_CHAT auto-reopen hook
            pPanel->close();
            QCoreApplication::processEvents();
            qputenv("MUDLET_REOPEN_DEV_CHAT", "1");
            DevFeedbackController* pGlobalCtrl = DevFeedbackController::initialize(mudlet::self());
            QVERIFY(pGlobalCtrl);
            QVERIFY2(!qEnvironmentVariableIsSet("MUDLET_REOPEN_DEV_CHAT"), "MUDLET_REOPEN_DEV_CHAT must be unset immediately on consume");
            QVERIFY2(QTest::qWaitFor(
                             [pGlobalCtrl]() {
                                 return pGlobalCtrl->chatPanel() && pGlobalCtrl->chatPanel()->isVisible();
                             },
                             2000),
                     "Expected Dev Chat panel to auto-reopen when MUDLET_REOPEN_DEV_CHAT was set");
            if (pGlobalCtrl->chatPanel()) {
                pGlobalCtrl->chatPanel()->close();
            }
        }
#endif // INCLUDE_DEV_FEEDBACK_TOOLS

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

    void test_mainToolBarFitsAllButtonsAndDockedPillWithoutOverflow()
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
#ifdef INCLUDE_DEV_FEEDBACK_TOOLS
        QPointer<DevFeedbackPill> pPill = new DevFeedbackPill(nullptr);
#endif
        const auto restore = qScopeGuard([&]() {
#ifdef INCLUDE_DEV_FEEDBACK_TOOLS
            if (pPill) {
                pPill->setDockedInToolBar(false, nullptr);
                delete pPill;
            }
#endif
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

        // Simulate a large 13pt monospace desktop font (where Qt's default 2-space QToolButton padding
        // pushed About + Full Screen behind "2 more" even on a 2048px window)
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
                if (pW && pAction->isVisible() && !pAction->isSeparator() && pW->objectName() != qsl("devFeedbackToolBarSpacer") && pW->isHidden()) {
                    ++hidden;
                }
            }
            return hidden;
        };

        // 1. At 2048px without docked pill: all main toolbar buttons fit with zero overflow
        pMain->resize(2048, 800);
        QCoreApplication::sendPostedEvents();
        QCoreApplication::processEvents();
        QTRY_COMPARE(countHiddenVisibleActions(), 0);
        QVERIFY2(!pMore->isVisible(), qPrintable(qsl("Expected zero overflow at 2048px with 13pt mono font; overflow text='%1'").arg(pMore->text())));

#ifdef INCLUDE_DEV_FEEDBACK_TOOLS
        // 2. Dock DevFeedbackPill at 2048px: all 20 toolbar buttons + docked pill fit with zero overflow
        pPill->setDockedInToolBar(true, pBar);
        QCoreApplication::sendPostedEvents();
        QCoreApplication::processEvents();
        QTRY_COMPARE(countHiddenVisibleActions(), 0);
        QVERIFY2(!pMore->isVisible(), qPrintable(qsl("Expected zero overflow with docked pill at 2048px; overflow text='%1'").arg(pMore->text())));
        QVERIFY2(pPill->isVisible(), "Docked DevFeedbackPill should be visible on mpMainToolBar");

        // 3. Resize to 1600px with docked pill and 13pt mono font: adaptive fit keeps zero overflow
        pMain->resize(1600, 800);
        QCoreApplication::sendPostedEvents();
        QCoreApplication::processEvents();
        QTRY_COMPARE(countHiddenVisibleActions(), 0);
        QVERIFY2(!pMore->isVisible(), qPrintable(qsl("Expected adaptive fit to keep zero overflow with docked pill at 1600px; overflow text='%1'").arg(pMore->text())));
        QVERIFY2(pPill->isVisible(), "Docked DevFeedbackPill should remain visible at 1600px");
#endif
    }

    void test_fourSectionRoadmapEnhancements()
    {
        auto* pDialog = dialog();
        auto* pMain = mudlet::self();
        QVERIFY(pDialog && pMain);
        pDialog->show();
        QCoreApplication::processEvents();

#ifdef INCLUDE_DEV_FEEDBACK_TOOLS
        // Section 1: Dev Chat Studio — live property/QSS/source HUD, pixel diff + wipe compare,
        // named session threads (v2 persistence), Dark+Light pair capture + contrast audit.
        {
            const QJsonObject hit = DevUiInspector::inspectWidget(pDialog, pDialog->host_name_entry);
            QVERIFY(hit.value(qsl("sizeHint")).toObject().value(qsl("width")).toInt() > 0);
            QVERIFY(!hit.value(qsl("styleClass")).toString().isEmpty());

            const QStringList contrastIssues = DevUiInspector::auditWindowContrast(pDialog);
            Q_UNUSED(contrastIssues);

            // Pixel diff image highlights differing pixels and reports accurate percentage
            QImage beforeImg(40, 20, QImage::Format_ARGB32);
            beforeImg.fill(QColor(20, 20, 20));
            QImage afterImg = beforeImg;
            for (int y = 0; y < 10; ++y) {
                for (int x = 0; x < 20; ++x) {
                    afterImg.setPixelColor(x, y, QColor(240, 240, 240));
                }
            }
            double changedPct = 0.0;
            const QImage diffImg = DevChatPanel::buildPixelDiffImage(beforeImg, afterImg, &changedPct);
            QCOMPARE(diffImg.size(), beforeImg.size());
            QVERIFY2(changedPct > 24.0 && changedPct < 26.0, qPrintable(qsl("Expected ~25% changed pixels, got %1%").arg(changedPct)));

            // Named session threads + v2 persistence + archive/rename
            QTemporaryDir tempInbox;
            QVERIFY(tempInbox.isValid());
            DevFeedbackController controller(tempInbox.path());
            DevFeedbackStore* pStore = controller.store();
            QVERIFY(pStore);
            QCOMPARE(pStore->activeThreadId(), QString::fromLatin1(DevFeedbackStore::scmDefaultThreadId));

            const DevFeedbackThread secondThread = pStore->createThread(qsl("Toolbar polish"));
            QVERIFY(!secondThread.id.isEmpty());
            QCOMPARE(pStore->activeThreadId(), secondThread.id);
            QVERIFY(pStore->renameThread(secondThread.id, qsl("Main Toolbar Polish")));
            pStore->appendUserMessage(qsl("Check button spacing"),
                                      pDialog->windowTitle(),
                                      QString::fromLatin1(pDialog->metaObject()->className()),
                                      pDialog->objectName(),
                                      pDialog->size(),
                                      qsl("dark"),
                                      beforeImg,
                                      beforeImg,
                                      QJsonArray(),
                                      QJsonObject());
            QCOMPARE(pStore->messages(qsl("all"), secondThread.id).size(), 1);
            QCOMPARE(pStore->messages(qsl("all"), QString::fromLatin1(DevFeedbackStore::scmDefaultThreadId)).size(), 0);

            // Reload from disk and verify threads & message scoping persisted
            DevFeedbackStore reloaded(tempInbox.path());
            QCOMPARE(reloaded.activeThreadId(), secondThread.id);
            QCOMPARE(reloaded.threads().size(), 2);
            QCOMPARE(reloaded.messages(qsl("all"), secondThread.id).size(), 1);
            QVERIFY(reloaded.setThreadArchived(secondThread.id, true));
            QCOMPARE(reloaded.threads(false).size(), 1);
            QCOMPARE(reloaded.threads(true).size(), 2);

            // DevChatPanel thread combo, Dark+Light pair capture, and 4-mode Compare dialog (Wipe + Pixel diff)
            controller.showChatPanel();
            auto* pPanel = controller.chatPanel();
            QVERIFY(pPanel);
            auto* pThreadCombo = pPanel->findChild<QComboBox*>(qsl("devChatThreadCombo"));
            auto* pSnapPairBtn = pPanel->findChild<QPushButton*>(qsl("devChatSnapPairBtn"));
            QVERIFY(pThreadCombo && pSnapPairBtn);
            QVERIFY(pThreadCombo->count() >= 2);

            const DevFeedbackMessage shotMsg = pStore->messages(qsl("all"), secondThread.id).first();
            auto* pCompareBtn = pPanel->findChild<QToolButton*>(qsl("devChatCompare_%1").arg(shotMsg.id));
            QVERIFY(pCompareBtn);
            pCompareBtn->click();
            QCoreApplication::processEvents();
            auto* pCompareDlg = pPanel->findChild<QDialog*>(qsl("devChatCompareDialog"));
            QVERIFY(pCompareDlg);
            auto* pWipeBtn = pCompareDlg->findChild<QToolButton*>(qsl("devChatCompareWipeBtn"));
            auto* pDiffBtn = pCompareDlg->findChild<QToolButton*>(qsl("devChatCompareDiffBtn"));
            auto* pWipeCanvas = pCompareDlg->findChild<QWidget*>(qsl("devChatCompareWipeCanvas"));
            auto* pDiffSummary = pCompareDlg->findChild<QLabel*>(qsl("devChatCompareDiffSummary"));
            QVERIFY(pWipeBtn && pDiffBtn && pWipeCanvas && pDiffSummary);
            pWipeBtn->click();
            QCoreApplication::processEvents();
            QVERIFY(pWipeBtn->isChecked());
            pDiffBtn->click();
            QCoreApplication::processEvents();
            QVERIFY(pDiffBtn->isChecked());
            QVERIFY(!pDiffSummary->text().isEmpty());
            pCompareDlg->close();

            // Dark+Light pair capture stages a wide side-by-side image and pre-fills contrast report
            controller.captureDarkLightPair(pDialog);
            QCoreApplication::processEvents();
            auto* pStagedBar = pPanel->findChild<QFrame*>(qsl("devChatStagedBar"));
            auto* pComposer = pPanel->findChild<QPlainTextEdit*>(qsl("devChatComposer"));
            QVERIFY2(pStagedBar && pStagedBar->isVisible(), "Dark+Light pair capture should stage composite image");
            QVERIFY2(pComposer && pComposer->toPlainText().contains(qsl("Dark + Light")), qPrintable(pComposer->toPlainText()));
            pPanel->close();

            // Launcher pill startup visibility preference persists to Mudlet.ini and hides/restores the pill immediately
            const bool savedPillStartup = DevFeedbackController::showLauncherPillOnStartup();
            const auto restorePillPref = qScopeGuard([&]() {
                controller.setShowLauncherPillOnStartup(savedPillStartup);
                controller.hideLauncherPill();
                QCoreApplication::processEvents();
            });
            controller.setShowLauncherPillOnStartup(true);
            QVERIFY(DevFeedbackController::showLauncherPillOnStartup());
            QVERIFY(controller.launcherPill() != nullptr);
            controller.setShowLauncherPillOnStartup(false);
            QCoreApplication::processEvents();
            QVERIFY(!DevFeedbackController::showLauncherPillOnStartup());
            QVERIFY(controller.launcherPill() == nullptr);
            controller.setShowLauncherPillOnStartup(true);
            QCoreApplication::processEvents();
            QVERIFY(DevFeedbackController::showLauncherPillOnStartup());
            QVERIFY(controller.launcherPill() != nullptr);
        }
#endif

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

        // Section 3: Main Toolbar customizer (density presets + hide/reset), global Command Palette (Ctrl+K),
        // and TDebugFilterBar uiDesign styling.
        {
            const auto savedDensity = pMain->mainToolBarDensity();
            const QStringList savedHidden = pMain->mainToolBarHiddenButtons();
            const auto restoreBar = qScopeGuard([&]() {
                pMain->resetMainToolBarButtons();
                for (const QString& name : savedHidden) {
                    pMain->setMainToolBarButtonHidden(name, true);
                }
                pMain->setMainToolBarDensity(savedDensity);
                QCoreApplication::processEvents();
            });

            pMain->setMainToolBarDensity(mudlet::MainToolBarDensity::IconOnly);
            QCOMPARE(pMain->mainToolBarDensity(), mudlet::MainToolBarDensity::IconOnly);
            QCOMPARE(pMain->mpMainToolBar->toolButtonStyle(), Qt::ToolButtonIconOnly);

            pMain->setMainToolBarDensity(mudlet::MainToolBarDensity::Standard);
            QCOMPARE(pMain->mainToolBarDensity(), mudlet::MainToolBarDensity::Standard);
            QCOMPARE(pMain->mpMainToolBar->toolButtonStyle(), Qt::ToolButtonTextUnderIcon);

            pMain->setMainToolBarButtonHidden(qsl("mainToolBar_irc"), true);
            QVERIFY(pMain->mainToolBarHiddenButtons().contains(qsl("mainToolBar_irc")));
            pMain->resetMainToolBarButtons();
            QVERIFY(pMain->mainToolBarHiddenButtons().isEmpty());

            // Command Palette fuzzy scorer + interactive filter dialog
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

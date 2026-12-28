/***************************************************************************
 *   Copyright (C) 2026 by Mudlet Developers - mudlet@mudlet.org           *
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

#include <QApplication>
#include <QComboBox>
#include <QDir>
#include <QSignalSpy>
#include <QStyleHints>
#include <QTemporaryDir>

#include "DarkTheme.h"
#include "GroupedTest.h"
#include "MudletApp.h"
#include "MudletInstanceCoordinator.h"
#include "MudletProxyStyle.h"
#include "PixelTestHelper.h"
#include "PortableModeTestHelper.h"
#include "dlgProfilePreferences.h"
#include "mudlet.h"
#include "uiDesign.h"

class SystemAppearanceTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;
    bool mConfigRedirected = false;

    // The offscreen theme cannot change its scheme. Deliver Qt's notification
    // directly to exercise Mudlet's connection, queue and subscribers in CI.
    static void reportScheme(Qt::ColorScheme scheme) { QGuiApplication::styleHints()->colorSchemeChanged(scheme); }

    static void verifyAppearance(enums::Appearance preference, bool dark)
    {
        QCOMPARE(mudlet::self()->mAppearance, preference);
        QCOMPARE(MudletApp::darkMode(), dark);
        QCOMPARE(qobject_cast<DarkTheme*>(qApp->style()) != nullptr, dark);
        QVERIFY(dark || qobject_cast<MudletProxyStyle*>(qApp->style()));
        QCOMPARE(uiDesign::themeTokens().darkPage, dark);
    }

    static void verifySystemSignal(const QSignalSpy& spy)
    {
        QCOMPARE(spy.size(), 1);
        QCOMPARE(spy.first().first().value<enums::Appearance>(), enums::systemSetting);
    }

    static QColor shellPixel(dlgProfilePreferences& preferences)
    {
        auto* pShell = preferences.findChild<QWidget*>(qsl("settingsShell"));
        const QPixmap shot = pShell->grab();
        const qreal scale = shot.devicePixelRatio();
        return shot.toImage().pixelColor(qRound(3 * scale), qRound((pShell->height() - 3) * scale));
    }

private slots:
    void initTestCase()
    {
        if (QGuiApplication::platformName() != qsl("offscreen")) {
            QSKIP("This test simulates the scheme notification on Qt offscreen");
        }
        if (portableMarkerPresent()) {
            QSKIP("portable.txt takes precedence over XDG_CONFIG_HOME");
        }
        QVERIFY(mConfigDir.isValid());
        QVERIFY(QDir().mkpath(qsl("%1/mudlet/profiles").arg(mConfigDir.path())));
        mSavedXdg = qgetenv("XDG_CONFIG_HOME");
        qputenv("XDG_CONFIG_HOME", mConfigDir.path().toUtf8());
        mConfigRedirected = true;

        mudlet::start();
        auto* pMudlet = mudlet::self();
        pMudlet->setupConfig();
        QCOMPARE(MudletApp::getMudletPath(enums::mainPath), qsl("%1/mudlet").arg(mConfigDir.path()));
        pMudlet->takeOwnershipOfInstanceCoordinator(std::make_unique<MudletInstanceCoordinator>(qsl("SystemAppearanceTest")));
        pMudlet->init();
        QCOMPARE(pMudlet->mAppearance, enums::systemSetting);
    }

    void init()
    {
        mudlet::self()->setAppearance(enums::light);
        mudlet::self()->setAppearance(enums::systemSetting);
        verifyAppearance(enums::systemSetting, false);
    }

    void cleanupTestCase()
    {
        if (mConfigRedirected) {
            delete mudlet::self();
            mSavedXdg.isNull() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", mSavedXdg);
        }
    }

    void test_twoOpenSettingsFollowBothDirectionsWithoutAProfile()
    {
        auto* pMudlet = mudlet::self();
        QVERIFY(!pMudlet->getActiveHost());
        dlgProfilePreferences first(pMudlet, nullptr);
        dlgProfilePreferences second(pMudlet, nullptr);
        for (auto* pDialog : {&first, &second}) {
            pDialog->resize(1060, 760);
            pDialog->show();
            QVERIFY(QTest::qWaitForWindowExposed(pDialog));
            QVERIFY(pDialog->findChild<QWidget*>(qsl("settingsShell")));
        }
        auto* pCombo = second.findChild<QComboBox*>(qsl("comboBox_appearance"));
        QVERIFY(pCombo);
        QCOMPARE(pCombo->currentIndex(), static_cast<int>(enums::systemSetting));

        const QPalette lightPalette = qApp->palette();
        QSignalSpy appearance(pMudlet, &mudlet::signal_appearanceChanged);
        QSignalSpy styleSheet(pMudlet, &mudlet::signal_appStyleSheetChanged);
        for (const bool dark : {true, false, true, false}) {
            reportScheme(dark ? Qt::ColorScheme::Dark : Qt::ColorScheme::Light);
            QVERIFY(appearance.isEmpty());
            QCOMPARE(MudletApp::darkMode(), !dark);
            TestPixels::settle();
            verifySystemSignal(appearance);
            if (QTest::currentTestFailed()) {
                return;
            }
            verifyAppearance(enums::systemSetting, dark);
            QCOMPARE(pCombo->currentIndex(), static_cast<int>(enums::systemSetting));
            QCOMPARE(qApp->palette().color(QPalette::Window), dark ? QColor(53, 53, 53) : lightPalette.color(QPalette::Window));
            const QColor expected = uiDesign::themeTokens().page;
            QCOMPARE(shellPixel(first), expected);
            QCOMPARE(shellPixel(second), expected);
            appearance.clear();
        }
        QVERIFY(styleSheet.isEmpty());
    }

    void test_explicitAppearanceWins_data()
    {
        QTest::addColumn<bool>("dark");
        QTest::newRow("explicit Light") << false;
        QTest::newRow("explicit Dark") << true;
    }

    void test_explicitAppearanceWins()
    {
        QFETCH(bool, dark);
        auto* pMudlet = mudlet::self();
        const auto preference = dark ? enums::dark : enums::light;
        const auto oppositeScheme = dark ? Qt::ColorScheme::Light : Qt::ColorScheme::Dark;
        QSignalSpy appearance(pMudlet, &mudlet::signal_appearanceChanged);
        pMudlet->setAppearance(preference);
        QCOMPARE(appearance.size(), 1);
        QCOMPARE(appearance.first().first().value<enums::Appearance>(), preference);

        const QPointer<QStyle> pStyle = qApp->style();
        const QPalette palette = qApp->palette();
        appearance.clear();
        reportScheme(oppositeScheme);
        TestPixels::settle();
        QVERIFY(appearance.isEmpty());
        QCOMPARE(pStyle.data(), qApp->style());
        QCOMPARE(qApp->palette(), palette);
        verifyAppearance(preference, dark);

        pMudlet->setAppearance(enums::systemSetting);
        verifySystemSignal(appearance);
        verifyAppearance(enums::systemSetting, false);

        appearance.clear();
        reportScheme(Qt::ColorScheme::Dark);
        TestPixels::settle();
        verifySystemSignal(appearance);
        verifyAppearance(enums::systemSetting, true);
    }

    void test_latestSchemeWinsAndDuplicatesKeepTheStyle()
    {
        QSignalSpy appearance(mudlet::self(), &mudlet::signal_appearanceChanged);
        reportScheme(Qt::ColorScheme::Dark);
        reportScheme(Qt::ColorScheme::Light);
        reportScheme(Qt::ColorScheme::Dark);
        reportScheme(Qt::ColorScheme::Dark);
        QVERIFY(appearance.isEmpty());
        TestPixels::settle();
        verifySystemSignal(appearance);
        verifyAppearance(enums::systemSetting, true);

        const QPointer<QStyle> pStyle = qApp->style();
        appearance.clear();
        reportScheme(Qt::ColorScheme::Dark);
        reportScheme(Qt::ColorScheme::Unknown);
        reportScheme(Qt::ColorScheme::Dark);
        TestPixels::settle();
        QVERIFY(appearance.isEmpty());
        QCOMPARE(pStyle.data(), qApp->style());
    }

    void test_rapidRoundTripRestoresTheOriginalAppearance()
    {
        auto* pMudlet = mudlet::self();
        dlgProfilePreferences preferences(pMudlet, nullptr);
        preferences.resize(1060, 760);
        preferences.show();
        QVERIFY(QTest::qWaitForWindowExposed(&preferences));
        QVERIFY(preferences.findChild<QWidget*>(qsl("settingsShell")));

        const QColor shell = shellPixel(preferences);
        const QPalette palette = qApp->palette();
        const QPointer<QStyle> pStyle = qApp->style();
        QSignalSpy appearance(pMudlet, &mudlet::signal_appearanceChanged);

        reportScheme(Qt::ColorScheme::Dark);
        reportScheme(Qt::ColorScheme::Light);
        QVERIFY(appearance.isEmpty());
        QCOMPARE(pStyle.data(), qApp->style());
        TestPixels::settle();

        verifySystemSignal(appearance);
        verifyAppearance(enums::systemSetting, false);
        QVERIFY(pStyle.isNull());
        QCOMPARE(qApp->palette(), palette);
        QCOMPARE(shellPixel(preferences), shell);
    }

    void test_unknownKeepsTheAppliedSchemeAndCancelsAQueuedChange()
    {
        QSignalSpy appearance(mudlet::self(), &mudlet::signal_appearanceChanged);
        reportScheme(Qt::ColorScheme::Dark);
        TestPixels::settle();
        verifySystemSignal(appearance);
        verifyAppearance(enums::systemSetting, true);
        appearance.clear();

        const QPointer<QStyle> pStyle = qApp->style();
        const QPalette palette = qApp->palette();
        reportScheme(Qt::ColorScheme::Unknown);
        TestPixels::settle();
        verifyAppearance(enums::systemSetting, true);
        QVERIFY(appearance.isEmpty());
        QCOMPARE(pStyle.data(), qApp->style());

        reportScheme(Qt::ColorScheme::Light);
        reportScheme(Qt::ColorScheme::Unknown);
        TestPixels::settle();
        verifyAppearance(enums::systemSetting, true);
        QVERIFY(appearance.isEmpty());
        QCOMPARE(pStyle.data(), qApp->style());
        QCOMPARE(qApp->palette(), palette);

        reportScheme(Qt::ColorScheme::Light);
        TestPixels::settle();
        verifySystemSignal(appearance);
        verifyAppearance(enums::systemSetting, false);
    }

    void test_pendingSystemUpdateCannotOverrideAnExplicitChoice()
    {
        auto* pMudlet = mudlet::self();
        QSignalSpy appearance(pMudlet, &mudlet::signal_appearanceChanged);
        reportScheme(Qt::ColorScheme::Dark);
        QVERIFY(appearance.isEmpty());
        pMudlet->setAppearance(enums::light);
        const QPointer<QStyle> pStyle = qApp->style();

        TestPixels::settle();
        QCOMPARE(appearance.size(), 1);
        QCOMPARE(appearance.first().first().value<enums::Appearance>(), enums::light);
        QCOMPARE(pStyle.data(), qApp->style());
        verifyAppearance(enums::light, false);

        pMudlet->setAppearance(enums::systemSetting);
        appearance.clear();
        reportScheme(Qt::ColorScheme::Dark);
        pMudlet->setAppearance(enums::light);
        pMudlet->setAppearance(enums::systemSetting);
        TestPixels::settle();
        QCOMPARE(appearance.size(), 2);
        verifyAppearance(enums::systemSetting, false);
    }
};

MUDLET_GROUPED_TEST_MAIN(SystemAppearanceTest)
#include "SystemAppearanceTest.moc"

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

#if defined(Q_OS_MACOS)
#include <QCommonStyle>
#include <QFile>
#include <QPointer>
#include <QProxyStyle>
#include <QScrollBar>
#include <QSet>

#include "Host.h"
#include "TMainConsole.h"
#endif

#if defined(Q_OS_MACOS)
class ConsolePalettePolishStyle : public QCommonStyle
{
public:
    ConsolePalettePolishStyle() { setObjectName(qsl("macos")); }

    void polish(QPalette& palette) override
    {
        ++mPolishes;
        mInputPalette = palette;
        palette.setColor(QPalette::Window, Qt::magenta);
    }

    int mPolishes = 0;
    QPalette mInputPalette;
};
#endif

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

#if defined(Q_OS_MACOS)
    QSet<QProxyStyle*> mConsoleStyles;

    bool eventFilter(QObject* pWatched, QEvent* pEvent) override
    {
        // Capture the console's proxy before a parent's QSS wraps it.
        if (pEvent->type() == QEvent::StyleChange) {
            if (auto* pBar = qobject_cast<QScrollBar*>(pWatched); pBar && pBar->testAttribute(Qt::WA_SetStyle)) {
                if (auto* pProxy = qobject_cast<QProxyStyle*>(pBar->style())) {
                    mConsoleStyles.insert(pProxy);
                }
            }
        }
        return QObject::eventFilter(pWatched, pEvent);
    }

    static TMainConsole* openOfflineConsole(const QString& profile)
    {
        const QString history = MudletApp::getMudletPath(enums::profileXmlFilesPath, profile);
        QFile xml(history + qsl("/2020-01-01#00-00-00.xml"));
        if (!xml.exists()) {
            constexpr auto contents = QByteArrayView("<!DOCTYPE MudletPackage>\n<MudletPackage version=\"1.001\"><HostPackage><Host/></HostPackage></MudletPackage>\n");
            if (!QDir().mkpath(history) || !xml.open(QIODevice::NewOnly | QIODevice::WriteOnly) || xml.write(contents.data(), contents.size()) != contents.size()) {
                return nullptr;
            }
            xml.close();
        }
        auto* pMudlet = mudlet::self();
        auto* pHost = pMudlet->loadProfile(profile, false);
        if (!pHost || !pHost->mLoadedOk) {
            return nullptr;
        }
        pMudlet->slot_connectionDialogueFinished(profile, false);
        return pHost->mainConsoleView();
    }
#endif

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

    void test_noPreferenceReturnsToLight()
    {
        QSignalSpy appearance(mudlet::self(), &mudlet::signal_appearanceChanged);
        reportScheme(Qt::ColorScheme::Dark);
        TestPixels::settle();
        verifySystemSignal(appearance);
        verifyAppearance(enums::systemSetting, true);

        appearance.clear();
        reportScheme(Qt::ColorScheme::Unknown);
        TestPixels::settle();
        verifySystemSignal(appearance);
        verifyAppearance(enums::systemSetting, false);

        const QPointer<QStyle> pStyle = qApp->style();
        appearance.clear();
        reportScheme(Qt::ColorScheme::Light);
        reportScheme(Qt::ColorScheme::Unknown);
        TestPixels::settle();
        QVERIFY(appearance.isEmpty());
        QCOMPARE(pStyle.data(), qApp->style());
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
#if defined(Q_OS_MACOS)
    void test_theSharedNativeConsoleStyleFollowsEffectiveAppearance()
    {
        auto* pMudlet = mudlet::self();
        QVERIFY(!pMudlet->getActiveHost());
        reportScheme(Qt::ColorScheme::Dark);
        TestPixels::settle();
        QVERIFY(MudletApp::darkMode());
        reportScheme(Qt::ColorScheme::Light);
        TestPixels::settle();
        QVERIFY(!MudletApp::darkMode());

        const QString first = qsl("ScrollbarAlpha");
        const QString second = qsl("ScrollbarBeta");
        pMudlet->setStorePasswordsSecurely(false);
        qApp->installEventFilter(this);
        const QPointer<TMainConsole> pFirst = openOfflineConsole(first);
        const QPointer<TMainConsole> pSecond = openOfflineConsole(second);
        qApp->removeEventFilter(this);
        QVERIFY(pFirst && pSecond);
        QCOMPARE(mConsoleStyles.size(), 1);
        auto* pProxy = *mConsoleStyles.constBegin();
        auto* pBase = new ConsolePalettePolishStyle;
        pProxy->setBaseStyle(pBase);

        pMudlet->setAppearance(enums::light);
        pMudlet->setAppearance(enums::systemSetting);
        QCOMPARE(pBase->mPolishes, 0);

        reportScheme(Qt::ColorScheme::Dark);
        reportScheme(Qt::ColorScheme::Dark);
        QCOMPARE(pBase->mPolishes, 0);
        TestPixels::settle();
        QCOMPARE(pBase->mPolishes, 1);
        QCOMPARE(qApp->palette(), pBase->mInputPalette);

        reportScheme(Qt::ColorScheme::Dark);
        reportScheme(Qt::ColorScheme::Light);
        reportScheme(Qt::ColorScheme::Dark);
        TestPixels::settle();
        QCOMPARE(pBase->mPolishes, 1);

        reportScheme(Qt::ColorScheme::Light);
        TestPixels::settle();
        QCOMPARE(pBase->mPolishes, 2);
        reportScheme(Qt::ColorScheme::Dark);
        TestPixels::settle();
        QCOMPARE(pBase->mPolishes, 3);

        pMudlet->setAppearance(enums::dark);
        QCOMPARE(pBase->mPolishes, 3);
        pMudlet->setAppearance(enums::light);
        QCOMPARE(pBase->mPolishes, 4);
        pMudlet->setAppearance(enums::dark);
        QCOMPARE(pBase->mPolishes, 5);
        pMudlet->setAppearance(enums::light);
        pMudlet->setAppearance(enums::systemSetting);
        QCOMPARE(pBase->mPolishes, 6);

        pMudlet->slot_closeProfileByName(first);
        pMudlet->slot_closeProfileByName(second);
        QTRY_VERIFY(pFirst.isNull() && pSecond.isNull());
        QVERIFY(!pMudlet->getActiveHost());
        reportScheme(Qt::ColorScheme::Dark);
        TestPixels::settle();
        QCOMPARE(pBase->mPolishes, 7);

        mConsoleStyles.clear();
        qApp->installEventFilter(this);
        auto* pReopened = openOfflineConsole(first);
        qApp->removeEventFilter(this);
        QVERIFY(pReopened);
        QCOMPARE(mConsoleStyles, QSet<QProxyStyle*>{pProxy});
        QCOMPARE(pProxy->baseStyle(), pBase);

        pBase->setObjectName(qsl("fusion"));
        reportScheme(Qt::ColorScheme::Light);
        TestPixels::settle();
        QCOMPARE(pBase->mPolishes, 7);
    }
#endif
};

MUDLET_GROUPED_TEST_MAIN(SystemAppearanceTest)
#include "SystemAppearanceTest.moc"

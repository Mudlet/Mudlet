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

/*
 * The two bundled editor themes pair only by the words "Light" and "Dark" in
 * their names, and a profile saved as "Mudlet" / "Mudlet.tmTheme" has to keep
 * resolving, or the preferences show no theme at all.
 *
 * Run with: ctest -R EditorThemePairTest -V
 */

#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLineEdit>
#include <QScopeGuard>
#include <QSpinBox>
#include <QStyleHints>
#include <QTreeWidget>
#include <QtTest/QtTest>

#include "Host.h"
#include "MudletApp.h"
#include "PixelTestHelper.h"
#include "ProfileSessionTestHelper.h"
#include "SettingsTestHelper.h"
#include "HostDialogs.h"
#include "dlgProfilePreferences.h"
#include "dlgTriggerEditor.h"
#include "mudlet.h"

#include "edbee/edbee.h"
#include "edbee/models/textdocument.h"
#include "edbee/models/textundostack.h"
#include "edbee/texteditorwidget.h"
#include "edbee/views/textrenderer.h"
#include "edbee/views/texttheme.h"

#include "GroupedTest.h"

class EditorThemePairTest : public QObject
{
    Q_OBJECT

private:
    TestProfile::Session mSession;
    Host* mpHost = nullptr;
    dlgProfilePreferences* mpPreferences = nullptr;
    const QString mProfileName = qsl("EditorThemePair-Test");

    // No "light" or "dark" in its name, so the counterpart rule finds it no pair
    const QString mLoneThemeName = qsl("PhaseDProbe");
    const QString mLoneThemeFile = qsl("PhaseDProbe.tmTheme");

    void writeEditorThemesFile()
    {
        const QString file = MudletApp::getMudletPath(enums::editorWidgetThemeJsonFile);
        QVERIFY(QDir().mkpath(QFileInfo(file).absolutePath()));
        QFile themes(file);
        QVERIFY(themes.open(QIODevice::WriteOnly | QIODevice::Truncate));
        const QByteArray contents = qsl(R"([{"Title": "%1", "FileName": "%2"}])").arg(mLoneThemeName, mLoneThemeFile).toUtf8();
        QVERIFY(themes.write(contents) == contents.size());
    }

    // Written, not copied: a copy keeps the resource's read-only flag, Windows will not remove a
    // read-only file, and the next case's copy then fails on the file left behind
    static bool putThemeInCache(const QString& file, bool dark = false)
    {
        QFile source(dark ? qsl(":/edbee_defaults/Mudlet Dark.tmTheme") : qsl(":/edbee_defaults/Mudlet Light.tmTheme"));
        QFile target(file);
        return QDir().mkpath(QFileInfo(file).absolutePath()) && source.open(QIODevice::ReadOnly) && target.open(QIODevice::WriteOnly | QIODevice::Truncate) && target.write(source.readAll()) > 0;
    }

    void openPreferences()
    {
        mpPreferences = new dlgProfilePreferences(mudlet::self(), mpHost);
        mpPreferences->setStyleSheet(mpHost->mProfileStyleSheet);
        mpPreferences->resize(1060, 760);
        mpPreferences->show();
        QVERIFY(QTest::qWaitForWindowExposed(mpPreferences));
    }

    QComboBox* themeBox() const { return mpPreferences->code_editor_theme_selection_combobox; }

    static edbee::TextEditorWidget* openScript(Host* pHost)
    {
        auto* pMudlet = mudlet::self();
        pMudlet->activateProfile(pHost);
        pMudlet->slot_showScriptDialog();
        if (auto* pEditor = HostDialogs::of(pHost).mpEditorDialog.data()) {
            pEditor->slot_addNewItem();
            return pEditor->findChild<edbee::TextEditorWidget*>(qsl("edbeeEditorWidget"));
        }
        return nullptr;
    }

    // A name of its own per case: edbee keeps every theme it loads for the life of the process, and a theme already
    // loaded hides the order it is loaded in
    static bool loaded(const QString& themeName) { return edbee::Edbee::instance()->themeManager()->theme(themeName) != nullptr; }

    // Through the control: the appearance slot it is wired to is private, and
    // this is the path a user takes
    void setAppearance(const enums::Appearance state)
    {
        mpPreferences->comboBox_appearance->setCurrentIndex(state);
        QCoreApplication::processEvents();
    }

    using Theme = std::pair<QString, QString>;

    const Theme mLightTheme{MudletApp::scmEditorThemeNameLight, MudletApp::scmEditorThemeFileLight};
    const Theme mDarkTheme{MudletApp::scmEditorThemeNameDark, MudletApp::scmEditorThemeFileDark};
    const Theme mCustomTheme{mLoneThemeName, mLoneThemeFile};

    void saveThemeChoices(const Theme& light, const Theme& dark)
    {
        mpHost->mEditorTheme = light.first;
        mpHost->mEditorThemeFile = light.second;
        mpHost->mEditorThemeDark = dark.first;
        mpHost->mEditorThemeFileDark = dark.second;
    }

    void verifyThemeChoices(const Theme& light, const Theme& dark) const
    {
        QCOMPARE(mpHost->mEditorTheme, light.first);
        QCOMPARE(mpHost->mEditorThemeFile, light.second);
        QCOMPARE(mpHost->mEditorThemeDark, dark.first);
        QCOMPARE(mpHost->mEditorThemeFileDark, dark.second);
    }

    void systemScheme(bool dark)
    {
        // Offscreen has no system theme source. Deliver the same notification as Cocoa
        // and run only Mudlet's queued call so a second flip can precede auto-apply.
        QSignalSpy appearance(mudlet::self(), &mudlet::signal_appearanceChanged);
        QGuiApplication::styleHints()->colorSchemeChanged(dark ? Qt::ColorScheme::Dark : Qt::ColorScheme::Light);
        QVERIFY(appearance.isEmpty());
        QCoreApplication::sendPostedEvents(mudlet::self(), QEvent::MetaCall);
        QCOMPARE(appearance.size(), 1);
        QCOMPARE(appearance.first().first().value<enums::Appearance>(), enums::systemSetting);
        QCOMPARE(mudlet::self()->mAppearance, enums::systemSetting);
        QCOMPARE(MudletApp::darkMode(), dark);
    }

    void useSystemAppearance(bool dark)
    {
        auto* pMudlet = mudlet::self();
        pMudlet->setAppearance(enums::light);
        pMudlet->setAppearance(enums::systemSetting);
        QVERIFY(!MudletApp::darkMode());
        if (dark) {
            systemScheme(true);
        }
    }

    void openSystemPreferences(bool dark)
    {
        useSystemAppearance(dark);
        openPreferences();
        QCOMPARE(mpPreferences->comboBox_appearance->currentIndex(), static_cast<int>(enums::systemSetting));
    }

    QStringList themesOffered() const
    {
        QStringList names;
        for (int index = 0; index < themeBox()->count(); ++index) {
            names << themeBox()->itemText(index);
        }
        return names;
    }

private slots:
    void initTestCase()
    {
        if (TestProfile::Session::configCannotBeRedirected()) {
            QSKIP(TestProfile::Session::configCannotBeRedirectedReason());
        }

        QVERIFY2(mSession.startMudlet(), qPrintable(mSession.why()));
        writeEditorThemesFile();
        QVERIFY2(mSession.openProfile(mProfileName), qPrintable(mSession.why()));
        mpHost = mSession.host();
    }

    void cleanupTestCase()
    {
        mpHost = nullptr;
        mSession.stop();
    }

    void cleanup()
    {
        delete mpPreferences;
        mpPreferences = nullptr;
        mudlet::self()->setAppearance(enums::Appearance::light);
        QCoreApplication::processEvents();
    }

    void test_openScriptFollowsTheSystemWithoutPreferences_data()
    {
        QTest::addColumn<bool>("targetDark");
        QTest::addColumn<bool>("available");
        QTest::newRow("light to dark") << true << true;
        QTest::newRow("dark to light") << false << true;
        QTest::newRow("unavailable dark") << true << false;
    }

    void test_openScriptFollowsTheSystemWithoutPreferences()
    {
        if (QGuiApplication::platformName() != qsl("offscreen")) {
            QSKIP("This case delivers synthetic system notifications on offscreen");
        }
        QFETCH(bool, targetDark);
        QFETCH(bool, available);
        const QString name = qsl("OpenEditorProbe-%1").arg(QString::fromLatin1(QTest::currentDataTag()));
        const Theme target{name, name + qsl(".tmTheme")};
        const QString path = MudletApp::getMudletPath(enums::editorWidgetThemePathFile, target.second);
        if (available) {
            QVERIFY(putThemeInCache(path, targetDark));
        }
        const auto removeTheme = qScopeGuard([path]() {
            QFile::remove(path);
        });
        QCOMPARE(MudletApp::editorThemeResolves(target.second), available);
        const Theme light = targetDark ? mLightTheme : target;
        const Theme dark = targetDark ? target : mDarkTheme;
        useSystemAppearance(!targetDark);
        saveThemeChoices(light, dark);

        auto* pCode = openScript(mpHost);
        const auto& dialogs = HostDialogs::of(mpHost);
        auto* pEditor = dialogs.mpEditorDialog.data();
        QVERIFY(pEditor && pCode);
        const auto closeEditor = qScopeGuard([pEditor]() {
            delete pEditor;
        });
        QVERIFY(!dialogs.mpDlgProfilePreferences);
        QVERIFY(QTest::qWaitForWindowExposed(pEditor));
        auto* pTree = pEditor->findChild<QTreeWidget*>(qsl("treeWidget_scripts"));
        QVERIFY(pTree);
        auto* pItem = pTree->currentItem();
        QVERIFY(pItem && pItem->data(0, Qt::UserRole).toInt() > 0);
        auto* pDocument = pCode->textDocument();
        const QString contents = qsl("local unsaved = 42");
        pDocument->append(contents);
        const auto undoCount = pDocument->textUndoStack()->size();
        QVERIFY(undoCount > 0);
        QVERIFY(!pDocument->isPersisted());
        QCOMPARE(pCode->textRenderer()->themeName(), (targetDark ? light : dark).first);
        QVERIFY(!loaded(name));

        systemScheme(targetDark);
        TestPixels::settle();

        QCOMPARE(pTree->currentItem(), pItem);
        QCOMPARE(pCode->textDocument(), pDocument);
        QCOMPARE(pDocument->text(), contents);
        QCOMPARE(pDocument->textUndoStack()->size(), undoCount);
        QVERIFY(!pDocument->isPersisted());
        verifyThemeChoices(light, dark);
        QVERIFY(!dialogs.mpDlgProfilePreferences);
        QCOMPARE(pCode->textRenderer()->themeName(), available ? name : mDarkTheme.first);
        QCOMPARE(loaded(name), available);
    }

    void test_openScriptTurnsDarkWithNoDarkThemeSaved()
    {
        if (QGuiApplication::platformName() != qsl("offscreen")) {
            QSKIP("This case delivers synthetic system notifications on offscreen");
        }
        useSystemAppearance(false);
        saveThemeChoices(mLightTheme, {});
        auto* pCode = openScript(mpHost);
        auto* pEditor = HostDialogs::of(mpHost).mpEditorDialog.data();
        QVERIFY(pEditor && pCode);
        const auto closeEditor = qScopeGuard([pEditor]() {
            delete pEditor;
        });
        QCOMPARE(pCode->textRenderer()->themeName(), mLightTheme.first);

        systemScheme(true);
        TestPixels::settle();
        QCOMPARE(pCode->textRenderer()->themeName(), mDarkTheme.first);

        systemScheme(false);
        TestPixels::settle();
        QCOMPARE(pCode->textRenderer()->themeName(), mLightTheme.first);
        verifyThemeChoices(mLightTheme, {});
    }

    // The legacy file name has to resolve too, or a value that skipped migrateBundledEditorTheme()
    // gets a path into a cache directory that has no such file
    void test_bothBundledThemesResolveToTheResourceFile()
    {
        QCOMPARE(MudletApp::getMudletPath(enums::editorWidgetThemePathFile, MudletApp::scmEditorThemeFileLight), qsl(":/edbee_defaults/Mudlet Light.tmTheme"));
        QCOMPARE(MudletApp::getMudletPath(enums::editorWidgetThemePathFile, MudletApp::scmEditorThemeFileDark), qsl(":/edbee_defaults/Mudlet Dark.tmTheme"));
        QCOMPARE(MudletApp::getMudletPath(enums::editorWidgetThemePathFile, MudletApp::scmEditorThemeFileLegacy), qsl(":/edbee_defaults/Mudlet Light.tmTheme"));

        QVERIFY2(QFile::exists(qsl(":/edbee_defaults/Mudlet Light.tmTheme")), "the light theme is not in the resource file");
        QVERIFY2(QFile::exists(qsl(":/edbee_defaults/Mudlet Dark.tmTheme")), "the dark theme is not in the resource file");

        QVERIFY2(!MudletApp::getMudletPath(enums::editorWidgetThemePathFile, mLoneThemeFile).startsWith(QLatin1Char(':')), "a downloaded theme is being looked for in the resource file");

        QVERIFY2(mudlet::loadEdbeeTheme(MudletApp::scmEditorThemeNameDark, MudletApp::scmEditorThemeFileDark), "the dark theme did not load - it is not a theme file edbee can read");
    }

    // The theme list does not offer "Mudlet", so an unmigrated profile would open
    // the preferences on no theme, and saving that would wipe its choice
    void test_aProfileSavedBeforeTheRenameOpensOnTheLightTheme()
    {
        QString name = qsl("Mudlet");
        QString file = qsl("Mudlet.tmTheme");
        MudletApp::migrateBundledEditorTheme(name, file);
        QCOMPARE(name, QString(MudletApp::scmEditorThemeNameLight));
        QCOMPARE(file, QString(MudletApp::scmEditorThemeFileLight));

        mpHost->mEditorTheme = qsl("Mudlet");
        mpHost->mEditorThemeFile = qsl("Mudlet.tmTheme");
        mpHost->mEditorThemeDark.clear();
        mpHost->mEditorThemeFileDark.clear();
        MudletApp::migrateBundledEditorTheme(mpHost->mEditorTheme, mpHost->mEditorThemeFile);

        openPreferences();
        QVERIFY2(themesOffered().contains(MudletApp::scmEditorThemeNameLight),
                 qPrintable(qsl("the theme list does not offer the light theme at all, it offers: %1").arg(themesOffered().join(qsl(", ")))));
        QCOMPARE(themeBox()->currentText(), QString(MudletApp::scmEditorThemeNameLight));
        QCOMPARE(themeBox()->currentData().toString(), QString(MudletApp::scmEditorThemeFileLight));
        QCOMPARE(mpHost->getEditorTheme(), QString(MudletApp::scmEditorThemeNameLight));
        QCOMPARE(mpHost->getEditorThemeFile(), QString(MudletApp::scmEditorThemeFileLight));
    }

    void test_theTwoBundledThemesPairOnTheirNames()
    {
        mpHost->mEditorTheme = MudletApp::scmEditorThemeNameLight;
        mpHost->mEditorThemeFile = MudletApp::scmEditorThemeFileLight;
        mpHost->mEditorThemeDark.clear();
        mpHost->mEditorThemeFileDark.clear();

        openPreferences();
        QCOMPARE(themeBox()->currentText(), QString(MudletApp::scmEditorThemeNameLight));

        setAppearance(enums::Appearance::dark);
        QCOMPARE(themeBox()->currentText(), QString(MudletApp::scmEditorThemeNameDark));
        QCOMPARE(themeBox()->currentData().toString(), QString(MudletApp::scmEditorThemeFileDark));
        // Kept as the light choice, so going back is a return rather than a guess
        QCOMPARE(mpHost->mEditorTheme, QString(MudletApp::scmEditorThemeNameLight));
        QCOMPARE(mpHost->mEditorThemeFile, QString(MudletApp::scmEditorThemeFileLight));

        setAppearance(enums::Appearance::light);
        QCOMPARE(themeBox()->currentText(), QString(MudletApp::scmEditorThemeNameLight));
        QCOMPARE(mpHost->mEditorThemeDark, QString(MudletApp::scmEditorThemeNameDark));
        QCOMPARE(mpHost->mEditorThemeFileDark, QString(MudletApp::scmEditorThemeFileDark));
    }

    void test_systemAppearancePreservesSavedThemes_data()
    {
        QTest::addColumn<bool>("targetDark");
        QTest::addColumn<bool>("available");
        QTest::newRow("saved dark") << true << true;
        QTest::newRow("saved light") << false << true;
        QTest::newRow("unavailable dark") << true << false;
        QTest::newRow("unavailable light") << false << false;
    }

    void test_systemAppearancePreservesSavedThemes()
    {
        if (QGuiApplication::platformName() != qsl("offscreen")) {
            QSKIP("This case delivers synthetic system notifications on offscreen");
        }
        QFETCH(bool, targetDark);
        QFETCH(bool, available);
        const Theme custom = available ? mCustomTheme : Theme{mLoneThemeName, qsl("UnavailableProbe.tmTheme")};
        const QString path = MudletApp::getMudletPath(enums::editorWidgetThemePathFile, mLoneThemeFile);
        QVERIFY(putThemeInCache(path));
        const auto cleanup = qScopeGuard([path]() {
            QFile::remove(path);
        });
        QCOMPARE(MudletApp::editorThemeResolves(custom.second), available);
        const Theme light = targetDark ? mLightTheme : custom;
        const Theme dark = targetDark ? custom : mDarkTheme;
        saveThemeChoices(light, dark);
        openSystemPreferences(!targetDark);
        verifyThemeChoices(light, dark);
        QCOMPARE(themeBox()->currentText(), (targetDark ? light : dark).first);

        QSignalSpy applied(mpPreferences, &dlgProfilePreferences::signal_preferencesSaved);
        systemScheme(targetDark);
        const QString shownImmediately = themeBox()->currentText();
        verifyThemeChoices(light, dark);

        QTest::qWait(TestSettings::scmQuietWindow);
        verifyThemeChoices(light, dark);
        QCOMPARE(shownImmediately, available ? custom.first : QString());
        QVERIFY(applied.isEmpty());

        auto* pUnrelated = mpPreferences->findChild<QCheckBox*>(qsl("checkBox_echoLuaErrors"));
        QVERIFY(pUnrelated);
        pUnrelated->setChecked(!pUnrelated->isChecked());
        QVERIFY(TestSettings::waitForApply(applied));
        verifyThemeChoices(light, dark);

        mpPreferences->close();
        delete mpPreferences;
        mpPreferences = nullptr;
        openPreferences();
        QCOMPARE(themeBox()->currentText(), available ? custom.first : QString());
        verifyThemeChoices(light, dark);
    }

    void test_systemRoundTripBeforeAutoApplyKeepsBothThemes()
    {
        if (QGuiApplication::platformName() != qsl("offscreen")) {
            QSKIP("This case delivers synthetic system notifications on offscreen");
        }
        const QString path = MudletApp::getMudletPath(enums::editorWidgetThemePathFile, mLoneThemeFile);
        QVERIFY(putThemeInCache(path));
        const auto cleanup = qScopeGuard([path]() {
            QFile::remove(path);
        });
        saveThemeChoices(mLightTheme, mCustomTheme);
        openSystemPreferences(false);

        QSignalSpy applied(mpPreferences, &dlgProfilePreferences::signal_preferencesSaved);
        systemScheme(true);
        systemScheme(false);
        QVERIFY(applied.isEmpty());
        QCOMPARE(themeBox()->currentText(), mLightTheme.first);
        verifyThemeChoices(mLightTheme, mCustomTheme);
        QTest::qWait(TestSettings::scmQuietWindow);
        QVERIFY(applied.isEmpty());
        verifyThemeChoices(mLightTheme, mCustomTheme);
    }

    void test_systemChangeStoresAPendingUserChoiceForItsOriginalScheme()
    {
        if (QGuiApplication::platformName() != qsl("offscreen")) {
            QSKIP("This case delivers synthetic system notifications on offscreen");
        }
        const QString path = MudletApp::getMudletPath(enums::editorWidgetThemePathFile, mLoneThemeFile);
        QVERIFY(putThemeInCache(path));
        const auto cleanup = qScopeGuard([path]() {
            QFile::remove(path);
        });
        saveThemeChoices(mLightTheme, mDarkTheme);
        openSystemPreferences(false);

        QSignalSpy applied(mpPreferences, &dlgProfilePreferences::signal_preferencesSaved);
        const int chosen = themeBox()->findText(mCustomTheme.first);
        QVERIFY(chosen >= 0);
        themeBox()->setCurrentIndex(chosen);
        auto* pUnrelated = mpPreferences->findChild<QCheckBox*>(qsl("checkBox_echoLuaErrors"));
        QVERIFY(pUnrelated);
        const bool echoErrors = !pUnrelated->isChecked();
        pUnrelated->setChecked(echoErrors);
        QCOMPARE(mpHost->mEditorTheme, mLightTheme.first);
        QVERIFY(applied.isEmpty());

        systemScheme(true);
        verifyThemeChoices(mCustomTheme, mDarkTheme);
        QCOMPARE(themeBox()->currentText(), mDarkTheme.first);
        QVERIFY(TestSettings::waitForApply(applied));
        QCOMPARE(mpHost->mEchoLuaErrors, echoErrors);
        verifyThemeChoices(mCustomTheme, mDarkTheme);

        systemScheme(false);
        QCOMPARE(themeBox()->currentText(), mCustomTheme.first);
        verifyThemeChoices(mCustomTheme, mDarkTheme);
    }

    void test_reactivationRefreshesWrapAfterASystemThemeChange()
    {
        if (QGuiApplication::platformName() != qsl("offscreen")) {
            QSKIP("This case delivers synthetic system notifications on offscreen");
        }
        saveThemeChoices(mLightTheme, mDarkTheme);
        openSystemPreferences(false);
        QCOMPARE(themeBox()->currentText(), mLightTheme.first);
        auto* pWrap = mpPreferences->findChild<QSpinBox*>(qsl("wrap_at_spinBox"));
        QVERIFY(pWrap);
        const int originalWrap = mpHost->mWrapAt;
        QCOMPARE(pWrap->value(), originalWrap);
        const auto restoreWrap = qScopeGuard([this, originalWrap]() {
            mpHost->mWrapAt = originalWrap;
        });

        QSignalSpy applied(mpPreferences, &dlgProfilePreferences::signal_preferencesSaved);
        systemScheme(true);
        QCOMPARE(themeBox()->currentText(), mDarkTheme.first);
        QVERIFY(applied.isEmpty());

        const int newWrap = originalWrap == pWrap->maximum() ? originalWrap - 1 : originalWrap + 1;
        mpHost->mWrapAt = newWrap;
        QEvent activation(QEvent::WindowActivate);
        QCoreApplication::sendEvent(mpPreferences, &activation);
        QCoreApplication::processEvents();

        QCOMPARE(pWrap->value(), newWrap);
        verifyThemeChoices(mLightTheme, mDarkTheme);
        QVERIFY(applied.isEmpty());
        QVERIFY(!applied.wait(TestSettings::scmQuietWindow));
        QCOMPARE(mpHost->mWrapAt, newWrap);
    }

    void test_pendingThemeSelectionUsesTheRowWhileTyping_data()
    {
        QTest::addColumn<bool>("systemFlip");
        QTest::newRow("ordinary apply") << false;
        QTest::newRow("system flip before apply") << true;
    }

    void test_pendingThemeSelectionUsesTheRowWhileTyping()
    {
        QFETCH(bool, systemFlip);
        if (systemFlip && QGuiApplication::platformName() != qsl("offscreen")) {
            QSKIP("This case delivers synthetic system notifications on offscreen");
        }
        const QString path = MudletApp::getMudletPath(enums::editorWidgetThemePathFile, mLoneThemeFile);
        QVERIFY(putThemeInCache(path));
        const auto cleanup = qScopeGuard([path]() {
            QFile::remove(path);
        });
        saveThemeChoices(mLightTheme, mDarkTheme);
        if (systemFlip) {
            openSystemPreferences(false);
        } else {
            TestPixels::setAppearanceAndWait(enums::light);
            openPreferences();
        }
        mpPreferences->setTab(qsl("editor"));
        auto* pThemeBox = themeBox();
        auto* pSearch = pThemeBox->lineEdit();
        QVERIFY(pSearch);
        pSearch->setFocus();

        QSignalSpy applied(mpPreferences, &dlgProfilePreferences::signal_preferencesSaved);
        const int chosen = pThemeBox->findText(mCustomTheme.first);
        QVERIFY(chosen >= 0);
        pThemeBox->setCurrentIndex(chosen);
        pSearch->selectAll();
        QTest::keyClicks(pSearch, qsl("Sol"));
        QCOMPARE(pThemeBox->currentIndex(), chosen);
        QCOMPARE(pThemeBox->currentText(), qsl("Sol"));
        QCOMPARE(pThemeBox->itemText(chosen), mCustomTheme.first);
        QCOMPARE(pThemeBox->itemData(chosen).toString(), mCustomTheme.second);
        verifyThemeChoices(mLightTheme, mDarkTheme);
        QVERIFY(applied.isEmpty());

        if (systemFlip) {
            systemScheme(true);
            verifyThemeChoices(mCustomTheme, mDarkTheme);
            QCOMPARE(pThemeBox->currentText(), mDarkTheme.first);
        }

        QVERIFY(TestSettings::waitForApply(applied));
        verifyThemeChoices(mCustomTheme, mDarkTheme);
    }

    void test_unacceptedThemeSearchDoesNotCreateACounterpart()
    {
        if (QGuiApplication::platformName() != qsl("offscreen")) {
            QSKIP("This case delivers synthetic system notifications on offscreen");
        }
        const QString path = MudletApp::getMudletPath(enums::editorWidgetThemePathFile, mLoneThemeFile);
        QVERIFY(putThemeInCache(path));
        const auto cleanup = qScopeGuard([path]() {
            QFile::remove(path);
        });
        saveThemeChoices(mCustomTheme, {});
        openSystemPreferences(false);
        mpPreferences->setTab(qsl("editor"));
        auto* pThemeBox = themeBox();
        auto* pSearch = pThemeBox->lineEdit();
        QVERIFY(pSearch);
        pSearch->setFocus();
        const int chosen = pThemeBox->currentIndex();
        QVERIFY(chosen >= 0);
        QCOMPARE(pThemeBox->itemText(chosen), mCustomTheme.first);

        QSignalSpy applied(mpPreferences, &dlgProfilePreferences::signal_preferencesSaved);
        pSearch->selectAll();
        QTest::keyClicks(pSearch, mLightTheme.first);
        QCOMPARE(pThemeBox->currentIndex(), chosen);
        QCOMPARE(pThemeBox->currentText(), mLightTheme.first);
        systemScheme(true);
        verifyThemeChoices(mCustomTheme, {});
        QCOMPARE(pThemeBox->currentText(), mCustomTheme.first);
        QVERIFY(applied.isEmpty());
        QVERIFY(!applied.wait(TestSettings::scmQuietWindow));
    }

    void test_aThemeWithNoCounterpartIsLeftAlone()
    {
        mpHost->mEditorTheme = mLoneThemeName;
        mpHost->mEditorThemeFile = mLoneThemeFile;
        mpHost->mEditorThemeDark.clear();
        mpHost->mEditorThemeFileDark.clear();

        openPreferences();
        QCOMPARE(themeBox()->currentText(), mLoneThemeName);

        setAppearance(enums::Appearance::dark);
        QVERIFY2(themeBox()->currentText() == mLoneThemeName, qPrintable(qsl("going dark moved a theme with no counterpart from %1 to %2").arg(mLoneThemeName, themeBox()->currentText())));
        QCOMPARE(mpHost->mEditorTheme, mLoneThemeName);

        setAppearance(enums::Appearance::light);
        QCOMPARE(themeBox()->currentText(), mLoneThemeName);
    }

    // edbee would answer a missing theme file with a fallback theme of its own
    void test_aThemeThisMachineDoesNotHaveFallsBackToTheBundledOne()
    {
        QVERIFY2(!MudletApp::editorThemeResolves(qsl("Monokai.tmTheme")), "the missing theme this case needs is somehow on this machine");

        mpHost->mEditorTheme = qsl("Monokai");
        mpHost->mEditorThemeFile = qsl("Monokai.tmTheme");
        mpHost->mEditorThemeDark.clear();
        mpHost->mEditorThemeFileDark.clear();

        TestPixels::setAppearanceAndWait(enums::Appearance::light);
        QCOMPARE(mpHost->getEditorTheme(), QString(MudletApp::scmEditorThemeNameLight));
        QCOMPARE(mpHost->getEditorThemeFile(), QString(MudletApp::scmEditorThemeFileLight));

        TestPixels::setAppearanceAndWait(enums::Appearance::dark);
        QCOMPARE(mpHost->getEditorTheme(), QString(MudletApp::scmEditorThemeNameDark));
        QCOMPARE(mpHost->getEditorThemeFile(), QString(MudletApp::scmEditorThemeFileDark));

        TestPixels::setAppearanceAndWait(enums::Appearance::light);
    }

    // Resolved at load rather than migrated, so the theme comes back if it is
    // installed again and an older Mudlet reads what it always read
    void test_theFallbackDoesNotRewriteWhatTheProfileRecorded()
    {
        mpHost->mEditorTheme = qsl("Monokai");
        mpHost->mEditorThemeFile = qsl("Monokai.tmTheme");
        mpHost->mEditorThemeDark.clear();
        mpHost->mEditorThemeFileDark.clear();

        TestPixels::setAppearanceAndWait(enums::Appearance::light);
        QCOMPARE(mpHost->getEditorTheme(), QString(MudletApp::scmEditorThemeNameLight));
        TestPixels::setAppearanceAndWait(enums::Appearance::dark);
        QCOMPARE(mpHost->getEditorTheme(), QString(MudletApp::scmEditorThemeNameDark));
        TestPixels::setAppearanceAndWait(enums::Appearance::light);

        QCOMPARE(mpHost->mEditorTheme, qsl("Monokai"));
        QCOMPARE(mpHost->mEditorThemeFile, qsl("Monokai.tmTheme"));
        QVERIFY2(mpHost->mEditorThemeDark.isEmpty(), "the fallback wrote a dark theme into the profile");
        QVERIFY2(mpHost->mEditorThemeFileDark.isEmpty(), "the fallback wrote a dark theme file into the profile");
    }

    void test_aThemeThisMachineDoesHaveIsUsedAsItStands()
    {
        const QString file = MudletApp::getMudletPath(enums::editorWidgetThemePathFile, mLoneThemeFile);
        QVERIFY2(putThemeInCache(file), "could not put a readable theme file in the cache for this case");
        QVERIFY2(MudletApp::editorThemeResolves(mLoneThemeFile), "the theme file was written but does not resolve");

        mpHost->mEditorTheme = mLoneThemeName;
        mpHost->mEditorThemeFile = mLoneThemeFile;
        mpHost->mEditorThemeDark.clear();
        mpHost->mEditorThemeFileDark.clear();

        TestPixels::setAppearanceAndWait(enums::Appearance::light);
        QCOMPARE(mpHost->getEditorTheme(), mLoneThemeName);
        QCOMPARE(mpHost->getEditorThemeFile(), mLoneThemeFile);

        TestPixels::setAppearanceAndWait(enums::Appearance::dark);
        QCOMPARE(mpHost->getEditorTheme(), mLoneThemeName);

        TestPixels::setAppearanceAndWait(enums::Appearance::light);
        QFile::remove(file);
    }

    void test_aDarkHalfThatCannotBeFoundDoesNotCostTheLightOne()
    {
        const QString file = MudletApp::getMudletPath(enums::editorWidgetThemePathFile, mLoneThemeFile);
        QVERIFY2(putThemeInCache(file), "could not put a readable theme file in the cache for this case");

        mpHost->mEditorTheme = mLoneThemeName;
        mpHost->mEditorThemeFile = mLoneThemeFile;
        mpHost->mEditorThemeDark = qsl("Monokai");
        mpHost->mEditorThemeFileDark = qsl("Monokai.tmTheme");

        TestPixels::setAppearanceAndWait(enums::Appearance::light);
        QCOMPARE(mpHost->getEditorTheme(), mLoneThemeName);

        TestPixels::setAppearanceAndWait(enums::Appearance::dark);
        QCOMPARE(mpHost->getEditorTheme(), QString(MudletApp::scmEditorThemeNameDark));
        QCOMPARE(mpHost->getEditorThemeFile(), QString(MudletApp::scmEditorThemeFileDark));

        TestPixels::setAppearanceAndWait(enums::Appearance::light);
        QCOMPARE(mpHost->getEditorTheme(), mLoneThemeName);
        QFile::remove(file);
    }

    // The settings page named the preview's theme before loading it, so the preview fell back to edbee's plain theme,
    // and naming the same theme again once it was loaded did not re-apply it
    void test_thePreviewWearsAThemeNothingHadLoadedYet()
    {
        const QString name = qsl("PreviewProbe");
        const QString fileName = qsl("PreviewProbe.tmTheme");
        QVERIFY2(!loaded(name), "SETUP: the theme is loaded already, so the order it is loaded in cannot show");
        const QString file = MudletApp::getMudletPath(enums::editorWidgetThemePathFile, fileName);
        QVERIFY2(putThemeInCache(file), "could not put a readable theme file in the cache for this case");
        auto restore = qScopeGuard([this, file]() {
            QFile::remove(file);
            writeEditorThemesFile();
        });
        QFile themes(MudletApp::getMudletPath(enums::editorWidgetThemeJsonFile));
        QVERIFY(themes.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QVERIFY(themes.write(qsl(R"([{"Title": "%1", "FileName": "%2"}])").arg(name, fileName).toUtf8()) > 0);
        themes.close();

        mpHost->mEditorTheme = name;
        mpHost->mEditorThemeFile = fileName;
        mpHost->mEditorThemeDark.clear();
        mpHost->mEditorThemeFileDark.clear();
        openPreferences();

        QCOMPARE(themeBox()->currentText(), name);
        QCOMPARE(mpPreferences->edbeePreviewWidget->textRenderer()->themeName(), name);
    }

    // The pane is handed a document with its own theme config when changing views.
    void test_theScriptEditorWearsTheDarkHalfAfterTheAppearanceTurns()
    {
        const QString name = qsl("EditorDarkProbe");
        const QString fileName = qsl("EditorDarkProbe.tmTheme");
        QVERIFY2(!loaded(name), "SETUP: the theme is loaded already, so the order it is loaded in cannot show");
        const QString file = MudletApp::getMudletPath(enums::editorWidgetThemePathFile, fileName);
        QVERIFY2(putThemeInCache(file), "could not put a readable theme file in the cache for this case");
        auto restore = qScopeGuard([file]() {
            QFile::remove(file);
        });

        mpHost->mEditorTheme = QString(MudletApp::scmEditorThemeNameLight);
        mpHost->mEditorThemeFile = QString(MudletApp::scmEditorThemeFileLight);
        mpHost->mEditorThemeDark = name;
        mpHost->mEditorThemeFileDark = fileName;
        TestPixels::setAppearanceAndWait(enums::Appearance::light);
        mudlet::self()->slot_showTriggerDialog();
        dlgTriggerEditor* pEditor = HostDialogs::of(mpHost).mpEditorDialog;
        QVERIFY2(pEditor, "the script editor did not open");
        auto* pCode = pEditor->findChild<edbee::TextEditorWidget*>(qsl("edbeeEditorWidget"));
        QVERIFY2(pCode, "the script editor has no code pane");
        QVERIFY2(!loaded(name), "SETUP: opening the editor on the light appearance loaded the dark half already");

        TestPixels::setAppearanceAndWait(enums::Appearance::dark);
        QCOMPARE(mpHost->getEditorTheme(), name);
        mudlet::self()->slot_showAliasDialog();
        QCoreApplication::processEvents();
        QCOMPARE(pCode->textRenderer()->themeName(), name);
    }

    void test_twoScriptEditorsUseTheirOwnThemesAfterPreferencesSync_data()
    {
        QTest::addColumn<bool>("preferencesFirst");
        QTest::newRow("Preferences first") << true;
        QTest::newRow("editor first") << false;
    }

    void test_twoScriptEditorsUseTheirOwnThemesAfterPreferencesSync()
    {
        if (QGuiApplication::platformName() != qsl("offscreen")) {
            QSKIP("This case delivers synthetic system notifications on offscreen");
        }
        QFETCH(bool, preferencesFirst);
        const QString path = MudletApp::getMudletPath(enums::editorWidgetThemePathFile, mLoneThemeFile);
        QVERIFY(putThemeInCache(path));
        const auto removeTheme = qScopeGuard([path]() {
            QFile::remove(path);
        });

        const auto* suffix = QTest::currentDataTag();
        auto* pOriginalHost = mpHost;
        const auto restoreHost = qScopeGuard([this, pOriginalHost]() {
            mpHost = pOriginalHost;
            mudlet::self()->activateProfile(mpHost);
        });
        QVERIFY2(mSession.openProfile(qsl("With Preferences %1").arg(QString::fromLatin1(suffix))), qPrintable(mSession.why()));
        mpHost = mSession.host();
        saveThemeChoices(mCustomTheme, {});
        useSystemAppearance(false);
        if (preferencesFirst) {
            openPreferences();
        }
        auto* pCode = openScript(mpHost);
        QVERIFY(pCode);
        if (!preferencesFirst) {
            openPreferences();
        }
        QCOMPARE(pCode->textRenderer()->themeName(), mCustomTheme.first);

        QVERIFY2(mSession.openProfile(qsl("Without Preferences %1").arg(QString::fromLatin1(suffix))), qPrintable(mSession.why()));
        auto* pOtherHost = mSession.host();
        pOtherHost->mEditorTheme = mLightTheme.first;
        pOtherHost->mEditorThemeFile = mLightTheme.second;
        pOtherHost->mEditorThemeDark = mCustomTheme.first;
        pOtherHost->mEditorThemeFileDark = mCustomTheme.second;
        auto* pOtherCode = openScript(pOtherHost);
        QVERIFY(pOtherCode);
        QCOMPARE(pOtherCode->textRenderer()->themeName(), mLightTheme.first);

        // Pair the pending Light choice even though the saved theme has no counterpart.
        const int chosen = themeBox()->findText(mLightTheme.first);
        QVERIFY(chosen >= 0);
        QSignalSpy applied(mpPreferences, &dlgProfilePreferences::signal_preferencesSaved);
        themeBox()->setCurrentIndex(chosen);
        verifyThemeChoices(mCustomTheme, {});
        QSignalSpy firstEditorChanges(mpHost, &Host::signal_editorThemeChanged);
        QSignalSpy otherEditorChanges(pOtherHost, &Host::signal_editorThemeChanged);
        systemScheme(true);
        QVERIFY(applied.isEmpty());
        QCOMPARE(pCode->textRenderer()->themeName(), mDarkTheme.first);
        QCOMPARE(pOtherCode->textRenderer()->themeName(), mCustomTheme.first);
        TestPixels::settle();

        verifyThemeChoices(mLightTheme, mDarkTheme);
        QCOMPARE(themeBox()->currentText(), mDarkTheme.first);
        QCOMPARE(pCode->textRenderer()->themeName(), mDarkTheme.first);
        QCOMPARE(pOtherCode->textRenderer()->themeName(), mCustomTheme.first);
        QCOMPARE(firstEditorChanges.size(), 1);
        QCOMPARE(otherEditorChanges.size(), 1);
        QVERIFY(!HostDialogs::of(pOtherHost).mpDlgProfilePreferences);

        systemScheme(false);
        TestPixels::settle();
        QCOMPARE(pCode->textRenderer()->themeName(), mLightTheme.first);
        QCOMPARE(pOtherCode->textRenderer()->themeName(), mLightTheme.first);
        verifyThemeChoices(mLightTheme, mDarkTheme);
    }
};

#include "EditorThemePairTest.moc"
MUDLET_GROUPED_TEST_MAIN(EditorThemePairTest)

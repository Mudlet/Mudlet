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
 * A script's setCmdLineStyleSheet() can give the main input line a font of its
 * own, which Qt puts ahead of the display font chosen in the settings. The Font
 * card on the Main display page then says so, and names the package the script
 * is in, for as long as the sheet holds the input line's font apart from the
 * console's - and says nothing for a sheet that only colours or frames it.
 *
 * Run with: ctest -R SettingsInputLineFontNoticeTest -V
 */

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest/QtTest>

#include <QFontDatabase>
#include <QFrame>
#include <QGridLayout>
#include <QGroupBox>
#include <QLabel>
#include <QSpinBox>

#include "Host.h"
#include "MudletApp.h"
#include "MudletInstanceCoordinator.h"
#include "PortableModeTestHelper.h"
#include "ProfileTestHelper.h"
#include "SettingsTestHelper.h"
#include "TCommandLine.h"
#include "TLuaInterpreter.h"
#include "TMainConsole.h"
#include "TelnetServerStub.h"
#include "dlgProfilePreferences.h"
#include "mudlet.h"

#include "GroupedTest.h"

class SettingsInputLineFontNoticeTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;
    TelnetServerStub* mpServer = nullptr;
    Host* mpHost = nullptr;
    dlgProfilePreferences* mpPreferences = nullptr;
    QList<int> mApplicationFontIds;
    const QString mProfileName = qsl("SettingsInputLineFontNotice-Test");
    const QString mLocalhost = qsl("localhost");
    const QString mPackage = qsl("InputLineFontNoticePackage");
    const int mDisplayFontSize = 14;
    // Installed here, and not the profile's
    QString mOtherFamily;

    void deleteProfileDirectory(const QString& profileName)
    {
        QDir dir(MudletApp::getMudletPath(enums::profileHomePath, profileName));
        if (dir.exists()) {
            dir.removeRecursively();
        }
    }

    void openPreferences()
    {
        mpPreferences = new dlgProfilePreferences(mudlet::self(), mpHost);
        mpPreferences->show();
        QVERIFY(QTest::qWaitForWindowExposed(mpPreferences));
    }

    bool runLua(const QString& code) { return mpHost->getLuaInterpreter()->compileAndExecuteScript(code); }

    bool setSheet(const QString& sheet) { return runLua(qsl("setCmdLineStyleSheet([[%1]])").arg(sheet)); }

    TCommandLine* commandLine() const { return mpHost->mainConsoleView()->mpCommandLine; }

    QFrame* notice() const { return mpPreferences->findChild<QFrame*>(qsl("settingsInputLineFontNotice")); }

    // Hidden rather than visible: the dialog may be showing another page
    bool noticeShown() const { return notice() && !notice()->isHidden(); }

    QString noticeText() const
    {
        const auto* pLabel = mpPreferences->findChild<QLabel*>(qsl("settingsInputLineFontNoticeText"));
        return pLabel ? pLabel->text() : QString();
    }

    QString familySheet() const { return qsl("QPlainTextEdit { font-family: \"%1\"; }").arg(mOtherFamily); }

    // Through the dialog's own translation context, so the comparison holds in any language
    static QString expected(const char* sourceText) { return dlgProfilePreferences::tr(sourceText); }

    static QString sizeWording() { return expected("A script sets the input line's text size, so the size chosen here does not change it."); }
    static QString familyWording() { return expected("A script sets the input line's font, so the font chosen here does not change it."); }
    static QString bothWording() { return expected("A script sets the input line's font and text size, so the choices here do not change it."); }

    bool installPackage()
    {
        const QString path = mConfigDir.filePath(qsl("%1.xml").arg(mPackage));
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly)) {
            return false;
        }
        file.write(R"(<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE MudletPackage>
<MudletPackage version="1.001">
<ScriptPackage><Script isActive="yes" isFolder="no"><name>inputLineFontNoticeScript</name><packageName></packageName><script>function inputLineFontNoticeSheet(sheet) setCmdLineStyleSheet(sheet) end</script><eventHandlerList/></Script></ScriptPackage>
</MudletPackage>
)");
        file.close();
        const auto [installed, why] = mpHost->installPackage(path, enums::PackageModuleType::Package, true);
        if (!installed) {
            qWarning().noquote() << "installing" << mPackage << "failed:" << why;
        }
        return installed;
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

#ifdef INCLUDE_FONTS
        // A test binary never copies the bundled fonts out of the resources as main.cpp does, so the font list
        // would not hold the profile's and a size change would bring another family with it
        const int id = QFontDatabase::addApplicationFont(qsl(":/fonts/ttf-bitstream-vera-1.10/VeraMono.ttf"));
        QVERIFY(id != -1);
        mApplicationFontIds.append(id);
#endif

        mpServer = new TelnetServerStub(qApp);
        mpServer->start(mLocalhost, 0);
        mudlet::start();
        mudlet::self()->setupConfig();
        QCOMPARE(MudletApp::getMudletPath(enums::mainPath), qsl("%1/mudlet").arg(mConfigDir.path()));
        mudlet::self()->takeOwnershipOfInstanceCoordinator(std::make_unique<MudletInstanceCoordinator>(qsl("MudletInstanceCoordinator")));
        mudlet::self()->init();
        mudlet::self()->setStorePasswordsSecurely(false);
        deleteProfileDirectory(mProfileName);

        mpHost = TestProfile::create(mProfileName, mLocalhost, QString::number(mpServer->serverPort()));
        QVERIFY2(mpHost, "No active host after profile creation");
        QVERIFY(mpHost->mainConsoleView());

        const QString profileFamily = mpHost->getDisplayFont().family();
        for (const QString& family : QFontDatabase::families()) {
            // A leading dot is one of macOS's hidden system families
            if (family != profileFamily && !family.startsWith(QLatin1Char('.'))) {
                mOtherFamily = family;
                break;
            }
        }
        QVERIFY2(!mOtherFamily.isEmpty(), "no installed font family other than the profile's");
        QVERIFY(installPackage());
    }

    void cleanupTestCase()
    {
        mpHost = nullptr;
        delete mpServer;
        mpServer = nullptr;
        if (mudlet::self()) {
            deleteProfileDirectory(mProfileName);
            delete mudlet::self();
        }
        for (const int id : std::as_const(mApplicationFontIds)) {
            QFontDatabase::removeApplicationFont(id);
        }
        mSavedXdg.isNull() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", mSavedXdg);
    }

    void init()
    {
        QVERIFY(setSheet(QString()));
        QFont font = mpHost->getDisplayFont();
        font.setPointSize(mDisplayFontSize);
        QVERIFY(mpHost->setDisplayFont(font).first);
    }

    void cleanup()
    {
        delete mpPreferences;
        mpPreferences = nullptr;
        if (mpHost) {
            setSheet(QString());
        }
    }

    // Hidden, and so no room taken, between the font's rows and the two warnings under them
    void test_noSheetNoNotice()
    {
        openPreferences();
        QVERIFY(notice());
        QVERIFY(!noticeShown());
        auto* pGrid = qobject_cast<QGridLayout*>(mpPreferences->groupBox_font->layout());
        QVERIFY(pGrid);
        QLayoutItem* pNoticeItem = pGrid->itemAtPosition(2, 0);
        QVERIFY(pNoticeItem);
        QCOMPARE(pNoticeItem->widget(), notice());
        QVERIFY2(pNoticeItem->isEmpty(), "the hidden notice still takes room in the card");
        QCOMPARE(pGrid->itemAtPosition(3, 0)->widget(), mpPreferences->label_invalidFontError);
        QCOMPARE(pGrid->itemAtPosition(4, 0)->widget(), mpPreferences->label_variableWidthFontWarning);
    }

    // Set before the dialog opens; the size chosen in the dialog still does not reach the input line
    void test_aSizeSheetIsNamed()
    {
        QVERIFY(setSheet(qsl("QPlainTextEdit { font-size: 30pt; }")));
        openPreferences();
        QVERIFY2(noticeShown(), "no notice for a sheet giving the input line its own size");
        QCOMPARE(noticeText(), sizeWording());
        QCOMPARE(notice()->accessibleDescription(), sizeWording());

        mpPreferences->spinBox_displayFontSize->setValue(mDisplayFontSize + 4);
        QCOMPARE(mpHost->getDisplayFont().pointSize(), mDisplayFontSize + 4);
        QCOMPARE(commandLine()->font().pointSizeF(), 30.0);
        QCOMPARE(noticeText(), sizeWording());
    }

    void test_aPixelSizeSheetIsNamed()
    {
        openPreferences();
        QVERIFY(setSheet(qsl("QPlainTextEdit { font-size: 20px; }")));
        QVERIFY(noticeShown());
        QCOMPARE(noticeText(), sizeWording());
    }

    void test_aFamilySheetIsNamed()
    {
        openPreferences();
        QVERIFY(!noticeShown());
        QVERIFY(setSheet(familySheet()));
        QVERIFY2(noticeShown(), "no notice for a sheet giving the input line its own font");
        QCOMPARE(noticeText(), familyWording());
    }

    void test_aFamilyAndSizeSheetIsNamed()
    {
        openPreferences();
        QVERIFY(setSheet(qsl("QPlainTextEdit { font-family: \"%1\"; font-size: 30pt; }").arg(mOtherFamily)));
        QVERIFY(noticeShown());
        QCOMPARE(noticeText(), bothWording());
    }

    void test_aSheetWithNoFontIsNotNamed()
    {
        openPreferences();
        QVERIFY(setSheet(qsl("QPlainTextEdit { color: red; border: 1px solid red; font-weight: bold; }")));
        QVERIFY2(!noticeShown(), "a sheet that only colours, frames and thickens the input line was taken for a font");
    }

    // Qt hands the input line the font it was last given once the sheet goes
    void test_clearingTheSheetHidesTheNotice()
    {
        openPreferences();
        QVERIFY(setSheet(qsl("QPlainTextEdit { font-size: 30pt; }")));
        QVERIFY(noticeShown());
        QVERIFY(setSheet(QString()));
        QVERIFY2(!noticeShown(), "the notice stayed after the script cleared its sheet");
        QCOMPARE(commandLine()->font().pointSizeF(), static_cast<qreal>(mDisplayFontSize));

        mpPreferences->spinBox_displayFontSize->setValue(mDisplayFontSize + 2);
        QCOMPARE(commandLine()->font().pointSize(), mDisplayFontSize + 2);
        QCOMPARE(commandLine()->font().family(), mpHost->mainConsoleView()->font().family());
        QVERIFY(!noticeShown());
    }

    // The sheet's size is the one chosen, until another is chosen
    void test_aSizeEqualToTheSettingsShowsOnceTheSizeChanges()
    {
        QVERIFY(setSheet(qsl("QPlainTextEdit { font-size: %1pt; }").arg(mDisplayFontSize)));
        openPreferences();
        QVERIFY2(!noticeShown(), "a sheet holding the size chosen in the settings was taken for one that keeps it out");

        mpPreferences->spinBox_displayFontSize->setValue(mDisplayFontSize + 2);
        QVERIFY2(noticeShown(), "no notice once the size chosen differs from the sheet's");
        QCOMPARE(noticeText(), sizeWording());
        QCOMPARE(commandLine()->font().pointSize(), mDisplayFontSize);
    }

    void test_aPackagesSheetNamesThePackage()
    {
        openPreferences();
        QVERIFY(runLua(qsl("inputLineFontNoticeSheet([[QPlainTextEdit { font-family: \"%1\"; font-size: 30pt; }]])").arg(mOtherFamily)));
        QCOMPARE(mpHost->windowRegistry().mainCommandLineStyleSheetSetters(), QStringList{mPackage});
        QVERIFY(noticeShown());
        QCOMPARE(noticeText(), expected("A script in %1 sets the input line's font and text size, so the choices here do not change it.").arg(mPackage));

        QVERIFY(runLua(qsl("inputLineFontNoticeSheet([[QPlainTextEdit { font-size: 30pt; }]])")));
        QCOMPARE(noticeText(), expected("A script in %1 sets the input line's text size, so the size chosen here does not change it.").arg(mPackage));
        QVERIFY(runLua(qsl("inputLineFontNoticeSheet([[%1]])").arg(familySheet())));
        QCOMPARE(noticeText(), expected("A script in %1 sets the input line's font, so the font chosen here does not change it.").arg(mPackage));

        // The same sheet, now from the profile's own script
        QVERIFY(setSheet(familySheet()));
        QCOMPARE(mpHost->windowRegistry().mainCommandLineStyleSheetSetters(), QStringList());
        QCOMPARE(noticeText(), familyWording());

        QVERIFY(runLua(qsl("inputLineFontNoticeSheet([[%1]])").arg(familySheet())));
        QCOMPARE(noticeText(), expected("A script in %1 sets the input line's font, so the font chosen here does not change it.").arg(mPackage));
        QVERIFY(runLua(qsl("inputLineFontNoticeSheet('')")));
        QVERIFY(!noticeShown());
        QCOMPARE(mpHost->windowRegistry().mainCommandLineStyleSheetSetters(), QStringList());
    }

    // What a script did is not a setting to search for
    void test_searchPassesTheNoticeOver()
    {
        openPreferences();
        QVERIFY(setSheet(qsl("QPlainTextEdit { font-size: 30pt; }")));
        QVERIFY(noticeShown());
        QVERIFY2(TestSettings::search(mpPreferences, qsl("script sets")), "the search never ran");
        QVERIFY2(mpPreferences->groupBox_font->parentWidget() != mpPreferences->findChild<QWidget*>(qsl("settingsColumn_searchResults")), "the Font card was found by the words of the notice");
        QVERIFY(!mpPreferences->findChild<QLabel*>(qsl("settingsInputLineFontNoticeText"))->property("searchMatch").toBool());
        QVERIFY(TestSettings::search(mpPreferences, QString()));
    }

    // Gone with the profile, and nothing left listening to it
    void test_theNoticeGoesWithTheProfile()
    {
        openPreferences();
        QVERIFY(setSheet(qsl("QPlainTextEdit { font-size: 30pt; }")));
        QVERIFY(noticeShown());
        mpPreferences->slot_handleHostDeletion(mpHost);
        QVERIFY(!noticeShown());
        QVERIFY(setSheet(qsl("QPlainTextEdit { font-size: 31pt; }")));
        QVERIFY2(!noticeShown(), "a dialog that let go of its profile still follows that profile's input line");
    }
};

#include "SettingsInputLineFontNoticeTest.moc"
MUDLET_GROUPED_TEST_MAIN(SettingsInputLineFontNoticeTest)

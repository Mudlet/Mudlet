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
 * console's - and says nothing for a sheet that only colours or frames it. Where
 * the call came from an item or a package's file it names that and the line too,
 * an item as a link that opens it in the profile's script editor on that line.
 *
 * Run with: ctest -R SettingsInputLineFontNoticeTest -V
 */

#include <QDir>
#include <QFile>
#include <QPointer>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QtTest/QtTest>

#include <QComboBox>
#include <QFocusEvent>
#include <QFontDatabase>
#include <QFontMetrics>
#include <QFrame>
#include <QGridLayout>
#include <QGroupBox>
#include <QHash>
#include <QLabel>
#include <QSpinBox>
#include <QTextDocumentFragment>
#include <QTreeWidget>

#include "Host.h"
#include "HostDialogs.h"
#include "MudletApp.h"
#include "MudletInstanceCoordinator.h"
#include "PixelTestHelper.h"
#include "PortableModeTestHelper.h"
#include "ProfileTestHelper.h"
#include "ScriptUnit.h"
#include "SettingsTestHelper.h"
#include "TCommandLine.h"
#include "TLuaInterpreter.h"
#include "TMainConsole.h"
#include "TScript.h"
#include "TTrigger.h"
#include "TelnetServerStub.h"
#include "dlgProfilePreferences.h"
#include "dlgTriggerEditor.h"
#include "edbee/models/textdocument.h"
#include "edbee/models/textrange.h"
#include "edbee/texteditorcontroller.h"
#include "edbee/texteditorwidget.h"
#include "mudlet.h"
#include "uiDesign.h"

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
    // The package's script that sets the sheet on its line 3; a name that is markup if it is not escaped
    const QString mThemeScript = qsl("Theme <b>&\"setup");
    // The package's script that sets it through noticeLibrarySheet() on its line 2, and through the next package's
    // noticeDependencySheet() on its line 5
    const QString mLibraryCaller = qsl("noticeLibraryCaller");
    const QString mDependency = qsl("InputLineFontNoticeDependency");
    // The profile's own script, setting it on its line 2, and its own trigger, on its line 2 as well
    const QString mProfileScript = qsl("noticeProfileScript");
    const QString mProfileTrigger = qsl("noticeProfileTrigger");
    // The profile's own script running what it is given as a "lua" alias does
    const QString mLuaAliasScript = qsl("noticeLuaAliasScript");
    int mTriggerId = 0;
    const int mDisplayFontSize = 14;
    // Installed here, and not the profile's
    QString mOtherFamily;
    // A file of the package's, setting the sheet on its line 40
    QString mPackageFile;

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

    QLabel* noticeLabel() const { return mpPreferences->findChild<QLabel*>(qsl("settingsInputLineFontNoticeText")); }

    // The words as they read, without the markup a link is made of, and a line break as one
    QString noticeText() const
    {
        const QLabel* pLabel = noticeLabel();
        return pLabel ? QTextDocumentFragment::fromHtml(pLabel->text()).toPlainText().replace(QChar::LineSeparator, QLatin1Char('\n')) : QString();
    }

    // As written, before the link was inked
    QString noticeRichText() const
    {
        const QLabel* pLabel = noticeLabel();
        return pLabel ? pLabel->property("settingsRichText").toString() : QString();
    }

    QString familySheet() const { return qsl("QPlainTextEdit { font-family: \"%1\"; }").arg(mOtherFamily); }
    static QString sizeSheet() { return qsl("QPlainTextEdit { font-size: 30pt; }"); }

    // Through the dialog's own translation context, so the comparison holds in any language
    static QString expected(const char* sourceText) { return dlgProfilePreferences::tr(sourceText); }

    static QString sizeWording() { return expected("A script sets the input line's text size, so the size chosen here does not change it."); }
    static QString familyWording() { return expected("A script sets the input line's font, so the font chosen here does not change it."); }
    static QString bothWording() { return expected("A script sets the input line's font and text size, so the choices here do not change it."); }
    QString sizeInPackageWording() const { return expected("A script in %1 sets the input line's text size, so the size chosen here does not change it.").arg(mPackage); }
    static QString whereWording(const QString& name, const int line) { return expected("It is set in %1, line %2.").arg(name, QString::number(line)); }
    // As written into the label, given the name already escaped or made a link
    static QString whereRichWording(const QString& shownName, const int line) { return expected("It is set in %1, line %2.").toHtmlEscaped().arg(shownName, QString::number(line)); }
    // The note's two sentences as the label shows them, the second on a line of its own
    static QString shown(const QString& first, const QString& second) { return first + QLatin1Char('\n') + second; }
    static QString shownRich(const QString& first, const QString& secondRich) { return first.toHtmlEscaped() + qsl("<br>") + secondRich; }
    static QString linkTo(const QString& name) { return qsl("<a href=\"#origin\">%1</a>").arg(name.toHtmlEscaped()); }
    QStringList setters() const { return mpHost->windowRegistry().mainCommandLineStyleSheetSetters(); }

    TWindowRegistry::ScriptOrigin origin() const { return mpHost->windowRegistry().mainCommandLineStyleSheetOrigin(); }

    TScript* packageScript(const QString& name) const
    {
        const std::vector<int> ids = mpHost->getScriptUnit()->findItems(name);
        return ids.size() == 1 ? mpHost->getScriptUnit()->getScript(ids.front()) : nullptr;
    }

    dlgTriggerEditor* editor() const
    {
        HostDialogs* pDialogs = HostDialogs::find(mpHost);
        return pDialogs ? pDialogs->mpEditorDialog.data() : nullptr;
    }

    // Counted from one, as the line in the notice is
    static int caretLine(dlgTriggerEditor* pEditor)
    {
        edbee::TextEditorController* pController = pEditor->mpSourceEditorEdbee->controller();
        return static_cast<int>(pController->textDocument()->lineFromOffset(pController->textSelection()->range(0).caret())) + 1;
    }

    static QString caretLineText(dlgTriggerEditor* pEditor)
    {
        edbee::TextEditorController* pController = pEditor->mpSourceEditorEdbee->controller();
        return pController->textDocument()->lineWithoutNewline(static_cast<size_t>(caretLine(pEditor) - 1));
    }

    static int currentItemId(const QTreeWidget* pTree)
    {
        const QTreeWidgetItem* pCurrent = pTree->currentItem();
        return pCurrent ? pCurrent->data(0, dlgTriggerEditor::IdRole).toInt() : 0;
    }

    void followTheLink()
    {
        QLabel* pLabel = noticeLabel();
        QVERIFY(pLabel);
        emit pLabel->linkActivated(qsl("#origin"));
    }

    static bool writeFile(const QString& path, const QString& contents)
    {
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            return false;
        }
        return file.write(contents.toUtf8()) == contents.toUtf8().size();
    }

    bool installPackage(const QString& package, const QString& scripts)
    {
        const QString path = mConfigDir.filePath(qsl("%1.xml").arg(package));
        const QString xml = qsl(R"(<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE MudletPackage>
<MudletPackage version="1.001">
<ScriptPackage>
%1
</ScriptPackage>
</MudletPackage>
)");
        if (!writeFile(path, xml.arg(scripts))) {
            return false;
        }
        const auto [installed, why] = mpHost->installPackage(path, enums::PackageModuleType::Package, true);
        if (!installed) {
            qWarning().noquote() << "installing" << package << "failed:" << why;
        }
        return installed;
    }

    bool installPackages()
    {
        return installPackage(
                       mPackage,
                       qsl(R"(<Script isActive="yes" isFolder="no"><name>inputLineFontNoticeScript</name><packageName></packageName><script>function inputLineFontNoticeSheet(sheet) setCmdLineStyleSheet(sheet) end</script><eventHandlerList/></Script>
<Script isActive="yes" isFolder="no"><name>Theme &lt;b&gt;&amp;&quot;setup</name><packageName></packageName><script>-- Gives the input line the look of the rest of the interface
function noticeThemeSetup(sheet)
  setCmdLineStyleSheet(sheet)
end</script><eventHandlerList/></Script>
<Script isActive="yes" isFolder="no"><name>noticeLibraryCaller</name><packageName></packageName><script>function noticeThroughLibrary(sheet)
  noticeLibrarySheet(sheet)
end
function noticeThroughDependency(sheet)
  noticeDependencySheet(sheet)
end</script><eventHandlerList/></Script>)"))
               && installPackage(mDependency, qsl(R"(<Script isActive="yes" isFolder="no"><name>noticeDependencyScript</name><packageName></packageName><script>function noticeDependencySheet(sheet)
  setCmdLineStyleSheet(sheet)
end</script><eventHandlerList/></Script>)"));
    }

    // Code no package owns, as Geyser's is, which a package's script calls into
    bool loadLibrary()
    {
        const QString path = mConfigDir.filePath(qsl("noticeLibrary.lua"));
        return writeFile(path, qsl("-- No package's\nfunction noticeLibrarySheet(sheet)\n  setCmdLineStyleSheet(sheet)\nend\n")) && runLua(qsl("dofile([[%1]])").arg(path));
    }

    // In the folder the package's files would be unpacked into, so the package owns it
    bool writePackageFile()
    {
        const QString folder = qsl("%1/%2").arg(MudletApp::getMudletPath(enums::profileHomePath, mProfileName), mPackage);
        if (!QDir().mkpath(folder)) {
            return false;
        }
        QStringList lines;
        for (int line = 1; line < 40; ++line) {
            lines << qsl("-- line %1").arg(line);
        }
        lines << qsl("setCmdLineStyleSheet(noticeFileSheet)");
        mPackageFile = qsl("%1/theme.lua").arg(folder);
        return writeFile(mPackageFile, lines.join(QLatin1Char('\n')) + QLatin1Char('\n'));
    }

    bool makeProfileItems()
    {
        auto* pScript = new TScript(mProfileScript, mpHost);
        mpHost->getScriptUnit()->registerScript(pScript);
        if (!pScript->setScript(qsl("function noticeProfileSheet(sheet)\n  setCmdLineStyleSheet(sheet)\nend\n"))) {
            return false;
        }
        auto* pLuaAlias = new TScript(mLuaAliasScript, mpHost);
        mpHost->getScriptUnit()->registerScript(pLuaAlias);
        if (!pLuaAlias->setScript(qsl("function noticeRunLua(code)\n  assert(loadstring(code))()\nend\n"))) {
            return false;
        }
        // Registered before its script is set: the function the script is compiled into is named after its id
        auto* pTrigger = new TTrigger(nullptr, mpHost);
        pTrigger->setName(mProfileTrigger);
        if (!pTrigger->registerTrigger()) {
            return false;
        }
        mTriggerId = pTrigger->getID();
        return pTrigger->setScript(qsl("local sheet = noticeTriggerSheet\nsetCmdLineStyleSheet(sheet)\n"));
    }

    // Through the settings dialog's control, the path a player takes, which restyles every open window. The dialog
    // restyles only when the control moves, so a control already on the wanted appearance is moved away and back.
    void setAppearance(const enums::Appearance appearance)
    {
        QComboBox* pAppearance = mpPreferences->comboBox_appearance;
        if (pAppearance->currentIndex() == appearance) {
            pAppearance->setCurrentIndex(appearance == enums::Appearance::dark ? enums::Appearance::light : enums::Appearance::dark);
            QCoreApplication::processEvents();
        }
        pAppearance->setCurrentIndex(appearance);
        TestPixels::settle();
        mpPreferences->grab();
    }

    // The commonest pixel inside the frame's hairline and rounded corners
    QColor noticeWash() const
    {
        const QImage shot = TestPixels::shot(mpPreferences);
        const qreal ratio = shot.devicePixelRatio();
        const int inset = uiDesign::scmRadiusPanel;
        const QRect logical = QRect(notice()->mapTo(mpPreferences, QPoint()), notice()->size()).adjusted(inset, inset, -inset, -inset);
        const QRect rect(QPoint(qRound(logical.left() * ratio), qRound(logical.top() * ratio)), QPoint(qRound(logical.right() * ratio), qRound(logical.bottom() * ratio)));
        QHash<QRgb, int> histogram;
        for (int y = rect.top(); y <= rect.bottom(); ++y) {
            for (int x = rect.left(); x <= rect.right(); ++x) {
                ++histogram[shot.pixel(x, y)];
            }
        }
        QRgb commonest = 0;
        int seen = 0;
        for (auto entry = histogram.cbegin(); entry != histogram.cend(); ++entry) {
            if (entry.value() > seen) {
                seen = entry.value();
                commonest = entry.key();
            }
        }
        return QColor(commonest);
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
        QVERIFY(installPackages());
        QVERIFY(loadLibrary());
        QVERIFY(writePackageFile());
        QVERIFY(makeProfileItems());
    }

    void cleanupTestCase()
    {
        // ~Host would do this, but only if the host is ever destroyed
        if (dlgTriggerEditor* pEditor = mpHost ? editor() : nullptr) {
            HostDialogs::of(mpHost).mpEditorDialog = nullptr;
            delete pEditor;
        }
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
        const QString where = QLatin1Char('\n') + whereWording(qsl("inputLineFontNoticeScript"), 1);
        QVERIFY(runLua(qsl("inputLineFontNoticeSheet([[QPlainTextEdit { font-family: \"%1\"; font-size: 30pt; }]])").arg(mOtherFamily)));
        QCOMPARE(setters(), QStringList{mPackage});
        QVERIFY(noticeShown());
        QCOMPARE(noticeText(), expected("A script in %1 sets the input line's font and text size, so the choices here do not change it.").arg(mPackage) + where);

        QVERIFY(runLua(qsl("inputLineFontNoticeSheet([[QPlainTextEdit { font-size: 30pt; }]])")));
        QCOMPARE(noticeText(), expected("A script in %1 sets the input line's text size, so the size chosen here does not change it.").arg(mPackage) + where);
        QVERIFY(runLua(qsl("inputLineFontNoticeSheet([[%1]])").arg(familySheet())));
        QCOMPARE(noticeText(), expected("A script in %1 sets the input line's font, so the font chosen here does not change it.").arg(mPackage) + where);

        // The same sheet, now from the profile's own script
        QVERIFY(setSheet(familySheet()));
        QCOMPARE(setters(), QStringList());
        QCOMPARE(noticeText(), familyWording());

        QVERIFY(runLua(qsl("inputLineFontNoticeSheet([[%1]])").arg(familySheet())));
        QCOMPARE(noticeText(), expected("A script in %1 sets the input line's font, so the font chosen here does not change it.").arg(mPackage) + where);
        QVERIFY(runLua(qsl("inputLineFontNoticeSheet('')")));
        QVERIFY(!noticeShown());
        QCOMPARE(setters(), QStringList());
    }

    // The item's name is markup unless it is escaped, and the link carries nothing of it
    void test_aPackagesScriptIsNamedWithItsLine()
    {
        openPreferences();
        QVERIFY(runLua(qsl("noticeThemeSetup([[%1]])").arg(sizeSheet())));
        QCOMPARE(setters(), QStringList{mPackage});
        QCOMPARE(origin().chunkName, qsl("Script: %1").arg(mThemeScript));
        QCOMPARE(origin().line, 3);
        QCOMPARE(noticeText(), shown(sizeInPackageWording(), whereWording(mThemeScript, 3)));
        QCOMPARE(notice()->accessibleDescription(), sizeInPackageWording() + QLatin1Char(' ') + whereWording(mThemeScript, 3));
        QCOMPARE(noticeRichText(), shownRich(sizeInPackageWording(), whereRichWording(linkTo(mThemeScript), 3)));
        QVERIFY2(!noticeLabel()->text().contains(qsl("<b>")), "the script's name went into the notice as markup");
        QVERIFY(noticeLabel()->textInteractionFlags() == (Qt::LinksAccessibleByMouse | Qt::LinksAccessibleByKeyboard));
    }

    void test_theProfilesOwnItemsAreLinked()
    {
        openPreferences();
        QVERIFY(runLua(qsl("noticeProfileSheet([[%1]])").arg(sizeSheet())));
        QCOMPARE(setters(), QStringList());
        QCOMPARE(origin().chunkName, qsl("Script: %1").arg(mProfileScript));
        QCOMPARE(origin().line, 2);
        QCOMPARE(noticeText(), shown(sizeWording(), whereWording(mProfileScript, 2)));
        QCOMPARE(noticeRichText(), shownRich(sizeWording(), whereRichWording(linkTo(mProfileScript), 2)));

        QVERIFY(runLua(qsl("noticeTriggerSheet = [[%1]] Trigger%2()").arg(sizeSheet()).arg(mTriggerId)));
        QCOMPARE(origin().chunkName, qsl("Trigger: %1").arg(mProfileTrigger));
        QCOMPARE(origin().line, 2);
        QCOMPARE(noticeRichText(), shownRich(sizeWording(), whereRichWording(linkTo(mProfileTrigger), 2)));
    }

    // Geyser's shape: code no package owns is passed over to the package's line that called into it
    void test_aLibraryNamesThePackagesLine()
    {
        openPreferences();
        QVERIFY(runLua(qsl("noticeThroughLibrary([[%1]])").arg(sizeSheet())));
        QCOMPARE(setters(), QStringList{mPackage});
        QCOMPARE(origin().chunkName, qsl("Script: %1").arg(mLibraryCaller));
        QCOMPARE(origin().line, 2);
        QCOMPARE(noticeText(), shown(sizeInPackageWording(), whereWording(mLibraryCaller, 2)));
        QVERIFY(noticeRichText().contains(linkTo(mLibraryCaller)));
    }

    // A package's library counts as the package that lists it as a dependency, and so does the line
    void test_aDependencyNamesTheDependentsLine()
    {
        openPreferences();
        const QString call = qsl("noticeThroughDependency([[%1]])").arg(sizeSheet());
        QVERIFY(runLua(call));
        QCOMPARE(setters(), QStringList{mDependency});
        QCOMPARE(origin().chunkName, qsl("Script: noticeDependencyScript"));
        QCOMPARE(origin().line, 2);

        QVERIFY(runLua(qsl("setPackageInfo([[%1]], 'dependencies', [[%2]])").arg(mPackage, mDependency)));
        auto noDependency = qScopeGuard([this]() {
            runLua(qsl("setPackageInfo([[%1]], 'dependencies', '')").arg(mPackage));
        });
        QVERIFY(runLua(call));
        QCOMPARE(setters(), QStringList{mPackage});
        QCOMPARE(origin().chunkName, qsl("Script: %1").arg(mLibraryCaller));
        QCOMPARE(origin().line, 5);
        QCOMPARE(noticeText(), shown(sizeInPackageWording(), whereWording(mLibraryCaller, 5)));
    }

    // As a "lua" alias runs what is typed: the string has no item or file to name, and the item that compiled it did
    // not make the call
    void test_codeCompiledFromAStringNamesNoLine()
    {
        openPreferences();
        QVERIFY(runLua(qsl("noticeThemeSetup([[%1]])").arg(sizeSheet())));
        QCOMPARE(origin().line, 3);
        QVERIFY(runLua(qsl("noticeRunLua([=[setCmdLineStyleSheet([[%1]])]=])").arg(sizeSheet())));
        QCOMPARE(setters(), QStringList());
        QCOMPARE(origin().chunkName, QString());
        QCOMPARE(origin().line, 0);
        QCOMPARE(noticeText(), sizeWording());
        QCOMPARE(noticeRichText(), sizeWording().toHtmlEscaped());

        QVERIFY(setSheet(familySheet()));
        QCOMPARE(origin().chunkName, QString());
        QCOMPARE(noticeText(), familyWording());
    }

    // By its name alone, and with no link, as the editor has nothing to open a file in
    void test_aPackagesFileIsNamedWithoutALink()
    {
        openPreferences();
        QVERIFY(runLua(qsl("noticeFileSheet = [[%1]] dofile([[%2]])").arg(sizeSheet(), mPackageFile)));
        QCOMPARE(setters(), QStringList{mPackage});
        QCOMPARE(origin().chunkName, qsl("@%1").arg(mPackageFile));
        QCOMPARE(origin().line, 40);
        QCOMPARE(noticeText(), shown(sizeInPackageWording(), whereWording(qsl("theme.lua"), 40)));
        QCOMPARE(noticeRichText(), shownRich(sizeInPackageWording(), whereRichWording(qsl("theme.lua"), 40)));
    }

    // The name the call was made under stays, without a link; one followed before the notice caught up opens nothing
    void test_anItemRenamedSinceIsNamedWithoutALink()
    {
        TScript* pScript = packageScript(mThemeScript);
        QVERIFY(pScript);
        openPreferences();
        QVERIFY(runLua(qsl("noticeThemeSetup([[%1]])").arg(sizeSheet())));
        QVERIFY(noticeRichText().contains(linkTo(mThemeScript)));

        pScript->setName(qsl("noticeRenamedTheme"));
        auto restoreName = qScopeGuard([this, pScript]() {
            pScript->setName(mThemeScript);
        });
        const QPointer<dlgTriggerEditor> pEditorBefore = editor();
        const bool editorShownBefore = pEditorBefore && pEditorBefore->isVisible();
        const QString unlinked = shownRich(sizeInPackageWording(), whereRichWording(mThemeScript.toHtmlEscaped(), 3));
        followTheLink();
        QCOMPARE(editor(), pEditorBefore.data());
        QCOMPARE(pEditorBefore && pEditorBefore->isVisible(), editorShownBefore);
        QCOMPARE(noticeRichText(), unlinked);
        QCOMPARE(noticeText(), shown(sizeInPackageWording(), whereWording(mThemeScript, 3)));

        emit mpHost->signal_mainCommandLineStyleSheetChanged();
        QCOMPARE(noticeRichText(), unlinked);
        pScript->setName(mThemeScript);
        emit mpHost->signal_mainCommandLineStyleSheetChanged();
        QVERIFY(noticeRichText().contains(linkTo(mThemeScript)));
    }

    // Package and file names come from outside and are words, not markup
    void test_packageAndFileNamesAreEscaped()
    {
        const QString package = qsl("Pkg <i>&\"x");
        const QString file = qsl("the<me>&\".lua");
        openPreferences();
        QVERIFY(setSheet(sizeSheet()));
        TWindowRegistry& registry = mpHost->windowRegistry();
        registry.setMainCommandLineStyleSheetSetters({package});
        registry.setMainCommandLineStyleSheetOrigin({qsl("@/some/dir/%1").arg(file), 7});
        emit mpHost->signal_mainCommandLineStyleSheetChanged();

        const QString first = expected("A script in %1 sets the input line's text size, so the size chosen here does not change it.").arg(package);
        QCOMPARE(noticeText(), shown(first, whereWording(file, 7)));
        QCOMPARE(noticeRichText(), shownRich(first, whereRichWording(file.toHtmlEscaped(), 7)));
        QVERIFY2(!noticeLabel()->text().contains(qsl("<i>")) && !noticeLabel()->text().contains(qsl("<me>")), "a package or file name went into the notice as markup");
    }

    void test_clearingTheSheetForgetsWhereItWasSet()
    {
        QVERIFY(runLua(qsl("noticeThemeSetup([[%1]])").arg(sizeSheet())));
        QCOMPARE(origin().line, 3);
        QVERIFY(runLua(qsl("noticeThemeSetup('')")));
        QCOMPARE(setters(), QStringList());
        QCOMPARE(origin().chunkName, QString());
        QCOMPARE(origin().line, 0);
    }

    // In the editor of the notice's own profile, in the item's own view, the caret at the start of the line
    void test_theLinkOpensTheScriptOnItsLine()
    {
        TScript* pScript = packageScript(mThemeScript);
        QVERIFY(pScript);
        openPreferences();
        QVERIFY(runLua(qsl("noticeThemeSetup([[%1]])").arg(sizeSheet())));
        followTheLink();
        dlgTriggerEditor* pEditor = editor();
        QVERIFY2(pEditor, "following the link opened no script editor for the profile");
        QVERIFY(pEditor->isVisible());
        QCOMPARE(pEditor->mCurrentView, EditorViewType::cmScriptView);
        QCOMPARE(currentItemId(pEditor->treeWidget_scripts), pScript->getID());
        QTRY_COMPARE(caretLine(pEditor), 3);
        // Nothing still queued puts the caret back where the item was last left
        TestPixels::settle();
        QCOMPARE(caretLine(pEditor), 3);
        QCOMPARE(caretLineText(pEditor), qsl("  setCmdLineStyleSheet(sheet)"));
    }

    void test_theLinkOpensATriggerInItsOwnView()
    {
        openPreferences();
        QVERIFY(runLua(qsl("noticeProfileSheet([[%1]])").arg(sizeSheet())));
        followTheLink();
        dlgTriggerEditor* pEditor = editor();
        QVERIFY(pEditor);
        TestPixels::settle();
        QCOMPARE(pEditor->mCurrentView, EditorViewType::cmScriptView);
        QCOMPARE(caretLine(pEditor), 2);

        // Minimized since, which following a link undoes
        pEditor->showMinimized();
        QVERIFY(runLua(qsl("noticeTriggerSheet = [[%1]] Trigger%2()").arg(sizeSheet()).arg(mTriggerId)));
        followTheLink();
        QCOMPARE(editor(), pEditor);
        QVERIFY(!(pEditor->windowState() & Qt::WindowMinimized));
        QCOMPARE(pEditor->mCurrentView, EditorViewType::cmTriggerView);
        QCOMPARE(currentItemId(pEditor->treeWidget_triggers), mTriggerId);
        QTRY_COMPARE(caretLine(pEditor), 2);
        TestPixels::settle();
        QCOMPARE(caretLine(pEditor), 2);
        QCOMPARE(caretLineText(pEditor), qsl("setCmdLineStyleSheet(sheet)"));
    }

    // Dragging an item into or out of a package changes whose it is, not which item set the sheet
    void test_anItemMovedToAnotherPackageKeepsItsLink()
    {
        openPreferences();
        QVERIFY(runLua(qsl("noticeProfileSheet([[%1]])").arg(sizeSheet())));
        QCOMPARE(noticeRichText(), shownRich(sizeWording(), whereRichWording(linkTo(mProfileScript), 2)));
        const std::vector<int> ids = mpHost->getScriptUnit()->findItems(mProfileScript);
        QCOMPARE(ids.size(), static_cast<size_t>(1));
        TScript* pScript = mpHost->getScriptUnit()->getScript(ids.front());
        QVERIFY(pScript);
        QVERIFY(!pScript->getParent());
        pScript->mPackageName = qsl("NoticeMovedInto");
        emit mpHost->signal_mainCommandLineStyleSheetChanged();
        const QString linked = noticeRichText();
        pScript->mPackageName.clear();
        QCOMPARE(linked, shownRich(sizeWording(), whereRichWording(linkTo(mProfileScript), 2)));
    }

    // An editor opened from the toolbar before hands the focus to the main window as it closes
    void test_closingTheEditorComesBackToTheSettings()
    {
        openPreferences();
        QVERIFY(runLua(qsl("noticeProfileSheet([[%1]])").arg(sizeSheet())));
        mudlet::setupEditorFocusRestoration(HostDialogs::editor(mpHost), mpHost->getName(), nullptr);
        followTheLink();
        dlgTriggerEditor* pEditor = editor();
        QVERIFY(pEditor);
        TestPixels::settle();
        QTRY_COMPARE(QApplication::activeWindow(), pEditor);
        // Never the main window on the way, which would show in front for a frame
        bool mainWindowTookFocus = false;
        const QMetaObject::Connection watch = connect(qApp, &QGuiApplication::focusWindowChanged, this, [&mainWindowTookFocus](const QWindow* pWindow) {
            mainWindowTookFocus = mainWindowTookFocus || (pWindow && pWindow == mudlet::self()->windowHandle());
        });
        pEditor->close();
        QTRY_COMPARE(QApplication::activeWindow(), mpPreferences);
        // Past the 50ms the shared restoration waits before it moves the focus
        QTest::qWait(150);
        disconnect(watch);
        QCOMPARE(QApplication::activeWindow(), mpPreferences);
        QVERIFY2(!mainWindowTookFocus, "the main window was given the focus between the editor and the settings");
    }

    // The way back to the settings is for the opening the link made: the editor opened again later, as the toolbar opens
    // it, goes back to the profile
    void test_aLaterOpeningOfTheEditorGoesBackToTheProfile()
    {
        openPreferences();
        QVERIFY(runLua(qsl("noticeProfileSheet([[%1]])").arg(sizeSheet())));
        mudlet::setupEditorFocusRestoration(HostDialogs::editor(mpHost), mpHost->getName(), nullptr);
        followTheLink();
        dlgTriggerEditor* pEditor = editor();
        QVERIFY(pEditor);
        TestPixels::settle();
        QTRY_COMPARE(QApplication::activeWindow(), pEditor);
        pEditor->close();
        QTRY_COMPARE(QApplication::activeWindow(), mpPreferences);

        pEditor->show();
        pEditor->raise();
        pEditor->activateWindow();
        QTRY_COMPARE(QApplication::activeWindow(), pEditor);
        pEditor->close();
        QTRY_COMPARE(QApplication::activeWindow(), mudlet::self());
    }

    // The profile's sheet reaches the input line through the main window, and is no package's doing on the input line
    void test_aProfileSheetIsNamedWithoutThePackageOfTheInputLinesOwn()
    {
        const auto restore = qScopeGuard([this]() {
            runLua(qsl("setProfileStyleSheet('')"));
            QCoreApplication::processEvents();
        });
        openPreferences();
        QVERIFY(runLua(qsl("setProfileStyleSheet([[%1]])").arg(sizeSheet())));
        QTRY_VERIFY2(noticeShown(), "a size from the profile's sheet is not named");
        QCOMPARE(noticeText(), sizeWording());

        // A sheet with no font in it is not looked into for who set it
        QVERIFY(runLua(qsl("inputLineFontNoticeSheet([[QPlainTextEdit { color: red; }]])")));
        QCOMPARE(setters(), QStringList());
        QTRY_COMPARE(noticeText(), sizeWording());

        // Nor is a weight from the line's own sheet what holds the size
        QVERIFY(runLua(qsl("inputLineFontNoticeSheet([[QPlainTextEdit { font-weight: bold; }]])")));
        QCOMPARE(setters(), QStringList{mPackage});
        QTRY_COMPARE(noticeText(), sizeWording());

        // The family from the profile's sheet and only a weight from the line's own: the package is not named
        QVERIFY(runLua(qsl("setProfileStyleSheet([[%1]])").arg(familySheet())));
        QTRY_COMPARE(noticeText(), familyWording());

        QVERIFY(runLua(qsl("setProfileStyleSheet('')")));
        QTRY_VERIFY2(!noticeShown(), "the notice stayed once the profile's sheet was cleared");
    }

    // The settings delete themselves as they close, which must not take the editor's way back to the profile with them
    void test_closingTheEditorAfterTheSettingsComesBackToTheProfile()
    {
        openPreferences();
        QVERIFY(runLua(qsl("noticeProfileSheet([[%1]])").arg(sizeSheet())));
        followTheLink();
        dlgTriggerEditor* pEditor = editor();
        QVERIFY(pEditor);
        TestPixels::settle();
        delete mpPreferences;
        mpPreferences = nullptr;
        pEditor->activateWindow();
        QTRY_COMPARE(QApplication::activeWindow(), pEditor);
        pEditor->close();
        QTRY_COMPARE(QApplication::activeWindow(), mudlet::self());
    }

    // The second sentence takes one line of its own and no more, the card grows by the note alone, and a note that goes
    // gives all of its room back
    void test_theSecondSentenceTakesOneLineOfItsOwn()
    {
        openPreferences();
        mpPreferences->resize(1060, 760);
        mpPreferences->setTab(qsl("mainDisplay"));
        TestPixels::settle();
        const QGroupBox* pCard = mpPreferences->groupBox_font;
        const int cardBare = pCard->height();

        QVERIFY(setSheet(sizeSheet()));
        TestPixels::settle();
        const QFontMetrics metrics = noticeLabel()->fontMetrics();
        // Its words' own height: the row can be taller, for the glyph
        const auto textHeight = [this]() {
            return noticeLabel()->heightForWidth(noticeLabel()->width());
        };
        const int textOneSentence = textHeight();
        QVERIFY2(textOneSentence < 2 * metrics.height(), "the first sentence wraps at this width, so the line the second takes cannot be measured");
        const int noticeOneSentence = notice()->height();
        const int cardOneSentence = pCard->height();

        QVERIFY(runLua(qsl("noticeProfileSheet([[%1]])").arg(sizeSheet())));
        TestPixels::settle();
        const int grown = textHeight() - textOneSentence;
        qInfo().noquote() << qsl("  the words grew %1 px for the second sentence, the note %2 px; a line is %3 px, %4 px apart")
                                     .arg(grown)
                                     .arg(notice()->height() - noticeOneSentence)
                                     .arg(metrics.height())
                                     .arg(metrics.lineSpacing());
        QVERIFY2(grown >= metrics.height() - 1 && grown <= metrics.lineSpacing() + 1, qPrintable(qsl("the second sentence took %1 px rather than one line").arg(grown)));
        // As tall as the taller of the words and the glyph, with its padding and hairline: no more
        int tallest = textHeight();
        for (const QLabel* pChild : notice()->findChildren<QLabel*>()) {
            if (pChild != noticeLabel()) {
                tallest = std::max(tallest, pChild->sizeHint().height());
            }
        }
        const int hairlines = notice()->height() - notice()->contentsRect().height();
        QCOMPARE(notice()->height(), tallest + 2 * uiDesign::scmNoticePaddingVertical + hairlines);
        QCOMPARE(pCard->height() - cardOneSentence, notice()->height() - noticeOneSentence);

        QVERIFY(setSheet(QString()));
        TestPixels::settle();
        QVERIFY(!noticeShown());
        QCOMPARE(pCard->height(), cardBare);
    }

    // From the keyboard, as Tab into the note reaches the link and Return follows it, and by a click on the line it is on
    void test_theLinkIsFollowedFromTheKeyboardAndByMouse()
    {
        openPreferences();
        mpPreferences->resize(1060, 760);
        mpPreferences->setTab(qsl("mainDisplay"));
        QVERIFY(runLua(qsl("noticeProfileSheet([[%1]])").arg(sizeSheet())));
        TestPixels::settle();
        QLabel* pLabel = noticeLabel();
        QVERIFY(pLabel->focusPolicy() & Qt::TabFocus);
        QSignalSpy followed(pLabel, &QLabel::linkActivated);

        // As a QLabel takes Tab: onto the note first, then on to the link inside it
        mpPreferences->activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(mpPreferences));
        pLabel->setFocus(Qt::TabFocusReason);
        QVERIFY(pLabel->hasFocus());
        QTest::keyClick(pLabel, Qt::Key_Tab);
        QVERIFY2(pLabel->hasFocus(), "Tab left the note rather than moving on to its link");
        QTest::keyClick(pLabel, Qt::Key_Return);
        QCOMPARE(followed.count(), 1);
        QCOMPARE(followed.constFirst().constFirst().toString(), qsl("#origin"));

        const int secondLine = pLabel->height() * 3 / 4;
        for (int x = 0; x < pLabel->width() && followed.count() < 2; x += 2) {
            QTest::mouseClick(pLabel, Qt::LeftButton, Qt::NoModifier, QPoint(x, secondLine));
        }
        QCOMPARE(followed.count(), 2);
        // Nowhere on the first line, which has no link
        const int firstLine = pLabel->height() / 4;
        for (int x = 0; x < pLabel->width(); x += 2) {
            QTest::mouseClick(pLabel, Qt::LeftButton, Qt::NoModifier, QPoint(x, firstLine));
        }
        QCOMPARE(followed.count(), 2);
    }

    // In the accent every settings link has, which reads on the notice's own wash in either appearance
    void test_theLinkReadsOnTheNoticeInBothAppearances()
    {
        openPreferences();
        mpPreferences->resize(1060, 760);
        mpPreferences->setTab(qsl("mainDisplay"));
        QVERIFY(runLua(qsl("noticeThemeSetup([[%1]])").arg(sizeSheet())));
        QVERIFY(noticeShown());
        const int appearanceBefore = mpPreferences->comboBox_appearance->currentIndex();
        auto restoreAppearance = qScopeGuard([this, appearanceBefore]() {
            mpPreferences->comboBox_appearance->setCurrentIndex(appearanceBefore);
            TestPixels::settle();
        });
        QStringList inks;
        for (const enums::Appearance appearance : {enums::Appearance::light, enums::Appearance::dark}) {
            setAppearance(appearance);
            QVERIFY(notice()->isVisible());
            const QColor ink = uiDesign::themeTokens().accentText;
            inks << ink.name();
            QVERIFY2(noticeLabel()->text().contains(qsl("<a style=\"color: %1\" href=\"#origin\">").arg(ink.name())),
                     qPrintable(qsl("the link is not inked %1: \"%2\"").arg(ink.name(), noticeLabel()->text())));
            const QColor wash = noticeWash();
            const qreal ratio = uiDesign::contrastRatio(ink, wash);
            qInfo().noquote() << qsl("  appearance %1: link %2 on wash %3, ratio %4").arg(static_cast<int>(appearance)).arg(ink.name(), wash.name()).arg(ratio, 0, 'f', 2);
            QVERIFY2(ratio >= uiDesign::scmTextMinimumRatio, qPrintable(qsl("the link %1 reads at %2:1 on the notice's %3").arg(ink.name()).arg(ratio, 0, 'f', 2).arg(wash.name())));
        }
        QVERIFY2(inks.constFirst() != inks.constLast(), "both appearances answer the same accent ink, so the check cannot tell them apart");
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

/***************************************************************************
 *   Copyright (C) 2026 by Mike Conley - mike.conley@stickmud.com          *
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

#include <QAccessible>
#include <QApplication>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QtTest/QtTest>

#include "Host.h"
#include "MudletApp.h"
#include "MudletInstanceCoordinator.h"
#include "PortableModeTestHelper.h"
#include "ProfileTestHelper.h"
#include "TAccessibleTextEdit.h"
#include "TBuffer.h"
#include "TCommandLine.h"
#include "TCaretNavigation.h"
#include "TDocumentPanes.h"
#include "TDocumentView.h"
#include "TTabBar.h"
#include "TTextEdit.h"
#include "TTextSelection.h"
#include "TLuaInterpreter.h"
#include "TMainConsole.h"
#include "TParagraphLayout.h"
#include "TelnetServerStub.h"
#include "XMLimport.h"
#include "dlgProfilePreferences.h"
#include "ctelnet.h"
#include "mudlet.h"

#include "GroupedTest.h"

class MainWindowViewTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;
    TelnetServerStub* mpServer = nullptr;
    const QString mpHostname = qsl("Test-MainWindowView");
    const QString mpLocalhost = qsl("localhost");
    Host* mpHost = nullptr;
    TMainConsole* mpConsole = nullptr;
    TDocumentPanes* mpDocument = nullptr;

    // Returns the row the first line went on
    int feed(const QStringList& lines)
    {
        TBuffer& buffer = mpConsole->buffer;
        const int first = static_cast<int>(buffer.lineBuffer.size()) - 1;
        const int before = static_cast<int>(buffer.lineBuffer.size());
        // Plain lines: formatted text would switch the main window by itself, which only some of these tests want
        QByteArray data = (lines.join(QChar::LineFeed) + QChar::LineFeed).toUtf8();
        mpHost->mTelnet.loopbackTest(data);
        QTest::qWaitFor(
                [&]() {
                    return buffer.lineBuffer.size() >= before + lines.size();
                },
                5000);
        settle();
        return first;
    }

    static QStringList numbered(const int count, const QString& stem = qsl("Line"))
    {
        QStringList lines;
        for (int index = 1; index <= count; ++index) {
            lines << qsl("%1 %2 of some words").arg(stem).arg(index);
        }
        return lines;
    }

    static void settle()
    {
        for (int pass = 0; pass < 3; ++pass) {
            QCoreApplication::processEvents();
        }
    }

    TDocumentView* upper() const { return mpDocument->upper(); }
    TDocumentView* lower() const { return mpDocument->lower(); }

    void paintSettled() const
    {
        for (TDocumentView* pView : {upper(), lower()}) {
            settle();
            pView->repaint();
            settle();
            pView->repaint();
        }
    }

    bool connected() const
    {
        return QTest::qWaitFor(
                [&]() {
                    return mpConsole->buffer.lineBuffer.join(QChar::LineFeed).contains(qsl("Open connection made"));
                },
                5000);
    }

    int rowOf(const QString& text) const
    {
        const QStringList& lines = mpConsole->buffer.lineBuffer;
        for (int row = static_cast<int>(lines.size()) - 1; row >= 0; --row) {
            if (lines.at(row).contains(text)) {
                return row;
            }
        }
        return -1;
    }

    bool lua(const QString& script) { return mpHost->getLuaInterpreter()->compileAndExecuteScript(script); }

    // Handing the focus to the command line runs on single-shot timers up to 50 ms long
    static void drainDeferredFocusChange() { QTest::qWait(80); }

    static void press(TDocumentView* view, const Qt::Key key, const Qt::KeyboardModifiers modifiers = Qt::NoModifier)
    {
        QTest::keyClick(view, key, modifiers);
        settle();
    }

    inline static QStringList smAnnouncements;
    inline static QList<QObject*> smRemovedFrom;

    static void record(QAccessibleEvent* event)
    {
        if (event->type() == QAccessible::Announcement) {
            smAnnouncements.append(static_cast<QAccessibleAnnouncementEvent*>(event)->message());
        } else if (event->type() == QAccessible::TextRemoved) {
            smRemovedFrom.append(event->object());
        }
    }

    // Qt only hands events to the handler while accessibility is active, and with no screen reader here only
    // setActive() makes it so, from Qt 6.10
    static bool startRecording()
    {
        smAnnouncements.clear();
        smRemovedFrom.clear();
        QAccessible::installUpdateHandler(record);
        QAccessible::setActive(true);
        return QAccessible::isActive();
    }

    static void stopRecording()
    {
        QAccessible::setActive(false);
        QAccessible::installUpdateHandler(nullptr);
    }

    TTextEdit* gridPane() const { return mpConsole->mUpperPane; }

    // The upper pane of whichever view shows
    QWidget* shownPane() const { return mpConsole->documentShown() ? static_cast<QWidget*>(upper()) : static_cast<QWidget*>(gridPane()); }

    int linesContaining(const QString& text) const
    {
        int count = 0;
        for (const QString& line : mpConsole->buffer.lineBuffer) {
            count += line.contains(text) ? 1 : 0;
        }
        return count;
    }

    // One packet as the game sends it, taken in without the event loop running
    void sendPacket(const QString& text)
    {
        QByteArray data = text.toUtf8();
        mpHost->mTelnet.loopbackTest(data);
    }

    static QString markdown(const QString& text) { return qsl("\x1b]67;1\x1b\\") + text + qsl("\x1b]67;0\x1b\\"); }

    // The profile as saved, or an empty string with the failure in the second
    std::pair<QString, QString> savedProfileXml()
    {
        QTemporaryDir saveDir;
        if (!saveDir.isValid()) {
            return {{}, qsl("could not create a directory to save the profile into")};
        }
        mpHost->waitForProfileSave();
        auto [saved, xmlPath, saveError] = mpHost->saveProfile(saveDir.path(), qsl("mainWindowView"));
        if (!saved) {
            return {{}, saveError};
        }
        mpHost->waitForProfileSave();
        QFile file(xmlPath);
        if (!file.open(QFile::ReadOnly | QFile::Text)) {
            return {{}, file.errorString()};
        }
        return {QString::fromUtf8(file.readAll()), {}};
    }

    // Reads a profile's settings into the live profile, as a profile load does
    bool importProfileXml(const QString& xml)
    {
        QTemporaryDir importDir;
        const QString path = qsl("%1/profile.xml").arg(importDir.path());
        QFile out(path);
        if (!importDir.isValid() || !out.open(QFile::WriteOnly | QFile::Text)) {
            return false;
        }
        out.write(xml.toUtf8());
        out.close();
        QFile in(path);
        if (!in.open(QFile::ReadOnly | QFile::Text)) {
            return false;
        }
        XMLimport importer(mpHost);
        return importer.importPackage(&in).first;
    }

    // A profile opened from a save whose Host element is this, as starting Mudlet with it does
    static Host* openSavedProfile(const QString& name, const QString& hostElement)
    {
        TestProfile::removeProfileDirectory(name);
        const QString folder = MudletApp::getMudletPath(enums::profileXmlFilesPath, name);
        QFile save(qsl("%1/2020-01-01#00-00-00.xml").arg(folder));
        if (!QDir().mkpath(folder) || !save.open(QIODevice::WriteOnly | QIODevice::Text)) {
            return nullptr;
        }
        save.write(qsl("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<!DOCTYPE MudletPackage>\n<MudletPackage version=\"1.001\">\n"
                       "<HostPackage>%1</HostPackage>\n</MudletPackage>\n")
                           .arg(hostElement)
                           .toUtf8());
        save.close();
        Host* pHost = mudlet::self()->loadProfile(name, false);
        if (!pHost) {
            return nullptr;
        }
        mudlet::self()->slot_connectionDialogueFinished(name, false);
        settle();
        return pHost->mainConsoleView() ? pHost : nullptr;
    }

    static int linesContaining(const Host* pHost, const QString& text)
    {
        int count = 0;
        for (const QString& line : pHost->mainConsoleView()->buffer.lineBuffer) {
            count += line.contains(text) ? 1 : 0;
        }
        return count;
    }

    // The profile's preferences, open, as mudlet::showOptionsDialog() shows them
    std::unique_ptr<dlgProfilePreferences> openPreferences()
    {
        auto pDialog = std::make_unique<dlgProfilePreferences>(mudlet::self(), mpHost);
        pDialog->resize(1060, 760);
        pDialog->show();
        if (!QTest::qWaitForWindowExposed(pDialog.get())) {
            return nullptr;
        }
        return pDialog;
    }

    bool selectionLeft() const
    {
        for (const auto& line : mpConsole->buffer.buffer) {
            for (int column = 0; column < static_cast<int>(line.size()); ++column) {
                if (line.at(column).isSelected()) {
                    return true;
                }
            }
        }
        return false;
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
        // The developer switch forces the document view, which is what these tests must do without
        qunsetenv("MUDLET_DOCUMENT_VIEW");
        // main() installs it in the app
        QAccessible::installFactory(TAccessibleTextEdit::textEditFactory);
    }

    void cleanupTestCase()
    {
        QAccessible::removeFactory(TAccessibleTextEdit::textEditFactory);
        mSavedXdg.isNull() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", mSavedXdg);
    }

    void init()
    {
        mpServer = new TelnetServerStub(qApp);
        mpServer->setSendsWelcome(false);
        mpServer->start(mpLocalhost, 0);
        mudlet::start();
        mudlet::self()->setupConfig();
        QCOMPARE(MudletApp::getMudletPath(enums::mainPath), qsl("%1/mudlet").arg(mConfigDir.path()));
        mudlet::self()->takeOwnershipOfInstanceCoordinator(std::make_unique<MudletInstanceCoordinator>("MudletInstanceCoordinator"));
        mudlet::self()->init();
        mudlet::self()->setStorePasswordsSecurely(false);
        TestProfile::removeProfileDirectory(mpHostname);
        mpHost = TestProfile::create(mpHostname, mpLocalhost, QString::number(mpServer->serverPort()));
        QVERIFY(mpHost);
        mpHost->setPageLayoutEnabled(true);
        mpConsole = mpHost->mainConsoleView();
        mudlet::self()->resize(1200, 800);
        QCoreApplication::processEvents();
        mpDocument = mpConsole->mpDocument;
        QVERIFY(mpDocument);
        QVERIFY(connected());
        settle();
    }

    void cleanup()
    {
        stopRecording();
        if (mpHost && mpHost->caretEnabled()) {
            mpHost->setCaretEnabled(false);
        }
        drainDeferredFocusChange();
        mpDocument = nullptr;
        mpHost = nullptr;
        mpConsole = nullptr;
        delete mudlet::self();
        delete mpServer;
        mpServer = nullptr;
        TestProfile::removeProfileDirectory(mpHostname);
    }

    void test_everyMainConsoleHasItsDocumentViewsHidden()
    {
        QVERIFY(mpConsole->mpDocument);
        QVERIFY(!mpConsole->documentShown());
        QVERIFY(gridPane()->isVisible());
        QVERIFY(!upper()->isVisible());
    }

    void test_showingAndHidingTheDocumentView()
    {
        feed(numbered(5));
        mpConsole->setDocumentShown(true);
        settle();
        QVERIFY(mpConsole->documentShown());
        QVERIFY(!gridPane()->isVisible());
        QVERIFY(upper()->isVisible());
        mpConsole->setDocumentShown(false);
        settle();
        QVERIFY(!mpConsole->documentShown());
        QVERIFY(gridPane()->isVisible());
        QVERIFY(!upper()->isVisible());
        QVERIFY(!lower()->isVisible());
    }

    void test_aSwitchKeepsTheTextAndReportsTheSize()
    {
        feed(numbered(20));
        const QStringList before = mpConsole->buffer.lineBuffer;
        mpConsole->setDocumentShown(true);
        paintSettled();
        QCOMPARE(mpConsole->buffer.lineBuffer, before);
        QCOMPARE(mpHost->windowGridSize(qsl("main")).value_or(QSize()), mpDocument->nominalGridSize());
        mpConsole->setDocumentShown(false);
        paintSettled();
        QCOMPARE(mpConsole->buffer.lineBuffer, before);
        QCOMPARE(mpHost->windowGridSize(qsl("main")).value_or(QSize()), QSize(gridPane()->getColumnCount(), gridPane()->getRowCount()));
    }

    void test_aSwitchWhileFollowingKeepsFollowing()
    {
        feed(numbered(200));
        mpConsole->setDocumentShown(true);
        paintSettled();
        QVERIFY(mpDocument->followsNewLines());
        QVERIFY(lower()->isHidden());
        mpConsole->setDocumentShown(false);
        paintSettled();
        QVERIFY(gridPane()->mIsTailMode);
        QVERIFY(mpConsole->mLowerPane->isHidden());
    }

    void test_aSwitchKeepsThePlaceInTheScrollback()
    {
        feed(numbered(200));
        const int row = rowOf(qsl("Line 50 of some words"));
        mpConsole->scrollTo(row + 1);
        paintSettled();
        QVERIFY(!gridPane()->mIsTailMode);
        mpConsole->setDocumentShown(true);
        paintSettled();
        QCOMPARE(upper()->lastVisibleRow(), row);
        QVERIFY(!lower()->isHidden());
        QVERIFY(!mpDocument->followsNewLines());

        const int other = rowOf(qsl("Line 80 of some words"));
        mpConsole->scrollTo(other + 1);
        paintSettled();
        mpConsole->setDocumentShown(false);
        paintSettled();
        QVERIFY(!gridPane()->mIsTailMode);
        QVERIFY(!mpConsole->mLowerPane->isHidden());
        QCOMPARE(mpConsole->buffer.mCursorY, other + 1);
    }

    void test_aSwitchKeepsCaretModeAndTheCaret()
    {
        feed(numbered(10));
        const int row = rowOf(qsl("Line 6 of some words"));
        mpHost->setCaretEnabled(true);
        mpConsole->caretPane()->caret().setPosition(row, 3);
        for (const bool toDocument : {true, false}) {
            mpConsole->setDocumentShown(toDocument);
            drainDeferredFocusChange();
            QVERIFY2(mpHost->caretEnabled(), toDocument ? "lost going to the document view" : "lost going to the grid");
            QCOMPARE(mpConsole->caretPane()->caret().mCaretLine, row);
            QCOMPARE(mpConsole->caretPane()->caret().mCaretColumn, 3);
            QCOMPARE(mudlet::self()->focusWidget(), shownPane());
            QWidget* hidden = toDocument ? static_cast<QWidget*>(gridPane()) : static_cast<QWidget*>(upper());
            QCOMPARE(hidden->focusProxy(), mpConsole->mpCommandLine);
#if defined(Q_OS_WINDOWS) || defined(Q_OS_LINUX)
            QCOMPARE(QWidget::keyboardGrabber(), shownPane());
#endif
        }
    }

    void test_aSwitchDropsTheSelection()
    {
        feed(numbered(10));
        const int row = rowOf(qsl("Line 6 of some words"));
        gridPane()->mpSelection->mPA = QPoint(0, row);
        gridPane()->mpSelection->mPB = QPoint(4, row);
        gridPane()->highlightSelection();
        QVERIFY(selectionLeft());
        mpConsole->setDocumentShown(true);
        settle();
        QVERIFY(!selectionLeft());
    }

    void test_switchingBackToTheGridReadsOutNothingOld()
    {
        mpHost->mAnnounceIncomingText = true;
        mpConsole->setDocumentShown(true);
        settle();
        feed(numbered(5));
        mpConsole->setDocumentShown(false);
        settle();
        if (!startRecording()) {
            QSKIP("QAccessible::setActive(true) does not make isActive() true without a screen reader before Qt 6.10");
        }
        feed({qsl("only this line")});
        QCOMPARE(smAnnouncements, QStringList({qsl("only this line")}));
    }

    void test_thePanesAreNamedAfterASwitch()
    {
        feed(numbered(200));
        mpConsole->setDocumentShown(true);
        paintSettled();
        QCOMPARE(upper()->accessibleName(), qsl("Profile main window."));
        mpConsole->setDocumentShown(false);
        paintSettled();
        QCOMPARE(gridPane()->accessibleName(), qsl("Profile main window."));
        mpConsole->scrollTo(rowOf(qsl("Line 50 of some words")) + 1);
        paintSettled();
        mpConsole->setDocumentShown(true);
        paintSettled();
        QCOMPARE(upper()->accessibleName(), qsl("Profile main window past content."));
    }

    void test_aNewMainWindowFontRestylesThePage()
    {
        mpConsole->setDocumentShown(true);
        settle();
        QFont display = mpHost->getDisplayFont();
        display.setPointSize(display.pointSize() + 3);
        QVERIFY(mpHost->setDisplayFont(display, Host::DisplayFontChange::UserChoice).first);
        settle();
        QCOMPARE(upper()->style().prose.family(), mpConsole->font().family());
        QCOMPARE(upper()->style().prose.pointSizeF(), mpConsole->font().pointSizeF());
    }

    void test_aNewProfileIsOnTheGridWithThePageLayoutAllowed()
    {
        QVERIFY(mpHost->pageLayoutEnabled());
        QVERIFY(!mpHost->mFormattedTextSeen);
        QVERIFY(!mpConsole->documentShown());
    }

    void test_plainTextChangesNothing()
    {
        sendPacket(qsl("just a plain line\nand another\n"));
        settle();
        QVERIFY(!mpConsole->documentShown());
        QVERIFY(!mpHost->mFormattedTextSeen);
        QCOMPARE(linesContaining(qsl("This game sends formatted text")), 0);
    }

    void test_theFirstFormattedTextSwitchesAfterItsPacket()
    {
        sendPacket(markdown(qsl("# A heading here\nsome **formatted** words\n")) + qsl("a plain line after\n"));
        QVERIFY2(!mpConsole->documentShown(), "the view switched inside the packet");
        settle();
        QVERIFY(mpConsole->documentShown());
        QVERIFY(mpHost->mFormattedTextSeen);
        QCOMPARE(linesContaining(qsl("A heading here")), 1);
        QCOMPARE(linesContaining(qsl("some formatted words")), 1);
        QCOMPARE(linesContaining(qsl("a plain line after")), 1);
        QVERIFY(rowOf(qsl("A heading here")) < rowOf(qsl("a plain line after")));
        QCOMPARE(linesContaining(qsl("This game sends formatted text")), 1);
        QVERIFY(rowOf(qsl("This game sends formatted text")) > rowOf(qsl("a plain line after")));
    }

    // A table held for its column widths when the packet ends goes in before the notice, not after it
    void test_theNoticeWaitsForAHeldTable()
    {
        sendPacket(qsl("\x1b]67;1\x1b\\| Item | Qty |\n|---|---|\n| SpecHeldRow | 2 |\n"));
        QTRY_COMPARE_WITH_TIMEOUT(linesContaining(qsl("This game sends formatted text")), 1, 3000);
        QTRY_COMPARE_WITH_TIMEOUT(linesContaining(qsl("SpecHeldRow")), 1, 3000);
        QVERIFY2(rowOf(qsl("This game sends formatted text")) > rowOf(qsl("SpecHeldRow")), "the notice went in above the table");
    }

    // A trigger on the first formatted line that spins the event loop, as invokeFileDialog() does, runs the slot mid-line
    void test_theNoticeWaitsForTheTriggersToFinish()
    {
        sendPacket(qsl("a plain line before\n"));
        settle();
        const int rows = static_cast<int>(mpConsole->buffer.lineBuffer.size());
        mpHost->mainConsoleModel().mTriggerEngineMode = true;
        QVERIFY(QMetaObject::invokeMethod(mpHost, "slot_formattedTextArrived"));
        settle();
        QCOMPARE(linesContaining(qsl("This game sends formatted text")), 0);
        QCOMPARE(static_cast<int>(mpConsole->buffer.lineBuffer.size()), rows);
        QVERIFY(!mpHost->mFormattedTextSeen);
        mpHost->mainConsoleModel().mTriggerEngineMode = false;
        QTRY_COMPARE_WITH_TIMEOUT(linesContaining(qsl("This game sends formatted text")), 1, 2000);
        QVERIFY(rowOf(qsl("This game sends formatted text")) > rowOf(qsl("a plain line before")));
    }

    void test_theNoticeNamesTheCheckboxAndWhereItIs()
    {
        sendPacket(markdown(qsl("formatted words\n")));
        settle();
        const auto pDialog = openPreferences();
        QVERIFY(pDialog);
        const QString checkbox = pDialog->checkBox_pageLayout->text();
        QCOMPARE(linesContaining(qsl("\"%1\" in Settings, Main display, Display options").arg(checkbox)), 1);
    }

    void test_aSwitchInABackgroundTabKeepsTheSizeItComesBackTo()
    {
        const QString otherName = qsl("Test-MainWindowView-Front");
        TestProfile::removeProfileDirectory(otherName);
        auto removeOther = qScopeGuard([&]() {
            TestProfile::removeProfileDirectory(otherName);
        });
        QVERIFY(TestProfile::create(otherName, mpLocalhost, QString::number(mpServer->serverPort())));
        settle();
        QVERIFY2(mpConsole->isHidden(), "this profile should be in a background tab by now");
        // What a hidden view last measured is stale once the window has changed size
        mudlet::self()->resize(800, 600);
        QTest::qWait(400);
        settle();
        const QSize told(mpHost->mScreenWidth, mpHost->mScreenHeight);
        QVERIFY2(told.width() > 40, "the background profile was never told a usable size to start with");
        sendPacket(markdown(qsl("formatted words\n")));
        settle();
        QVERIFY(mpConsole->documentShown());
        QTest::qWait(50);
        settle();
        QCOMPARE(QSize(mpHost->mScreenWidth, mpHost->mScreenHeight), told);
        mudlet::self()->mpTabBar->setCurrentIndex(mudlet::self()->mpTabBar->tabIndex(mpHostname));
        QTest::qWait(50);
        settle();
        QVERIFY(!mpConsole->isHidden());
        QCOMPARE(QSize(mpHost->mScreenWidth, mpHost->mScreenHeight), mpDocument->nominalGridSize());
    }

    void test_moreFormattedTextSaysNothingMore()
    {
        sendPacket(markdown(qsl("first formatted\n")));
        settle();
        sendPacket(markdown(qsl("second formatted\n")));
        settle();
        QCOMPARE(linesContaining(qsl("This game sends formatted text")), 1);
    }

    void test_withThePageLayoutOffNothingSwitches()
    {
        mpHost->setPageLayoutEnabled(false);
        sendPacket(markdown(qsl("formatted words\n")));
        settle();
        QVERIFY(!mpConsole->documentShown());
        QCOMPARE(linesContaining(qsl("This game sends formatted text")), 0);
        QVERIFY(mpHost->mFormattedTextSeen);
    }

    void test_turningThePageLayoutOffAndOnAgain()
    {
        sendPacket(markdown(qsl("formatted words\n")));
        settle();
        QVERIFY(mpConsole->documentShown());
        mpHost->setPageLayoutEnabled(false);
        settle();
        QVERIFY(!mpConsole->documentShown());
        mpHost->setPageLayoutEnabled(true);
        settle();
        QVERIFY(mpConsole->documentShown());
        QCOMPARE(linesContaining(qsl("This game sends formatted text")), 1);
    }

    void test_turningMarkdownOffShowsTheGrid()
    {
        sendPacket(markdown(qsl("formatted words\n")));
        settle();
        QVERIFY(mpConsole->documentShown());
        mpHost->setEnableMarkdown(false);
        settle();
        QVERIFY(!mpConsole->documentShown());
        mpHost->setEnableMarkdown(true);
        settle();
        QVERIFY(mpConsole->documentShown());
    }

    void test_theSwitchIsToldOnce()
    {
        mpHost->mAnnounceIncomingText = true;
        if (!startRecording()) {
            QSKIP("QAccessible::setActive(true) does not make isActive() true without a screen reader before Qt 6.10");
        }
        sendPacket(markdown(qsl("announced formatted words\n")));
        settle();
        feed({qsl("a later line")});
        int told = 0;
        int formatted = 0;
        for (const QString& announcement : std::as_const(smAnnouncements)) {
            told += announcement.contains(qsl("This game sends formatted text")) ? 1 : 0;
            formatted += announcement.contains(qsl("announced formatted words")) ? 1 : 0;
        }
        QCOMPARE(told, 1);
        QCOMPARE(formatted, 1);
    }

    void test_theSettingsAreSavedWithTheProfile()
    {
        sendPacket(markdown(qsl("formatted words\n")));
        settle();
        QVERIFY(mpConsole->documentShown());
        const auto [xml, error] = savedProfileXml();
        QVERIFY2(!xml.isEmpty(), qPrintable(error));
        QVERIFY(xml.contains(qsl("pageLayout=\"yes\"")));
        QVERIFY(xml.contains(qsl("formattedTextSeen=\"yes\"")));
        mpHost->mFormattedTextSeen = false;
        mpHost->updateMainWindowView();
        settle();
        QVERIFY(!mpConsole->documentShown());
        const int told = linesContaining(qsl("This game sends formatted text"));
        QVERIFY(importProfileXml(xml));
        settle();
        QVERIFY(mpHost->mFormattedTextSeen);
        QVERIFY(mpConsole->documentShown());
        QCOMPARE(linesContaining(qsl("This game sends formatted text")), told);
    }

    void test_thePageLayoutTurnedOffIsSaved()
    {
        sendPacket(markdown(qsl("formatted words\n")));
        settle();
        mpHost->setPageLayoutEnabled(false);
        const auto [xml, error] = savedProfileXml();
        QVERIFY2(!xml.isEmpty(), qPrintable(error));
        QVERIFY(xml.contains(qsl("pageLayout=\"no\"")));
        mpHost->setPageLayoutEnabled(true);
        settle();
        QVERIFY(mpConsole->documentShown());
        QVERIFY(importProfileXml(xml));
        settle();
        QVERIFY(!mpHost->pageLayoutEnabled());
        QVERIFY(!mpConsole->documentShown());
    }

    void test_aProfileSavedBeforeThisStartsOnTheGrid()
    {
        const QString name = qsl("Test-MainWindowView-Older");
        auto removeIt = qScopeGuard([&]() {
            TestProfile::removeProfileDirectory(name);
        });
        Host* pHost = openSavedProfile(name, qsl("<Host enableMarkdown=\"yes\"></Host>"));
        QVERIFY(pHost);
        QVERIFY(pHost->pageLayoutEnabled());
        QVERIFY(!pHost->mFormattedTextSeen);
        QVERIFY(!pHost->mainConsoleView()->documentShown());
    }

    void test_aProfileThatHasSeenFormattedTextReopensOnThePage()
    {
        const QString name = qsl("Test-MainWindowView-Reopened");
        auto removeIt = qScopeGuard([&]() {
            TestProfile::removeProfileDirectory(name);
        });
        Host* pHost = openSavedProfile(name, qsl("<Host enableMarkdown=\"yes\" pageLayout=\"yes\" formattedTextSeen=\"yes\"></Host>"));
        QVERIFY(pHost);
        QVERIFY(pHost->mainConsoleView()->documentShown());
        QCOMPARE(linesContaining(pHost, qsl("This game sends formatted text")), 0);
    }

    void test_aProfileWithThePageLayoutOffReopensOnTheGrid()
    {
        const QString name = qsl("Test-MainWindowView-ReopenedOff");
        auto removeIt = qScopeGuard([&]() {
            TestProfile::removeProfileDirectory(name);
        });
        Host* pHost = openSavedProfile(name, qsl("<Host enableMarkdown=\"yes\" pageLayout=\"no\" formattedTextSeen=\"yes\"></Host>"));
        QVERIFY(pHost);
        QVERIFY(!pHost->mainConsoleView()->documentShown());
    }

    void test_theCheckboxShowsTheProfilesSetting()
    {
        {
            auto pDialog = openPreferences();
            QVERIFY(pDialog);
            auto* pBox = pDialog->findChild<QCheckBox*>(qsl("checkBox_pageLayout"));
            QVERIFY2(pBox, "no page layout checkbox");
            QVERIFY(pBox->isChecked());
            QVERIFY(pBox->isEnabled());
        }
        mpHost->setPageLayoutEnabled(false);
        auto pDialog = openPreferences();
        QVERIFY(pDialog);
        QVERIFY(!pDialog->findChild<QCheckBox*>(qsl("checkBox_pageLayout"))->isChecked());
    }

    void test_uncheckingItShowsTheGrid()
    {
        sendPacket(markdown(qsl("formatted words\n")));
        settle();
        QVERIFY(mpConsole->documentShown());
        auto pDialog = openPreferences();
        QVERIFY(pDialog);
        auto* pBox = pDialog->findChild<QCheckBox*>(qsl("checkBox_pageLayout"));
        QVERIFY(pBox);
        pBox->setChecked(false);
        settle();
        QVERIFY(!mpHost->pageLayoutEnabled());
        QVERIFY(!mpConsole->documentShown());
        pBox->setChecked(true);
        settle();
        QVERIFY(mpConsole->documentShown());
    }

    void test_itIsDisabledWhileMarkdownIsOff()
    {
        auto pDialog = openPreferences();
        QVERIFY(pDialog);
        auto* pBox = pDialog->findChild<QCheckBox*>(qsl("checkBox_pageLayout"));
        auto* pMarkdown = pDialog->findChild<QCheckBox*>(qsl("checkBox_enableMarkdown"));
        QVERIFY(pBox && pMarkdown);
        pMarkdown->setChecked(false);
        settle();
        QVERIFY(!pBox->isEnabled());
        pMarkdown->setChecked(true);
        settle();
        QVERIFY(pBox->isEnabled());
    }

    void test_eachProfileSwitchesForItself()
    {
        const QString otherName = qsl("Test-MainWindowView-Other");
        TestProfile::removeProfileDirectory(otherName);
        Host* pOther = TestProfile::create(otherName, mpLocalhost, QString::number(mpServer->serverPort()));
        QVERIFY(pOther);
        auto removeOther = qScopeGuard([&]() {
            TestProfile::removeProfileDirectory(otherName);
        });
        pOther->setPageLayoutEnabled(true);
        sendPacket(markdown(qsl("formatted words\n")));
        settle();
        QVERIFY(mpConsole->documentShown());
        QVERIFY(!pOther->mFormattedTextSeen);
        QVERIFY(!pOther->mainConsoleView()->documentShown());
    }
};

#include "MainWindowViewTest.moc"
MUDLET_GROUPED_TEST_MAIN(MainWindowViewTest)

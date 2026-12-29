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
 * Saving an alias whose pattern is plain text, which also runs for any command containing it,
 * offers to anchor it in the editor's notice; the pattern itself is only changed on that click.
 *
 * Run with: ctest -R EditorAliasAnchorNoticeTest -V
 */

#include <QAccessible>
#include <QLineEdit>
#include <QRegularExpression>
#include <QtTest/QtTest>

#include "AliasUnit.h"
#include "Host.h"
#include "HostDialogs.h"
#include "MudletApp.h"
#include "ProfileSessionTestHelper.h"
#include "TAlias.h"
#include "dlgAliasMainArea.h"
#include "dlgSystemMessageArea.h"
#include "dlgTriggerEditor.h"
#include "mudlet.h"

#include "GroupedTest.h"

class EditorAliasAnchorNoticeTest : public QObject
{
    Q_OBJECT

private:
    TestProfile::Session mSession;
    dlgTriggerEditor* mpEditor = nullptr;
    Host* mpHost = nullptr;
    const QString mProfileName = qsl("EditorAliasAnchorNotice-Test-Profile");
    bool mWasFirstLaunch = false;
    inline static QStringList smHeard;

    static void recordAccessibleEvent(QAccessibleEvent* pEvent)
    {
        if (pEvent->type() == QAccessible::Announcement) {
            smHeard << static_cast<QAccessibleAnnouncementEvent*>(pEvent)->message();
        }
    }

    void clickListening(const QString& link)
    {
        smHeard.clear();
        const bool wasActive = QAccessible::isActive();
        const QAccessible::UpdateHandler previousHandler = QAccessible::installUpdateHandler(recordAccessibleEvent);
        QAccessible::setActive(true);
        mpEditor->slot_clickedMessageBox(link);
        QCoreApplication::processEvents();
        QAccessible::installUpdateHandler(previousHandler);
        QAccessible::setActive(wasActive);
    }

    TAlias* currentAlias() const
    {
        if (!mpEditor->mpCurrentAliasItem) {
            return nullptr;
        }
        return mpHost->getAliasUnit()->getAlias(mpEditor->mpCurrentAliasItem->data(0, Qt::UserRole).toInt());
    }

    bool noticeShowing() const { return mpEditor->mpSystemMessageArea->isVisible(); }

    QString anchorLink() const
    {
        static const QRegularExpression link(qsl("href='(mudlet-anchor-alias:\\d+)'"));
        return link.match(mpEditor->systemMessage()).captured(1);
    }

    void saveNewAlias(const QString& pattern)
    {
        mpEditor->slot_showAliases();
        mpEditor->addAlias(false);
        QCoreApplication::processEvents();
        mpEditor->mpAliasMainArea->lineEdit_alias_pattern->setText(pattern);
        mpEditor->mpAliasMainArea->lineEdit_alias_command->setText(qsl("get gold from corpse"));
        mpEditor->slot_saveEdits();
        QCoreApplication::processEvents();
    }

private slots:
    void initTestCase()
    {
        if (TestProfile::Session::configCannotBeRedirected()) {
            QSKIP(TestProfile::Session::configCannotBeRedirectedReason());
        }

        QVERIFY2(mSession.start(mProfileName), qPrintable(mSession.why()));
        mpHost = mSession.host();

        // The placeholder case is about a returning player, whose editor is built on a later launch
        mWasFirstLaunch = MudletApp::firstLaunch();
        MudletApp::setFirstLaunch(false);
        mudlet::self()->slot_showTriggerDialog();
        QCoreApplication::processEvents();
        mpEditor = HostDialogs::of(mpHost).mpEditorDialog;
        QVERIFY2(mpEditor != nullptr, "Editor dialog should be created");
        mpEditor->show();
        QCoreApplication::processEvents();
    }

    void cleanupTestCase()
    {
        MudletApp::setFirstLaunch(mWasFirstLaunch);
        mpEditor = nullptr;
        mpHost = nullptr;
        mSession.stop();
    }

    void test_plainTextPatterns_data()
    {
        QTest::addColumn<QString>("pattern");
        QTest::addColumn<bool>("plain");

        QTest::newRow("word") << qsl("gg") << true;
        QTest::newRow("phrase") << qsl("get gold") << true;
        QTest::newRow("punctuation without meaning") << qsl("don't-stop!") << true;
        QTest::newRow("empty") << QString() << false;
        QTest::newRow("whitespace") << qsl("  ") << false;
        QTest::newRow("padded") << qsl("gg ") << false;
        QTest::newRow("anchored") << qsl("^gg$") << false;
        QTest::newRow("start anchor only") << qsl("^gg") << false;
        QTest::newRow("end anchor only") << qsl("gg$") << false;
        QTest::newRow("dot") << qsl("g.g") << false;
        QTest::newRow("capture") << qsl("heal (\\w+)") << false;
        QTest::newRow("alternation") << qsl("n|s") << false;
        QTest::newRow("class") << qsl("[ab]") << false;
        QTest::newRow("quantifier") << qsl("go{2}") << false;
        QTest::newRow("escape") << qsl("\\bgg\\b") << false;
        QTest::newRow("optional") << qsl("colou?r") << false;
        QTest::newRow("plus") << qsl("a+") << false;
        QTest::newRow("star") << qsl("a*") << false;
    }

    void test_plainTextPatterns()
    {
        QFETCH(QString, pattern);
        QFETCH(bool, plain);
        QCOMPARE(dlgTriggerEditor::aliasPatternIsPlainText(pattern), plain);
    }

    void test_placeholderExplainsAnchoring()
    {
        saveNewAlias(QString());
        QVERIFY2(mpEditor->mpAliasMainArea->lineEdit_alias_pattern->placeholderText().contains(qsl("^myalias$")),
                 qPrintable(qsl("the empty pattern box says \"%1\"").arg(mpEditor->mpAliasMainArea->lineEdit_alias_pattern->placeholderText())));
    }

    void test_plainPatternOffersToAnchorAndClickAnchors()
    {
        saveNewAlias(qsl("gg"));
        TAlias* pAlias = currentAlias();
        QVERIFY(pAlias);
        QCOMPARE(pAlias->getRegexCode(), qsl("gg"));
        QVERIFY2(noticeShowing(), "saving a plain-text alias pattern raised no notice");
        QVERIFY2(mpEditor->systemMessage().contains(qsl("Match only 'gg'")), qPrintable(mpEditor->systemMessage()));
        const QString link = anchorLink();
        QVERIFY2(!link.isEmpty(), qPrintable(qsl("the notice has no link to anchor the pattern: %1").arg(mpEditor->systemMessage())));

        clickListening(link);

        QCOMPARE(pAlias->getRegexCode(), qsl("^gg$"));
        QVERIFY2(smHeard.join(QChar('\n')).contains(qsl("^gg$")), qPrintable(qsl("the screen reader heard: %1").arg(smHeard.join(qsl(" | ")))));
        QCOMPARE(mpEditor->mpAliasMainArea->lineEdit_alias_pattern->text(), qsl("^gg$"));
        QVERIFY2(!noticeShowing(), qPrintable(qsl("a notice stayed up after anchoring: %1").arg(mpEditor->systemMessage())));

        mpEditor->slot_saveEdits();
        QCoreApplication::processEvents();
        QVERIFY2(!noticeShowing(), qPrintable(qsl("an anchored pattern still raised: %1").arg(mpEditor->systemMessage())));
    }

    void test_regexPatternRaisesNoNotice()
    {
        saveNewAlias(qsl("^heal(?: (\\w+))?$"));
        QVERIFY2(!noticeShowing(), qPrintable(qsl("a regex pattern raised: %1").arg(mpEditor->systemMessage())));
    }

    void test_editingAnExistingAliasToPlainTextOffersToAnchor()
    {
        saveNewAlias(qsl("^mm$"));
        QVERIFY(!noticeShowing());
        mpEditor->mpAliasMainArea->lineEdit_alias_pattern->setText(qsl("mm"));
        mpEditor->slot_saveEdits();
        QCoreApplication::processEvents();
        QVERIFY2(noticeShowing(), "editing an existing alias down to plain text raised no notice");
        QVERIFY(!anchorLink().isEmpty());
    }

    void test_linkClickedFromAnotherViewChangesNothing()
    {
        saveNewAlias(qsl("vv"));
        TAlias* pAlias = currentAlias();
        QVERIFY(pAlias);
        const QString link = anchorLink();
        QVERIFY(!link.isEmpty());

        mpEditor->slot_showTriggers();
        QCoreApplication::processEvents();
        mpEditor->slot_clickedMessageBox(link);
        QCoreApplication::processEvents();
        QCOMPARE(pAlias->getRegexCode(), qsl("vv"));
        QCOMPARE(mpEditor->mpAliasMainArea->lineEdit_alias_pattern->text(), qsl("vv"));
    }

    void test_savingWithoutBeingAskedRaisesNoNotice()
    {
        saveNewAlias(qsl("^qq$"));
        mpEditor->mpAliasMainArea->lineEdit_alias_pattern->setText(qsl("qq"));
        QVERIFY(mpEditor->saveOpenChanges());
        QCoreApplication::processEvents();
        QCOMPARE(currentAlias()->getRegexCode(), qsl("qq"));
        QVERIFY2(!noticeShowing(), qPrintable(qsl("a save the player did not ask for raised: %1").arg(mpEditor->systemMessage())));
    }

    void test_linkAfterEditingThePatternChangesNothing()
    {
        saveNewAlias(qsl("ee"));
        TAlias* pAlias = currentAlias();
        QVERIFY(pAlias);
        const QString link = anchorLink();
        QVERIFY(!link.isEmpty());

        mpEditor->mpAliasMainArea->lineEdit_alias_pattern->setText(qsl("go home"));
        mpEditor->slot_clickedMessageBox(link);
        QCoreApplication::processEvents();
        QCOMPARE(pAlias->getRegexCode(), qsl("ee"));
        QCOMPARE(mpEditor->mpAliasMainArea->lineEdit_alias_pattern->text(), qsl("go home"));
    }

    void test_refusedSaveIsNotAnnouncedAsDone()
    {
        saveNewAlias(qsl("zz"));
        TAlias* pAlias = currentAlias();
        QVERIFY(pAlias);
        const QString link = anchorLink();
        QVERIFY(!link.isEmpty());

        // The substitution would run the anchored alias again, so it is refused
        mpEditor->mpAliasMainArea->lineEdit_alias_command->setText(qsl("zz"));
        clickListening(link);
        QCOMPARE(pAlias->getCommand(), qsl("get gold from corpse"));
        QVERIFY2(mpEditor->mEditorCompileMessage.contains(qsl("infinite loop")), "the loop was not reported");
        QVERIFY2(!smHeard.join(QChar('\n')).contains(qsl("^zz$")), qPrintable(qsl("the screen reader heard: %1").arg(smHeard.join(qsl(" | ")))));
    }

    void test_refusedCommandRaisesNoNotice()
    {
        saveNewAlias(qsl("ll"));
        mpEditor->mpAliasMainArea->lineEdit_alias_command->setText(qsl("say ll"));
        mpEditor->slot_saveEdits();
        QCoreApplication::processEvents();
        QCOMPARE(currentAlias()->getCommand(), qsl("get gold from corpse"));
        QVERIFY2(mpEditor->mEditorCompileMessage.contains(qsl("infinite loop")), "the loop was not reported");
        QVERIFY2(!noticeShowing(), qPrintable(qsl("a save with an error to fix also raised: %1").arg(mpEditor->systemMessage())));
    }

    void test_linkForAnotherAliasChangesNothing()
    {
        saveNewAlias(qsl("kk"));
        const QString staleLink = anchorLink();
        QVERIFY(!staleLink.isEmpty());

        saveNewAlias(qsl("jj"));
        TAlias* pAlias = currentAlias();
        QVERIFY(pAlias);
        mpEditor->slot_clickedMessageBox(staleLink);
        QCoreApplication::processEvents();
        QCOMPARE(pAlias->getRegexCode(), qsl("jj"));
    }
};

#include "EditorAliasAnchorNoticeTest.moc"
MUDLET_GROUPED_TEST_MAIN(EditorAliasAnchorNoticeTest)

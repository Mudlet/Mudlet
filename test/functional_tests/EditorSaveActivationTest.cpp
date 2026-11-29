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
 * What saving in the script editor does to whether an item runs: an error
 * stops an item without switching it off, a new item runs only once saved,
 * and closing the window saves what was typed.
 */

#include <QLabel>
#include <QLineEdit>
#include <QRegularExpression>
#include <QTimeEdit>
#include <QtTest/QtTest>

#include "AliasUnit.h"
#include "Host.h"
#include "HostDialogs.h"
#include "ProfileSessionTestHelper.h"
#include "TAlias.h"
#include "TTimer.h"
#include "TTrigger.h"
#include "TimerUnit.h"
#include "TriggerUnit.h"
#include "dlgAliasMainArea.h"
#include "dlgSystemMessageArea.h"
#include "dlgTimersMainArea.h"
#include "dlgTriggerEditor.h"
#include "dlgTriggerPatternEdit.h"
#include "dlgTriggersMainArea.h"
#include "mudlet.h"

#include "GroupedTest.h"

class EditorSaveActivationTest : public QObject
{
    Q_OBJECT

private:
    TestProfile::Session mSession;
    dlgTriggerEditor* mpEditor = nullptr;
    Host* mpHost = nullptr;
    const QString mProfileName = qsl("EditorSaveActivation-Test-Profile");

    QString notice() const { return mpEditor->mpSystemMessageArea->isVisibleTo(mpEditor) ? mpEditor->systemMessage() : QString(); }

    void setCode(const QString& code) { mpEditor->mpSourceEditorEdbeeDocument->setText(code); }

    void save()
    {
        mpEditor->slot_saveEdits();
        QCoreApplication::processEvents();
    }

    int activeCount()
    {
        mpEditor->updateEditorItemCounts();
        static const QRegularExpression lastNumber(qsl("(\\d+)\\D*$"));
        const QRegularExpressionMatch match = lastNumber.match(mpEditor->mpLabel_statusCounts->text());
        return match.hasMatch() ? match.captured(1).toInt() : -1;
    }

    TTrigger* addTrigger(const QString& name, const QString& pattern)
    {
        mpEditor->slot_showTriggers();
        mpEditor->treeWidget_triggers->setCurrentItem(mpEditor->mpTriggerBaseItem);
        mpEditor->addTrigger(false);
        QCoreApplication::processEvents();
        QTreeWidgetItem* pItem = mpEditor->treeWidget_triggers->currentItem();
        TTrigger* pT = pItem ? mpHost->getTriggerUnit()->getTrigger(pItem->data(0, Qt::UserRole).toInt()) : nullptr;
        mpEditor->mpTriggersMainArea->lineEdit_trigger_name->setText(name);
        mpEditor->mTriggerPatternEdit.at(0)->singleLineTextEdit_pattern->setPlainText(pattern);
        return pT;
    }

    TAlias* addAlias(const QString& name, const QString& pattern)
    {
        mpEditor->slot_showAliases();
        mpEditor->treeWidget_aliases->setCurrentItem(mpEditor->mpAliasBaseItem);
        mpEditor->addAlias(false);
        QCoreApplication::processEvents();
        QTreeWidgetItem* pItem = mpEditor->treeWidget_aliases->currentItem();
        TAlias* pT = pItem ? mpHost->getAliasUnit()->getAlias(pItem->data(0, Qt::UserRole).toInt()) : nullptr;
        mpEditor->mpAliasMainArea->lineEdit_alias_name->setText(name);
        mpEditor->mpAliasMainArea->lineEdit_alias_pattern->setText(pattern);
        return pT;
    }

    TTimer* addTimer(const QString& name)
    {
        mpEditor->slot_showTimers();
        mpEditor->treeWidget_timers->setCurrentItem(mpEditor->mpTimerBaseItem);
        mpEditor->addTimer(false);
        QCoreApplication::processEvents();
        QTreeWidgetItem* pItem = mpEditor->treeWidget_timers->currentItem();
        TTimer* pT = pItem ? mpHost->getTimerUnit()->getTimer(pItem->data(0, Qt::UserRole).toInt()) : nullptr;
        mpEditor->mpTimersMainArea->lineEdit_timer_name->setText(name);
        return pT;
    }

private slots:
    void initTestCase()
    {
        if (TestProfile::Session::configCannotBeRedirected()) {
            QSKIP(TestProfile::Session::configCannotBeRedirectedReason());
        }

        QVERIFY2(mSession.start(mProfileName), qPrintable(mSession.why()));
        mpHost = mSession.host();

        mudlet::self()->slot_showEditorDialog();
        QCoreApplication::processEvents();
        mpEditor = HostDialogs::of(mpHost).mpEditorDialog;
        QVERIFY2(mpEditor != nullptr, "Editor dialog should be created");
        mpEditor->resize(1600, 800);
    }

    void cleanupTestCase()
    {
        mpEditor = nullptr;
        mpHost = nullptr;
        mSession.stop();
    }

    void init()
    {
        if (!mpEditor->isVisible()) {
            mpEditor->show();
            QCoreApplication::processEvents();
        }
    }

    void test_aTriggerAnErrorStoppedRunsAgainOnceFixed()
    {
        TTrigger* pT = addTrigger(qsl("qaThirstTrigger"), qsl("You are thirsty"));
        QVERIFY(pT);
        setCode(qsl("send(\"drink water\")"));
        save();
        QVERIFY2(pT->isActive(), "a trigger saved without errors should run");

        setCode(qsl("send(\"drink water\""));
        save();
        QVERIFY2(!pT->isActive(), "a trigger whose code does not compile cannot run");
        QVERIFY2(pT->shouldBeActive(), "the error switched the trigger off, so fixing it will not bring it back");

        setCode(qsl("send(\"drink water\")"));
        save();
        QVERIFY2(pT->isActive(), "the trigger stayed off after its error was fixed");
        QVERIFY2(notice().contains(qsl("qaThirstTrigger")) && notice().contains(qsl("works again")), qPrintable(qsl("the notice after the fix reads \"%1\"").arg(notice())));
    }

    void test_aTriggerSwitchedOffByThePlayerStaysOffWhenFixed()
    {
        TTrigger* pT = addTrigger(qsl("qaOffTrigger"), qsl("You are hungry"));
        QVERIFY(pT);
        setCode(qsl("send(\"eat bread\")"));
        save();
        mpEditor->slot_toggleItemOrGroupActiveFlag();
        QVERIFY2(!pT->shouldBeActive(), "the toggle did not switch the trigger off");

        setCode(qsl("send(\"eat bread\""));
        save();
        setCode(qsl("send(\"eat bread\")"));
        save();
        QVERIFY2(!pT->isActive() && !pT->shouldBeActive(), "fixing an error switched on a trigger the player had switched off");
        QVERIFY2(!notice().contains(qsl("works again")), "a trigger that stays off was said to work again");
    }

    void test_anAliasWithABadPatternRunsAgainOnceFixed()
    {
        TAlias* pT = addAlias(qsl("qaDrinkAlias"), qsl("^dr$"));
        QVERIFY(pT);
        setCode(qsl("send(\"drink water\")"));
        save();
        QVERIFY2(pT->isActive(), "an alias saved without errors should run");

        mpEditor->mpAliasMainArea->lineEdit_alias_pattern->setText(qsl("^dr($"));
        save();
        QVERIFY2(!pT->isActive(), "an alias whose pattern does not compile cannot run");
        QVERIFY2(pT->shouldBeActive(), "the error switched the alias off");

        mpEditor->mpAliasMainArea->lineEdit_alias_pattern->setText(qsl("^dr$"));
        save();
        QVERIFY2(pT->isActive(), "the alias stayed off after its pattern was fixed");
        QVERIFY2(notice().contains(qsl("works again")), qPrintable(qsl("the notice after the fix reads \"%1\"").arg(notice())));
    }

    void test_aTimerAnErrorStoppedRunsAgainOnceFixed()
    {
        TTimer* pT = addTimer(qsl("qaRepairedTimer"));
        QVERIFY(pT);
        mpEditor->mpTimersMainArea->timeEdit_timer_seconds->setTime(QTime(0, 0, 30));
        setCode(qsl("echo(\"tick\")"));
        save();
        mpEditor->slot_toggleItemOrGroupActiveFlag();
        QVERIFY2(pT->isActive(), "switching a saved timer on did not start it");

        setCode(qsl("echo(\"tick\""));
        save();
        QVERIFY2(!pT->isActive(), "a timer whose code does not compile cannot run");

        setCode(qsl("echo(\"tick\")"));
        save();
        QVERIFY2(pT->isActive(), "the timer stayed off after its error was fixed");
        QVERIFY2(notice().contains(qsl("works again")), qPrintable(qsl("the notice after the fix reads \"%1\"").arg(notice())));
    }

    // QTimeEdit reads a section into time() only once it loses focus or the text is complete
    void test_secondsBeingTypedAreSaved()
    {
        TTimer* pT = addTimer(qsl("qaTypedSecondsTimer"));
        QVERIFY(pT);
        QTimeEdit* pSeconds = mpEditor->mpTimersMainArea->timeEdit_timer_seconds;
        auto* pLineEdit = pSeconds->findChild<QLineEdit*>();
        QVERIFY2(pLineEdit, "the seconds box has no text field to type into");
        pLineEdit->setText(qsl("5"));
        QVERIFY2(pSeconds->time().second() != 5, "the box took the typed text in at once, so this case cannot show it being read on Save");

        save();
        QCOMPARE(pT->getTime(), QTime(0, 0, 5));
        QVERIFY2(pT->state(), qPrintable(qsl("the timer was saved with no time: %1").arg(pT->getError())));
    }

    void test_aNewTimersFirstSaveSaysHowToStartIt()
    {
        TTimer* pT = addTimer(qsl("qaFirstSaveTimer"));
        QVERIFY(pT);
        mpEditor->mpTimersMainArea->timeEdit_timer_seconds->setTime(QTime(0, 0, 10));
        save();
        QVERIFY2(!pT->shouldBeActive(), "a new timer switched itself on with its first save");
        QVERIFY2(notice().contains(mpEditor->mpAction_toggleActive->text()), qPrintable(qsl("the notice after a new timer's first save reads \"%1\", naming no button that starts it").arg(notice())));
    }

    void test_aNewAliasOffersToSaveRatherThanToSwitchOff()
    {
        const int activeBefore = [this] {
            mpEditor->slot_showAliases();
            return activeCount();
        }();
        TAlias* pT = addAlias(qsl("qaUnsavedAlias"), qsl("^qaunsaved$"));
        QVERIFY(pT);
        mpEditor->updateEditorActivateAction();
        QCOMPARE(mpEditor->mpAction_toggleActive->text(), mpEditor->tr("Save to switch on"));
        QCOMPARE(activeCount(), activeBefore);

        mpEditor->mpAction_toggleActive->trigger();
        QCoreApplication::processEvents();
        QVERIFY2(pT->isActive(), "the button did not save the new alias and switch it on");
        QCOMPARE(pT->getRegexCode(), qsl("^qaunsaved$"));
        QCOMPARE(mpEditor->mpAction_toggleActive->text(), mpEditor->tr("Deactivate"));
        QCOMPARE(activeCount(), activeBefore + 1);
    }

    void test_aBrokenAliasIsNotCountedAsActive()
    {
        TAlias* pT = addAlias(qsl("qaCountedAlias"), qsl("^qacounted$"));
        QVERIFY(pT);
        save();
        const int running = activeCount();
        mpEditor->mpAliasMainArea->lineEdit_alias_pattern->setText(qsl("^qacounted($"));
        save();
        QVERIFY2(pT->shouldBeActive(), "the error switched the alias off, so this case cannot show it counted as on");
        QCOMPARE(activeCount(), running - 1);
    }

    void test_closingTheWindowSavesTheOpenItem()
    {
        TAlias* pT = addAlias(qsl("qaClosedAlias"), qsl("^qaclosed$"));
        QVERIFY(pT);
        setCode(qsl("send(\"look\")"));
        mpEditor->close();
        QCoreApplication::processEvents();
        QVERIFY2(!mpEditor->isVisible(), "the editor did not close");
        QCOMPARE(pT->getRegexCode(), qsl("^qaclosed$"));
        QCOMPARE(pT->getScript(), qsl("send(\"look\")"));
        QVERIFY2(pT->isActive(), "closing the editor left the new alias not running");
    }
};

#include "EditorSaveActivationTest.moc"
MUDLET_GROUPED_TEST_MAIN(EditorSaveActivationTest)

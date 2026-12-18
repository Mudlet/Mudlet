/***************************************************************************
 *   Copyright (C) 2026 by Mudlet Developers                                  *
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
 * Input methods such as ibus send an empty QInputMethodEvent when the window
 * loses focus or is moved. That event must leave selected code alone, while a
 * real composition still replaces the selection and can still be cancelled.
 *
 * Run with: ctest -R EditorInputMethodSelectionTest -V
 */

#include <QtTest/QtTest>

#include "Host.h"
#include "HostDialogs.h"
#include "ProfileSessionTestHelper.h"
#include "dlgTriggerEditor.h"
#include "mudlet.h"

#include "edbee/texteditorcontroller.h"
#include "edbee/texteditorwidget.h"
#include "edbee/views/components/texteditorcomponent.h"
#include "edbee/views/textselection.h"

#include "GroupedTest.h"

class EditorInputMethodSelectionTest : public QObject
{
    Q_OBJECT

private:
    TestProfile::Session mSession;
    dlgTriggerEditor* mpEditor = nullptr;
    Host* mpHost = nullptr;
    const QString mProfileName = qsl("EditorInputMethodSelection-Test-Profile");
    const QString mCode = qsl("local a = 1\nlocal b = 2\n");

    edbee::TextEditorWidget* mpEdbee = nullptr;

    edbee::TextEditorController* controller() const { return mpEdbee->controller(); }
    QWidget* component() const { return mpEdbee->textEditorComponent(); }
    QString text() const { return controller()->textDocument()->text(); }

    void selectFirstLine()
    {
        controller()->textDocument()->setText(mCode);
        controller()->moveCaretAndAnchorToOffset(11, 0);
        QVERIFY(controller()->textSelection()->hasSelection());
    }

    void sendInputMethodEvent(const QString& preedit, const QString& commit)
    {
        QInputMethodEvent event(preedit, {});
        event.setCommitString(commit);
        QCoreApplication::sendEvent(component(), &event);
    }

private slots:
    void initTestCase()
    {
        if (TestProfile::Session::configCannotBeRedirected()) {
            QSKIP(TestProfile::Session::configCannotBeRedirectedReason());
        }

        QVERIFY2(mSession.start(mProfileName), qPrintable(mSession.why()));
        mpHost = mSession.host();

        mudlet::self()->slot_showTriggerDialog();
        QCoreApplication::processEvents();
        mpEditor = HostDialogs::of(mpHost).mpEditorDialog;
        QVERIFY2(mpEditor != nullptr, "Editor dialog should be created");
        mpEditor->slot_showScripts();
        mpEditor->slot_addNewItem();
        QCoreApplication::processEvents();
        mpEdbee = mpEditor->findChild<edbee::TextEditorWidget*>();
        QVERIFY2(mpEdbee != nullptr, "the editor has no code pane");
        QVERIFY2(controller() != nullptr, "the code pane has no controller to type into");
    }

    void cleanupTestCase()
    {
        mpEdbee = nullptr;
        mpEditor = nullptr;
        mpHost = nullptr;
        mSession.stop();
    }

    void test_emptyEventAndFocusOutKeepTheSelectedCode()
    {
        selectFirstLine();

        sendInputMethodEvent(QString(), QString());
        QFocusEvent focusOut(QEvent::FocusOut, Qt::ActiveWindowFocusReason);
        QCoreApplication::sendEvent(component(), &focusOut);

        QCOMPARE(text(), mCode);
        QVERIFY2(controller()->textSelection()->hasSelection(), "the selection was collapsed by an event that carried no text");
    }

    void test_compositionReplacesTheSelection()
    {
        selectFirstLine();

        sendInputMethodEvent(qsl("a"), QString());
        QCOMPARE(text(), qsl("a\nlocal b = 2\n"));
        sendInputMethodEvent(QString(), qsl("á"));

        QCOMPARE(text(), qsl("á\nlocal b = 2\n"));
    }

    void test_cancelledCompositionLeavesNoPreeditText()
    {
        controller()->textDocument()->setText(mCode);
        controller()->moveCaretToOffset(0, false);

        sendInputMethodEvent(qsl("a"), QString());
        QCOMPARE(text(), qsl("a") + mCode);
        sendInputMethodEvent(QString(), QString());

        QCOMPARE(text(), mCode);
    }

    // edbee does not end a composition on a click, so the input method may still think it is open
    void test_clickDuringCompositionThenSelectionSurvivesAnEmptyEvent()
    {
        controller()->textDocument()->setText(mCode);
        controller()->moveCaretToOffset(mCode.length(), false);
        sendInputMethodEvent(qsl("a"), QString());
        QTest::mouseClick(component(), Qt::LeftButton, Qt::NoModifier, QPoint(2, 2));
        selectFirstLine();

        sendInputMethodEvent(QString(), QString());

        QCOMPARE(text(), mCode);
    }
};

#include "EditorInputMethodSelectionTest.moc"
MUDLET_GROUPED_TEST_MAIN(EditorInputMethodSelectionTest)

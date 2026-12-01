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
 * The editor worked from the keyboard alone, as a screen reader user works it: the
 * sidebar walked with the arrows, Tab from the sidebar down to the code in every
 * view, Ctrl+Tab between the parts of each form, and a name on every stop.
 *
 * Run with: ctest -R EditorKeyboardFocusTest -V
 */

#include <QAccessible>
#include <QApplication>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QScrollArea>
#include <QToolButton>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QtTest/QtTest>

#include "ChipRow.h"
#include "Host.h"
#include "HostDialogs.h"
#include "ProfileSessionTestHelper.h"
#include "ScriptUnit.h"
#include "SidebarToggle.h"
#include "TConsole.h"
#include "TScript.h"
#include "dlgActionMainArea.h"
#include "dlgAliasMainArea.h"
#include "dlgKeysMainArea.h"
#include "dlgScriptsMainArea.h"
#include "dlgSourceEditorArea.h"
#include "dlgSystemMessageArea.h"
#include "dlgTimersMainArea.h"
#include "dlgTriggerEditor.h"
#include "dlgTriggerPatternEdit.h"
#include "dlgTriggersMainArea.h"
#include "dlgVarsMainArea.h"
#include "mudlet.h"

#include "GroupedTest.h"

// The Folders view shows the form of the type it opened, so it has no EditorViewType of its own
enum class Section { Triggers, Aliases, Scripts, Timers, Keys, Buttons, Variables, Folders };
Q_DECLARE_METATYPE(Section)

class EditorKeyboardFocusTest : public QObject
{
    Q_OBJECT

private:
    // The section shortcuts are on the Control key, which Qt calls Meta on macOS
#if defined(Q_OS_MACOS)
    static constexpr Qt::KeyboardModifier scmSectionModifier = Qt::MetaModifier;
    static constexpr Qt::Modifier scmSectionKey = Qt::META;
#else
    static constexpr Qt::KeyboardModifier scmSectionModifier = Qt::ControlModifier;
    static constexpr Qt::Modifier scmSectionKey = Qt::CTRL;
#endif
    TestProfile::Session mSession;
    dlgTriggerEditor* mpEditor = nullptr;
    Host* mpHost = nullptr;
    const QStringList mScriptEvents{qsl("sysConnectionEvent"), qsl("MyEvent")};
    // A string, which the code pane edits; a table's value is not typed there
    const QString mVariableName = qsl("keyboardFocusVariable");

    void settle() { QCoreApplication::processEvents(); }

    QListWidget* sidebar() const { return mpEditor->mpListWidget_editorSidebar; }
    QWidget* codeEditor() const { return mpEditor->mpSourceEditorEdbee->textEditorComponent(); }
    uiDesign::ChipRow* chipRow() const { return mpEditor->mpChipRow_scriptEvents; }
    QToolButton* addEventButton() const { return chipRow()->findChild<QToolButton*>(qsl("editorChipAdd")); }

    static QString describe(QWidget* pWidget)
    {
        if (!pWidget) {
            return qsl("(nothing)");
        }
        const QString kind = pWidget->objectName().isEmpty() ? QString::fromLatin1(pWidget->metaObject()->className()) : pWidget->objectName();
        const QString name = accessibleNameOf(pWidget);
        return name.isEmpty() ? kind : qsl("%1 \"%2\"").arg(kind, name);
    }

    static QString describe(const QList<QWidget*>& widgets)
    {
        QStringList words;
        for (QWidget* pWidget : widgets) {
            words << describe(pWidget);
        }
        return words.join(qsl(" -> "));
    }

    // What a screen reader is given, which is not always QWidget::accessibleName(): a buddy label names a field too
    static QString accessibleNameOf(QWidget* pWidget)
    {
        // Qt names a combo box after its current text on Unix and macOS only; on Windows the name is its own or that
        // of a label beside it, so that is the rule held to on every platform
        if (qobject_cast<QComboBox*>(pWidget)) {
            if (!pWidget->accessibleName().isEmpty() || !pWidget->parentWidget()) {
                return pWidget->accessibleName();
            }
            for (QObject* pSibling : pWidget->parentWidget()->children()) {
                auto* pLabel = qobject_cast<QLabel*>(pSibling);
                if (pLabel && pLabel->buddy() == pWidget) {
                    return pLabel->text();
                }
            }
            return QString();
        }
        QAccessibleInterface* pInterface = pWidget ? QAccessible::queryAccessibleInterface(pWidget) : nullptr;
        return pInterface ? pInterface->text(QAccessible::Name) : QString();
    }

    // Mapped to the window: the controls sit a different number of layouts deep
    QRect onWindow(const QWidget* pWidget) const { return QRect(pWidget->mapTo(mpEditor, QPoint(0, 0)), pWidget->size()); }

    // Down the form line by line, and along each line
    static bool readsBefore(const QRect& earlier, const QRect& later)
    {
        const bool sameLine = earlier.top() < later.bottom() && later.top() < earlier.bottom();
        return sameLine ? earlier.left() < later.left() : earlier.top() < later.top();
    }

    // The code keeps Tab to indent, and so does a plain text field that does not hand Tab on
    bool keepsTab(QWidget* pWidget) const
    {
        const auto* pText = qobject_cast<QPlainTextEdit*>(pWidget);
        return pWidget == codeEditor() || (pText && !pText->tabChangesFocus());
    }

    // Ends where Tab stays, rather than typing a tab into the item
    QList<QWidget*> tabWalkFrom(QWidget* pStart)
    {
        pStart->setFocus(Qt::TabFocusReason);
        settle();
        QList<QWidget*> walk;
        for (int step = 0; step < 80; ++step) {
            QWidget* pAt = QApplication::focusWidget();
            if (!pAt || walk.contains(pAt)) {
                break;
            }
            walk << pAt;
            if (keepsTab(pAt)) {
                break;
            }
            QTest::keyClick(pAt, Qt::Key_Tab);
            settle();
        }
        return walk;
    }

    QList<QWidget*> backTabWalk(QWidget* pStart, QWidget* pUntil)
    {
        pStart->setFocus(Qt::BacktabFocusReason);
        settle();
        QList<QWidget*> walk;
        for (int step = 0; step < 80; ++step) {
            QWidget* pAt = QApplication::focusWidget();
            if (!pAt || walk.contains(pAt)) {
                break;
            }
            walk << pAt;
            if (pAt == pUntil) {
                break;
            }
            QTest::keyClick(pAt, Qt::Key_Backtab, Qt::ShiftModifier);
            settle();
        }
        return walk;
    }

    // Until the keyboard comes back to where it started
    QList<QWidget*> sectionCycleFrom(QWidget* pStart, const bool backwards)
    {
        pStart->setFocus(Qt::OtherFocusReason);
        settle();
        const Qt::KeyboardModifiers modifiers = backwards ? (scmSectionModifier | Qt::ShiftModifier) : scmSectionModifier;
        QList<QWidget*> cycle{pStart};
        for (int step = 0; step < 10; ++step) {
            QWidget* pAt = QApplication::focusWidget();
            QTest::keyClick(pAt ? pAt : static_cast<QWidget*>(mpEditor), backwards ? Qt::Key_Backtab : Qt::Key_Tab, modifiers);
            settle();
            QWidget* pNow = QApplication::focusWidget();
            if (!pNow || pNow == pStart || cycle.contains(pNow)) {
                break;
            }
            cycle << pNow;
        }
        return cycle;
    }

    QWidget* formOf(const Section section) const
    {
        switch (section) {
        case Section::Triggers:
        case Section::Folders:
            return mpEditor->mpTriggersMainArea;
        case Section::Aliases:
            return mpEditor->mpAliasMainArea;
        case Section::Scripts:
            return mpEditor->mpScriptsMainArea;
        case Section::Timers:
            return mpEditor->mpTimersMainArea;
        case Section::Keys:
            return mpEditor->mpKeysMainArea;
        case Section::Buttons:
            return mpEditor->mpActionsMainArea;
        case Section::Variables:
            return mpEditor->mpVarsMainArea;
        }
        return nullptr;
    }

    QWidget* nameFieldOf(const Section section) const
    {
        switch (section) {
        case Section::Triggers:
        case Section::Folders:
            return mpEditor->mpTriggersMainArea->lineEdit_trigger_name;
        case Section::Aliases:
            return mpEditor->mpAliasMainArea->lineEdit_alias_name;
        case Section::Scripts:
            return mpEditor->mpScriptsMainArea->lineEdit_script_name;
        case Section::Timers:
            return mpEditor->mpTimersMainArea->lineEdit_timer_name;
        case Section::Keys:
            return mpEditor->mpKeysMainArea->lineEdit_key_name;
        case Section::Buttons:
            return mpEditor->mpActionsMainArea->lineEdit_action_name;
        case Section::Variables:
            return mpEditor->mpVarsMainArea->lineEdit_var_name;
        }
        return nullptr;
    }

    QTreeWidget* treeOf(const Section section) const
    {
        switch (section) {
        case Section::Triggers:
            return mpEditor->treeWidget_triggers;
        case Section::Aliases:
            return mpEditor->treeWidget_aliases;
        case Section::Scripts:
            return mpEditor->treeWidget_scripts;
        case Section::Timers:
            return mpEditor->treeWidget_timers;
        case Section::Keys:
            return mpEditor->treeWidget_keys;
        case Section::Buttons:
            return mpEditor->treeWidget_actions;
        case Section::Variables:
            return mpEditor->treeWidget_variables;
        case Section::Folders:
            return mpEditor->mpFolderTree;
        }
        return nullptr;
    }

    EditorViewType viewOf(const Section section) const
    {
        switch (section) {
        case Section::Triggers:
        case Section::Folders:
            return EditorViewType::cmTriggerView;
        case Section::Aliases:
            return EditorViewType::cmAliasView;
        case Section::Scripts:
            return EditorViewType::cmScriptView;
        case Section::Timers:
            return EditorViewType::cmTimerView;
        case Section::Keys:
            return EditorViewType::cmKeysView;
        case Section::Buttons:
            return EditorViewType::cmActionView;
        case Section::Variables:
            return EditorViewType::cmVarsView;
        }
        return EditorViewType::cmUnknownView;
    }

    void show(const Section section)
    {
        if (section != Section::Folders && mpEditor->mFolderViewActive) {
            mpEditor->leaveFolderView();
        }
        switch (section) {
        case Section::Triggers:
            mpEditor->slot_showTriggers();
            break;
        case Section::Aliases:
            mpEditor->slot_showAliases();
            break;
        case Section::Scripts:
            mpEditor->slot_showScripts();
            break;
        case Section::Timers:
            mpEditor->slot_showTimers();
            break;
        case Section::Keys:
            mpEditor->slot_showKeys();
            break;
        case Section::Buttons:
            mpEditor->slot_showActions();
            break;
        case Section::Variables:
            mpEditor->slot_showVariables();
            if (QTreeWidgetItem* pRoot = mpEditor->treeWidget_variables->topLevelItem(0)) {
                for (int i = 0; i < pRoot->childCount(); ++i) {
                    if (pRoot->child(i)->text(0) == mVariableName) {
                        mpEditor->treeWidget_variables->setCurrentItem(pRoot->child(i));
                        mpEditor->slot_variableSelected(pRoot->child(i));
                        break;
                    }
                }
            }
            break;
        case Section::Folders:
            mpEditor->slot_showTriggers();
            mpEditor->slot_showFolders();
            break;
        }
        settle();
    }

    // The part of the form each Ctrl+Tab lands on, from the tree round to the code
    QList<QWidget*> sectionStopsOf(const Section section) const
    {
        QList<QWidget*> stops{treeOf(section), nameFieldOf(section)};
        if (section == Section::Triggers || section == Section::Folders) {
            stops << mpEditor->mTriggerPatternEdit.at(0)->singleLineTextEdit_pattern;
        } else if (section == Section::Scripts) {
            stops << chipRow()->chipAt(0);
        }
        stops << codeEditor();
        return stops;
    }

    static void addSections()
    {
        QTest::addColumn<Section>("section");
        QTest::newRow("Triggers") << Section::Triggers;
        QTest::newRow("Aliases") << Section::Aliases;
        QTest::newRow("Scripts") << Section::Scripts;
        QTest::newRow("Timers") << Section::Timers;
        QTest::newRow("Keys") << Section::Keys;
        QTest::newRow("Buttons") << Section::Buttons;
        QTest::newRow("Variables") << Section::Variables;
        QTest::newRow("Folders") << Section::Folders;
    }

    QListWidgetItem* sidebarRowCalled(const QString& text) const
    {
        const QList<QListWidgetItem*> found = sidebar()->findItems(text, Qt::MatchExactly);
        return found.isEmpty() ? nullptr : found.first();
    }

    // The focus events a screen reader is sent from one view. Qt calls an installed handler in place of the
    // platform's, but only while accessibility is active.
    class FocusRecorder
    {
    public:
        struct Heard
        {
            QString name;
            bool focused = false;
        };

        explicit FocusRecorder(QObject* pView)
        : mWasActive(QAccessible::isActive())
        , mpPrevious(QAccessible::installUpdateHandler(record))
        {
            watched() = pView;
            heard().clear();
            QAccessible::setActive(true);
        }
        ~FocusRecorder()
        {
            QAccessible::installUpdateHandler(mpPrevious);
            QAccessible::setActive(mWasActive);
            watched() = nullptr;
        }
        static QList<Heard>& heard()
        {
            static QList<Heard> events;
            return events;
        }

    private:
        static QObject*& watched()
        {
            static QObject* pView = nullptr;
            return pView;
        }
        // Resolved on arrival, as a platform does, since the row the event resolves to is what can be wrong
        static void record(QAccessibleEvent* pEvent)
        {
            if (pEvent->type() != QAccessible::Focus || pEvent->object() != watched()) {
                return;
            }
            QAccessibleInterface* pInterface = pEvent->accessibleInterface();
            heard().append({pInterface ? pInterface->text(QAccessible::Name) : QString(), pInterface && pInterface->state().focused});
        }
        const bool mWasActive;
        const QAccessible::UpdateHandler mpPrevious;
    };

    // The name QAccessibleTableCell gives a row
    static QString spokenNameOf(const QModelIndex& index)
    {
        const QString name = index.data(Qt::AccessibleTextRole).toString();
        return name.isEmpty() ? index.data(Qt::DisplayRole).toString() : name;
    }

    // Empty when the focus event after the key resolves to the row the key landed on, and that row is focused
    QString misheardAfter(QAbstractItemView* pView, const Qt::Key key)
    {
        FocusRecorder::heard().clear();
        QTest::keyClick(pView, key);
        settle();
        const QString keyName = QKeySequence(key).toString(QKeySequence::PortableText);
        const QString expected = spokenNameOf(pView->currentIndex());
        if (FocusRecorder::heard().isEmpty()) {
            return qsl("%1 onto \"%2\" sent no focus event").arg(keyName, expected);
        }
        const FocusRecorder::Heard& heard = FocusRecorder::heard().constLast();
        if (heard.name == expected && heard.focused) {
            return QString();
        }
        return qsl("%1 onto \"%2\" was sent as \"%3\"%4").arg(keyName, expected, heard.name, heard.focused ? QString() : qsl(", not focused"));
    }

    // End, then Up row by row back to the top
    QStringList misheardUpTheSidebar()
    {
        QStringList misheard;
        if (const QString miss = misheardAfter(sidebar(), Qt::Key_End); !miss.isEmpty()) {
            misheard << miss;
        }
        for (int step = 0; sidebar()->currentRow() > 0 && step < sidebar()->count(); ++step) {
            if (const QString miss = misheardAfter(sidebar(), Qt::Key_Up); !miss.isEmpty()) {
                misheard << miss;
            }
        }
        return misheard;
    }

    // The deepest last row of an expanded folder
    static QTreeWidgetItem* lastRowOf(QTreeWidgetItem* pItem)
    {
        while (pItem->childCount() > 0) {
            pItem = pItem->child(pItem->childCount() - 1);
        }
        return pItem;
    }

private slots:
    void initTestCase()
    {
        if (TestProfile::Session::configCannotBeRedirected()) {
            QSKIP(TestProfile::Session::configCannotBeRedirectedReason());
        }
        QVERIFY2(mSession.start(qsl("EditorKeyboardFocus-Test-Profile")), qPrintable(mSession.why()));
        mpHost = mSession.host();
        mudlet::self()->slot_showScriptDialog();
        settle();
        mpEditor = HostDialogs::of(mpHost).mpEditorDialog;
        QVERIFY2(mpEditor, "the editor did not open");
        // Wide enough for the sidebar's names, so its toggle is enabled and takes the keyboard
        mpEditor->resize(1300, 900);
        mpEditor->show();
        mpEditor->activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(mpEditor));

        // One item in every view, so each shows its form
        mpEditor->slot_showTriggers();
        mpEditor->addTrigger(false);
        mpEditor->slot_showAliases();
        mpEditor->addAlias(false);
        mpEditor->slot_showTimers();
        mpEditor->addTimer(false);
        mpEditor->slot_showKeys();
        mpEditor->addKey(false);
        mpEditor->slot_showActions();
        mpEditor->addAction(false);
        mpEditor->slot_showScripts();
        mpEditor->addScript(false);
        settle();
        QTreeWidgetItem* pScriptItem = mpEditor->mpCurrentScriptItem;
        QVERIFY2(pScriptItem, "the new script is not the one shown");
        TScript* pScript = mpHost->getScriptUnit()->getScript(pScriptItem->data(0, Qt::UserRole).toInt());
        QVERIFY(pScript);
        pScript->setEventHandlerList(mScriptEvents);
        mpEditor->slot_scriptsSelected(pScriptItem);
        QVERIFY2(mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("%1 = \"north\"").arg(mVariableName)), "the variable the Variables view shows could not be made");
        mpEditor->repopulateVars();
        mpHost->setFolderViewInEditor(true);
        settle();
    }

    void cleanup()
    {
        if (mpEditor && mpEditor->mFolderViewActive) {
            mpEditor->leaveFolderView();
            mpEditor->slot_showTriggers();
            settle();
        }
    }

    void cleanupTestCase()
    {
        mpEditor = nullptr;
        mpHost = nullptr;
        mSession.stop();
    }

    void test_arrowingTheSidebarKeepsTheKeyboardOnIt()
    {
        show(Section::Triggers);
        QListWidgetItem* pTriggers = sidebarRowCalled(dlgTriggerEditor::tr("Triggers"));
        QVERIFY(pTriggers);
        QCOMPARE(sidebar()->currentItem(), pTriggers);
        sidebar()->setFocus(Qt::TabFocusReason);
        settle();
        QCOMPARE(QApplication::focusWidget(), static_cast<QWidget*>(sidebar()));

        const QList<QPair<EditorViewType, QTreeWidget*>> walk{{EditorViewType::cmAliasView, mpEditor->treeWidget_aliases},
                                                              {EditorViewType::cmScriptView, mpEditor->treeWidget_scripts},
                                                              {EditorViewType::cmTimerView, mpEditor->treeWidget_timers},
                                                              {EditorViewType::cmKeysView, mpEditor->treeWidget_keys},
                                                              {EditorViewType::cmActionView, mpEditor->treeWidget_actions},
                                                              {EditorViewType::cmVarsView, mpEditor->treeWidget_variables}};
        for (const auto& [view, pTree] : walk) {
            QTest::keyClick(sidebar(), Qt::Key_Down);
            settle();
            QVERIFY2(QApplication::focusWidget() == sidebar(),
                     qPrintable(qsl("Down onto the %1 row left the keyboard on %2").arg(sidebar()->currentItem()->text(), describe(QApplication::focusWidget()))));
            QVERIFY2(mpEditor->mCurrentView == view && !mpEditor->mFolderViewActive && pTree->isVisible(),
                     qPrintable(qsl("Down onto the %1 row did not open that view").arg(sidebar()->currentItem()->text())));
        }

        QTest::keyClick(sidebar(), Qt::Key_Down);
        settle();
        QCOMPARE(sidebar()->currentItem(), mpEditor->mpSidebarItem_folders);
        QVERIFY2(QApplication::focusWidget() == sidebar(), qPrintable(qsl("Down onto the Folders row left the keyboard on %1").arg(describe(QApplication::focusWidget()))));
        QVERIFY2(mpEditor->mFolderViewActive && mpEditor->mpFolderTree->isVisible(), "Down onto the Folders row did not open the Folders view");

        // Past the separator the rows run once-off actions, which arrowing must not set off
        const bool errorsShowing = mpEditor->mpErrorConsole->isVisible();
        for (const QString& row : {dlgTriggerEditor::tr("Errors"), dlgTriggerEditor::tr("Statistics"), dlgTriggerEditor::tr("Debug")}) {
            QTest::keyClick(sidebar(), Qt::Key_Down);
            settle();
            QVERIFY2(sidebar()->currentItem() == sidebarRowCalled(row), qPrintable(qsl("Down did not reach the %1 row").arg(row)));
            QVERIFY2(QApplication::focusWidget() == sidebar(), qPrintable(qsl("Down onto the %1 row moved the keyboard to %2").arg(row, describe(QApplication::focusWidget()))));
            QVERIFY2(mpEditor->mpErrorConsole->isVisible() == errorsShowing, qPrintable(qsl("arrowing onto the %1 row ran an action").arg(row)));
            QVERIFY2(mpEditor->mFolderViewActive, qPrintable(qsl("arrowing onto the %1 row left the Folders view").arg(row)));
        }

        QTest::keyClick(sidebar(), Qt::Key_Home);
        settle();
        QCOMPARE(sidebar()->currentItem(), pTriggers);
        QVERIFY2(QApplication::focusWidget() == sidebar(), qPrintable(qsl("Home back to the Triggers row moved the keyboard to %1").arg(describe(QApplication::focusWidget()))));
        QVERIFY2(mpEditor->mCurrentView == EditorViewType::cmTriggerView && !mpEditor->mFolderViewActive, "Home back to the Triggers row did not open the triggers");
    }

    void test_activatingAnActionRowFromTheKeyboardStillRunsIt()
    {
        show(Section::Triggers);
        QListWidgetItem* pErrors = sidebarRowCalled(dlgTriggerEditor::tr("Errors"));
        QVERIFY(pErrors);
        sidebar()->setFocus(Qt::TabFocusReason);
        sidebar()->setCurrentItem(pErrors);
        settle();
        const bool errorsShowing = mpEditor->mpErrorConsole->isVisible();

        // On a Mac Qt's item views take Return to edit a row, and Command+O activates it
#if defined(Q_OS_MACOS)
        QTest::keyClick(sidebar(), Qt::Key_O, Qt::ControlModifier);
#else
        QTest::keyClick(sidebar(), Qt::Key_Return);
#endif
        settle();
        const bool afterActivation = mpEditor->mpErrorConsole->isVisible();
        mpEditor->mpErrorConsole->setVisible(errorsShowing);
        settle();
        QVERIFY2(afterActivation != errorsShowing, "activating the Errors row from the keyboard did not show or hide the errors");
        QVERIFY2(sidebar()->currentItem() == sidebarRowCalled(dlgTriggerEditor::tr("Triggers")), "the sidebar stayed on the Errors row once it had run");
        QVERIFY2(QApplication::focusWidget() == sidebar(), qPrintable(qsl("activating the Errors row moved the keyboard to %1").arg(describe(QApplication::focusWidget()))));
    }

    void test_aClickOnASidebarRowGivesTheKeyboardToItsTree()
    {
        show(Section::Triggers);
        sidebar()->setFocus(Qt::TabFocusReason);
        settle();
        QListWidgetItem* pAliases = sidebarRowCalled(dlgTriggerEditor::tr("Aliases"));
        QVERIFY(pAliases);

        QTest::mouseClick(sidebar()->viewport(), Qt::LeftButton, Qt::NoModifier, sidebar()->visualItemRect(pAliases).center());
        settle();
        QCOMPARE(mpEditor->mCurrentView, EditorViewType::cmAliasView);
        QVERIFY2(QApplication::focusWidget() == mpEditor->treeWidget_aliases,
                 qPrintable(qsl("a click on the Aliases row left the keyboard on %1 rather than the aliases").arg(describe(QApplication::focusWidget()))));

        // The press is over, so arrowing afterwards is the keyboard again
        sidebar()->setFocus(Qt::TabFocusReason);
        settle();
        QTest::keyClick(sidebar(), Qt::Key_Down);
        settle();
        QCOMPARE(mpEditor->mCurrentView, EditorViewType::cmScriptView);
        QVERIFY2(QApplication::focusWidget() == sidebar(), qPrintable(qsl("Down after a click moved the keyboard to %1").arg(describe(QApplication::focusWidget()))));
    }

    void test_tabRunsFromTheSidebarToTheCode_data() { addSections(); }
    void test_tabRunsFromTheSidebarToTheCode()
    {
        QFETCH(Section, section);
        show(section);
        QTreeWidget* pTree = treeOf(section);
        QWidget* pForm = formOf(section);
        QVERIFY2(pTree->isVisible() && pForm->isVisible(), "the view is not showing its tree and form");

        if (section == Section::Variables) {
            QVERIFY2(mpEditor->treeWidget_variables->currentItem() && mpEditor->treeWidget_variables->currentItem()->text(0) == mVariableName, "the string variable is not the one shown");
        }

        const QList<QWidget*> walk = tabWalkFrom(sidebar());
        qInfo().noquote() << qsl("  Tab from the sidebar: %1").arg(describe(walk));
        QVERIFY2(!walk.isEmpty(), "the sidebar did not take the keyboard");

        // A button's stylesheet keeps Tab to indent, as the code does, so in Buttons the walk ends there
        QWidget* pLast = section == Section::Buttons ? static_cast<QWidget*>(mpEditor->mpActionsMainArea->plainTextEdit_action_css) : codeEditor();
        QVERIFY2(walk.last() == pLast, qPrintable(qsl("Tab from the sidebar ended on %1, not on %2").arg(describe(walk.last()), describe(pLast))));
        QList<QWidget*> head{sidebar(), mpEditor->mpToggle_editorSidebar, mpEditor->comboBox_searchTerms};
        if (section == Section::Variables) {
            head << mpEditor->checkBox_displayAllVariables;
        }
        head << pTree;
        QVERIFY2(walk.mid(0, head.size()) == head, qPrintable(qsl("the walk should open with %1").arg(describe(head))));

        QWidget* pNotice = mpEditor->mpSystemMessageArea->notificationAreaMessageBox;
        QWidget* pCompileNote = mpEditor->mpWidget_editorCompileNote;
        QList<QWidget*> formStops;
        bool pastTheForm = false;
        const QList<QWidget*> body = walk.last() == codeEditor() ? walk.mid(head.size(), walk.size() - head.size() - 1) : walk.mid(head.size());
        for (QWidget* pStop : body) {
            QVERIFY2(pStop->isVisible(), qPrintable(qsl("%1 is a stop while hidden").arg(describe(pStop))));
            QVERIFY2(!qobject_cast<QScrollArea*>(pStop), qPrintable(qsl("%1 is a stop, and holds nothing to type into").arg(describe(pStop))));
            if (pStop == pNotice) {
                QVERIFY2(formStops.isEmpty(), "the notice over the form is reached after some of the form");
                continue;
            }
            // On the heading between the form and the code
            if (pStop == pCompileNote) {
                pastTheForm = true;
                continue;
            }
            QVERIFY2(!pastTheForm, qPrintable(qsl("%1 is reached after the note on the code's heading").arg(describe(pStop))));
            QVERIFY2(pForm->isAncestorOf(pStop), qPrintable(qsl("%1 is a stop between the tree and the code, and is not on the form").arg(describe(pStop))));
            formStops << pStop;
        }
        QVERIFY2(!formStops.isEmpty() && formStops.first() == nameFieldOf(section), qPrintable(qsl("the form should start at its name: %1").arg(describe(formStops))));

        for (int i = 1; i < formStops.size(); ++i) {
            QVERIFY2(readsBefore(onWindow(formStops.at(i - 1)), onWindow(formStops.at(i))),
                     qPrintable(qsl("%1 at %2,%3 is reached before %4 at %5,%6, which comes first on the form")
                                        .arg(describe(formStops.at(i - 1)))
                                        .arg(onWindow(formStops.at(i - 1)).left())
                                        .arg(onWindow(formStops.at(i - 1)).top())
                                        .arg(describe(formStops.at(i)))
                                        .arg(onWindow(formStops.at(i)).left())
                                        .arg(onWindow(formStops.at(i)).top())));
        }

        // Qt's inner parts, such as a spin box's line edit, hand the keyboard to the control around them
        for (QWidget* pWidget : pForm->findChildren<QWidget*>()) {
            if (pWidget->isVisible() && pWidget->isEnabled() && (pWidget->focusPolicy() & Qt::TabFocus) && !pWidget->focusProxy() && !qobject_cast<QScrollArea*>(pWidget)) {
                QVERIFY2(walk.contains(pWidget), qPrintable(qsl("%1 is on the form and Tab never reaches it").arg(describe(pWidget))));
            }
        }

        // The way back is the same road: Shift+Tab from the last stop that hands Tab on
        QList<QWidget*> expectedBack;
        for (QWidget* pStop : walk) {
            if (!keepsTab(pStop)) {
                expectedBack.prepend(pStop);
            }
        }
        const QList<QWidget*> back = backTabWalk(expectedBack.first(), sidebar());
        QVERIFY2(back == expectedBack, qPrintable(qsl("Shift+Tab back to the sidebar runs %1").arg(describe(back))));

        QStringList unnamed;
        for (QWidget* pStop : walk) {
            if (accessibleNameOf(pStop).isEmpty()) {
                unnamed << describe(pStop);
            }
        }
        QVERIFY2(unnamed.isEmpty(), qPrintable(qsl("no name for a screen reader on %1").arg(unnamed.join(qsl(", ")))));
        QCOMPARE(accessibleNameOf(codeEditor()), mpEditor->codeHeaderTitleFor(viewOf(section)));
        QCOMPARE(accessibleNameOf(codeEditor()), mpEditor->mpLabel_editorCodeHeaderTitle->text());
    }

    void test_ctrlTabVisitsEveryPartOfTheForm_data() { addSections(); }
    void test_ctrlTabVisitsEveryPartOfTheForm()
    {
        QFETCH(Section, section);
        show(section);
        const QList<QWidget*> parts = sectionStopsOf(section);
        QVERIFY2(!parts.contains(nullptr), "a part of the form this walks is missing");

        const QList<QWidget*> forwards = sectionCycleFrom(treeOf(section), false);
        qInfo().noquote() << qsl("  Ctrl+Tab from the tree: %1").arg(describe(forwards));
        QVERIFY2(forwards == parts, qPrintable(qsl("Ctrl+Tab should run %1").arg(describe(parts))));

        QList<QWidget*> backwardParts{parts.first()};
        for (int i = parts.size() - 1; i > 0; --i) {
            backwardParts << parts.at(i);
        }
        const QList<QWidget*> backwards = sectionCycleFrom(treeOf(section), true);
        qInfo().noquote() << qsl("  Ctrl+Shift+Tab from the tree: %1").arg(describe(backwards));
        QVERIFY2(backwards == backwardParts, qPrintable(qsl("Ctrl+Shift+Tab should run %1").arg(describe(backwardParts))));
    }

    void test_ctrlTabReachesTheAddButtonOfAScriptWithNoEvents()
    {
        show(Section::Scripts);
        chipRow()->setItems({});
        settle();
        auto restore = qScopeGuard([this]() {
            chipRow()->setItems(mScriptEvents);
            settle();
        });

        QWidget* pName = mpEditor->mpScriptsMainArea->lineEdit_script_name;
        pName->setFocus(Qt::OtherFocusReason);
        settle();
        QTest::keyClick(pName, Qt::Key_Tab, scmSectionModifier);
        settle();
        QVERIFY2(QApplication::focusWidget() == addEventButton(), qPrintable(qsl("Ctrl+Tab from the name of a script with no events landed on %1").arg(describe(QApplication::focusWidget()))));
        QTest::keyClick(addEventButton(), Qt::Key_Tab, scmSectionModifier);
        settle();
        QCOMPARE(QApplication::focusWidget(), codeEditor());
        QTest::keyClick(codeEditor(), Qt::Key_Backtab, scmSectionModifier | Qt::ShiftModifier);
        settle();
        QCOMPARE(QApplication::focusWidget(), static_cast<QWidget*>(addEventButton()));
    }

    void test_theEventsStayAfterTheNameWhenOneIsAdded()
    {
        show(Section::Scripts);
        auto restore = qScopeGuard([this]() {
            chipRow()->setItems(mScriptEvents);
            settle();
        });

        chipRow()->beginAdd();
        settle();
        auto* pField = chipRow()->findChild<QLineEdit*>(qsl("editorChipEditor"));
        QVERIFY(pField && pField->isVisible());
        pField->setText(qsl("AddedEvent"));
        QTest::keyClick(pField, Qt::Key_Return);
        settle();
        QTest::keyClick(pField, Qt::Key_Escape);
        settle();
        QCOMPARE(chipRow()->count(), mScriptEvents.size() + 1);

        const QList<QWidget*> walk = tabWalkFrom(sidebar());
        qInfo().noquote() << qsl("  Tab from the sidebar with an event added: %1").arg(describe(walk));
        QList<QWidget*> expected{mpEditor->mpScriptsMainArea->lineEdit_script_name};
        for (int i = 0; i < chipRow()->count(); ++i) {
            expected << chipRow()->chipAt(i);
        }
        expected << addEventButton() << codeEditor();
        const int name = walk.indexOf(expected.first());
        QVERIFY2(name > 0 && walk.mid(name) == expected, qPrintable(qsl("the walk should end %1").arg(describe(expected))));
    }

    void test_triggerTabSkipsThePatternListAndEndsInTheCode()
    {
        show(Section::Triggers);
        mpEditor->slot_addPattern();
        settle();
        auto restore = qScopeGuard([this]() {
            mpEditor->showPatternItems(1);
            settle();
        });
        QVERIFY(mpEditor->mVisiblePatternCount >= 2);

        const QList<QWidget*> walk = tabWalkFrom(sidebar());
        qInfo().noquote() << qsl("  Tab from the sidebar with two patterns: %1").arg(describe(walk));
        // Anywhere in the window's round, not only on the way down: Shift+Tab off the sidebar reaches the far end
        QList<QWidget*> round;
        QWidget* pAt = sidebar();
        do {
            if ((pAt->focusPolicy() & Qt::TabFocus) && pAt->isVisibleTo(mpEditor) && pAt->isEnabled()) {
                round << pAt;
            }
            pAt = pAt->nextInFocusChain();
        } while (pAt && pAt != sidebar() && round.size() < 400);
        QVERIFY2(!round.contains(mpEditor->mpScrollArea), "the pattern list's scroll area is a stop of its own");
        const int secondPattern = walk.indexOf(mpEditor->mTriggerPatternEdit.at(1)->singleLineTextEdit_pattern);
        const int addPattern = walk.indexOf(mpEditor->mpButton_addPattern);
        QVERIFY2(secondPattern > walk.indexOf(mpEditor->mTriggerPatternEdit.at(0)->singleLineTextEdit_pattern), "the second pattern is not reached after the first");
        QVERIFY2(addPattern > secondPattern, "Add pattern is not reached after the patterns");
        // A new trigger has not compiled, so the note on the code's heading can be between them
        QList<QWidget*> toTheCode = walk.mid(addPattern + 1);
        toTheCode.removeAll(mpEditor->mpWidget_editorCompileNote.data());
        QVERIFY2(toTheCode == QList<QWidget*>{codeEditor()}, qPrintable(qsl("after Add pattern the walk runs %1 rather than into the code").arg(describe(toTheCode))));
        QCOMPARE(accessibleNameOf(mpEditor->mTriggerPatternEdit.at(1)->singleLineTextEdit_pattern), dlgTriggerEditor::tr("Pattern %1").arg(2));
    }

    void test_theStylesheetSaysHowToLeaveIt()
    {
        show(Section::Buttons);
        QWidget* pStylesheet = mpEditor->mpActionsMainArea->plainTextEdit_action_css;
        QAccessibleInterface* pInterface = QAccessible::queryAccessibleInterface(pStylesheet);
        QVERIFY(pInterface);
        const QString description = pInterface->text(QAccessible::Description);
        QVERIFY2(description.contains(QKeySequence(scmSectionKey | Qt::Key_Tab).toString(QKeySequence::NativeText)), "the description does not name the key to the next part");
        QVERIFY2(description.contains(QKeySequence(scmSectionKey | Qt::SHIFT | Qt::Key_Tab).toString(QKeySequence::NativeText)), "the description does not name the key to the previous part");

        pStylesheet->setFocus(Qt::OtherFocusReason);
        settle();
        QTest::keyClick(pStylesheet, Qt::Key_Tab, scmSectionModifier);
        settle();
        QCOMPARE(QApplication::focusWidget(), codeEditor());
    }

    void test_theCodeSaysHowToLeaveIt()
    {
        show(Section::Scripts);
        QAccessibleInterface* pInterface = QAccessible::queryAccessibleInterface(codeEditor());
        QVERIFY(pInterface);
        const QString description = pInterface->text(QAccessible::Description);
        qInfo().noquote() << qsl("  the code is described as: %1").arg(description);
        QVERIFY2(description.contains(QKeySequence(scmSectionKey | Qt::Key_Tab).toString(QKeySequence::NativeText)), "the description does not name the key to the next part");
        QVERIFY2(description.contains(QKeySequence(scmSectionKey | Qt::SHIFT | Qt::Key_Tab).toString(QKeySequence::NativeText)), "the description does not name the key to the previous part");

        // And Tab still indents there
        codeEditor()->setFocus(Qt::OtherFocusReason);
        settle();
        QTest::keyClick(codeEditor(), Qt::Key_Tab);
        settle();
        QCOMPARE(QApplication::focusWidget(), codeEditor());
    }

    // The sidebar most players have, as the Folders view is off by default
    void test_aScreenReaderIsSentEverySidebarRowWithoutTheFoldersView()
    {
        show(Section::Triggers);
        mpHost->setFolderViewInEditor(false);
        settle();
        auto restore = qScopeGuard([this]() {
            mpHost->setFolderViewInEditor(true);
            settle();
        });
        QVERIFY2(!mpEditor->mpSidebarItem_folders->listWidget(), "the Folders row is still in the sidebar with the Folders view off");
        for (int row = 0; row < sidebar()->count(); ++row) {
            QVERIFY2(!sidebar()->item(row)->isHidden(), qPrintable(qsl("the sidebar's row %1, \"%2\", is hidden").arg(QString::number(row), sidebar()->item(row)->text())));
        }

        const FocusRecorder recorder(sidebar());
        sidebar()->setFocus(Qt::TabFocusReason);
        settle();
        QCOMPARE(QApplication::focusWidget(), static_cast<QWidget*>(sidebar()));
        const QStringList misheard = misheardUpTheSidebar();
        QCOMPARE(sidebar()->currentRow(), 0);
        QVERIFY2(misheard.isEmpty(), qPrintable(misheard.join(qsl("; "))));

        // Turned back on with accessibility active: the rows after the Folders row move down one, and each is still sent as itself
        mpHost->setFolderViewInEditor(true);
        settle();
        QCOMPARE(mpEditor->mpSidebarItem_folders->listWidget(), sidebar());
        const QStringList misheardWithFolders = misheardUpTheSidebar();
        QCOMPARE(sidebar()->currentRow(), 0);
        QVERIFY2(misheardWithFolders.isEmpty(), qPrintable(misheardWithFolders.join(qsl("; "))));
        QVERIFY2(QApplication::focusWidget() == sidebar(), qPrintable(qsl("arrowing up the sidebar moved the keyboard to %1").arg(describe(QApplication::focusWidget()))));
    }

    void test_aScreenReaderIsSentTheRowsBelowACollapsedFolder()
    {
        show(Section::Scripts);
        QTreeWidget* pTree = mpEditor->treeWidget_scripts;
        // The script with events that the other cases find on show
        QTreeWidgetItem* pWasCurrent = pTree->currentItem();
        QVERIFY(pWasCurrent);
        auto restore = qScopeGuard([this, pTree, pWasCurrent]() {
            pTree->setCurrentItem(pWasCurrent);
            mpEditor->slot_scriptsSelected(pWasCurrent);
            settle();
        });
        pTree->expandAll();
        settle();

        // A folder with three rows after its children, which a collapse moves up into the children's places
        static constexpr int scmRowsChecked = 3;
        QTreeWidgetItem* pFolder = nullptr;
        QTreeWidgetItem* pLastChecked = nullptr;
        for (QTreeWidgetItemIterator it(pTree); *it && !pFolder; ++it) {
            if (!(*it)->parent() || (*it)->childCount() == 0) {
                continue;
            }
            QTreeWidgetItem* pBelow = lastRowOf(*it);
            int rows = 0;
            while (rows < scmRowsChecked && (pBelow = pTree->itemBelow(pBelow))) {
                ++rows;
            }
            if (rows == scmRowsChecked) {
                pFolder = *it;
                pLastChecked = pBelow;
            }
        }
        QVERIFY2(pFolder, "the scripts have no folder with rows below it to collapse");

        pTree->setFocus(Qt::TabFocusReason);
        settle();
        QCOMPARE(QApplication::focusWidget(), static_cast<QWidget*>(pTree));
        const FocusRecorder recorder(pTree);
        // Down over the rows and back caches an accessible interface for each, which a collapse leaves stale
        QTest::keyClick(pTree, Qt::Key_Home);
        settle();
        for (int step = 0; pTree->currentItem() != pLastChecked && step < 500; ++step) {
            QTest::keyClick(pTree, Qt::Key_Down);
            settle();
        }
        QCOMPARE(pTree->currentItem(), pLastChecked);
        for (int step = 0; pTree->currentItem() != pFolder && step < 500; ++step) {
            QTest::keyClick(pTree, Qt::Key_Up);
            settle();
        }
        QCOMPARE(pTree->currentItem(), pFolder);

        QTest::keyClick(pTree, Qt::Key_Left);
        settle();
        QVERIFY2(!pFolder->isExpanded(), qPrintable(qsl("Left did not collapse \"%1\"").arg(pFolder->text(0))));
        QStringList misheard;
        for (int step = 0; step < scmRowsChecked; ++step) {
            if (const QString miss = misheardAfter(pTree, Qt::Key_Down); !miss.isEmpty()) {
                misheard << miss;
            }
        }
        QVERIFY2(misheard.isEmpty(), qPrintable(qsl("below the collapsed \"%1\": %2").arg(pFolder->text(0), misheard.join(qsl("; ")))));
    }
};

#include "EditorKeyboardFocusTest.moc"
MUDLET_GROUPED_TEST_MAIN(EditorKeyboardFocusTest)

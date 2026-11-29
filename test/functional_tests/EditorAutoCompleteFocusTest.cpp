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
 * EditorAutoCompleteFocusHandler, and through it the two editors that show a
 * completion list: the script editor's own widget and the preview in the
 * preferences dialog.
 *
 * The navigation keys are delivered through the popup's own QWindow, which is
 * the only way to exercise the real path. While a Qt::Popup is open,
 * QWidgetWindow::handleKeyEvent() hands every key to that popup, and
 * QApplication::notify() then passes an *ignored* key on to the ignored
 * widget's parent - which for edbee's suggestion list is the popup QMenu
 * itself, because edbee parents the list to the menu. So a navigation key the
 * list cannot act on comes back up to the menu the routing filter is installed
 * on, and routing it to the list again is a loop.
 *
 * Reaching the end of a test is most of what the navigation cases assert: the
 * loop ends the process with a stack overflow rather than a failed comparison.
 *
 * QTest::keyClick() on the popup's windowHandle() is what exercises that path.
 * QApplication::sendEvent() straight to a widget skips popup routing
 * altogether, so a test built on it passes whether or not the bug is there.
 *
 * Run with: ctest -R EditorAutoCompleteFocusTest -V
 */

#include <QAccessible>
#include <QAction>
#include <QFocusEvent>
#include <QLineEdit>
#include <QListWidget>
#include <QTemporaryDir>
#include <QVBoxLayout>
#include <QtTest/QtTest>
#include <chrono>

#include "EditorAutoCompleteFocusHandler.h"
#include "PortableModeTestHelper.h"
#include "dlgProfilePreferences.h"
#include "dlgSourceEditorArea.h"
#include "mudlet.h"

#include "edbee/edbee.h"
#include "edbee/models/textautocompleteprovider.h"
#include "edbee/models/textdocument.h"
#include "edbee/models/texteditorconfig.h"
#include "edbee/texteditorwidget.h"
#include "edbee/views/components/texteditorautocompletecomponent.h"
#include "edbee/views/components/texteditorcomponent.h"

#include "GroupedTest.h"

using namespace std::chrono_literals;

// Before Qt 6.10, QAccessible::setActive() left the platform inactive, so with no screen
// reader isActive() stays false and the handler rightly announces nothing
#if QT_VERSION < QT_VERSION_CHECK(6, 10, 0)
#define SKIP_UNLESS_ACCESSIBILITY_ACTIVE()                                                                                                                                                             \
    if (!QAccessible::isActive()) {                                                                                                                                                                    \
        QSKIP("before Qt 6.10, QAccessible::setActive(true) does not make isActive() true without a screen reader");                                                                                   \
    }
#else
#define SKIP_UNLESS_ACCESSIBILITY_ACTIVE()
#endif

class EditorAutoCompleteFocusTest : public QObject
{
    Q_OBJECT

private:
    // Counts the FocusOut events that got through to the editor, i.e. the ones
    // the handler did not consume. Qt runs event filters in reverse order of
    // installation, so a probe installed before the handler sees only what the
    // handler passed on - which is exactly what the handler's FocusOut
    // narrowing has to be judged on.
    class FocusOutProbe : public QObject
    {
    public:
        int count = 0;

    protected:
        bool eventFilter(QObject* pWatched, QEvent* pEvent) override
        {
            Q_UNUSED(pWatched)
            if (pEvent->type() == QEvent::FocusOut) {
                ++count;
            }
            return false;
        }
    };

    // Records the objects that QAccessible::Focus events name - what a screen
    // reader follows, as opposed to where Qt's keyboard focus is
    class FocusEventRecorder
    {
    public:
        FocusEventRecorder()
        : mWasActive(QAccessible::isActive())
        {
            smObjects.clear();
            mPreviousHandler = QAccessible::installUpdateHandler(&record);
            QAccessible::setActive(true);
        }
        ~FocusEventRecorder()
        {
            QAccessible::installUpdateHandler(mPreviousHandler);
            QAccessible::setActive(mWasActive);
        }
        QObject* last() const { return smObjects.isEmpty() ? nullptr : smObjects.constLast(); }
        QList<QObject*> since(qsizetype index) const { return smObjects.mid(index); }
        qsizetype count() const { return smObjects.size(); }

    private:
        static void record(QAccessibleEvent* pEvent)
        {
            if (pEvent->type() == QAccessible::Focus) {
                smObjects.append(pEvent->object());
            }
        }

        inline static QList<QObject*> smObjects;
        QAccessible::UpdateHandler mPreviousHandler = nullptr;
        bool mWasActive = false;
    };

    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;

    dlgSourceEditorArea* mpArea = nullptr;
    edbee::TextEditorWidget* mpEditor = nullptr;
    edbee::TextEditorComponent* mpEditorComponent = nullptr;
    QListWidget* mpList = nullptr;
    QWidget* mpMenu = nullptr;

    // A second editor, with the probe installed before the handler, for the
    // cases that need to see which FocusOuts the handler consumes
    edbee::TextEditorWidget* mpProbeEditor = nullptr;
    edbee::TextEditorComponent* mpProbeComponent = nullptr;
    FocusOutProbe mProbe;
    EditorAutoCompleteFocusHandler* mpProbeHandler = nullptr;

    dlgProfilePreferences* mpPreferences = nullptr;
    edbee::TextEditorWidget* mpPreviewEditor = nullptr;

    // A prefix no Lua function can collide with, so the popup's rows are
    // exactly the ones planted below. Three of the words match it, one does.
    static QString manyWordPrefix() { return qsl("qazauto"); }
    static QString oneWordPrefix() { return qsl("qazautoo"); }

    static bool popupIsOpen() { return QApplication::activePopupWidget() != nullptr; }

    void plantWords()
    {
        auto* provider = new edbee::StringTextAutoCompleteProvider();
        provider->add(qsl("qazautoone"), 3, qsl("qazautoone()"));
        provider->add(qsl("qazautotwo"), 3, qsl("qazautotwo()"));
        provider->add(qsl("qazautothree"), 3, qsl("qazautothree()"));
        provider->add(qsl("wsxbase"), 3, qsl("wsxbase()"));
        provider->add(qsl("wsxbaseextra"), 3, qsl("wsxbaseextra()"));
        edbee::Edbee::instance()->autoCompleteProviderList()->giveProvider(provider);
    }

    void closePopup()
    {
        if (auto* popup = QApplication::activePopupWidget()) {
            popup->close();
        }
        QTest::qWait(10ms);
    }

    // Types a prefix, which is what makes edbee refill the list and pop the
    // menu up. Reports rather than QVERIFYing, so the calling test can say
    // what state it got instead of leaving the rest of the case to measure
    // nothing.
    bool openPopupOn(edbee::TextEditorWidget* pEditor, edbee::TextEditorComponent* pComponent, const QString& prefix, int expectedRows)
    {
        closePopup();
        // The preferences dialog and the probe editor each have a window of
        // their own and either can hold the activation, but the keyboard can
        // only be given in the active one - and every case below is about
        // where the focus goes, so each takes its own window back first.
        if (auto* window = pEditor->window()) {
            window->activateWindow();
            window->raise();
        }
        pEditor->textDocument()->setText(QString());
        QTest::qWait(10ms);
        pComponent->setFocus();
        QTest::qWait(10ms);
        // edbee suppresses the popup after an Escape until it sees a key typed on an empty word
        QTest::keyClick(pComponent, Qt::Key_Space);
        pEditor->textDocument()->setText(QString());
        QTest::keyClicks(pComponent, prefix);

        if (!QTest::qWaitFor(&popupIsOpen, 2s)) {
            return false;
        }
        auto* list = pEditor->autoCompleteComponent()->listWidget();
        if (QApplication::activePopupWidget() != list->parentWidget()) {
            return false;
        }
        return list->count() == expectedRows;
    }

    bool openPopupFor(const QString& prefix, int expectedRows) { return openPopupOn(mpEditor, mpEditorComponent, prefix, expectedRows); }

    // The popup's own window, so Qt's popup routing is what delivers the key.
    // Reports rather than QVERIFYing: a popup that is not there would leave
    // the rest of the case measuring nothing.
    bool pressInPopup(Qt::Key key, Qt::KeyboardModifiers modifiers = Qt::NoModifier)
    {
        auto* popup = QApplication::activePopupWidget();
        if (!popup || !popup->isVisible()) {
            return false;
        }
        auto* window = popup->windowHandle();
        if (!window) {
            return false;
        }
        if (modifiers == Qt::NoModifier) {
            QTest::keyClick(window, key);
        } else {
            // keyClick() would press the modifier on its own first, which closes the popup
            QTest::simulateEvent(window, true, key, modifiers, QString(), false);
            QTest::simulateEvent(window, false, key, modifiers, QString(), false);
        }
        QTest::qWait(10ms);
        return true;
    }

    // The list the editor holds the keyboard for, which is the whole point of
    // the change: a suggestion popup must not take the keyboard away from the
    // text being edited.
    bool focusStayedWithEditor() const { return QApplication::focusWidget() == mpEditorComponent; }

    // The state a navigation key the list cannot act on should leave behind:
    // the current row unmoved, the popup still up, the editor still holding
    // the keyboard.
    bool endsWhereItStarted(int expectedRow) const { return mpList->currentRow() == expectedRow && mpMenu->isVisible() && focusStayedWithEditor(); }

    static edbee::TextEditorWidget* makeEditor()
    {
        auto* editor = new edbee::TextEditorWidget();
        editor->config()->setAutocompleteAutoShow(true);
        editor->config()->setAutocompleteMinimalCharacters(3);
        editor->resize(640, 400);
        editor->show();
        return editor;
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

        // The mudlet constructor is what primes the edbee singleton with the
        // Lua grammar and the Mudlet theme, so it has to run before an editor
        // can be built.
        mudlet::start();
        mudlet::self()->setupConfig();
        mudlet::self()->init();
        plantWords();

        mpArea = new dlgSourceEditorArea(nullptr);
        mpEditor = mpArea->edbeeEditorWidget;
        QVERIFY(mpEditor);
        mpEditorComponent = mpEditor->textEditorComponent();
        QVERIFY(mpEditorComponent);
        mpList = mpEditor->autoCompleteComponent()->listWidget();
        QVERIFY(mpList);
        // edbee parents the list to the menu, which is what makes an ignored
        // key travel from one to the other
        mpMenu = mpList->parentWidget();
        QVERIFY(mpMenu);

        mpEditor->config()->setAutocompleteAutoShow(true);
        mpArea->resize(640, 400);
        mpArea->show();
        QTRY_VERIFY(mpArea->isVisible());
        QTest::qWait(100ms);

        // The probe goes on before the handler, so it only ever sees the
        // FocusOuts the handler let through
        mpProbeEditor = makeEditor();
        QVERIFY(mpProbeEditor);
        mpProbeComponent = mpProbeEditor->textEditorComponent();
        QVERIFY(mpProbeComponent);
        mpProbeComponent->installEventFilter(&mProbe);
        mpProbeHandler = new EditorAutoCompleteFocusHandler(mpProbeEditor, mpProbeEditor);
        QVERIFY(mpProbeHandler);
        QTest::qWait(100ms);

        // No profile: the constructor only stores the Host, so the preview
        // editor is there to be inspected without one.
        mpPreferences = new dlgProfilePreferences(nullptr, nullptr);
        QVERIFY(mpPreferences);
        mpPreviewEditor = mpPreferences->findChild<edbee::TextEditorWidget*>(qsl("edbeePreviewWidget"));
        QVERIFY2(mpPreviewEditor, "the preferences dialog has no edbeePreviewWidget");
        QTest::qWait(100ms);
    }

    void cleanupTestCase()
    {
        closePopup();
        delete mpPreferences;
        mpPreferences = nullptr;
        delete mpArea;
        mpArea = nullptr;
        if (mudlet::self()) {
            delete mudlet::self();
        }
        mSavedXdg.isNull() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", mSavedXdg);
    }

    void cleanup() { closePopup(); }

    // edbee makes row 0 current every time it refills the list, so this is the
    // state a user is in the moment a prefix with more than one match has been
    // typed - no deliberate navigation needed to reach it.
    void test_upOnTheFirstSuggestion()
    {
        QVERIFY2(openPopupFor(manyWordPrefix(), 3), "the autocomplete popup never came up with the three planted suggestions");
        QCOMPARE(mpList->currentRow(), 0);
        QVERIFY2(focusStayedWithEditor(), "the popup took the keyboard focus off the editor before any key was pressed");

        QVERIFY2(pressInPopup(Qt::Key_Up), "the popup was not there to take the Up key");
        QVERIFY2(endsWhereItStarted(0), "Up on the first suggestion moved the selection, closed the popup or moved the focus");
    }

    void test_downOnTheLastSuggestion()
    {
        QVERIFY2(openPopupFor(manyWordPrefix(), 3), "the autocomplete popup never came up with the three planted suggestions");

        // walk to the end the way a user would, so the key under test is the
        // one that cannot move any further
        for (int i = 0, last = mpList->count() - 1; i < last; ++i) {
            QVERIFY2(pressInPopup(Qt::Key_Down), "the popup stopped taking Down keys before the last suggestion");
        }
        QCOMPARE(mpList->currentRow(), mpList->count() - 1);

        QVERIFY2(pressInPopup(Qt::Key_Down), "the popup was not there to take the second Down key");
        QVERIFY2(endsWhereItStarted(mpList->count() - 1), "Down on the last suggestion moved the selection, closed the popup or moved the focus");
    }

    void test_anArrowKeyWithOnlyOneSuggestion()
    {
        QVERIFY2(openPopupFor(oneWordPrefix(), 1), "the autocomplete popup never came up with the single planted suggestion");
        QCOMPARE(mpList->currentRow(), 0);

        QVERIFY2(pressInPopup(Qt::Key_Down), "the popup was not there to take the Down key");
        QVERIFY2(endsWhereItStarted(0), "Down on a one-suggestion list moved the selection, closed the popup or moved the focus");
    }

    void test_pageUpOnTheFirstSuggestion()
    {
        QVERIFY2(openPopupFor(manyWordPrefix(), 3), "the autocomplete popup never came up with the three planted suggestions");
        QCOMPARE(mpList->currentRow(), 0);

        QVERIFY2(pressInPopup(Qt::Key_PageUp), "the popup was not there to take the PageUp key");
        QVERIFY2(endsWhereItStarted(0), "PageUp on the first suggestion moved the selection, closed the popup or moved the focus");
    }

    // The counterpart to the four cases above: a key the list *can* act on
    // still reaches it. Dropping every key that comes back up from the list
    // would pass those four and leave the popup unnavigable.
    void test_navigationStillMovesTheSelection()
    {
        QVERIFY2(openPopupFor(manyWordPrefix(), 3), "the autocomplete popup never came up with the three planted suggestions");

        QVERIFY2(pressInPopup(Qt::Key_Down), "the popup was not there to take the first Down key");
        QCOMPARE(mpList->currentRow(), 1);
        QVERIFY2(focusStayedWithEditor(), "navigating the list moved the keyboard focus off the editor");

        QVERIFY2(pressInPopup(Qt::Key_Up), "the popup was not there to take the Up key");
        QCOMPARE(mpList->currentRow(), 0);
        QVERIFY2(focusStayedWithEditor(), "navigating the list moved the keyboard focus off the editor");
    }

    // The reason the routing exists: with the popup up, ordinary typing still
    // reaches the editor and the popup keeps tracking the word.
    void test_typingReachesTheEditorWhileThePopupIsOpen()
    {
        QVERIFY2(openPopupFor(manyWordPrefix(), 3), "the autocomplete popup never came up with the three planted suggestions");

        QVERIFY2(pressInPopup(Qt::Key_Down), "the popup was not there to take the Down key");
        QCOMPARE(mpList->currentRow(), 1);

        // a letter, delivered the way Qt delivers it while a popup is open
        auto* window = QApplication::activePopupWidget()->windowHandle();
        QVERIFY(window);
        QTest::keyClick(window, 't');
        QTest::qWait(10ms);

        QCOMPARE(mpEditor->textDocument()->text(), qsl("%1t").arg(manyWordPrefix()));
        QVERIFY2(QApplication::activePopupWidget() == mpMenu, "typing a letter closed the popup instead of narrowing it");
        QVERIFY2(focusStayedWithEditor(), "typing a letter moved the keyboard focus off the editor");
    }

    // The list announces each suggestion as the accessibility focus, so closing
    // the popup has to announce the editor again: Qt gives the keyboard back to
    // it silently, and a screen reader is otherwise left on a suggestion in a
    // window that is gone.
    void test_acceptingASuggestionGivesTheScreenReaderTheEditorBack()
    {
        FocusEventRecorder recorder;
        SKIP_UNLESS_ACCESSIBILITY_ACTIVE();
        QVERIFY2(openPopupFor(manyWordPrefix(), 3), "the autocomplete popup never came up with the three planted suggestions");
        QVERIFY2(recorder.last() == mpList, "the suggestion list did not announce its current row, so there is nothing for the editor to take back");
        QVERIFY(mpList->currentItem());
        const QString suggestion = mpList->currentItem()->text();

        QVERIFY2(pressInPopup(Qt::Key_Tab), "the popup was not there to take the Tab key");
        QVERIFY2(!popupIsOpen(), "Tab did not accept the suggestion");
        QCOMPARE(mpEditor->textDocument()->text(), suggestion);
        QVERIFY2(recorder.last() == mpEditorComponent, "accepting a suggestion left the screen reader on the closed suggestion list");
    }

    // Accepting a word that is itself a prefix of others reopens the popup at once;
    // announcing the editor in between would be cut off by the next suggestion
    void test_acceptingIntoAReopenedPopupDoesNotAnnounceTheEditor()
    {
        FocusEventRecorder recorder;
        SKIP_UNLESS_ACCESSIBILITY_ACTIVE();
        QVERIFY2(openPopupFor(qsl("wsx"), 2), "the autocomplete popup never came up with the two planted wsx suggestions");
        while (mpList->currentItem() && mpList->currentItem()->text() != qsl("wsxbase") && mpList->currentRow() < mpList->count() - 1) {
            QVERIFY(pressInPopup(Qt::Key_Down));
        }
        QVERIFY(mpList->currentItem());
        QCOMPARE(mpList->currentItem()->text(), qsl("wsxbase"));
        const qsizetype before = recorder.count();

        QVERIFY2(pressInPopup(Qt::Key_Tab), "the popup was not there to take the Tab key");
        QCOMPARE(mpEditor->textDocument()->text(), qsl("wsxbase"));
        QVERIFY2(popupIsOpen(), "accepting a word with longer completions did not reopen the popup");
        QVERIFY2(!recorder.since(before).contains(mpEditorComponent), "the editor was announced although the popup reopened straight away");
        QVERIFY2(recorder.last() == mpList, "the reopened popup did not announce its current suggestion");
    }

    void test_typingPastThePopupGivesTheScreenReaderTheEditorBack()
    {
        FocusEventRecorder recorder;
        SKIP_UNLESS_ACCESSIBILITY_ACTIVE();
        QVERIFY2(openPopupFor(manyWordPrefix(), 3), "the autocomplete popup never came up with the three planted suggestions");
        QVERIFY2(recorder.last() == mpList, "the suggestion list did not announce its current row, so there is nothing for the editor to take back");

        auto* window = QApplication::activePopupWidget()->windowHandle();
        QVERIFY(window);
        QTest::keyClick(window, '(');
        QTest::qWait(10ms);

        QVERIFY2(!popupIsOpen(), "a character that cannot be part of a name did not close the popup");
        QCOMPARE(mpEditor->textDocument()->text(), qsl("%1(").arg(manyWordPrefix()));
        QVERIFY2(recorder.last() == mpEditorComponent, "typing past the popup left the screen reader on the closed suggestion list");
    }

    // Keyboard focus stays on the editor, so a shortcut scoped around it - the
    // script editor closes its find bar on Escape - would take Escape from the popup
    void test_escapeClosesThePopupDespiteAnEscapeShortcutAroundTheEditor()
    {
        auto* closeFindBar = new QAction(mpArea);
        closeFindBar->setShortcutContext(Qt::WidgetWithChildrenShortcut);
        closeFindBar->setShortcut(QKeySequence(QKeySequence::Cancel));
        mpArea->addAction(closeFindBar);
        auto removeAction = qScopeGuard([&] {
            delete closeFindBar;
        });
        int triggered = 0;
        connect(closeFindBar, &QAction::triggered, this, [&] {
            ++triggered;
        });

        QVERIFY2(openPopupFor(manyWordPrefix(), 3), "the autocomplete popup never came up with the three planted suggestions");
        QVERIFY2(pressInPopup(Qt::Key_Escape), "the popup was not there to take the Escape key");

        QVERIFY2(!popupIsOpen(), "Escape did not close the autocomplete popup");
        QCOMPARE(triggered, 0);
        QCOMPARE(mpEditor->textDocument()->text(), manyWordPrefix());
        QVERIFY2(focusStayedWithEditor(), "closing the popup with Escape moved the keyboard focus off the editor");

        // with the popup gone, Escape is the shortcut's again
        QTest::keyClick(mpEditorComponent, Qt::Key_Escape);
        QCOMPARE(triggered, 1);
    }

    // Shortcuts scoped around the editor on modified completion keys must still
    // fire while the popup is open, rather than being taken as plain Tab or Up
    void test_modifiedCompletionKeysStillReachTheEditorShortcuts()
    {
        int triggered = 0;
        QList<QAction*> actions;
        for (const QKeySequence& sequence : {QKeySequence(Qt::CTRL | Qt::Key_Tab), QKeySequence(Qt::ALT | Qt::Key_Up)}) {
            auto* action = new QAction(mpArea);
            action->setShortcutContext(Qt::WidgetWithChildrenShortcut);
            action->setShortcut(sequence);
            mpArea->addAction(action);
            connect(action, &QAction::triggered, this, [&] {
                ++triggered;
            });
            actions << action;
        }
        auto removeActions = qScopeGuard([&] {
            qDeleteAll(actions);
        });

        QVERIFY2(openPopupFor(manyWordPrefix(), 3), "the autocomplete popup never came up with the three planted suggestions");
        QVERIFY2(pressInPopup(Qt::Key_Tab, Qt::ControlModifier), "the popup was not there to take Ctrl+Tab");
        QCOMPARE(triggered, 1);
        QCOMPARE(mpEditor->textDocument()->text(), manyWordPrefix());

        QVERIFY2(openPopupFor(manyWordPrefix(), 3), "the autocomplete popup did not come back for Alt+Up");
        QVERIFY2(pressInPopup(Qt::Key_Up, Qt::AltModifier), "the popup was not there to take Alt+Up");
        QCOMPARE(triggered, 2);
        QCOMPARE(mpEditor->textDocument()->text(), manyWordPrefix());
    }

    // The attribute that keeps the popup window from taking the window
    // activation is only consulted for a top-level window, so it belongs on
    // the menu. It is also left off the list, where it would look like it
    // helped but could never do anything.
    void test_onlyThePopupWindowIsMarkedAsNotActivating()
    {
        QVERIFY2(mpMenu->isWindow(), "the autocomplete popup is not a window, so Qt would not consult its attributes at all");
        QVERIFY2(mpMenu->testAttribute(Qt::WA_ShowWithoutActivating), "the popup window is not marked as not activating");
        QVERIFY2(!mpList->isWindow(), "edbee no longer parents the list to the menu, so the test above no longer covers the loop");
        QVERIFY2(!mpList->testAttribute(Qt::WA_ShowWithoutActivating), "the attribute is set on a widget that is not a window, where it has no effect");
    }

    // Opening the popup makes Qt send a FocusOut with Qt::PopupFocusReason to
    // whatever has the keyboard, and edbee's focusOutEvent() answers that by
    // resetting the undo coalescing ids - which would split a word being typed
    // into one undo step per popup refresh. Only that one may be swallowed: any
    // other reason is a real focus change, and hiding it from the editor would
    // leave it believing it still has the focus.
    void test_onlyThePopupFocusOutIsSwallowed()
    {
        auto* component = mpProbeComponent;
        auto* editor = mpProbeEditor;

        // with no popup open nothing is swallowed, whatever the reason
        const int beforeNothingOpen = mProbe.count;
        QFocusEvent popupReasonWhileClosed(QEvent::FocusOut, Qt::PopupFocusReason);
        QCoreApplication::sendEvent(component, &popupReasonWhileClosed);
        QCOMPARE(mProbe.count, beforeNothingOpen + 1);

        QVERIFY2(openPopupOn(editor, component, manyWordPrefix(), 3), "the autocomplete popup never came up on the probe editor");
        // the popup's own synthetic FocusOut on the way up was swallowed, so
        // the count is only ever moved by what this test sends itself
        const int before = mProbe.count;

        QFocusEvent popupOut(QEvent::FocusOut, Qt::PopupFocusReason);
        QCoreApplication::sendEvent(component, &popupOut);
        QCOMPARE(mProbe.count, before);

        QFocusEvent otherOut(QEvent::FocusOut, Qt::OtherFocusReason);
        QCoreApplication::sendEvent(component, &otherOut);
        QCOMPARE(mProbe.count, before + 1);

        QFocusEvent mouseOut(QEvent::FocusOut, Qt::MouseFocusReason);
        QCoreApplication::sendEvent(component, &mouseOut);
        QCOMPARE(mProbe.count, before + 2);
    }

    // The preferences dialog's preview has autocomplete switched on too, so it
    // gets the same treatment as the script editor. Without the handler edbee
    // hands the keyboard to its suggestion list as soon as the popup opens.
    void test_thePreferencesPreviewEditorIsHandledToo()
    {
        auto* previewComponent = mpPreviewEditor->textEditorComponent();
        QVERIFY(previewComponent);
        auto* previewList = mpPreviewEditor->autoCompleteComponent()->listWidget();
        QVERIFY(previewList);

        QVERIFY2(previewList->focusProxy() == previewComponent, "the preview editor's suggestion list would still take the keyboard focus");
        QCOMPARE(previewList->focusPolicy(), Qt::NoFocus);
        QVERIFY2(previewList->parentWidget()->testAttribute(Qt::WA_ShowWithoutActivating), "the preview editor's popup window is not marked as not activating");
    }

    // A focus policy set on the list passes to its focus proxy, the editor, and
    // only a click shows it: setFocus(), which the cases above use, works whatever
    // the policy.
    void test_clickingIntoTheEditorGivesItTheKeyboard()
    {
        QWidget window;
        auto* layout = new QVBoxLayout(&window);
        auto* nameField = new QLineEdit(&window);
        layout->addWidget(nameField);
        auto* editor = new edbee::TextEditorWidget(&window);
        layout->addWidget(editor);
        new EditorAutoCompleteFocusHandler(editor, editor);
        window.resize(640, 400);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));

        auto* component = editor->textEditorComponent();
        QCOMPARE(component->focusPolicy(), Qt::WheelFocus);
        nameField->setFocus();
        QCOMPARE(window.focusWidget(), nameField);

        QTest::mouseClick(component, Qt::LeftButton, Qt::NoModifier, component->rect().center());
        QVERIFY2(window.focusWidget() == component, "a click into the code area left the keyboard with the field that had it before");

        nameField->setFocus();
        QTest::keyClick(nameField, Qt::Key_Tab);
        QVERIFY2(window.focusWidget() == component, "Tab from the field before the code area did not reach it");

        QCOMPARE(mpEditorComponent->focusPolicy(), Qt::WheelFocus);
        QCOMPARE(mpPreviewEditor->textEditorComponent()->focusPolicy(), Qt::WheelFocus);
    }
};

#include "EditorAutoCompleteFocusTest.moc"
MUDLET_GROUPED_TEST_MAIN(EditorAutoCompleteFocusTest)

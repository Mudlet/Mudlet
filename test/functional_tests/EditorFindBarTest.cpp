/***************************************************************************
 *   Copyright (C) 2026 by Morquin - morquin@morquin.dk                    *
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
 * The find bar over the script editor's code: what Replace all changes, the marks it leaves, and the bar to the
 * keyboard and the eye. None of it has a Lua entry point, so a spec cannot reach it.
 *
 * Run with: ctest -R EditorFindBarTest -V
 */

#include <QComboBox>
#include <QElapsedTimer>
#include <QLineEdit>
#include <QPushButton>
#include <QScopeGuard>
#include <QScrollBar>
#include <QStatusBar>
#include <QTreeWidget>
#include <QtTest/QtTest>
#include <algorithm>
#include <limits>

#include "Host.h"
#include "HostDialogs.h"
#include "PixelTestHelper.h"
#include "ProfileSessionTestHelper.h"
#include "ScriptUnit.h"
#include "TScript.h"
#include "dlgSourceEditorFindArea.h"
#include "dlgTriggerEditor.h"
#include "edbee/models/textdocument.h"
#include "edbee/models/textrange.h"
#include "edbee/models/textundostack.h"
#include "edbee/texteditorcontroller.h"
#include "edbee/texteditorwidget.h"
#include "mudlet.h"
#include "uiDesign.h"

#include "GroupedTest.h"

class EditorFindBarTest : public QObject
{
    Q_OBJECT

private:
    TestProfile::Session mSession;
    dlgTriggerEditor* mpEditor = nullptr;
    QTreeWidgetItem* mpScriptItem = nullptr;
    QSize mEditorSize;
    enums::Appearance mAppearanceBefore = enums::Appearance::systemSetting;
    const QString mProfileName = qsl("EditorFindBar-Test-Profile");
    const QString mScriptCode = qsl("-- the find bar opens over this\n");

    // The most a pixel may differ per channel from the ink it is drawn in
    static constexpr int scmInkTolerance = 6;
    // As slot_sourceFindMove() keeps the bar off the pane's trailing and bottom edges
    static constexpr int scmFindBarInset = 8;

    dlgSourceEditorFindArea* findBar() const { return mpEditor->mpSourceEditorFindArea; }

    edbee::TextDocument* document() const { return mpEditor->mpSourceEditorEdbeeDocument; }

    edbee::TextRangeSet* findMarks() const { return mpEditor->mpSourceEditorEdbee->controller()->borderedTextRanges(); }

    QString statusMessage() const { return mpEditor->statusBar()->currentMessage(); }

    static QString replacedMessage(const int count) { return dlgTriggerEditor::tr("Replaced %n match(es)", nullptr, count); }

    // The search of every item, which shares its searcher with the find bar
    void search(const QString& term)
    {
        auto* box = mpEditor->comboBox_searchTerms;
        box->clear();
        box->addItem(term);
        mpEditor->slot_searchMudletItems(0);
    }

    // A mark moved along with the text rather than found again can end up over something else
    int marksNotReading(const QString& term) const
    {
        const QString text = document()->text();
        const edbee::TextRangeSet* marked = findMarks();
        int misplaced = 0;
        for (size_t index = 0; index < marked->rangeCount(); ++index) {
            const edbee::TextRange& range = marked->constRange(index);
            if (text.mid(static_cast<qsizetype>(range.min()), static_cast<qsizetype>(range.length())).compare(term, Qt::CaseInsensitive) != 0) {
                ++misplaced;
            }
        }
        return misplaced;
    }

    QList<QPushButton*> findBarButtons() const
    {
        dlgSourceEditorFindArea* pBar = findBar();
        return {pBar->pushButton_findPrevious, pBar->pushButton_findNext, pBar->pushButton_replace, pBar->pushButton_replaceAll, pBar->pushButton_close};
    }

    // In reading order
    QList<QWidget*> findBarControls() const
    {
        dlgSourceEditorFindArea* pBar = findBar();
        return {pBar->lineEdit_findText,
                pBar->pushButton_findPrevious,
                pBar->pushButton_findNext,
                pBar->lineEdit_replaceText,
                pBar->pushButton_replace,
                pBar->pushButton_replaceAll,
                pBar->pushButton_close};
    }

    static QString nameOf(const QWidget* pWidget)
    {
        if (!pWidget) {
            return qsl("nothing");
        }
        return pWidget->objectName().isEmpty() ? QString::fromLatin1(pWidget->metaObject()->className()) : pWidget->objectName();
    }

    // The appearance already in force first, so that consecutive cases switch once each: a switch restyles every
    // widget in the application and is the dearest step these cases take
    static void addAppearances()
    {
        QTest::addColumn<int>("appearance");
        const bool darkNow = mudlet::self() && mudlet::self()->mAppearance == enums::Appearance::dark;
        for (const enums::Appearance appearance : {darkNow ? enums::Appearance::dark : enums::Appearance::light, darkNow ? enums::Appearance::light : enums::Appearance::dark}) {
            QTest::newRow(appearance == enums::Appearance::dark ? "dark" : "light") << static_cast<int>(appearance);
        }
    }

    void useAppearance(const enums::Appearance appearance)
    {
        if (mudlet::self()->mAppearance != appearance) {
            TestPixels::setAppearanceAndWait(appearance, mpEditor);
        }
    }

    // The code pane shows only for an item that carries code
    void openTheFindBar()
    {
        mpEditor->slot_showScripts();
        mpEditor->treeWidget_scripts->setCurrentItem(mpScriptItem);
        mpEditor->slot_scriptsSelected(mpScriptItem);
        mpEditor->activateWindow();
        QVERIFY2(QTest::qWaitForWindowActive(mpEditor), "the editor never became the active window, so nothing in it can hold the keyboard");
        mpEditor->slot_openSourceFind();
        TestPixels::settle();
        QVERIFY2(findBar()->isVisible(), "the find bar did not open over the code");
    }

    // From the window, so what shows round the bar's corners is in the picture
    QImage shotOfTheFindBar() const
    {
        TestPixels::settle();
        return mpEditor->grab(QRect(findBar()->mapTo(mpEditor, QPoint(0, 0)), findBar()->size())).toImage().convertToFormat(QImage::Format_ARGB32);
    }

    // A grab is in device pixels while geometry is logical
    QImage controlIn(const QImage& barShot, const QWidget* pControl) const
    {
        const qreal ratio = barShot.devicePixelRatio();
        const QRect area(pControl->mapTo(findBar(), QPoint(0, 0)), pControl->size());
        return barShot.copy(QRect(qRound(area.x() * ratio), qRound(area.y() * ratio), qRound(area.width() * ratio), qRound(area.height() * ratio)));
    }

    static int pixelsReading(const QImage& shot, const QColor& colour)
    {
        int found = 0;
        for (int y = 0; y < shot.height(); ++y) {
            for (int x = 0; x < shot.width(); ++x) {
                if (TestPixels::readsAs(shot.pixelColor(x, y), colour, scmInkTolerance)) {
                    ++found;
                }
            }
        }
        return found;
    }

    QList<QRect> findBarGeometry() const
    {
        QList<QRect> boxes{findBar()->geometry()};
        for (const QWidget* pControl : findBarControls()) {
            boxes << pControl->geometry();
        }
        return boxes;
    }

    // The code and the find bar ready for the button, with the find bar's marks on the term's matches
    void prepareReplaceAll(const QString& code, const QString& term, const QString& replacement)
    {
        document()->setText(code);
        // The same term set again would not mark its matches in the new code
        findBar()->lineEdit_findText->clear();
        findBar()->lineEdit_findText->setText(term);
        findBar()->lineEdit_replaceText->setText(replacement);
    }

    qint64 nanosecondsToReplaceAll()
    {
        QElapsedTimer timer;
        timer.start();
        findBar()->pushButton_replaceAll->click();
        return timer.nsecsElapsed();
    }

private slots:
    void initTestCase()
    {
        if (TestProfile::Session::configCannotBeRedirected()) {
            QSKIP(TestProfile::Session::configCannotBeRedirectedReason());
        }
        QVERIFY2(mSession.start(mProfileName), qPrintable(mSession.why()));
        Host* pHost = mSession.host();
        mAppearanceBefore = mudlet::self()->mAppearance;

        mudlet::self()->slot_showScriptDialog();
        QCoreApplication::processEvents();
        mpEditor = HostDialogs::of(pHost).mpEditorDialog;
        QVERIFY2(mpEditor, "the editor was not created");

        mpEditor->slot_showScripts();
        mpEditor->addScript(false);
        QCoreApplication::processEvents();
        mpScriptItem = mpEditor->mpCurrentScriptItem;
        QVERIFY2(mpScriptItem, "addScript() left no current script");
        TScript* pScript = pHost->getScriptUnit()->getScript(mpScriptItem->data(0, Qt::UserRole).toInt());
        QVERIFY2(pScript, "the new script is not in the script unit");
        QVERIFY2(pScript->setScript(mScriptCode), "the script the find bar opens over did not compile");
        mpEditor->slot_scriptsSelected(mpScriptItem);
        QCOMPARE(document()->text(), mScriptCode);

        mpEditor->show();
        QVERIFY(QTest::qWaitForWindowExposed(mpEditor));
        mEditorSize = mpEditor->size();
    }

    void cleanupTestCase()
    {
        if (mudlet::self()) {
            mudlet::self()->setAppearance(mAppearanceBefore);
        }
        mpScriptItem = nullptr;
        mpEditor = nullptr;
        mSession.stop();
    }

    // The script item owns the pane, so what a case typed there goes before the next one starts
    void cleanup()
    {
        if (!mpEditor) {
            return;
        }
        findBar()->lineEdit_findText->clear();
        findBar()->lineEdit_replaceText->clear();
        mpEditor->slot_closeSourceFind();
        mpEditor->resize(mEditorSize);
        document()->setText(mScriptCode);
        findMarks()->clear();
        mpEditor->setSearchOptions(enums::EditorSearchOptionNone);
        mpEditor->statusBar()->clearMessage();
    }

    void test_replaceAllReplacesEveryMatchOnce_data()
    {
        QTest::addColumn<QString>("script");
        QTest::addColumn<QString>("term");
        QTest::addColumn<QString>("replacement");
        QTest::addColumn<QString>("expected");
        QTest::addColumn<int>("count");
        // Where the one caret is left: after the first replacement, or -1 where nothing was replaced
        QTest::addColumn<int>("caret");

        QTest::newRow("every match, whatever its case") << "Foo foo FOO fOo\n" << "foo" << "bar" << "bar bar bar bar\n" << 4 << 3;
        QTest::newRow("a term of one character") << "a-a-a\n" << "a" << "b" << "b-b-b\n" << 3 << 1;
        QTest::newRow("matches that touch") << "aaaa\n" << "aa" << "b" << "bb\n" << 2 << 1;
        QTest::newRow("a replacement holding the term") << "foo x foo\n" << "foo" << "foofoo" << "foofoo x foofoo\n" << 2 << 6;
        QTest::newRow("an empty replacement") << "x foo y foo\n" << "foo" << "" << "x  y \n" << 2 << 2;
        QTest::newRow("a match only folding makes") << "-- Strasse\n" << "straße" << "road" << "-- road\n" << 1 << 7;
        QTest::newRow("no match") << "abc\n" << "zzz" << "q" << "abc\n" << 0 << -1;
    }

    // Through the button, as a player reaches it; the same matching as find next and Replace
    void test_replaceAllReplacesEveryMatchOnce()
    {
        QFETCH(QString, script);
        QFETCH(QString, term);
        QFETCH(QString, replacement);
        QFETCH(QString, expected);
        QFETCH(int, count);
        QFETCH(int, caret);

        document()->setText(script);
        findBar()->lineEdit_findText->setText(term);
        findBar()->lineEdit_replaceText->setText(replacement);
        edbee::TextRangeSet* selection = mpEditor->mpSourceEditorEdbee->controller()->textSelection();
        selection->clear();
        selection->addRange(0, 0);

        findBar()->pushButton_replaceAll->click();

        QCOMPARE(document()->text(), expected);
        QCOMPARE(statusMessage(), replacedMessage(count));
        if (caret >= 0) {
            QCOMPARE(selection->rangeCount(), size_t{1});
            QCOMPARE(selection->range(0).caret(), static_cast<size_t>(caret));
            QVERIFY2(!selection->range(0).hasSelection(), "Replace all left text selected, which the next key typed would overwrite");
        }
    }

    void test_oneUndoPutsBackWhatReplaceAllChanged()
    {
        const QString script = qsl("local foo = 1\nfoo = foo + 1\nprint(FOO)\n");
        document()->setText(script);
        edbee::TextEditorController* controller = mpEditor->mpSourceEditorEdbee->controller();
        controller->moveCaretToOffset(20, false);
        findBar()->lineEdit_findText->setText(qsl("foo"));
        findBar()->lineEdit_replaceText->setText(qsl("counter"));

        findBar()->pushButton_replaceAll->click();
        QCOMPARE(document()->text(), qsl("local counter = 1\ncounter = counter + 1\nprint(counter)\n"));

        controller->undo();
        QCOMPARE(document()->text(), script);
        QCOMPARE(controller->textSelection()->rangeCount(), size_t{1});
        QCOMPARE(controller->textSelection()->range(0).caret(), size_t{20});
    }

    // edbee moves every mark through every change an undo or a redo replays, so marks left in place while one replays
    // the thousands of changes of a Replace all of thousands of matches freeze the editor for half a minute
    void test_anUndoOfReplaceAllReplaysWithNoMarksToMove()
    {
        constexpr int lines = 50;
        edbee::TextDocument* pDocument = document();
        edbee::TextRangeSet* marked = findMarks();
        const QString script = qsl("foo = 1\n").repeated(lines);
        pDocument->setText(script);
        findBar()->lineEdit_findText->setText(qsl("foo"));
        findBar()->lineEdit_replaceText->setText(qsl("foofoo"));
        findBar()->pushButton_replaceAll->click();
        const QString replaced = qsl("foofoo = 1\n").repeated(lines);
        QCOMPARE(pDocument->text(), replaced);
        QVERIFY2(marked->rangeCount() == size_t{2 * lines}, "SETUP: Replace all did not mark the term twice in every replacement");

        int changes = 0;
        int changesWithMarks = 0;
        const auto counter = connect(pDocument, &edbee::TextDocument::textChanged, this, [marked, &changes, &changesWithMarks]() {
            ++changes;
            if (marked->rangeCount() > 0) {
                ++changesWithMarks;
            }
        });
        auto disconnectCounter = qScopeGuard([counter]() {
            disconnect(counter);
        });

        mpEditor->slot_smartUndo();
        QCOMPARE(pDocument->text(), script);
        QVERIFY2(changesWithMarks == 0, qPrintable(qsl("%1 of the %2 changes the undo replayed had marks to move").arg(QString::number(changesWithMarks), QString::number(changes))));
        QCOMPARE(marked->rangeCount(), size_t{lines});
        QCOMPARE(marksNotReading(qsl("foo")), 0);

        changes = 0;
        changesWithMarks = 0;
        mpEditor->slot_smartRedo();
        QCOMPARE(pDocument->text(), replaced);
        QVERIFY2(changesWithMarks == 0, qPrintable(qsl("%1 of the %2 changes the redo replayed had marks to move").arg(QString::number(changesWithMarks), QString::number(changes))));
        QCOMPARE(marked->rangeCount(), size_t{2 * lines});
        QCOMPARE(marksNotReading(qsl("foo")), 0);
    }

    // The find bar shares its searcher with the search of every item, so its marks took the case that search last set,
    // while Find next, Find previous and Replace all always ignore it
    void test_theFindBarMarksWhatReplaceAllReplacesAfterACaseSensitiveSearch()
    {
        mpEditor->setSearchOptions(enums::EditorSearchOptionCaseSensitive);
        search(qsl("qaNothingMatchesThis"));
        document()->setText(qsl("HPX hpx Hpx phpx\n"));
        findBar()->lineEdit_findText->setText(qsl("HPX"));
        const size_t marked = findMarks()->rangeCount();
        QCOMPARE(marksNotReading(qsl("HPX")), 0);
        findBar()->lineEdit_replaceText->setText(qsl("health"));

        findBar()->pushButton_replaceAll->click();

        QCOMPARE(document()->text(), qsl("health health health phealth\n"));
        QVERIFY2(marked == size_t{4}, qPrintable(qsl("the find bar marked %1 of the 4 matches Replace all replaced").arg(QString::number(marked))));
    }

    void test_replaceAllWithNoTermChangesNothing()
    {
        document()->setText(qsl("foo bar\n"));
        findBar()->lineEdit_findText->clear();
        findBar()->lineEdit_replaceText->setText(qsl("x"));
        mpEditor->statusBar()->clearMessage();
        const qsizetype changes = document()->textUndoStack()->size();

        findBar()->pushButton_replaceAll->click();

        QCOMPARE(document()->text(), qsl("foo bar\n"));
        QCOMPARE(document()->textUndoStack()->size(), changes);
        QVERIFY2(statusMessage().isEmpty(), "Replace all with nothing to find put a message on the status bar");
    }

    void test_replaceAllBringsTheMarksUpToDate_data()
    {
        QTest::addColumn<QString>("replacement");
        QTest::addColumn<int>("marks");

        QTest::newRow("the term is gone") << "bar" << 0;
        // Every replacement holds the term twice
        QTest::newRow("the term is still there") << "foofoo" << 4;
    }

    void test_replaceAllBringsTheMarksUpToDate()
    {
        QFETCH(QString, replacement);
        QFETCH(int, marks);

        document()->setText(qsl("foo x foo\n"));
        edbee::TextRangeSet* marked = findMarks();
        findBar()->lineEdit_findText->setText(qsl("foo"));
        QCOMPARE(marked->rangeCount(), size_t{2});
        findBar()->lineEdit_replaceText->setText(replacement);

        findBar()->pushButton_replaceAll->click();

        QCOMPARE(marked->rangeCount(), static_cast<size_t>(marks));
    }

    // Each mark left in place is moved through every replacement, so with the matches marked Replace all grows with the
    // square of their number. A term of two characters is never marked, so the same replacements made of one are the
    // yardstick, which holds on a slow or sanitized machine as well as a fast one. Measured in a release build: 1.0 times
    // as long with the marks cleared first, 43 times with them left in place.
    void test_replaceAllOfAMarkedTermTakesAboutAsLongAsOfAnUnmarkedOne()
    {
        constexpr int lines = 1000;
        constexpr int runs = 3;
        constexpr qreal bound = 4.0;
        const QString code = qsl("foo = 1\n").repeated(lines);

        qint64 unmarked = std::numeric_limits<qint64>::max();
        qint64 marked = std::numeric_limits<qint64>::max();
        for (int run = 0; run < runs; ++run) {
            prepareReplaceAll(code, qsl("fo"), qsl("ba"));
            QVERIFY2(findMarks()->rangeCount() == 0, "SETUP: the find bar marked a term of two characters");
            unmarked = std::min(unmarked, nanosecondsToReplaceAll());
            QCOMPARE(statusMessage(), replacedMessage(lines));
            QCOMPARE(document()->text(), qsl("bao = 1\n").repeated(lines));

            prepareReplaceAll(code, qsl("foo"), qsl("bar"));
            QVERIFY2(findMarks()->rangeCount() == size_t{lines}, "SETUP: the find bar did not mark every match");
            marked = std::min(marked, nanosecondsToReplaceAll());
            QCOMPARE(statusMessage(), replacedMessage(lines));
            QCOMPARE(document()->text(), qsl("bar = 1\n").repeated(lines));
        }

        const qreal ratio = static_cast<qreal>(marked) / static_cast<qreal>(std::max(unmarked, qint64{1}));
        qInfo().noquote() << qsl("  Replace all of %1 matches: %2 ms marked, %3 ms unmarked, %4 times as long")
                                     .arg(QString::number(lines), QString::number(marked / 1e6, 'f', 1), QString::number(unmarked / 1e6, 'f', 1), QString::number(ratio, 'f', 1));
        QVERIFY2(ratio < bound,
                 qPrintable(qsl("Replace all of %1 marked matches took %2 times as long as of as many unmarked ones; the find bar's marks were likely left in place while it replaced")
                                    .arg(QString::number(lines), QString::number(ratio, 'f', 1))));
    }

    // The bar itself shows nothing with the keyboard on it, so it must not be a stop of its own
    void test_tabWalksTheFindBarInReadingOrder()
    {
        openTheFindBar();
        if (QTest::currentTestFailed()) {
            return;
        }

        const QList<QWidget*> controls = findBarControls();
        controls.first()->setFocus(Qt::TabFocusReason);
        QStringList visited;
        for (int step = 0; step < controls.size(); ++step) {
            visited << nameOf(QApplication::focusWidget());
            QTest::keyClick(QApplication::focusWidget(), Qt::Key_Tab);
        }
        QStringList readingOrder;
        for (const QWidget* pControl : controls) {
            readingOrder << nameOf(pControl);
        }
        QCOMPARE(visited, readingOrder);
        QWidget* pAfter = QApplication::focusWidget();
        QVERIFY2(pAfter && pAfter != findBar() && !findBar()->isAncestorOf(pAfter), qPrintable(qsl("Tab from the last control went to %1, still inside the bar").arg(nameOf(pAfter))));

        controls.first()->setFocus(Qt::TabFocusReason);
        QTest::keyClick(controls.first(), Qt::Key_Backtab, Qt::ShiftModifier);
        QVERIFY2(QApplication::focusWidget() != findBar(), "Shift+Tab from the find field put the keyboard on the bar itself, which shows nothing for it");
    }

    void test_everyFindBarControlIsNamed()
    {
        openTheFindBar();
        if (QTest::currentTestFailed()) {
            return;
        }

        for (const QWidget* pControl : findBarControls()) {
            QVERIFY2(!pControl->accessibleName().isEmpty(), qPrintable(qsl("%1 has no accessible name").arg(nameOf(pControl))));
        }
        for (const QPushButton* pButton : findBarButtons()) {
            QVERIFY2(!pButton->toolTip().isEmpty(), qPrintable(qsl("%1 has no tooltip").arg(nameOf(pButton))));
            QVERIFY2(!pButton->icon().isNull(), qPrintable(qsl("%1 shows no glyph").arg(nameOf(pButton))));
            QVERIFY2(pButton->text().isEmpty(), qPrintable(qsl("%1 carries the word \"%2\" beside its glyph").arg(nameOf(pButton), pButton->text())));
        }
    }

    // A push button outside a dialog takes only Space
    void test_returnPressesTheFocusedFindBarButton()
    {
        openTheFindBar();
        if (QTest::currentTestFailed()) {
            return;
        }
        // Nothing in the script matches, so no press changes the code
        findBar()->lineEdit_findText->setText(qsl("qaMatchesNothingAtAll"));

        for (QPushButton* pButton : findBarButtons()) {
            for (const Qt::Key key : {Qt::Key_Return, Qt::Key_Enter}) {
                if (!findBar()->isVisible()) {
                    mpEditor->slot_openSourceFind();
                }
                pButton->setFocus(Qt::TabFocusReason);
                QSignalSpy pressed(pButton, &QPushButton::clicked);
                QTest::keyClick(pButton, key);
                QVERIFY2(pressed.count() == 1, qPrintable(qsl("%1 on a focused %2 pressed it %3 times").arg(QKeySequence(key).toString(), nameOf(pButton), QString::number(pressed.count()))));
            }
        }
        QVERIFY2(!findBar()->isVisible(), "Return on the focused close button left the bar open");
    }

    void test_theFindBarStaysInsideANarrowCodePane()
    {
        mpEditor->resize(1300, 800);
        openTheFindBar();
        if (QTest::currentTestFailed()) {
            return;
        }

        QWidget* pPane = mpEditor->mpSourceEditorEdbee;
        const int hinted = findBar()->sizeHint().width();
        QVERIFY2(pPane->width() > hinted + 2 * scmFindBarInset,
                 qPrintable(qsl("SETUP: a 1300px editor gives the code pane only %1px, too little for the bar's %2px size hint").arg(QString::number(pPane->width()), QString::number(hinted))));
        QCOMPARE(findBar()->width(), hinted);

        mpEditor->resize(mpEditor->minimumSizeHint().width(), 800);
        TestPixels::settle();
        QVERIFY2(pPane->width() < hinted,
                 qPrintable(qsl("SETUP: the narrowest editor still gives the code pane %1px, room for the bar's %2px size hint").arg(QString::number(pPane->width()), QString::number(hinted))));
        const QRect bar = findBar()->geometry();
        QVERIFY2(pPane->rect().contains(bar),
                 qPrintable(qsl("the find bar (%1,%2 %3x%4) stands outside the %5x%6 code pane")
                                    .arg(QString::number(bar.x()), QString::number(bar.y()), QString::number(bar.width()), QString::number(bar.height()))
                                    .arg(QString::number(pPane->width()), QString::number(pPane->height()))));
        const QScrollBar* pVerticalBar = mpEditor->mpSourceEditorEdbee->verticalScrollBar();
        const int trailingEdge = pPane->width() - (pVerticalBar->isVisible() ? pVerticalBar->width() : 0);
        QCOMPARE(trailingEdge - (bar.right() + 1), scmFindBarInset);
        QCOMPARE(bar.left(), scmFindBarInset);
    }

    void test_aClickOnAFindBarButtonLeavesTheKeyboardInTheField_data()
    {
        QTest::addColumn<bool>("fromTheReplaceField");
        QTest::newRow("find field") << false;
        QTest::newRow("replace field") << true;
    }

    // A click gives a StrongFocus button the keyboard, and with it the focus frame the keyboard is shown by
    void test_aClickOnAFindBarButtonLeavesTheKeyboardInTheField()
    {
        QFETCH(bool, fromTheReplaceField);
        openTheFindBar();
        if (QTest::currentTestFailed()) {
            return;
        }
        // Nothing in the script matches, so no click changes the code
        findBar()->lineEdit_findText->setText(qsl("qaMatchesNothingAtAll"));
        QLineEdit* pField = fromTheReplaceField ? findBar()->lineEdit_replaceText : findBar()->lineEdit_findText;
        const QColor focus = uiDesign::themeTokens().focus;

        for (QPushButton* pButton : findBarButtons()) {
            if (!findBar()->isVisible()) {
                mpEditor->slot_openSourceFind();
            }
            pField->setFocus(Qt::MouseFocusReason);
            QSignalSpy pressed(pButton, &QPushButton::clicked);
            QTest::mouseClick(pButton, Qt::LeftButton);
            QVERIFY2(pressed.count() == 1, qPrintable(qsl("a click on %1 pressed it %2 times").arg(nameOf(pButton), QString::number(pressed.count()))));
            if (pButton == findBar()->pushButton_close) {
                QVERIFY2(!findBar()->isVisible(), "a click on the close button left the bar open");
                continue;
            }
            QVERIFY2(QApplication::focusWidget() == pField, qPrintable(qsl("a click on %1 from %2 left the keyboard on %3").arg(nameOf(pButton), nameOf(pField), nameOf(QApplication::focusWidget()))));
            QVERIFY2(pixelsReading(controlIn(shotOfTheFindBar(), pButton), focus) == 0, qPrintable(qsl("a click left the focus frame on %1").arg(nameOf(pButton))));
        }
    }

    // A player typing in the code who clicks Find next types on in the code, not into the term
    void test_aClickOnAFindBarButtonLeavesTheKeyboardInTheCode()
    {
        openTheFindBar();
        if (QTest::currentTestFailed()) {
            return;
        }

        document()->setText(qsl("foo x foo\n"));
        findBar()->lineEdit_findText->setText(qsl("foo"));
        edbee::TextEditorController* controller = mpEditor->mpSourceEditorEdbee->controller();
        controller->moveCaretToOffset(1, false);
        QWidget* pCode = mpEditor->mpSourceEditorEdbee->textEditorComponent();
        pCode->setFocus(Qt::MouseFocusReason);
        QVERIFY2(QApplication::focusWidget() == pCode, qPrintable(qsl("SETUP: the code did not take the keyboard, %1 has it").arg(nameOf(QApplication::focusWidget()))));

        QTest::mouseClick(findBar()->pushButton_findNext, Qt::LeftButton);

        QVERIFY2(QApplication::focusWidget() == pCode, qPrintable(qsl("a click on Find next from the code left the keyboard on %1").arg(nameOf(QApplication::focusWidget()))));
        const edbee::TextRange& found = controller->textSelection()->range(0);
        QVERIFY2(found.min() == size_t{6} && found.max() == size_t{9}, qPrintable(qsl("the click on Find next selected %1..%2, not the second foo at 6..9").arg(found.min()).arg(found.max())));

        QTest::keyClick(mpEditor->windowHandle(), 'z');
        QCOMPARE(document()->text(), qsl("foo x z\n"));
        QCOMPARE(findBar()->lineEdit_findText->text(), qsl("foo"));
    }

    // With nowhere left to go back to, the keyboard goes to the field it was last in, not onto the button
    void test_aClickOnAFindBarButtonWithItsLastPlaceGoneGoesToTheField()
    {
        openTheFindBar();
        if (QTest::currentTestFailed()) {
            return;
        }
        findBar()->lineEdit_replaceText->setFocus(Qt::MouseFocusReason);
        // Nothing in the script matches, so the click changes nothing
        findBar()->lineEdit_findText->setText(qsl("qaMatchesNothingAtAll"));

        auto* pGone = new QLineEdit(mpEditor);
        pGone->show();
        pGone->setFocus(Qt::MouseFocusReason);
        QVERIFY2(QApplication::focusWidget() == pGone, qPrintable(qsl("SETUP: the stand-in did not take the keyboard, %1 has it").arg(nameOf(QApplication::focusWidget()))));
        delete pGone;

        QTest::mouseClick(findBar()->pushButton_findNext, Qt::LeftButton);

        QVERIFY2(QApplication::focusWidget() == findBar()->lineEdit_replaceText,
                 qPrintable(qsl("a click on Find next after the keyboard's last place went left the keyboard on %1").arg(nameOf(QApplication::focusWidget()))));
    }

    void test_theFindBarButtonsAreTabStopsOnEveryPlatform_data() { addAppearances(); }

    // With macOS "Keyboard navigation" off, Tab passes over a TabFocus widget; checked after each appearance's restyle
    void test_theFindBarButtonsAreTabStopsOnEveryPlatform()
    {
        QFETCH(int, appearance);
        useAppearance(static_cast<enums::Appearance>(appearance));
        openTheFindBar();
        if (QTest::currentTestFailed()) {
            return;
        }

        for (const QPushButton* pButton : findBarButtons()) {
            QVERIFY2(pButton->focusPolicy() == Qt::StrongFocus,
                     qPrintable(qsl("%1 has focus policy %2, which Tab passes over on macOS unless Keyboard navigation is on").arg(nameOf(pButton), QString::number(pButton->focusPolicy()))));
        }
    }

    void test_theFindBarShowsTheKeyboardOnEveryControl_data() { addAppearances(); }

    // The focus frame takes its extra width out of the padding, so it shows without moving anything
    void test_theFindBarShowsTheKeyboardOnEveryControl()
    {
        QFETCH(int, appearance);
        useAppearance(static_cast<enums::Appearance>(appearance));
        openTheFindBar();
        if (QTest::currentTestFailed()) {
            return;
        }

        const QColor focus = uiDesign::themeTokens().focus;
        for (QWidget* pControl : findBarControls()) {
            mpEditor->mpSourceEditorEdbee->setFocus(Qt::TabFocusReason);
            const QImage atRest = shotOfTheFindBar();
            const QList<QRect> restingGeometry = findBarGeometry();
            QVERIFY2(pixelsReading(controlIn(atRest, pControl), focus) == 0, qPrintable(qsl("%1 carries the focus colour without the keyboard on it").arg(nameOf(pControl))));

            pControl->setFocus(Qt::TabFocusReason);
            QVERIFY2(pControl->hasFocus(), qPrintable(qsl("SETUP: %1 did not take the keyboard").arg(nameOf(pControl))));
            const QImage focused = shotOfTheFindBar();
            QVERIFY2(controlIn(focused, pControl) != controlIn(atRest, pControl), qPrintable(qsl("not one pixel of %1 changed with the keyboard on it").arg(nameOf(pControl))));
            QVERIFY2(pixelsReading(controlIn(focused, pControl), focus) > 0, qPrintable(qsl("nothing in the focus colour shows the keyboard on %1").arg(nameOf(pControl))));
            QVERIFY2(findBarGeometry() == restingGeometry, qPrintable(qsl("the keyboard on %1 moved or resized the bar or a control in it").arg(nameOf(pControl))));
        }
    }

    void test_theFindBarFollowsTheAppearance_data() { addAppearances(); }

    // The editor restyles the bar from its own StyleChange and PaletteChange, which a system theme switch sends too
    void test_theFindBarFollowsTheAppearance()
    {
        QFETCH(int, appearance);
        useAppearance(static_cast<enums::Appearance>(appearance));
        openTheFindBar();
        if (QTest::currentTestFailed()) {
            return;
        }

        // Inside the hairline, in the padding before the find field
        const QPoint inTheCard(findBar()->lineEdit_findText->x() / 2, findBar()->height() / 2);
        const QColor card = uiDesign::themeTokens().card;
        const QColor read = TestPixels::sampled(shotOfTheFindBar(), inTheCard);
        QVERIFY2(TestPixels::readsAs(read, card, scmInkTolerance), qPrintable(qsl("the find bar's card reads %1 where this appearance's card is %2").arg(read.name(), card.name())));
    }

    // Built once in the constructor, so a language picked while the editor is open needs them again
    void test_aLanguageChangeNamesTheFindBarAgain()
    {
        dlgSourceEditorFindArea* pBar = findBar();
        const QString name = pBar->lineEdit_findText->accessibleName();
        const QString tip = pBar->pushButton_close->toolTip();
        QVERIFY2(!name.isEmpty() && !tip.isEmpty(), "SETUP: the find field has no accessible name or the close button no tooltip to begin with");
        auto restore = qScopeGuard([pBar, name, tip]() {
            pBar->lineEdit_findText->setAccessibleName(name);
            pBar->pushButton_close->setToolTip(tip);
        });

        pBar->lineEdit_findText->setAccessibleName(QString());
        pBar->pushButton_close->setToolTip(QString());
        QEvent languageChange(QEvent::LanguageChange);
        QCoreApplication::sendEvent(pBar, &languageChange);

        QCOMPARE(pBar->lineEdit_findText->accessibleName(), name);
        QCOMPARE(pBar->pushButton_close->toolTip(), tip);
        QCOMPARE(pBar->objectName(), qsl("editorFindBar"));
    }
};

#include "EditorFindBarTest.moc"
MUDLET_GROUPED_TEST_MAIN(EditorFindBarTest)

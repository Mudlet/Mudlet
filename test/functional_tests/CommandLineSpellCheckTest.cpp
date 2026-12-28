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

// The command line's spell checking and its right-click menu: the underline a
// word gets as it is typed, the spelling suggestions and user dictionary
// entries the menu offers, and the entries scripts add to it with
// addCommandLineMenuEvent().
//
// Lua can reach the spell checker itself but not the command line's use of
// it: what a word looks like and what a right-click offers are only visible
// from the widget.
//
// Most words checked here are made up, so no system dictionary can know them
// and which one is installed cannot change the outcome. The few that are
// common English words, or near misses of one, rely on the profile's English
// dictionary, which init() requires to be there, knowing "look".

#include <QClipboard>
#include <QInputMethodEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QPointer>
#include <QScrollBar>
#include <QTemporaryDir>
#include <QTextBlock>
#include <QtMath>
#include <QtTest/QtTest>
#include <algorithm>

#include "Host.h"
#include "MudletApp.h"
#include "MudletInstanceCoordinator.h"
#include "ProfileTestHelper.h"
#include "TCommandLine.h"
#include "TLuaInterpreter.h"
#include "TMainConsole.h"
#include "TUiTour.h"
#include "TelnetServerStub.h"
#include "mudlet.h"
#include "utils.h"

#include "GroupedTest.h"

using namespace std::chrono_literals;

class CommandLineSpellCheckTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;
    TelnetServerStub* mpServer = nullptr;
    Host* mpHost = nullptr;
    const QString mHostname = qsl("Test-CommandLine-SpellCheck");
    const QString mLocalhost = qsl("localhost");
    int mLineCounter = 0;
    QStringList mAddedWords;

    static bool portableMarkerPresent()
    {
        return QFileInfo::exists(qsl("%1/portable.txt").arg(QCoreApplication::applicationDirPath())) || QFileInfo::exists(qsl("%1/.config/mudlet/portable.txt").arg(QDir::homePath()));
    }

    // A command line of this test's own, so no test inherits another's text or
    // menu entries. Lua cannot delete one again, but it is parented into the
    // console so the profile's teardown takes it with it.
    QString freshCommandLineName() { return qsl("spellCheckLine%1").arg(++mLineCounter); }

    TCommandLine* freshCommandLine(const QString& name)
    {
        auto [created, message] = mpHost->mainConsoleView()->createCommandLine(QString(), name, 0, 0, 300, 30);
        if (!created) {
            qWarning() << "CommandLineSpellCheckTest - could not create a command line:" << message;
            return nullptr;
        }
        TCommandLine* pCommandLine = mpHost->mainConsoleView()->subCommandLineWidget(name);
        if (pCommandLine) {
            pCommandLine->mSaveCommands = false;
        }
        return pCommandLine;
    }

    TCommandLine* freshCommandLine() { return freshCommandLine(freshCommandLineName()); }

    bool runLua(const QString& script) { return mpHost->mLuaInterpreter.compileAndExecuteScript(script); }

    QString luaGlobal(const char* name) const
    {
        lua_State* L = mpHost->mLuaInterpreter.getLuaGlobalState();
        lua_getglobal(L, name);
        const QString value = lua_isstring(L, -1) ? QString::fromUtf8(lua_tostring(L, -1)) : QString();
        lua_pop(L, 1);
        return value;
    }

    void addToUserDictionary(const QString& word)
    {
        mpHost->spellChecker().addWord(word);
        mAddedWords << word;
    }

    // A mark covering only part of the word fails too
    static bool everyCharacterHas(const TCommandLine* pCommandLine, const QString& word, const QTextCharFormat::UnderlineStyle style, const QColor& colour = QColor())
    {
        const int start = pCommandLine->toPlainText().indexOf(word);
        if (start < 0) {
            return false;
        }
        QTextCursor cursor(pCommandLine->document());
        for (int i = 1; i <= word.length(); ++i) {
            // A cursor reports the format of the character before it
            cursor.setPosition(start + i);
            const QTextCharFormat format = cursor.charFormat();
            if (format.underlineStyle() != style || (colour.isValid() && format.underlineColor() != colour)) {
                return false;
            }
        }
        return true;
    }

    static bool markedMisspelt(const TCommandLine* pCommandLine, const QString& word) { return everyCharacterHas(pCommandLine, word, QTextCharFormat::SpellCheckUnderline, QColor(Qt::red)); }

    static bool markedAsTheUsersOwn(const TCommandLine* pCommandLine, const QString& word) { return everyCharacterHas(pCommandLine, word, QTextCharFormat::DashUnderline, QColor(Qt::cyan)); }

    static bool unmarked(const TCommandLine* pCommandLine, const QString& word) { return everyCharacterHas(pCommandLine, word, QTextCharFormat::NoUnderline); }

    // Right-clicks the middle of the word and returns the menu that opened.
    // The menu is parented on the command line, so any left over from an
    // earlier right-click are cleared out first to make the find unambiguous.
    static QMenu* rightClick(TCommandLine* pCommandLine, const QString& word)
    {
        for (QMenu* stale : pCommandLine->findChildren<QMenu*>()) {
            delete stale;
        }
        return rightClickLeavingOtherMenus(pCommandLine, word);
    }

    static QMenu* rightClickLeavingOtherMenus(TCommandLine* pCommandLine, const QString& word)
    {
        const QList<QMenu*> menusBefore = pCommandLine->findChildren<QMenu*>();
        const int start = pCommandLine->toPlainText().indexOf(word);
        if (start < 0) {
            return nullptr;
        }
        QTextCursor cursor(pCommandLine->document());
        cursor.setPosition(start + word.size() / 2);
        const QPoint position = pCommandLine->cursorRect(cursor).center();
        QWidget* pViewport = pCommandLine->viewport();
        QMouseEvent press(QEvent::MouseButtonPress, position, pViewport->mapToGlobal(position), Qt::RightButton, Qt::RightButton, Qt::NoModifier);
        QApplication::sendEvent(pViewport, &press);
        QMouseEvent release(QEvent::MouseButtonRelease, position, pViewport->mapToGlobal(position), Qt::RightButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(pViewport, &release);
        for (QMenu* pMenu : pCommandLine->findChildren<QMenu*>()) {
            if (!menusBefore.contains(pMenu)) {
                return pMenu;
            }
        }
        return nullptr;
    }

    static QAction* findAction(const QMenu* pMenu, const QString& text)
    {
        for (QAction* pAction : pMenu->actions()) {
            if (pAction->text() == text) {
                return pAction;
            }
        }
        return nullptr;
    }

    static QStringList actionTexts(const QMenu* pMenu)
    {
        QStringList texts;
        for (const QAction* pAction : pMenu->actions()) {
            texts << pAction->text();
        }
        return texts;
    }

    static void closeMenu(QMenu* pMenu)
    {
        pMenu->close();
        delete pMenu;
    }

    // Puts the text in and the caret at its end, then has the word the caret is
    // on checked the way a key press has it checked
    static void enterText(TCommandLine* pCommandLine, const QString& text)
    {
        pCommandLine->setPlainText(text);
        pCommandLine->moveCursor(QTextCursor::End);
        QTest::keyClick(pCommandLine, Qt::Key_End);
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

        mpServer = new TelnetServerStub(qApp);
        mpServer->start(mLocalhost, 0);

        mudlet::start();
        mudlet::self()->setupConfig();
        // the first-run tour's application-wide event filter would swallow the
        // key presses below
        TUiTour::rememberShown();
        mudlet::self()->takeOwnershipOfInstanceCoordinator(std::make_unique<MudletInstanceCoordinator>(qsl("MudletInstanceCoordinator")));
        mudlet::self()->init();
        mudlet::self()->setStorePasswordsSecurely(false);
        QDir(MudletApp::getMudletPath(enums::profileHomePath, mHostname)).removeRecursively();

        mpHost = TestProfile::create(mHostname, mLocalhost, QString::number(mpServer->serverPort()));
        QVERIFY2(mpHost, "Could not create the test profile - see the warning above for the step that timed out.");
    }

    void cleanupTestCase()
    {
        mpHost = nullptr;
        delete mpServer;
        mpServer = nullptr;
        if (mudlet::self()) {
            QDir(MudletApp::getMudletPath(enums::profileHomePath, mHostname)).removeRecursively();
            delete mudlet::self();
        }
        mSavedXdg.isNull() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", mSavedXdg);
    }

    void init()
    {
        QVERIFY(mpHost);
        mpHost->setEnableSpellCheck(true);
        mpHost->setUserDictionaryOptions(true, false);
        // hunspell hands back a handle even when it found no files to load
        const QString dictionary = mpHost->getSpellDic();
        const QString dictionaryPath = MudletApp::getMudletPath(enums::hunspellDictionaryPath, dictionary);
        QVERIFY2(QFile::exists(qsl("%1%2.dic").arg(dictionaryPath, dictionary)),
                 qPrintable(qsl("no \"%1\" system dictionary in \"%2\", so nothing below gets checked at all").arg(dictionary, dictionaryPath)));
        QVERIFY2(mpHost->spellChecker().systemHandle(), "the profile has no system dictionary handle, so nothing below gets checked at all");
        QVERIFY2(mpHost->spellChecker().userHandle(), "the profile has no user dictionary to add words to");
    }

    void cleanup()
    {
        for (const QString& word : std::as_const(mAddedWords)) {
            mpHost->spellChecker().removeWord(word);
        }
        mAddedWords.clear();
    }

    void test_aMisspeltWordIsUnderlinedAsItIsTyped()
    {
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);

        QTest::keyClicks(pCommandLine, qsl("qzxfrob"));

        QVERIFY2(markedMisspelt(pCommandLine, qsl("qzxfrob")), "a word no dictionary knows was not marked as misspelt");
    }

    // The control for the test above
    void test_nothingIsUnderlinedWithSpellCheckOff()
    {
        mpHost->setEnableSpellCheck(false);
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);

        QTest::keyClicks(pCommandLine, qsl("qzxfrob"));

        QVERIFY2(unmarked(pCommandLine, qsl("qzxfrob")), "a word was marked with spell check off");
    }

    // Undo takes back the typing, not just the mark the key added after it, and
    // Redo brings both back
    void test_undoAndRedoTakeBackTypingWithSpellCheckOn()
    {
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);
        QTest::keyClicks(pCommandLine, qsl("qzxfrob"));
        QVERIFY(markedMisspelt(pCommandLine, qsl("qzxfrob")));

        // One step for the whole run of typing, as with spell check off
        QTest::keySequence(pCommandLine, QKeySequence::Undo);
        QCOMPARE(pCommandLine->toPlainText(), QString());

        QTest::keySequence(pCommandLine, QKeySequence::Redo);
        QCOMPARE(pCommandLine->toPlainText(), qsl("qzxfrob"));
        QVERIFY2(markedMisspelt(pCommandLine, qsl("qzxfrob")), "the word Redo brought back lost its mark");
    }

    // Undo puts the caret back where the edit was, so typing after it carries on
    // there rather than at the start of the line
    void test_undoLeavesTheCaretWhereTheEditWas()
    {
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);
        QTest::keyClicks(pCommandLine, qsl("go north"));
        QTest::keyClick(pCommandLine, Qt::Key_Backspace);

        QTest::keySequence(pCommandLine, QKeySequence::Undo);

        QCOMPARE(pCommandLine->toPlainText(), qsl("go north"));
        QCOMPARE(pCommandLine->textCursor().position(), 8);
    }

    // A word's mark stays on the word: what is typed after it, even straight after
    // an Undo, starts unmarked
    void test_aSpaceTypedAfterUndoIsNotMarked()
    {
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);
        QTest::keyClicks(pCommandLine, qsl("qzxfrob"));
        QTest::keyClick(pCommandLine, Qt::Key_Backspace);
        QTest::keySequence(pCommandLine, QKeySequence::Undo);
        QCOMPARE(pCommandLine->toPlainText(), qsl("qzxfrob"));

        QTest::keyClicks(pCommandLine, qsl(" go"));

        QTextCursor space(pCommandLine->document());
        space.setPosition(8);
        QCOMPARE(space.charFormat().underlineStyle(), QTextCharFormat::NoUnderline);
        QVERIFY(markedMisspelt(pCommandLine, qsl("qzxfrob")));
    }

    // The menu's Undo, like a mouse click, puts the caret at the end of a marked
    // word without a key press, and the space typed there must still start unmarked
    void test_aSpaceTypedAfterTheMenusUndoIsNotMarked()
    {
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);
        QTest::keyClicks(pCommandLine, qsl("go qzxfrob"));
        QTest::keyClick(pCommandLine, Qt::Key_Backspace);
        pCommandLine->undo();
        QCOMPARE(pCommandLine->toPlainText(), qsl("go qzxfrob"));

        QTest::keyClicks(pCommandLine, qsl(" ab"));

        QTextCursor space(pCommandLine->document());
        space.setPosition(11);
        QCOMPARE(space.charFormat().underlineStyle(), QTextCharFormat::NoUnderline);
    }

    // Spaces belong to the run of typing, as they do with spell check off
    void test_undoTakesBackSeveralTypedWordsAtOnce()
    {
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);
        QTest::keyClicks(pCommandLine, qsl("qzxa qzxb qzxc"));

        QTest::keySequence(pCommandLine, QKeySequence::Undo);

        QCOMPARE(pCommandLine->toPlainText(), QString());
    }

    // Switching spell check on rechecks the whole line outside any key press. Undo
    // must get past that recheck too, with the bare Ctrl a real Ctrl+Z starts with.
    void test_undoGetsPastARecheckOfTheWholeLine()
    {
        TCommandLine* pCommandLine = mpHost->mainConsoleView()->mpCommandLine;
        QVERIFY(pCommandLine);
        const auto clearTheLine = qScopeGuard([pCommandLine]() {
            pCommandLine->clear();
        });
        pCommandLine->clear();
        QTest::keyClicks(pCommandLine, qsl("qzxab"));
        mpHost->setEnableSpellCheck(false);
        QTest::keyClicks(pCommandLine, qsl("cd"));
        mpHost->setEnableSpellCheck(true);
        mpHost->setUserDictionaryOptions(true, false);
        QTest::keyClicks(pCommandLine, qsl("ef"));

        for (int presses = 0; presses < 10 && !pCommandLine->toPlainText().isEmpty(); ++presses) {
            QTest::keyClick(pCommandLine, Qt::Key_Control);
            QTest::keySequence(pCommandLine, QKeySequence::Undo);
        }

        QVERIFY2(pCommandLine->toPlainText().isEmpty(), qPrintable(qsl("Undo stuck at \"%1\"").arg(pCommandLine->toPlainText())));
    }

    // Deleting is undone as typing is
    void test_undoTakesBackBackspaceWithSpellCheckOn()
    {
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);
        QTest::keyClicks(pCommandLine, qsl("qzxfrob"));
        QTest::keyClick(pCommandLine, Qt::Key_Backspace);
        QTest::keyClick(pCommandLine, Qt::Key_Backspace);
        QCOMPARE(pCommandLine->toPlainText(), qsl("qzxfr"));

        QTest::keySequence(pCommandLine, QKeySequence::Undo);

        QCOMPARE(pCommandLine->toPlainText(), qsl("qzxfrob"));
    }

    // The mark is set inside the key's own edit, which must still count as the
    // player's typing - that is what moves it into a password box that opens
    void test_typingWithSpellCheckOnIsStillThePlayersOwn()
    {
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);

        QTest::keyClicks(pCommandLine, qsl("qzxfrob"));
        QVERIFY(pCommandLine->playerTypedLine());

        QTest::keyClick(pCommandLine, Qt::Key_Backspace);
        QVERIFY(pCommandLine->playerTypedLine());
    }

    // A paste is an edit of its own inside the key's, and must not end the key's
    void test_pastingWithSpellCheckOnIsStillThePlayersOwn()
    {
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);
        QGuiApplication::clipboard()->setText(qsl("pasted"));

        QTest::keySequence(pCommandLine, QKeySequence::Paste);

        QCOMPARE(pCommandLine->toPlainText(), qsl("pasted"));
        QVERIFY(pCommandLine->playerTypedLine());
    }

    void test_editingNearTheEndOfAScrolledLine_data()
    {
        QTest::addColumn<QString>("edit");
        QTest::newRow("typed key") << qsl("key");
        QTest::newRow("paste") << qsl("paste");
        QTest::newRow("input method") << qsl("input method");
    }

    // The key, paste or commit is laid out only once spell check has marked it, but Qt scrolls to the caret
    // before that, and the line's old layout has no place for a caret past where the text used to end
    void test_editingNearTheEndOfAScrolledLine()
    {
        QFETCH(QString, edit);
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);
        QTest::keyClicks(pCommandLine, qsl("look at the very long line of text that wraps onto the next row of this line"));
        QTest::keyClick(pCommandLine, Qt::Key_Left);
        QVERIFY2(pCommandLine->verticalScrollBar()->value() > 0, "the line did not scroll, so Qt never tries to bring the caret into view");

        if (edit == qsl("key")) {
            QTest::keyClicks(pCommandLine, qsl("x"));
        } else if (edit == qsl("paste")) {
            QGuiApplication::clipboard()->setText(qsl("x"));
            QTest::keySequence(pCommandLine, QKeySequence::Paste);
        } else {
            QInputMethodEvent commit;
            commit.setCommitString(qsl("x"));
            QApplication::sendEvent(pCommandLine, &commit);
        }

        QVERIFY(pCommandLine->toPlainText().endsWith(qsl("linxe")));
        QVERIFY(pCommandLine->viewport()->rect().contains(pCommandLine->cursorRect()));
    }

    // Unwrapping a row moves the lines below it up, so they must be repainted where they now are
    void test_unwrappingARowRepaintsTheLinesBelowIt()
    {
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);
        QTest::keyClicks(pCommandLine, qsl("look at "));
        for (int keys = 0; keys < 500 && pCommandLine->document()->firstBlock().lineCount() < 2; ++keys) {
            QTest::keyClick(pCommandLine, Qt::Key_X);
        }
        QCOMPARE(pCommandLine->document()->firstBlock().lineCount(), 2);
        for (int lines = 0; lines < 3; ++lines) {
            QTest::keyClick(pCommandLine, Qt::Key_Return, Qt::ShiftModifier);
            QTest::keyClicks(pCommandLine, qsl("ab"));
        }
        // More rows than fit both before and after the Backspace, so neither centering the rows nor scrolling repaints the whole line anyway
        const int rowHeight = qCeil(pCommandLine->document()->firstBlock().layout()->lineAt(0).height());
        pCommandLine->resize(pCommandLine->width(), 3 * rowHeight);
        pCommandLine->moveCursor(QTextCursor::Start);
        QTextCursor endOfFirstLine(pCommandLine->document()->firstBlock());
        endOfFirstLine.movePosition(QTextCursor::EndOfBlock);
        pCommandLine->setTextCursor(endOfFirstLine);
        const QRect caret = pCommandLine->cursorRect();
        const QRect wrappedRow(0, caret.top(), pCommandLine->viewport()->width(), caret.height());
        QVERIFY2(pCommandLine->viewport()->rect().contains(wrappedRow), "the wrapped row is not in view, so a stale copy of it could not be seen");

        QSignalSpy repaints(pCommandLine, &QPlainTextEdit::updateRequest);
        QTest::keyClick(pCommandLine, Qt::Key_Backspace);

        QCOMPARE(pCommandLine->document()->firstBlock().lineCount(), 1);
        QRegion repainted;
        for (const QList<QVariant>& repaint : std::as_const(repaints)) {
            repainted += repaint.at(0).toRect();
        }
        QVERIFY2((QRegion(wrappedRow) - repainted).isEmpty(), "the row the line unwrapped from was not repainted, so it still shows the text that left it");
    }

    // Shift pressed alone for a capital is part of the run, not an edit
    void test_undoTakesBackTypingWithACapitalInIt()
    {
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);
        QTest::keyClicks(pCommandLine, qsl("go "));
        QTest::keyClick(pCommandLine, Qt::Key_Shift);
        QTest::keyClicks(pCommandLine, qsl("North"));

        QTest::keySequence(pCommandLine, QKeySequence::Undo);

        QCOMPARE(pCommandLine->toPlainText(), QString());
    }

    // Moving the caret without a key, as a click does, ends the run of typing
    void test_typingAfterTheCaretMovedIsUndoneOnItsOwn()
    {
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);
        QTest::keyClicks(pCommandLine, qsl("go north"));
        QTextCursor caret = pCommandLine->textCursor();
        caret.setPosition(2);
        pCommandLine->setTextCursor(caret);
        QTest::keyClicks(pCommandLine, qsl("x"));
        QCOMPARE(pCommandLine->toPlainText(), qsl("gox north"));

        QTest::keySequence(pCommandLine, QKeySequence::Undo);

        QCOMPARE(pCommandLine->toPlainText(), qsl("go north"));
    }

    void test_typingIntoAMisspeltWordMarksTheLetterTyped()
    {
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);
        QTest::keyClicks(pCommandLine, qsl("qzxfrob"));
        for (int i = 0; i < 3; ++i) {
            QTest::keyClick(pCommandLine, Qt::Key_Left);
        }

        QTest::keyClicks(pCommandLine, qsl("z"));

        QCOMPARE(pCommandLine->toPlainText(), qsl("qzxfzrob"));
        QVERIFY2(markedMisspelt(pCommandLine, qsl("qzxfzrob")), "the letter typed into a misspelt word was left out of its mark");
    }

    // Typing over a selection replaces it, so it is a step of its own even where
    // the selection ends at the caret the last typing left
    void test_typingOverASelectionIsUndoneOnItsOwn()
    {
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);
        QTest::keyClicks(pCommandLine, qsl("go qzxfrob"));
        QTextCursor selection = pCommandLine->textCursor();
        selection.setPosition(3);
        selection.setPosition(10, QTextCursor::KeepAnchor);
        pCommandLine->setTextCursor(selection);
        QTest::keyClicks(pCommandLine, qsl("x"));
        QCOMPARE(pCommandLine->toPlainText(), qsl("go x"));

        QTest::keySequence(pCommandLine, QKeySequence::Undo);

        QCOMPARE(pCommandLine->toPlainText(), qsl("go qzxfrob"));
    }

    void test_selectingTheLineKeepsItsMarks()
    {
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);
        QTest::keyClicks(pCommandLine, qsl("qzxfrob qzxgrok"));
        const int undoRecords = pCommandLine->document()->availableUndoSteps();

        QTest::keySequence(pCommandLine, QKeySequence::SelectAll);
        QTest::keyClick(pCommandLine, Qt::Key_Left, Qt::ShiftModifier);

        QVERIFY(pCommandLine->textCursor().hasSelection());
        QVERIFY2(markedMisspelt(pCommandLine, qsl("qzxfrob")), "selecting the line took the mark off the first word");
        QVERIFY2(markedMisspelt(pCommandLine, qsl("qzxgrok")), "selecting the line took the mark off the last word");
        QCOMPARE(pCommandLine->document()->availableUndoSteps(), undoRecords);
    }

    void test_undoTakesBackARunOfDeleteWithSpellCheckOn()
    {
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);
        QTest::keyClicks(pCommandLine, qsl("qzxfrob"));
        QTest::keyClick(pCommandLine, Qt::Key_Home);
        QTest::keyClick(pCommandLine, Qt::Key_Delete);
        QTest::keyClick(pCommandLine, Qt::Key_Delete);
        QCOMPARE(pCommandLine->toPlainText(), qsl("xfrob"));

        QTest::keySequence(pCommandLine, QKeySequence::Undo);

        QCOMPARE(pCommandLine->toPlainText(), qsl("qzxfrob"));
    }

    // Rechecking a word that keeps its mark changes nothing, so moving the caret about
    // must not pile up records on an undo stack that only clearing the line empties
    void test_movingTheCaretAddsNothingToUndo()
    {
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);
        QTest::keyClicks(pCommandLine, qsl("qzxfrob qzxgrok"));
        const int undoRecords = pCommandLine->document()->availableUndoSteps();

        for (int i = 0; i < 10; ++i) {
            QTest::keyClick(pCommandLine, Qt::Key_Left);
        }
        for (int i = 0; i < 10; ++i) {
            QTest::keyClick(pCommandLine, Qt::Key_Right);
        }

        QCOMPARE(pCommandLine->document()->availableUndoSteps(), undoRecords);
        QVERIFY(markedMisspelt(pCommandLine, qsl("qzxfrob")));
        QVERIFY(markedMisspelt(pCommandLine, qsl("qzxgrok")));
    }

    // Grouping a key with its mark is for spell check alone: without it Qt still
    // merges a run of typing into the one step it always was
    void test_undoTakesBackAWholeRunOfTypingWithSpellCheckOff()
    {
        mpHost->setEnableSpellCheck(false);
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);
        QTest::keyClicks(pCommandLine, qsl("qzxfrob"));

        QTest::keySequence(pCommandLine, QKeySequence::Undo);

        QCOMPARE(pCommandLine->toPlainText(), QString());
    }

    // A word the player added themselves is still not in the system dictionary,
    // and gets a mark of its own to say where it was found
    void test_aWordFromTheUserDictionaryGetsADashedUnderline()
    {
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);
        addToUserDictionary(qsl("qzxmyword"));

        QTest::keyClicks(pCommandLine, qsl("qzxmyword"));

        QVERIFY2(markedAsTheUsersOwn(pCommandLine, qsl("qzxmyword")), "a word from the user dictionary was not marked as the player's own");
    }

    // Switching spell check in the preferences reaches text already sitting in
    // the main command line: on marks every word in it, off takes the marks away
    void test_switchingSpellCheckRechecksTheWholeMainCommandLine()
    {
        TCommandLine* pCommandLine = mpHost->mainConsoleView()->mpCommandLine;
        QVERIFY(pCommandLine);
        const auto clearTheLine = qScopeGuard([pCommandLine]() {
            pCommandLine->clear();
        });
        mpHost->setEnableSpellCheck(false);
        mpHost->setUserDictionaryOptions(true, false);
        pCommandLine->setPlainText(qsl("qzxfirst qzxsecond qzxthird"));
        QVERIFY(unmarked(pCommandLine, qsl("qzxfirst")));
        QVERIFY(unmarked(pCommandLine, qsl("qzxthird")));

        // the order dlgProfilePreferences applies them in
        mpHost->setEnableSpellCheck(true);
        mpHost->setUserDictionaryOptions(true, false);

        QVERIFY2(markedMisspelt(pCommandLine, qsl("qzxfirst")), "turning spell check on did not check the first word already in the line");
        QVERIFY2(markedMisspelt(pCommandLine, qsl("qzxsecond")), "turning spell check on did not check a word in the middle of the line");
        QVERIFY2(markedMisspelt(pCommandLine, qsl("qzxthird")), "turning spell check on did not check the last word already in the line");

        mpHost->setEnableSpellCheck(false);
        mpHost->setUserDictionaryOptions(true, false);

        QVERIFY2(unmarked(pCommandLine, qsl("qzxfirst")), "turning spell check off left a word marked");
        QVERIFY2(unmarked(pCommandLine, qsl("qzxthird")), "turning spell check off left a word marked");
    }

    void test_switchingSpellCheckOnChecksWordsNextToPunctuationAndSpaces_data()
    {
        QTest::addColumn<QString>("text");
        QTest::newRow("comma after the first word") << qsl("qzxfirst, qzxsecond qzxthird");
        QTest::newRow("comma and full stop") << qsl("qzxfirst qzxsecond, qzxthird.");
        QTest::newRow("leading and doubled spaces") << qsl(" qzxfirst  qzxsecond qzxthird");
        QTest::newRow("parentheses and a hyphen") << qsl("(qzxfirst) qzxsecond-qzxthird");
        QTest::newRow("runs of dots and exclamation marks") << qsl("qzxfirst... qzxsecond qzxthird!!!");
    }

    void test_switchingSpellCheckOnChecksWordsNextToPunctuationAndSpaces()
    {
        QFETCH(QString, text);
        TCommandLine* pCommandLine = mpHost->mainConsoleView()->mpCommandLine;
        QVERIFY(pCommandLine);
        const auto clearTheLine = qScopeGuard([pCommandLine]() {
            pCommandLine->clear();
        });
        mpHost->setEnableSpellCheck(false);
        mpHost->setUserDictionaryOptions(true, false);
        pCommandLine->setPlainText(text);
        QVERIFY(unmarked(pCommandLine, qsl("qzxfirst")));

        mpHost->setEnableSpellCheck(true);
        mpHost->setUserDictionaryOptions(true, false);

        QVERIFY2(markedMisspelt(pCommandLine, qsl("qzxfirst")), "the first word was not checked");
        QVERIFY2(markedMisspelt(pCommandLine, qsl("qzxsecond")), "the second word was not checked");
        QVERIFY2(markedMisspelt(pCommandLine, qsl("qzxthird")), "the third word was not checked");
    }

    void test_typingIntoAWordRechecksItEvenBeforePunctuation_data()
    {
        QTest::addColumn<QString>("text");
        QTest::newRow("a space after it") << qsl("qzxgood bar");
        QTest::newRow("a comma after it") << qsl("qzxgood, bar");
        QTest::newRow("a full stop after it") << qsl("qzxgood.");
        QTest::newRow("in parentheses") << qsl("(qzxgood) bar");
    }

    // Typing onto the end of a word from the user dictionary makes it a word
    // in neither, whatever follows it
    void test_typingIntoAWordRechecksItEvenBeforePunctuation()
    {
        QFETCH(QString, text);
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);
        addToUserDictionary(qsl("qzxgood"));
        pCommandLine->setPlainText(text);
        QVERIFY(unmarked(pCommandLine, qsl("qzxgood")));
        QTextCursor caret(pCommandLine->document());
        caret.setPosition(text.indexOf(qsl("qzxgood")) + qsl("qzxgood").size());
        pCommandLine->setTextCursor(caret);

        QTest::keyClick(pCommandLine, Qt::Key_X);

        QVERIFY2(pCommandLine->toPlainText().contains(qsl("qzxgoodx")), qPrintable(pCommandLine->toPlainText()));
        QVERIFY2(markedMisspelt(pCommandLine, qsl("qzxgoodx")), "the word being typed was not checked");
    }

    void test_rightClickingAMisspeltWordOffersToAddIt()
    {
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);
        // the caret ends up on the last word, not the one right-clicked
        enterText(pCommandLine, qsl("qzxnewword qzxother"));
        QVERIFY(!mpHost->spellChecker().wordSet().contains(qsl("qzxnewword")));

        QMenu* pMenu = rightClick(pCommandLine, qsl("qzxnewword"));
        QVERIFY2(pMenu, "right-clicking the command line opened no menu");
        QAction* pAdd = findAction(pMenu, TCommandLine::tr("Add to user dictionary"));
        QAction* pRemove = findAction(pMenu, TCommandLine::tr("Remove from user dictionary"));
        QVERIFY2(pAdd && pRemove, qPrintable(actionTexts(pMenu).join(qsl(" | "))));
        QVERIFY2(pAdd->isEnabled(), "a word in neither dictionary could not be added");
        QVERIFY2(!pRemove->isEnabled(), "a word that is not in the user dictionary was offered for removal");
        // the profile's own dictionary has no suggestions for a word it has never seen
        QVERIFY2(findAction(pMenu, TCommandLine::tr("no suggestions (profile)")), qPrintable(actionTexts(pMenu).join(qsl(" | "))));

        pAdd->trigger();
        mAddedWords << qsl("qzxnewword");
        closeMenu(pMenu);

        QVERIFY2(mpHost->spellChecker().wordSet().contains(qsl("qzxnewword")), "choosing to add the word did not put it in the user dictionary");
        QVERIFY2(markedAsTheUsersOwn(pCommandLine, qsl("qzxnewword")), "the added word was not rechecked");
        QVERIFY(markedMisspelt(pCommandLine, qsl("qzxother")));
    }

    void test_rightClickingAUserDictionaryWordOffersToRemoveIt()
    {
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);
        addToUserDictionary(qsl("qzxoldword"));
        enterText(pCommandLine, qsl("qzxoldword"));
        QVERIFY(markedAsTheUsersOwn(pCommandLine, qsl("qzxoldword")));
        // move the caret off the word that will be right-clicked
        QTest::keyClicks(pCommandLine, qsl(" look"));
        QVERIFY(markedAsTheUsersOwn(pCommandLine, qsl("qzxoldword")));

        QMenu* pMenu = rightClick(pCommandLine, qsl("qzxoldword"));
        QVERIFY2(pMenu, "right-clicking the command line opened no menu");
        QAction* pAdd = findAction(pMenu, TCommandLine::tr("Add to user dictionary"));
        QAction* pRemove = findAction(pMenu, TCommandLine::tr("Remove from user dictionary"));
        QVERIFY2(pAdd && pRemove, qPrintable(actionTexts(pMenu).join(qsl(" | "))));
        QVERIFY2(!pAdd->isEnabled(), "a word already in the user dictionary was offered to be added again");
        QVERIFY2(pRemove->isEnabled(), "a word in the user dictionary could not be removed");

        pRemove->trigger();
        closeMenu(pMenu);

        QVERIFY2(!mpHost->spellChecker().wordSet().contains(qsl("qzxoldword")), "choosing to remove the word left it in the user dictionary");
        QVERIFY2(markedMisspelt(pCommandLine, qsl("qzxoldword")), "the removed word was not rechecked");
    }

    // A suggestion from the user dictionary replaces the word that was
    // right-clicked, and only that word
    void test_choosingASuggestionReplacesTheWord()
    {
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);
        // two letters swapped, which hunspell always tries
        addToUserDictionary(qsl("qzxforb"));
        enterText(pCommandLine, qsl("say qzxfrob now"));

        QMenu* pMenu = rightClick(pCommandLine, qsl("qzxfrob"));
        QVERIFY2(pMenu, "right-clicking the command line opened no menu");
        QAction* pSuggestion = findAction(pMenu, qsl("qzxforb"));
        QVERIFY2(pSuggestion, qPrintable(actionTexts(pMenu).join(qsl(" | "))));
        QVERIFY(pSuggestion->isEnabled());

        pSuggestion->trigger();
        closeMenu(pMenu);

        QCOMPARE(pCommandLine->toPlainText(), qsl("say qzxforb now"));
        QVERIFY2(markedAsTheUsersOwn(pCommandLine, qsl("qzxforb")), "the chosen spelling was not rechecked");
        QCOMPARE(pCommandLine->textCursor().position(), pCommandLine->toPlainText().size());
        QVERIFY(!pCommandLine->textCursor().hasSelection());
    }

    // Short words are not checked, so neither are they offered anything
    void test_rightClickingAShortWordOffersNoSpellings()
    {
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);
        enterText(pCommandLine, qsl("qz"));

        QMenu* pMenu = rightClick(pCommandLine, qsl("qz"));
        QVERIFY2(pMenu, "right-clicking the command line opened no menu");
        QVERIFY2(!findAction(pMenu, TCommandLine::tr("Add to user dictionary")), qPrintable(actionTexts(pMenu).join(qsl(" | "))));
        closeMenu(pMenu);
    }

    // A word the line does not underline is not one to correct, so it gets the standard menu alone
    void test_rightClickingAWordSpeltRightOffersNoSpellings()
    {
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);
        // too short to be checked, so its menu is the standard one
        enterText(pCommandLine, qsl("qz look"));
        QVERIFY(unmarked(pCommandLine, qsl("look")));
        QMenu* pStandardMenu = rightClick(pCommandLine, qsl("qz"));
        QVERIFY2(pStandardMenu, "right-clicking the command line opened no menu");
        const QStringList standardEntries = actionTexts(pStandardMenu);
        closeMenu(pStandardMenu);

        QMenu* pMenu = rightClick(pCommandLine, qsl("look"));
        QVERIFY2(pMenu, "right-clicking the command line opened no menu");
        const QStringList entries = actionTexts(pMenu);
        closeMenu(pMenu);
        QCOMPARE(entries, standardEntries);
    }

    // The system dictionary's own suggestions are what the menu is for
    void test_rightClickingANearMissOffersTheRealWord()
    {
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);
        QTest::keyClicks(pCommandLine, qsl("lokk qzxother"));
        QVERIFY(markedMisspelt(pCommandLine, qsl("lokk")));

        QMenu* pMenu = rightClick(pCommandLine, qsl("lokk"));
        QVERIFY2(pMenu, "right-clicking the command line opened no menu");
        const QStringList entries = actionTexts(pMenu);
        closeMenu(pMenu);
        QVERIFY2(entries.contains(qsl("look")), qPrintable(entries.join(qsl(" | "))));
        QVERIFY2(!entries.contains(TCommandLine::tr("no suggestions (system)")), qPrintable(entries.join(qsl(" | "))));
    }

    // Nothing is underlined without a dictionary, so nothing is offered either
    void test_rightClickingWithNoDictionaryOffersNoSpellings()
    {
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);
        enterText(pCommandLine, qsl("qzxnodict"));
        // nothing may return early before the profile's dictionary is put back, or every later init() fails
        const QString dictionary = mpHost->getSpellDic();
        mpHost->setSpellDic(qsl("qq_QZX"));
        const bool dictionaryLoaded = mpHost->spellChecker().systemHandle();

        QMenu* pMenu = rightClick(pCommandLine, qsl("qzxnodict"));
        const QString texts = pMenu ? actionTexts(pMenu).join(qsl(" | ")) : QString();
        if (pMenu) {
            closeMenu(pMenu);
        }
        mpHost->setSpellDic(dictionary);
        QVERIFY(!dictionaryLoaded);
        QVERIFY2(pMenu, "right-clicking the command line opened no menu");
        QVERIFY2(!texts.contains(TCommandLine::tr("Add to user dictionary")) && !texts.contains(TCommandLine::tr("no suggestions (system)")), qPrintable(texts));
        QVERIFY(mpHost->spellChecker().systemHandle());
    }

    // Scripts add their own entries to the menu, which raise the event they
    // were given when chosen, and can take them away again
    void test_aMenuEntryFromAScriptRaisesItsEvent()
    {
        mpHost->setEnableSpellCheck(false);
        const QString name = freshCommandLineName();
        TCommandLine* pCommandLine = freshCommandLine(name);
        QVERIFY(pCommandLine);
        enterText(pCommandLine, qsl("look"));
        QVERIFY(runLua(qsl("cmdLineMenuEventSeen = ''\n"
                           "registerAnonymousEventHandler('cmdLineSpellTestMenuEvent', function(event) cmdLineMenuEventSeen = event end)\n"
                           "addCommandLineMenuEvent('%1', 'Do the thing', 'cmdLineSpellTestMenuEvent')")
                               .arg(name)));

        QMenu* pMenu = rightClick(pCommandLine, qsl("look"));
        QVERIFY2(pMenu, "right-clicking the command line opened no menu");
        QAction* pEntry = findAction(pMenu, qsl("Do the thing"));
        QVERIFY2(pEntry, qPrintable(actionTexts(pMenu).join(qsl(" | "))));
        QCOMPARE(luaGlobal("cmdLineMenuEventSeen"), QString());

        pEntry->trigger();
        closeMenu(pMenu);

        QCOMPARE(luaGlobal("cmdLineMenuEventSeen"), qsl("cmdLineSpellTestMenuEvent"));

        QVERIFY(runLua(qsl("removeCommandLineMenuEvent('%1', 'Do the thing')").arg(name)));
        pMenu = rightClick(pCommandLine, qsl("look"));
        QVERIFY2(pMenu, "right-clicking the command line opened no menu");
        QVERIFY2(!findAction(pMenu, qsl("Do the thing")), "a removed menu entry was still offered");
        closeMenu(pMenu);
    }

    // Every right-click builds a new menu, so one the user dismisses has to go
    // away together with its entries instead of piling up on the command line
    void test_aDismissedMenuIsDeletedWithItsEntries_data()
    {
        QTest::addColumn<bool>("chooseAnEntry");
        QTest::newRow("dismissed with Escape") << false;
        QTest::newRow("an entry chosen with Return") << true;
    }

    void test_aDismissedMenuIsDeletedWithItsEntries()
    {
        QFETCH(bool, chooseAnEntry);
        const QString name = freshCommandLineName();
        TCommandLine* pCommandLine = freshCommandLine(name);
        QVERIFY(pCommandLine);
        enterText(pCommandLine, qsl("qzxleaky"));
        QVERIFY(markedMisspelt(pCommandLine, qsl("qzxleaky")));
        QVERIFY(runLua(qsl("addCommandLineMenuEvent('%1', 'Leak check', 'cmdLineSpellTestLeakEvent')").arg(name)));
        const qsizetype actionsBefore = pCommandLine->findChildren<QAction*>().size();

        QList<QPointer<QObject>> built;
        for (int i = 0; i < 3; ++i) {
            QMenu* pMenu = rightClickLeavingOtherMenus(pCommandLine, qsl("qzxleaky"));
            QVERIFY2(pMenu, "right-clicking the command line opened no menu");
            QVERIFY2(findAction(pMenu, qsl("Add to user dictionary")), qPrintable(actionTexts(pMenu).join(qsl(" | "))));
            QAction* pEntry = findAction(pMenu, qsl("Leak check"));
            QVERIFY2(pEntry, qPrintable(actionTexts(pMenu).join(qsl(" | "))));
            built << pMenu;
            for (QAction* pAction : pMenu->actions()) {
                built << pAction;
            }
            if (chooseAnEntry) {
                pMenu->setActiveAction(pEntry);
                QTest::keyClick(pMenu, Qt::Key_Return);
            } else {
                QTest::keyClick(pMenu, Qt::Key_Escape);
            }
        }

        const auto stillAlive = [&built]() {
            return std::count_if(built.cbegin(), built.cend(), [](const QPointer<QObject>& pObject) {
                return !pObject.isNull();
            });
        };
        QTRY_COMPARE_WITH_TIMEOUT(stillAlive(), 0, 2s);
        QCOMPARE(pCommandLine->findChildren<QMenu*>().size(), 0);
        QCOMPARE(pCommandLine->findChildren<QAction*>().size(), actionsBefore);
    }
};

#include "CommandLineSpellCheckTest.moc"
MUDLET_GROUPED_TEST_MAIN(CommandLineSpellCheckTest)

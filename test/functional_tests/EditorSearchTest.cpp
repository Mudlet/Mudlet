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
 * The editor's search box walks the seven item units itself and files each hit
 * into a result tree with private data roles saying which field it came from -
 * none of which Lua can see or drive, so a spec cannot check that a match in a
 * button's stylesheet or a script's event handler is found and labelled.
 */

#include <QComboBox>
#include <QElapsedTimer>
#include <QHeaderView>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QTemporaryDir>
#include <QTreeWidget>
#include <QScopeGuard>
#include <QThread>
#include <QtTest/QtTest>
#include <chrono>
#include <functional>

#include "Host.h"
#include "HostDialogs.h"
#include "MudletInstanceCoordinator.h"
#include "MudletApp.h"
#include "PortableModeTestHelper.h"
#include "ProfileTestHelper.h"
#include "ActionUnit.h"
#include "AliasUnit.h"
#include "KeyUnit.h"
#include "ScriptUnit.h"
#include "SearchResultDelegate.h"
#include "TAction.h"
#include "TAlias.h"
#include "TKey.h"
#include "TLuaInterpreter.h"
#include "TScript.h"
#include "TTimer.h"
#include "TimerUnit.h"
#include "TTrigger.h"
#include "TelnetServerStub.h"
#include "ctelnet.h"
#include "dlgSourceEditorFindArea.h"
#include "dlgTriggerEditor.h"
#include "edbee/models/textdocument.h"
#include "edbee/models/textrange.h"
#include "edbee/texteditorcontroller.h"
#include "edbee/texteditorwidget.h"
#include "mudlet.h"
#include "uiDesign.h"

#include "GroupedTest.h"
#include "PixelTestHelper.h"

using namespace std::chrono_literals;

class EditorSearchTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;
    TelnetServerStub* mpServer = nullptr;
    Host* mpHost = nullptr;
    dlgTriggerEditor* mpEditor = nullptr;
    const QString mProfileName = qsl("EditorSearch-Test-Profile");
    const QString mLocalhost = qsl("localhost");
    // Deliberately a nonsense word, so every hit found is one this test planted
    const QString mNeedle = qsl("qaHaystack");
    const QString mLoneNeedle = qsl("qaSolitary");

    void deleteProfileDirectory(const QString& profileName)
    {
        QDir dir(MudletApp::getMudletPath(enums::profileHomePath, profileName));
        if (dir.exists()) {
            dir.removeRecursively();
        }
    }

    void search(const QString& term)
    {
        auto* box = mpEditor->comboBox_searchTerms;
        box->clear();
        box->addItem(term);
        mpEditor->slot_searchMudletItems(0);
    }

    // Each matched item is a heading row with every match, the first included, as a
    // child; SearchResultDelegate paints the rows from the roles below, not from columns
    static QString typeOf(const QTreeWidgetItem* row) { return row->data(0, uiDesign::SearchResultDelegate::TypeLabelRole).toString(); }
    static QString titleOf(const QTreeWidgetItem* row) { return row->data(0, uiDesign::SearchResultDelegate::TitleRole).toString(); }
    static QString whereOf(const QTreeWidgetItem* row) { return row->data(0, uiDesign::SearchResultDelegate::WhereRole).toString(); }
    static int kindOf(const QTreeWidgetItem* row) { return row->data(0, uiDesign::SearchResultDelegate::RowKindRole).toInt(); }
    static bool isNotice(const QTreeWidgetItem* row)
    {
        const int kind = kindOf(row);
        return kind == uiDesign::SearchResultDelegate::NoticeRow || kind == uiDesign::SearchResultDelegate::ActionRow;
    }

    QTreeWidgetItem* offerToSearchVariables() const
    {
        auto* results = mpEditor->treeWidget_searchResults;
        for (int i = 0, total = results->topLevelItemCount(); i < total; ++i) {
            QTreeWidgetItem* top = results->topLevelItem(i);
            if (kindOf(top) == uiDesign::SearchResultDelegate::ActionRow) {
                return top;
            }
        }
        return nullptr;
    }

    QStringList resultsFor(const QString& itemType) const
    {
        QStringList found;
        auto* results = mpEditor->treeWidget_searchResults;
        for (int i = 0, total = results->topLevelItemCount(); i < total; ++i) {
            QTreeWidgetItem* top = results->topLevelItem(i);
            if (isNotice(top) || typeOf(top) != itemType) {
                continue;
            }
            for (int j = 0, children = top->childCount(); j < children; ++j) {
                found << whereOf(top->child(j));
            }
        }
        return found;
    }

    // The rebuild doCleanReset() asks for is only queued, so it is over when the
    // items planted behind the editor's back are in its trees - which is what
    // this waits for, rather than for a length of time the machine gets to
    // decide the meaning of.
    bool waitForTreeToHold(const QString& name) const
    {
        return QTest::qWaitFor([this, &name]() {
            return !mpEditor->treeWidget_triggers->findItems(name, Qt::MatchCaseSensitive | Qt::MatchFixedString | Qt::MatchRecursive, 0).isEmpty();
        });
    }

    QTreeWidgetItem* topLevelResultFor(const QString& itemType) const
    {
        auto* results = mpEditor->treeWidget_searchResults;
        for (int i = 0, total = results->topLevelItemCount(); i < total; ++i) {
            QTreeWidgetItem* top = results->topLevelItem(i);
            if (!isNotice(top) && typeOf(top) == itemType) {
                return top;
            }
        }
        return nullptr;
    }

    // One line per row, children indented: the columns, the jump data bar the id (see verifyResultIds()), " +" if expanded
    QStringList describeResults() const
    {
        const auto describe = [](const QTreeWidgetItem* item, const QString& indent) {
            return qsl("%1%2|%3|%4|%5").arg(indent, item->text(0), item->text(1), item->text(2), item->text(3))
                   + qsl(" name=%1 view=%2 type=%3 line=%4 pos=%5 index=%6%7")
                             .arg(item->data(0, dlgTriggerEditor::NameRole).toString())
                             .arg(item->data(0, dlgTriggerEditor::ItemRole).toInt())
                             .arg(item->data(0, dlgTriggerEditor::TypeRole).toInt())
                             .arg(item->data(0, dlgTriggerEditor::PatternOrLineRole).toInt())
                             .arg(item->data(0, dlgTriggerEditor::PositionRole).toInt())
                             .arg(item->data(0, dlgTriggerEditor::IndexRole).toInt())
                             .arg(item->isExpanded() ? qsl(" +") : QString());
        };
        QStringList rows;
        auto* results = mpEditor->treeWidget_searchResults;
        for (int i = 0, total = results->topLevelItemCount(); i < total; ++i) {
            QTreeWidgetItem* top = results->topLevelItem(i);
            rows << describe(top, QString());
            for (int j = 0, children = top->childCount(); j < children; ++j) {
                rows << describe(top->child(j), qsl("  "));
            }
        }
        return rows;
    }

    void verifyResultIds() const
    {
        auto* results = mpEditor->treeWidget_searchResults;
        QList<QTreeWidgetItem*> rows;
        for (int i = 0, total = results->topLevelItemCount(); i < total; ++i) {
            rows << results->topLevelItem(i);
            for (int j = 0, children = results->topLevelItem(i)->childCount(); j < children; ++j) {
                rows << results->topLevelItem(i)->child(j);
            }
        }
        for (const auto* row : std::as_const(rows)) {
            const QString name = row->data(0, dlgTriggerEditor::NameRole).toString();
            const QVariant id = row->data(0, dlgTriggerEditor::IdRole);
            std::vector<int> ids;
            switch (static_cast<EditorViewType>(row->data(0, dlgTriggerEditor::ItemRole).toInt())) {
            case EditorViewType::cmTriggerView:
                ids = mpHost->getTriggerUnit()->findItems(name);
                break;
            case EditorViewType::cmAliasView:
                ids = mpHost->getAliasUnit()->findItems(name, true, true);
                break;
            case EditorViewType::cmScriptView:
                ids = mpHost->getScriptUnit()->findItems(name);
                break;
            case EditorViewType::cmActionView:
                ids = mpHost->getActionUnit()->findItems(name);
                break;
            case EditorViewType::cmTimerView:
                ids = mpHost->getTimerUnit()->findItems(name);
                break;
            case EditorViewType::cmKeysView:
                ids = mpHost->getKeyUnit()->findItems(name, true, true);
                break;
            case EditorViewType::cmVarsView:
                QCOMPARE(id.toStringList(), QStringList({name}));
                continue;
            default:
                QFAIL(qPrintable(qsl("the row for %1 names no item type").arg(name)));
            }
            QCOMPARE(ids.size(), size_t{1});
            QCOMPARE(id.toInt(), ids.front());
        }
    }

    // A search that finds nothing still leaves one notice row saying so, which is not a result
    int totalResultRows() const
    {
        auto* results = mpEditor->treeWidget_searchResults;
        int total = 0;
        for (int i = 0, tops = results->topLevelItemCount(); i < tops; ++i) {
            QTreeWidgetItem* top = results->topLevelItem(i);
            if (isNotice(top)) {
                continue;
            }
            total += 1 + top->childCount();
        }
        return total;
    }

    void populateProfile()
    {
        auto* pTrigger = new TTrigger(nullptr, mpHost);
        pTrigger->setName(qsl("qaSearchTrigger"));
        pTrigger->setRegexCodeList({qsl("^%1 pattern$").arg(mNeedle)}, {REGEX_PERL});
        pTrigger->setCommand(qsl("%1 command").arg(mNeedle));
        pTrigger->setScript(qsl("-- %1 in lua\nlocal unused = 1\n").arg(mNeedle));
        QVERIFY(pTrigger->registerTrigger());

        auto* pGroup = new TTrigger(nullptr, mpHost);
        pGroup->setName(qsl("qaSearchFolder"));
        pGroup->setIsFolder(true);
        QVERIFY(pGroup->registerTrigger());
        auto* pNested = new TTrigger(pGroup, mpHost);
        pNested->setName(qsl("qaNestedTrigger"));
        pNested->setRegexCodeList({qsl("%1 nested").arg(mNeedle)}, {REGEX_SUBSTRING});
        QVERIFY(pNested->registerTrigger());

        auto* pAlias = new TAlias(qsl("qaSearchAlias"), mpHost);
        pAlias->setRegexCode(qsl("^%1 alias$").arg(mNeedle));
        pAlias->setCommand(qsl("%1 command").arg(mNeedle));
        mpHost->getAliasUnit()->registerAlias(pAlias);

        auto* pScript = new TScript(qsl("qaSearchScript"), mpHost);
        pScript->setEventHandlerList({qsl("%1Event").arg(mNeedle)});
        pScript->setScript(qsl("-- %1 lives here too\n").arg(mNeedle));
        mpHost->getScriptUnit()->registerScript(pScript);

        auto* pLongScript = new TScript(qsl("qaMultiLineScript"), mpHost);
        pLongScript->setScript(qsl("local a = 1\n-- qaLater qaLaterWord\nlocal b = qaLater\n-- qaCafé qaCaféine\n-- 😀😀\n-- की कीमत\nx = obj:qaCall()\n"));
        mpHost->getScriptUnit()->registerScript(pLongScript);

        auto* pTimer = new TTimer(qsl("qaSearchTimer"), QTime(0, 0, 30), mpHost);
        pTimer->setCommand(qsl("%1 command").arg(mNeedle));
        mpHost->getTimerUnit()->registerTimer(pTimer);

        auto* pKey = new TKey(qsl("qaSearchKey"), mpHost);
        pKey->setCommand(qsl("%1 command").arg(mNeedle));
        mpHost->getKeyUnit()->registerKey(pKey);

        auto* pAction = new TAction(qsl("qaSearchButton"), mpHost);
        pAction->setIsPushDownButton(true);
        pAction->setCommandButtonDown(qsl("%1 down").arg(mNeedle));
        pAction->setCommandButtonUp(qsl("%1 up").arg(mNeedle));
        pAction->css = qsl("QPushButton {\n  border: 1px solid %1;\n}").arg(mNeedle);
        mpHost->getActionUnit()->registerAction(pAction);

        // Each matches mLoneNeedle in one field only, one that is not searched first
        auto* pUpButton = new TAction(qsl("qaUpOnlyButton"), mpHost);
        pUpButton->setIsPushDownButton(true);
        pUpButton->setCommandButtonUp(qsl("%1 up").arg(mLoneNeedle));
        mpHost->getActionUnit()->registerAction(pUpButton);

        auto* pCssButton = new TAction(qsl("qaCssOnlyButton"), mpHost);
        pCssButton->css = qsl("color: %1;").arg(mLoneNeedle);
        mpHost->getActionUnit()->registerAction(pCssButton);

        auto* pPatternAlias = new TAlias(qsl("qaPatternOnlyAlias"), mpHost);
        pPatternAlias->setRegexCode(qsl("^%1$").arg(mLoneNeedle));
        mpHost->getAliasUnit()->registerAlias(pPatternAlias);

        QVERIFY(mpHost->getLuaInterpreter()->compileAndExecuteScript(qsl("qaSearchVariable = \"%1 value\"").arg(mNeedle)));
        QVERIFY(mpHost->getLuaInterpreter()->compileAndExecuteScript(qsl("%1Variable = \"%1 too\"").arg(mNeedle)));
    }

    // The most a pixel may differ per channel from the ink it is drawn in
    static constexpr int scmInkTolerance = 6;
    // As slot_sourceFindMove() keeps the bar off the pane's trailing and bottom edges
    static constexpr int scmFindBarInset = 8;

    dlgSourceEditorFindArea* findBar() const { return mpEditor->mpSourceEditorFindArea; }

    // A mark moved along with the text rather than found again can end up over something else
    int marksNotReading(const QString& term) const
    {
        const QString text = mpEditor->mpSourceEditorEdbeeDocument->text();
        const edbee::TextRangeSet* marked = mpEditor->mpSourceEditorEdbee->controller()->borderedTextRanges();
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

    static void addAppearances()
    {
        QTest::addColumn<int>("appearance");
        QTest::newRow("light") << static_cast<int>(enums::Appearance::light);
        QTest::newRow("dark") << static_cast<int>(enums::Appearance::dark);
    }

    // What a find bar case changes, put back for the cases after it
    std::function<void()> rememberTheEditor()
    {
        const enums::Appearance appearance = mudlet::self()->mAppearance;
        const EditorViewType view = mpEditor->mCurrentView;
        QTreeWidgetItem* pScript = mpEditor->treeWidget_scripts->currentItem();
        const QSize size = mpEditor->size();
        return [this, appearance, view, pScript, size]() {
            findBar()->lineEdit_findText->clear();
            findBar()->lineEdit_replaceText->clear();
            mpEditor->slot_closeSourceFind();
            mpEditor->resize(size);
            if (pScript) {
                mpEditor->treeWidget_scripts->setCurrentItem(pScript);
                mpEditor->slot_scriptsSelected(pScript);
            }
            if (view == EditorViewType::cmVarsView) {
                mpEditor->slot_showVariables();
            } else if (view != EditorViewType::cmScriptView && view != EditorViewType::cmUnknownView) {
                mpEditor->showView(view);
            }
            TestPixels::setAppearanceAndWait(appearance, mpEditor);
        };
    }

    // The code pane shows only for an item that carries code
    void openTheFindBar(const enums::Appearance appearance)
    {
        TestPixels::setAppearanceAndWait(appearance, mpEditor);
        mpEditor->slot_showScripts();
        QTreeWidgetItem* pScript = mpEditor->treeWidget_scripts->findItems(qsl("qaSearchScript"), Qt::MatchExactly | Qt::MatchRecursive).value(0);
        QVERIFY2(pScript, "the script whose code the find bar opens over is not in the tree");
        mpEditor->treeWidget_scripts->setCurrentItem(pScript);
        mpEditor->slot_scriptsSelected(pScript);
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
        QVERIFY2(mpServer->isListening(), qPrintable(qsl("TelnetServerStub failed to start: %1").arg(mpServer->errorString())));
        mudlet::start();
        mudlet::self()->setupConfig();
        mudlet::self()->takeOwnershipOfInstanceCoordinator(std::make_unique<MudletInstanceCoordinator>("MudletInstanceCoordinator"));
        mudlet::self()->init();
        mudlet::self()->setStorePasswordsSecurely(false);
        deleteProfileDirectory(mProfileName);

        mpHost = TestProfile::create(mProfileName, mLocalhost, QString::number(mpServer->serverPort()));
        QVERIFY2(mpHost, "No active host available for the test.");
        QSignalSpy connectedSpy(&(mpHost->mTelnet), &cTelnet::signal_connected);
        QVERIFY2(connectedSpy.wait(1s), "Could not connect with the host.");

        mudlet::self()->slot_showScriptDialog();
        QTest::qWait(100ms);
        mpEditor = HostDialogs::of(mpHost).mpEditorDialog;
        QVERIFY2(mpEditor, "the editor dialog was not created");

        populateProfile();
        // The editor filled its trees as it opened, so items added
        // behind its back are only in them after the same rebuild that Host
        // does when a package is installed
        mpEditor->doCleanReset();
        QVERIFY2(waitForTreeToHold(qsl("qaSearchTrigger")), "the editor never rebuilt its trees around the items this test planted");
        mpEditor->setSearchOptions(enums::EditorSearchOptionNone);
    }

    void cleanupTestCase()
    {
        // ~Host would do this, but only if the host is ever destroyed - deleting
        // the editor here keeps the leak checker satisfied either way
        if (mpHost) {
            if (auto* pEditor = HostDialogs::of(mpHost).mpEditorDialog.data()) {
                HostDialogs::of(mpHost).mpEditorDialog = nullptr;
                delete pEditor;
            }
        }
        mpEditor = nullptr;
        mpHost = nullptr;
        delete mpServer;
        mpServer = nullptr;
        if (mudlet::self()) {
            deleteProfileDirectory(mProfileName);
            delete mudlet::self();
        }
        mSavedXdg.isNull() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", mSavedXdg);
    }

    void cleanup()
    {
        if (mpEditor) {
            mpEditor->setSearchOptions(enums::EditorSearchOptionNone);
            mpEditor->mSearchVariablesOfferTaken.invalidate();
        }
    }

    void test_findsTheNeedleInEveryItemType()
    {
        search(mNeedle);

        QCOMPARE(resultsFor(qsl("Trigger")), QStringList({qsl("Command"), qsl("Pattern 1"), qsl("Lua 1:4"), qsl("Pattern 1")}));
        QCOMPARE(resultsFor(qsl("Alias")), QStringList({qsl("Command"), qsl("Pattern")}));
        QCOMPARE(resultsFor(qsl("Script")), QStringList({qsl("Event"), qsl("Lua 1:4")}));
        QCOMPARE(resultsFor(qsl("Timer")), QStringList({qsl("Command")}));
        QCOMPARE(resultsFor(qsl("Key")), QStringList({qsl("Command")}));
        QCOMPARE(resultsFor(qsl("Button")), QStringList({qsl("Command (down)"), qsl("Command (up)"), qsl("Style 2:21")}));
    }

    // A match inside a folder is only found by the recursive walk, not by the
    // pass over the unit's root nodes
    void test_findsMatchesNestedInsideAFolder()
    {
        search(qsl("%1 nested").arg(mNeedle));

        auto* result = topLevelResultFor(qsl("Trigger"));
        QVERIFY2(result, "the nested trigger was not found at all");
        QCOMPARE(titleOf(result), qsl("qaNestedTrigger"));
        QCOMPARE(result->childCount(), 1);
        QCOMPARE(whereOf(result->child(0)), qsl("Pattern 1"));
    }

    // Every row carries the item type, its id and which field matched, so that
    // clicking it can jump to the right control
    void test_recordsWhereEachMatchCameFrom()
    {
        search(qsl("qaSearchButton"));

        auto* result = topLevelResultFor(qsl("Button"));
        QVERIFY(result);
        // Clicking the heading has to go where the first match under it goes
        QVERIFY(result->childCount() > 0);
        QCOMPARE(whereOf(result->child(0)), qsl("Name"));
        QCOMPARE(static_cast<EditorViewType>(result->data(0, dlgTriggerEditor::ItemRole).toInt()), EditorViewType::cmActionView);
        QCOMPARE(result->data(0, dlgTriggerEditor::TypeRole).toInt(), static_cast<int>(dlgTriggerEditor::SearchResultIsName));
        QCOMPARE(result->data(0, dlgTriggerEditor::NameRole).toString(), qsl("qaSearchButton"));

        TAction* pAction = mpHost->getActionUnit()->findAction(qsl("qaSearchButton"));
        QVERIFY(pAction);
        QCOMPARE(result->data(0, dlgTriggerEditor::IdRole).toInt(), pAction->getID());
    }

    // Sorted by type, descending, ties in the order the units are walked; only rows with children expanded
    // One heading per item, its matches under it, in the order the search finds them; the heading carries its first
    // match's jump data
    void test_resultsKeepTheOrderTheyWereFoundInAndParentsExpanded()
    {
        mpEditor->setSearchOptions(enums::EditorSearchOptionIncludeVariables);
        search(mNeedle);

        QVERIFY(!mpEditor->treeWidget_searchResults->isSortingEnabled());
        QCOMPARE(describeResults(),
                 QStringList({
                         qsl("qaSearchTrigger||| name=qaSearchTrigger view=1 type=4 line=0 pos=0 index=0 +"),
                         qsl("  Command qaHaystack command||| name=qaSearchTrigger view=1 type=4 line=0 pos=0 index=0"),
                         qsl("  Pattern 1 ^qaHaystack pattern$||| name=qaSearchTrigger view=1 type=3 line=0 pos=1 index=0"),
                         qsl("  Lua 1:4 -- qaHaystack in lua||| name=qaSearchTrigger view=1 type=1 line=0 pos=3 index=0"),
                         qsl("qaNestedTrigger||| name=qaNestedTrigger view=1 type=3 line=0 pos=0 index=0 +"),
                         qsl("  Pattern 1 qaHaystack nested||| name=qaNestedTrigger view=1 type=3 line=0 pos=0 index=0"),
                         qsl("qaSearchAlias||| name=qaSearchAlias view=3 type=4 line=0 pos=0 index=0 +"),
                         qsl("  Command qaHaystack command||| name=qaSearchAlias view=3 type=4 line=0 pos=0 index=0"),
                         qsl("  Pattern ^qaHaystack alias$||| name=qaSearchAlias view=3 type=3 line=0 pos=1 index=0"),
                         qsl("qaSearchScript||| name=qaSearchScript view=4 type=7 line=0 pos=0 index=0 +"),
                         qsl("  Event qaHaystackEvent||| name=qaSearchScript view=4 type=7 line=0 pos=0 index=0"),
                         qsl("  Lua 1:4 -- qaHaystack lives here too||| name=qaSearchScript view=4 type=1 line=0 pos=3 index=0"),
                         qsl("qaSearchButton||| name=qaSearchButton view=5 type=4 line=0 pos=0 index=0 +"),
                         qsl("  Command (down) qaHaystack down||| name=qaSearchButton view=5 type=4 line=0 pos=0 index=0"),
                         qsl("  Command (up) qaHaystack up||| name=qaSearchButton view=5 type=5 line=0 pos=0 index=0"),
                         qsl("  Style 2:21   border: 1px solid qaHaystack;||| name=qaSearchButton view=5 type=6 line=1 pos=20 index=0"),
                         qsl("qaSearchTimer||| name=qaSearchTimer view=2 type=4 line=0 pos=0 index=0 +"),
                         qsl("  Command qaHaystack command||| name=qaSearchTimer view=2 type=4 line=0 pos=0 index=0"),
                         qsl("qaSearchKey||| name=qaSearchKey view=6 type=4 line=0 pos=0 index=0 +"),
                         qsl("  Command qaHaystack command||| name=qaSearchKey view=6 type=4 line=0 pos=0 index=0"),
                         qsl("qaHaystackVariable||| name=qaHaystackVariable view=7 type=2 line=0 pos=0 index=0 +"),
                         qsl("  Name qaHaystackVariable||| name=qaHaystackVariable view=7 type=2 line=0 pos=0 index=0"),
                         qsl("  Value qaHaystack too||| name=qaHaystackVariable view=7 type=8 line=0 pos=0 index=0"),
                         qsl("qaSearchVariable||| name=qaSearchVariable view=7 type=8 line=0 pos=0 index=0 +"),
                         qsl("  Value qaHaystack value||| name=qaSearchVariable view=7 type=8 line=0 pos=0 index=0"),
                 }));
        verifyResultIds();
    }

    // Whichever field of an item matches first starts its row
    void test_aRowCanStartFromALaterField()
    {
        search(mLoneNeedle);

        QCOMPARE(describeResults(),
                 QStringList({
                         qsl("qaPatternOnlyAlias||| name=qaPatternOnlyAlias view=3 type=3 line=0 pos=1 index=0 +"),
                         qsl("  Pattern ^qaSolitary$||| name=qaPatternOnlyAlias view=3 type=3 line=0 pos=1 index=0"),
                         qsl("qaUpOnlyButton||| name=qaUpOnlyButton view=5 type=5 line=0 pos=0 index=0 +"),
                         qsl("  Command (up) qaSolitary up||| name=qaUpOnlyButton view=5 type=5 line=0 pos=0 index=0"),
                         qsl("qaCssOnlyButton||| name=qaCssOnlyButton view=5 type=6 line=0 pos=7 index=0 +"),
                         qsl("  Style 1:8 color: qaSolitary;||| name=qaCssOnlyButton view=5 type=6 line=0 pos=7 index=0"),
                 }));
        verifyResultIds();
    }

    // Added one at a time, each row costs a model signal and each role set on a child already
    // in the tree another, millions of them over a broad search
    void test_resultsJoinTheTreeInOneInsert()
    {
        auto* model = mpEditor->treeWidget_searchResults->model();
        QSignalSpy inserts(model, &QAbstractItemModel::rowsInserted);
        QSignalSpy changes(model, &QAbstractItemModel::dataChanged);

        mpEditor->setSearchOptions(enums::EditorSearchOptionIncludeVariables);
        search(mNeedle);

        QCOMPARE(inserts.count(), 1);
        QCOMPARE(changes.count(), 0);
    }

    // Clicking a column header re-sorts the results by it, and the next search keeps to that
    void test_resultsFollowTheColumnTheyWereSortedBy()
    {
        QSKIP("The results are one column without a header, in the order they were found, so there is no column to sort by");
        auto* results = mpEditor->treeWidget_searchResults;
        const int section = results->header()->sortIndicatorSection();
        const Qt::SortOrder order = results->header()->sortIndicatorOrder();
        auto restore = qScopeGuard([results, section, order]() {
            results->sortByColumn(section, order);
        });
        results->sortByColumn(1, Qt::AscendingOrder);

        mpEditor->setSearchOptions(enums::EditorSearchOptionIncludeVariables);
        search(mNeedle);

        QCOMPARE(results->header()->sortIndicatorSection(), 1);
        QCOMPARE(results->header()->sortIndicatorOrder(), Qt::AscendingOrder);
        QCOMPARE(describeResults(),
                 QStringList({
                         qsl("Variable|qaHaystackVariable|Name| name=qaHaystackVariable view=7 type=2 line=0 pos=0 index=0 +"),
                         qsl("  ||Value|qaHaystack too name=qaHaystackVariable view=7 type=8 line=0 pos=0 index=0"),
                         qsl("Trigger|qaNestedTrigger|Pattern {1}|qaHaystack nested name=qaNestedTrigger view=1 type=3 line=0 pos=0 index=0"),
                         qsl("Alias|qaSearchAlias|Command| name=qaSearchAlias view=3 type=4 line=0 pos=0 index=0 +"),
                         qsl("  ||Pattern|^qaHaystack alias$ name=qaSearchAlias view=3 type=3 line=0 pos=1 index=0"),
                         qsl("Button|qaSearchButton|Command {Down}| name=qaSearchButton view=5 type=4 line=0 pos=0 index=0 +"),
                         qsl("  ||Command {Up}| name=qaSearchButton view=5 type=5 line=0 pos=0 index=0"),
                         qsl("  ||Stylesheet {L: 2 C: 21}|  border: 1px solid qaHaystack; name=qaSearchButton view=5 type=6 line=1 pos=20 index=0"),
                         qsl("Key|qaSearchKey|Command| name=qaSearchKey view=6 type=4 line=0 pos=0 index=0"),
                         qsl("Script|qaSearchScript|Event Handler|qaHaystackEvent name=qaSearchScript view=4 type=7 line=0 pos=0 index=0 +"),
                         qsl("  ||Lua code (1:4)|-- qaHaystack lives here too name=qaSearchScript view=4 type=1 line=0 pos=3 index=0"),
                         qsl("Timer|qaSearchTimer|Command| name=qaSearchTimer view=2 type=4 line=0 pos=0 index=0"),
                         qsl("Trigger|qaSearchTrigger|Command| name=qaSearchTrigger view=1 type=4 line=0 pos=0 index=0 +"),
                         qsl("  ||Pattern {1}|^qaHaystack pattern$ name=qaSearchTrigger view=1 type=3 line=0 pos=1 index=0"),
                         qsl("  ||Lua code (1:4)|-- qaHaystack in lua name=qaSearchTrigger view=1 type=1 line=0 pos=3 index=0"),
                         qsl("Variable|qaSearchVariable|Value|qaHaystack value name=qaSearchVariable view=7 type=8 line=0 pos=0 index=0"),
                 }));
    }

    void test_caseSensitivityIsOptional()
    {
        search(qsl("QAHAYSTACK"));
        const int caseInsensitiveRows = totalResultRows();
        QVERIFY2(caseInsensitiveRows > 0, "a differently-cased needle found nothing while matching case-insensitively");

        mpEditor->setSearchOptions(enums::EditorSearchOptionCaseSensitive);
        search(qsl("QAHAYSTACK"));
        QCOMPARE(totalResultRows(), 0);

        search(mNeedle);
        QCOMPARE(totalResultRows(), caseInsensitiveRows);
    }

    void test_wholeWordSearchIgnoresMatchesInsideALongerWord()
    {
        search(qsl("qaSearchTrig"));
        QVERIFY2(totalResultRows() > 0, "a partial word found nothing while matching on substrings");

        mpEditor->setSearchOptions(enums::EditorSearchOptionWholeWord);
        search(qsl("qaSearchTrig"));
        QCOMPARE(totalResultRows(), 0);

        search(qsl("qaSearchTimer"));
        QVERIFY2(totalResultRows() > 0, "a whole word was not matched in whole-word mode");
    }

    // One search after another, with the needle or the case option changed in
    // between, must each match on their own terms
    void test_wholeWordSearchFollowsTheNeedleAndCaseOption()
    {
        mpEditor->setSearchOptions(enums::EditorSearchOptionWholeWord);
        search(qsl("qalater"));
        QCOMPARE(resultsFor(qsl("Script")), QStringList({qsl("Lua 2:4"), qsl("Lua 3:11")}));

        search(qsl("QALATERWORD"));
        QCOMPARE(resultsFor(qsl("Script")), QStringList({qsl("Lua 2:12")}));

        mpEditor->setSearchOptions(enums::EditorSearchOptionWholeWord | enums::EditorSearchOptionCaseSensitive);
        search(qsl("QALATERWORD"));
        QCOMPARE(resultsFor(qsl("Script")), QStringList());

        search(qsl("qaLater"));
        QCOMPARE(resultsFor(qsl("Script")), QStringList({qsl("Lua 2:4"), qsl("Lua 3:11")}));

        mpEditor->setSearchOptions(enums::EditorSearchOptionWholeWord);
        search(qsl("QALATER"));
        QCOMPARE(resultsFor(qsl("Script")), QStringList({qsl("Lua 2:4"), qsl("Lua 3:11")}));
    }

    // Patterns and Lua code are full of needles that start or end in punctuation
    void test_wholeWordSearchFindsNeedlesEdgedWithPunctuation()
    {
        mpEditor->setSearchOptions(enums::EditorSearchOptionWholeWord);
        search(qsl("^%1").arg(mNeedle));
        QCOMPARE(resultsFor(qsl("Trigger")), QStringList({qsl("Pattern 1")}));
        QCOMPARE(resultsFor(qsl("Alias")), QStringList({qsl("Pattern")}));

        search(qsl("pattern$"));
        QCOMPARE(resultsFor(qsl("Trigger")), QStringList({qsl("Pattern 1")}));

        search(qsl("-- qaLater"));
        QCOMPARE(resultsFor(qsl("Script")), QStringList({qsl("Lua 2:1")}));

        // The end that is a word character still has to finish the word
        search(qsl("^qaHay"));
        QCOMPARE(totalResultRows(), 0);
        search(qsl("tern$"));
        QCOMPARE(totalResultRows(), 0);

        // An end that is punctuation may sit against a word character
        search(qsl(":qaCall"));
        QCOMPARE(resultsFor(qsl("Script")), QStringList({qsl("Lua 7:8")}));
        search(qsl(":qaCal"));
        QCOMPARE(totalResultRows(), 0);
    }

    // Letters and combining marks outside ASCII belong to the word, and characters beyond the BMP are each found
    void test_wholeWordSearchHandlesTextOutsideAscii()
    {
        mpEditor->setSearchOptions(enums::EditorSearchOptionWholeWord);
        search(qsl("qaCafé"));
        QCOMPARE(resultsFor(qsl("Script")), QStringList({qsl("Lua 4:4")}));

        // Each emoji is two UTF-16 code units, and the second one is found after the first
        search(qsl("😀"));
        QCOMPARE(resultsFor(qsl("Script")), QStringList({qsl("Lua 5:4"), qsl("Lua 5:6")}));

        // The vowel sign ending "की" is a combining mark, which \w does not cover but still belongs to the word
        search(qsl("की"));
        QCOMPARE(resultsFor(qsl("Script")), QStringList({qsl("Lua 6:4")}));
        // ...so a vowel sign after or before a match keeps it inside the word
        search(qsl("क"));
        QCOMPARE(totalResultRows(), 0);
        search(qsl("मत"));
        QCOMPARE(totalResultRows(), 0);
    }

    // Variables live in the Lua state rather than in a unit, so from any view
    // but their own they are only walked when the option asks for it
    void test_variablesAreOnlySearchedWhenAskedFor()
    {
        mpEditor->slot_showScripts();
        search(qsl("qaSearchVariable"));
        QVERIFY2(!topLevelResultFor(qsl("Variable")), "a variable was searched without the option being set");

        mpEditor->setSearchOptions(enums::EditorSearchOptionIncludeVariables);
        search(qsl("qaSearchVariable"));
        auto* result = topLevelResultFor(qsl("Variable"));
        QVERIFY2(result, "the variable was not found with the option set");
        QCOMPARE(titleOf(result), qsl("qaSearchVariable"));
        QCOMPARE(result->data(0, dlgTriggerEditor::TypeRole).toInt(), static_cast<int>(dlgTriggerEditor::SearchResultIsName));
    }

    void test_selectingAResultSwitchesToThatItemsView_data()
    {
        QTest::addColumn<QString>("itemName");
        QTest::addColumn<int>("expectedView");

        QTest::newRow("trigger") << "qaSearchTrigger" << static_cast<int>(EditorViewType::cmTriggerView);
        QTest::newRow("alias") << "qaSearchAlias" << static_cast<int>(EditorViewType::cmAliasView);
        QTest::newRow("script") << "qaSearchScript" << static_cast<int>(EditorViewType::cmScriptView);
        QTest::newRow("timer") << "qaSearchTimer" << static_cast<int>(EditorViewType::cmTimerView);
        QTest::newRow("key") << "qaSearchKey" << static_cast<int>(EditorViewType::cmKeysView);
        QTest::newRow("button") << "qaSearchButton" << static_cast<int>(EditorViewType::cmActionView);
    }

    void test_selectingAResultSwitchesToThatItemsView()
    {
        QFETCH(QString, itemName);
        QFETCH(int, expectedView);

        // start somewhere other than the view being switched to, so that the
        // switch itself is what the comparison below is measuring
        if (expectedView == static_cast<int>(EditorViewType::cmTriggerView)) {
            mpEditor->slot_showAliases();
        } else {
            mpEditor->slot_showTriggers();
        }
        QVERIFY2(static_cast<int>(mpEditor->mCurrentView) != expectedView, "the editor was already showing the view the result should have switched it to");

        search(itemName);
        QTreeWidgetItem* result = mpEditor->treeWidget_searchResults->topLevelItem(0);
        QVERIFY2(result, qPrintable(qsl("%1 was not found").arg(itemName)));

        mpEditor->slot_itemSelectedInSearchResults(result);

        QCOMPARE(static_cast<int>(mpEditor->mCurrentView), expectedView);
    }

    void test_selectingATriggerResultSelectsThatTriggerInItsTree()
    {
        mpEditor->slot_showScripts();
        search(qsl("qaNestedTrigger"));
        QTreeWidgetItem* result = mpEditor->treeWidget_searchResults->topLevelItem(0);
        QVERIFY(result);

        mpEditor->slot_itemSelectedInSearchResults(result);

        QCOMPARE(mpEditor->mCurrentView, EditorViewType::cmTriggerView);
        QTreeWidgetItem* selected = mpEditor->treeWidget_triggers->currentItem();
        QVERIFY2(selected, "no trigger became current after its search result was chosen");
        QCOMPARE(selected->text(0), qsl("qaNestedTrigger"));
    }

    // A script that adds an item marks every tree stale; showing the result's
    // view then rebuilds them, which must not free the item about to be selected
    void test_selectingAResultAfterAScriptAddedAnItemSelectsIt()
    {
        mpEditor->slot_showScripts();
        search(qsl("qaNestedTrigger"));
        QTreeWidgetItem* result = mpEditor->treeWidget_searchResults->topLevelItem(0);
        QVERIFY(result);

        QVERIFY(mpHost->getLuaInterpreter()->compileAndExecuteScript(qsl("permAlias('qaStaleAlias', '', '^qaStale$', '')")));
        QVERIFY2(mpEditor->mNeedUpdateData, "the script did not mark the editor's trees as stale");

        mpEditor->slot_itemSelectedInSearchResults(result);

        QCOMPARE(mpEditor->mCurrentView, EditorViewType::cmTriggerView);
        QTreeWidgetItem* selected = mpEditor->treeWidget_triggers->currentItem();
        QVERIFY2(selected, "no trigger became current after its search result was chosen");
        QCOMPARE(selected->text(0), qsl("qaNestedTrigger"));
        QVERIFY(!mpEditor->treeWidget_aliases->findItems(qsl("qaStaleAlias"), Qt::MatchExactly | Qt::MatchRecursive).isEmpty());
    }

    void test_selectingAVariableResultAfterAScriptAddedAnItemSelectsIt()
    {
        mpEditor->setSearchOptions(enums::EditorSearchOptionIncludeVariables);
        mpEditor->slot_showScripts();
        search(qsl("qaSearchVariable"));
        QTreeWidgetItem* result = topLevelResultFor(qsl("Variable"));
        QVERIFY(result);

        QVERIFY(mpHost->getLuaInterpreter()->compileAndExecuteScript(qsl("permAlias('qaStaleVarAlias', '', '^qaStaleVar$', '')")));
        QVERIFY2(mpEditor->mNeedUpdateData, "the script did not mark the editor's trees as stale");

        mpEditor->slot_itemSelectedInSearchResults(result);

        QCOMPARE(mpEditor->mCurrentView, EditorViewType::cmVarsView);
        QTreeWidgetItem* selected = mpEditor->treeWidget_variables->currentItem();
        QVERIFY2(selected, "no variable became current after its search result was chosen");
        QCOMPARE(selected->text(0), qsl("qaSearchVariable"));
    }

    // A match on a later line of a string is shown and reached on that line, as one in a script is
    void test_aMatchInALaterLineOfAVariableValueLeadsToThatLine()
    {
        QVERIFY(mpHost->getLuaInterpreter()->compileAndExecuteScript(qsl("qaMultiLineVariable = \"first line\\nsecond line\\nthird qaBuried line\\nlast\"")));
        auto removeVariable = qScopeGuard([this]() {
            mpHost->getLuaInterpreter()->compileAndExecuteScript(qsl("qaMultiLineVariable = nil"));
        });
        mpEditor->setSearchOptions(enums::EditorSearchOptionIncludeVariables);
        mpEditor->slot_showScripts();
        search(qsl("qaBuried"));

        QCOMPARE(describeResults(),
                 QStringList({
                         qsl("qaMultiLineVariable||| name=qaMultiLineVariable view=7 type=8 line=2 pos=6 index=0 +"),
                         qsl("  Value third qaBuried line||| name=qaMultiLineVariable view=7 type=8 line=2 pos=6 index=0"),
                 }));

        mpEditor->slot_itemSelectedInSearchResults(topLevelResultFor(qsl("Variable")));
        auto* controller = mpEditor->mpSourceEditorEdbee->controller();
        QVERIFY(QTest::qWaitFor([controller]() {
            const size_t caret = controller->textSelection()->range(0).caret();
            return controller->textDocument()->lineFromOffset(caret) == 2 && controller->textDocument()->columnFromOffsetAndLine(caret, 2) == 6;
        }));
    }

    // The find box inside the script pane marks every match as the term is
    // typed, so it waits until enough has been typed to be worth a pass over
    // the document - one or two characters match most of a script (#3847).
    void test_theScriptFindBoxIgnoresTermsOfTwoCharactersOrFewer()
    {
        // whatever item is selected owns this pane, and the next save writes
        // the pane back into it, so put the script back before leaving
        const QString script = mpEditor->mpSourceEditorEdbeeDocument->text();
        auto restore = qScopeGuard([this, script]() {
            mpEditor->mpSourceEditorEdbeeDocument->setText(script);
            mpEditor->mpSourceEditorFindArea->lineEdit_findText->clear();
            mpEditor->mpSourceEditorEdbee->controller()->borderedTextRanges()->clear();
        });

        mpEditor->mpSourceEditorEdbeeDocument->setText(qsl("aaa bbb aaa\n"));
        QCOMPARE(mpEditor->mpSourceEditorEdbeeDocument->text(), qsl("aaa bbb aaa\n"));
        edbee::TextRangeSet* marked = mpEditor->mpSourceEditorEdbee->controller()->borderedTextRanges();
        marked->clear();

        mpEditor->mpSourceEditorFindArea->lineEdit_findText->setText(qsl("aa"));
        QCOMPARE(marked->rangeCount(), size_t{0});

        mpEditor->mpSourceEditorFindArea->lineEdit_findText->setText(qsl("aaa"));
        QCOMPARE(marked->rangeCount(), size_t{2});
    }

    void test_shorteningTheScriptFindTermDropsItsMarks()
    {
        const QString script = mpEditor->mpSourceEditorEdbeeDocument->text();
        auto restore = qScopeGuard([this, script]() {
            mpEditor->mpSourceEditorEdbeeDocument->setText(script);
            mpEditor->mpSourceEditorFindArea->lineEdit_findText->clear();
        });

        mpEditor->mpSourceEditorEdbeeDocument->setText(qsl("aaa bbb aaa\n"));
        edbee::TextRangeSet* marked = mpEditor->mpSourceEditorEdbee->controller()->borderedTextRanges();
        mpEditor->mpSourceEditorFindArea->lineEdit_findText->setText(qsl("aaa"));
        QCOMPARE(marked->rangeCount(), size_t{2});

        mpEditor->mpSourceEditorFindArea->lineEdit_findText->setText(qsl("aa"));
        QCOMPARE(marked->rangeCount(), size_t{0});
    }

    void test_scriptReplace_data()
    {
        QTest::addColumn<int>("anchor");
        QTest::addColumn<int>("caret");
        QTest::addColumn<QString>("expected");

        // "alpha beta gamma beta": the first "beta" spans 6..10, "alpha" 0..5
        QTest::newRow("selected left to right") << 6 << 10 << "alpha BETA gamma beta\n";
        QTest::newRow("selected right to left") << 10 << 6 << "alpha BETA gamma beta\n";
        QTest::newRow("selection differs in case") << 17 << 21 << "alpha beta gamma BETA\n";
        QTest::newRow("selection is not the term") << 0 << 5 << "alpha beta gamma beta\n";
        QTest::newRow("nothing selected") << 22 << 22 << "alpha beta gamma beta\n";
    }

    void test_scriptReplace()
    {
        QFETCH(int, anchor);
        QFETCH(int, caret);
        QFETCH(QString, expected);

        const QString script = mpEditor->mpSourceEditorEdbeeDocument->text();
        auto restore = qScopeGuard([this, script]() {
            mpEditor->mpSourceEditorEdbeeDocument->setText(script);
            mpEditor->mpSourceEditorFindArea->lineEdit_findText->clear();
            mpEditor->mpSourceEditorFindArea->lineEdit_replaceText->clear();
        });

        mpEditor->mpSourceEditorEdbeeDocument->setText(qsl("alpha beta gamma beta\n"));
        mpEditor->mpSourceEditorFindArea->lineEdit_findText->setText(qsl("Beta"));
        mpEditor->mpSourceEditorFindArea->lineEdit_replaceText->setText(qsl("BETA"));
        edbee::TextRangeSet* selection = mpEditor->mpSourceEditorEdbee->controller()->textSelection();
        selection->clear();
        selection->addRange(anchor, caret);

        mpEditor->slot_sourceReplace();

        QCOMPARE(mpEditor->mpSourceEditorEdbeeDocument->text(), expected);
    }

    // The find matches case-insensitively with full Unicode case folding, so
    // a match it selects must count as one when Replace is pressed
    void test_scriptReplaceReplacesAMatchThatOnlyFoldsToTheTerm()
    {
        const QString script = mpEditor->mpSourceEditorEdbeeDocument->text();
        auto restore = qScopeGuard([this, script]() {
            mpEditor->mpSourceEditorEdbeeDocument->setText(script);
            mpEditor->mpSourceEditorFindArea->lineEdit_findText->clear();
            mpEditor->mpSourceEditorFindArea->lineEdit_replaceText->clear();
        });

        mpEditor->mpSourceEditorEdbeeDocument->setText(qsl("-- Strasse\n"));
        mpEditor->mpSourceEditorFindArea->lineEdit_findText->setText(qsl("straße"));
        mpEditor->mpSourceEditorFindArea->lineEdit_replaceText->setText(qsl("road"));
        edbee::TextRangeSet* selection = mpEditor->mpSourceEditorEdbee->controller()->textSelection();
        selection->clear();
        selection->addRange(0, 0);

        mpEditor->slot_sourceFindNext();
        QCOMPARE(selection->range(0).min(), size_t{3});
        QCOMPARE(selection->range(0).max(), size_t{10});

        mpEditor->slot_sourceReplace();
        QCOMPARE(mpEditor->mpSourceEditorEdbeeDocument->text(), qsl("-- road\n"));
    }

    // With nothing to put in its place, a match is deleted and the caret is
    // left with no selection - the next press has to carry on forwards
    void test_scriptReplaceWithNothingDeletesMatchesInOrder()
    {
        const QString script = mpEditor->mpSourceEditorEdbeeDocument->text();
        auto restore = qScopeGuard([this, script]() {
            mpEditor->mpSourceEditorEdbeeDocument->setText(script);
            mpEditor->mpSourceEditorFindArea->lineEdit_findText->clear();
        });

        mpEditor->mpSourceEditorEdbeeDocument->setText(qsl("x foo y foo z foo\n"));
        mpEditor->mpSourceEditorFindArea->lineEdit_findText->setText(qsl("foo"));
        mpEditor->mpSourceEditorFindArea->lineEdit_replaceText->clear();
        edbee::TextRangeSet* selection = mpEditor->mpSourceEditorEdbee->controller()->textSelection();
        selection->clear();
        selection->addRange(0, 0);

        mpEditor->slot_sourceReplace();
        QCOMPARE(selection->range(0).min(), size_t{2});
        mpEditor->slot_sourceReplace();
        QCOMPARE(mpEditor->mpSourceEditorEdbeeDocument->text(), qsl("x  y foo z foo\n"));
        mpEditor->slot_sourceReplace();
        mpEditor->slot_sourceReplace();
        QCOMPARE(mpEditor->mpSourceEditorEdbeeDocument->text(), qsl("x  y  z foo\n"));
    }

    // Replace only steps over what is selected, so a selection that is not the
    // term is passed by to the next match, which the following Replace changes
    void test_scriptReplaceMovesPastANonMatchThenReplacesTheMatch()
    {
        const QString script = mpEditor->mpSourceEditorEdbeeDocument->text();
        auto restore = qScopeGuard([this, script]() {
            mpEditor->mpSourceEditorEdbeeDocument->setText(script);
            mpEditor->mpSourceEditorFindArea->lineEdit_findText->clear();
            mpEditor->mpSourceEditorFindArea->lineEdit_replaceText->clear();
        });

        mpEditor->mpSourceEditorEdbeeDocument->setText(qsl("alpha beta gamma beta\n"));
        mpEditor->mpSourceEditorFindArea->lineEdit_findText->setText(qsl("beta"));
        mpEditor->mpSourceEditorFindArea->lineEdit_replaceText->setText(qsl("delta"));
        edbee::TextRangeSet* selection = mpEditor->mpSourceEditorEdbee->controller()->textSelection();
        selection->clear();
        selection->addRange(5, 0);

        mpEditor->slot_sourceReplace();
        QCOMPARE(mpEditor->mpSourceEditorEdbeeDocument->text(), qsl("alpha beta gamma beta\n"));
        QCOMPARE(selection->range(0).min(), size_t{6});
        QCOMPARE(selection->range(0).max(), size_t{10});

        mpEditor->slot_sourceReplace();
        QCOMPARE(mpEditor->mpSourceEditorEdbeeDocument->text(), qsl("alpha delta gamma beta\n"));

        // the replacement is still selected, so the next press moves on to the second match
        mpEditor->slot_sourceReplace();
        mpEditor->slot_sourceReplace();
        QCOMPARE(mpEditor->mpSourceEditorEdbeeDocument->text(), qsl("alpha delta gamma delta\n"));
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

        const QString before = mpEditor->mpSourceEditorEdbeeDocument->text();
        auto restore = qScopeGuard([this, before]() {
            mpEditor->mpSourceEditorEdbeeDocument->setText(before);
            findBar()->lineEdit_findText->clear();
            findBar()->lineEdit_replaceText->clear();
            mpEditor->statusBar()->clearMessage();
        });

        mpEditor->mpSourceEditorEdbeeDocument->setText(script);
        findBar()->lineEdit_findText->setText(term);
        findBar()->lineEdit_replaceText->setText(replacement);
        edbee::TextRangeSet* selection = mpEditor->mpSourceEditorEdbee->controller()->textSelection();
        selection->clear();
        selection->addRange(0, 0);

        findBar()->pushButton_replaceAll->click();

        QCOMPARE(mpEditor->mpSourceEditorEdbeeDocument->text(), expected);
        QCOMPARE(mpEditor->statusBar()->currentMessage(), dlgTriggerEditor::tr("Replaced %n match(es)", nullptr, count));
        if (caret >= 0) {
            QCOMPARE(selection->rangeCount(), size_t{1});
            QCOMPARE(selection->range(0).caret(), static_cast<size_t>(caret));
            QVERIFY2(!selection->range(0).hasSelection(), "Replace all left text selected, which the next key typed would overwrite");
        }
    }

    void test_oneUndoPutsBackWhatReplaceAllChanged()
    {
        const QString before = mpEditor->mpSourceEditorEdbeeDocument->text();
        auto restore = qScopeGuard([this, before]() {
            mpEditor->mpSourceEditorEdbeeDocument->setText(before);
            findBar()->lineEdit_findText->clear();
            findBar()->lineEdit_replaceText->clear();
        });

        const QString script = qsl("local foo = 1\nfoo = foo + 1\nprint(FOO)\n");
        mpEditor->mpSourceEditorEdbeeDocument->setText(script);
        edbee::TextEditorController* controller = mpEditor->mpSourceEditorEdbee->controller();
        controller->moveCaretToOffset(20, false);
        findBar()->lineEdit_findText->setText(qsl("foo"));
        findBar()->lineEdit_replaceText->setText(qsl("counter"));

        findBar()->pushButton_replaceAll->click();
        QCOMPARE(mpEditor->mpSourceEditorEdbeeDocument->text(), qsl("local counter = 1\ncounter = counter + 1\nprint(counter)\n"));

        controller->undo();
        QCOMPARE(mpEditor->mpSourceEditorEdbeeDocument->text(), script);
        QCOMPARE(controller->textSelection()->rangeCount(), size_t{1});
        QCOMPARE(controller->textSelection()->range(0).caret(), size_t{20});
    }

    // edbee moves every mark through every change an undo or a redo replays, so marks left in place while one replays
    // the thousands of changes of a Replace all of thousands of matches freeze the editor for half a minute
    void test_anUndoOfReplaceAllReplaysWithNoMarksToMove()
    {
        constexpr int lines = 50;
        const QString before = mpEditor->mpSourceEditorEdbeeDocument->text();
        auto restore = qScopeGuard([this, before]() {
            mpEditor->mpSourceEditorEdbeeDocument->setText(before);
            findBar()->lineEdit_findText->clear();
            findBar()->lineEdit_replaceText->clear();
            mpEditor->mpSourceEditorEdbee->controller()->borderedTextRanges()->clear();
        });

        edbee::TextDocument* pDocument = mpEditor->mpSourceEditorEdbeeDocument;
        edbee::TextRangeSet* marked = mpEditor->mpSourceEditorEdbee->controller()->borderedTextRanges();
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
        const QString before = mpEditor->mpSourceEditorEdbeeDocument->text();
        auto restore = qScopeGuard([this, before]() {
            mpEditor->mpSourceEditorEdbeeDocument->setText(before);
            findBar()->lineEdit_findText->clear();
            findBar()->lineEdit_replaceText->clear();
            mpEditor->mpSourceEditorEdbee->controller()->borderedTextRanges()->clear();
            mpEditor->setSearchOptions(enums::EditorSearchOptionNone);
            mpEditor->statusBar()->clearMessage();
        });

        mpEditor->setSearchOptions(enums::EditorSearchOptionCaseSensitive);
        search(qsl("qaNothingMatchesThis"));
        mpEditor->mpSourceEditorEdbeeDocument->setText(qsl("HPX hpx Hpx phpx\n"));
        findBar()->lineEdit_findText->setText(qsl("HPX"));
        const size_t marks = mpEditor->mpSourceEditorEdbee->controller()->borderedTextRanges()->rangeCount();
        QCOMPARE(marksNotReading(qsl("HPX")), 0);
        findBar()->lineEdit_replaceText->setText(qsl("health"));

        findBar()->pushButton_replaceAll->click();

        QCOMPARE(mpEditor->mpSourceEditorEdbeeDocument->text(), qsl("health health health phealth\n"));
        QVERIFY2(marks == size_t{4}, qPrintable(qsl("the find bar marked %1 of the 4 matches Replace all replaced").arg(QString::number(marks))));
    }

    void test_replaceAllWithNoTermChangesNothing()
    {
        const QString before = mpEditor->mpSourceEditorEdbeeDocument->text();
        auto restore = qScopeGuard([this, before]() {
            mpEditor->mpSourceEditorEdbeeDocument->setText(before);
            findBar()->lineEdit_replaceText->clear();
        });

        mpEditor->mpSourceEditorEdbeeDocument->setText(qsl("foo bar\n"));
        findBar()->lineEdit_findText->clear();
        findBar()->lineEdit_replaceText->setText(qsl("x"));
        mpEditor->statusBar()->clearMessage();
        const qsizetype changes = mpEditor->mpSourceEditorEdbeeDocument->textUndoStack()->size();

        findBar()->pushButton_replaceAll->click();

        QCOMPARE(mpEditor->mpSourceEditorEdbeeDocument->text(), qsl("foo bar\n"));
        QCOMPARE(mpEditor->mpSourceEditorEdbeeDocument->textUndoStack()->size(), changes);
        QVERIFY2(mpEditor->statusBar()->currentMessage().isEmpty(), "Replace all with nothing to find put a message on the status bar");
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

        const QString before = mpEditor->mpSourceEditorEdbeeDocument->text();
        auto restore = qScopeGuard([this, before]() {
            mpEditor->mpSourceEditorEdbeeDocument->setText(before);
            findBar()->lineEdit_findText->clear();
            findBar()->lineEdit_replaceText->clear();
            mpEditor->mpSourceEditorEdbee->controller()->borderedTextRanges()->clear();
        });

        mpEditor->mpSourceEditorEdbeeDocument->setText(qsl("foo x foo\n"));
        edbee::TextRangeSet* marked = mpEditor->mpSourceEditorEdbee->controller()->borderedTextRanges();
        findBar()->lineEdit_findText->setText(qsl("foo"));
        QCOMPARE(marked->rangeCount(), size_t{2});
        findBar()->lineEdit_replaceText->setText(replacement);

        findBar()->pushButton_replaceAll->click();

        QCOMPARE(marked->rangeCount(), static_cast<size_t>(marks));
    }

    // The find bar marks every match, and edbee merges marks left in place again on every replacement. 2000 matches took
    // 0.2 s with the marks cleared first and 60 s without in a debug build, and about 7 s without in a release build; the
    // bound leaves room for a slow, sanitized CI runner and still catches the slow path in a release build
    void test_replaceAllOfThousandsOfMatchesFinishesPromptly()
    {
        constexpr int lines = 2000;
        constexpr qint64 boundMs = 5000;
        const QString before = mpEditor->mpSourceEditorEdbeeDocument->text();
        auto restore = qScopeGuard([this, before]() {
            mpEditor->mpSourceEditorEdbeeDocument->setText(before);
            findBar()->lineEdit_findText->clear();
            findBar()->lineEdit_replaceText->clear();
            mpEditor->mpSourceEditorEdbee->controller()->borderedTextRanges()->clear();
            mpEditor->statusBar()->clearMessage();
        });

        mpEditor->mpSourceEditorEdbeeDocument->setText(qsl("foo = 1\n").repeated(lines));
        findBar()->lineEdit_findText->setText(qsl("foo"));
        QVERIFY2(mpEditor->mpSourceEditorEdbee->controller()->borderedTextRanges()->rangeCount() == size_t{lines}, "SETUP: the find bar did not mark every match");
        findBar()->lineEdit_replaceText->setText(qsl("bar"));

        QElapsedTimer timer;
        timer.start();
        findBar()->pushButton_replaceAll->click();
        const qint64 took = timer.elapsed();

        QCOMPARE(mpEditor->mpSourceEditorEdbeeDocument->text(), qsl("bar = 1\n").repeated(lines));
        QCOMPARE(mpEditor->statusBar()->currentMessage(), dlgTriggerEditor::tr("Replaced %n match(es)", nullptr, lines));
        QVERIFY2(took < boundMs,
                 qPrintable(qsl("Replace all of %1 matches took %2 ms, more than %3 ms; the find bar's marks were likely left in place while it replaced")
                                    .arg(QString::number(lines), QString::number(took), QString::number(boundMs))));
    }

    void test_tabWalksTheFindBarInReadingOrder_data() { addAppearances(); }

    // The bar itself shows nothing with the keyboard on it, so it must not be a stop of its own
    void test_tabWalksTheFindBarInReadingOrder()
    {
        QFETCH(int, appearance);
        const auto restore = qScopeGuard(rememberTheEditor());
        openTheFindBar(static_cast<enums::Appearance>(appearance));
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

    void test_everyFindBarControlIsNamed_data() { addAppearances(); }

    void test_everyFindBarControlIsNamed()
    {
        QFETCH(int, appearance);
        const auto restore = qScopeGuard(rememberTheEditor());
        openTheFindBar(static_cast<enums::Appearance>(appearance));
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

    void test_theFindBarShowsTheKeyboardOnEveryControl_data() { addAppearances(); }

    // The focus frame takes its extra width out of the padding, so it shows without moving anything
    void test_theFindBarShowsTheKeyboardOnEveryControl()
    {
        QFETCH(int, appearance);
        const auto restore = qScopeGuard(rememberTheEditor());
        openTheFindBar(static_cast<enums::Appearance>(appearance));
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

    void test_returnPressesTheFocusedFindBarButton_data() { addAppearances(); }

    // A push button outside a dialog takes only Space
    void test_returnPressesTheFocusedFindBarButton()
    {
        QFETCH(int, appearance);
        const auto restore = qScopeGuard(rememberTheEditor());
        openTheFindBar(static_cast<enums::Appearance>(appearance));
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

    void test_theFindBarStaysInsideANarrowCodePane_data() { addAppearances(); }

    void test_theFindBarStaysInsideANarrowCodePane()
    {
        QFETCH(int, appearance);
        const auto restore = qScopeGuard(rememberTheEditor());
        mpEditor->resize(1300, 800);
        openTheFindBar(static_cast<enums::Appearance>(appearance));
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

    void test_theFindBarButtonsAreTabStopsOnEveryPlatform_data() { addAppearances(); }

    // With macOS "Keyboard navigation" off, Tab passes over a TabFocus widget; checked after each appearance's restyle
    void test_theFindBarButtonsAreTabStopsOnEveryPlatform()
    {
        QFETCH(int, appearance);
        const auto restore = qScopeGuard(rememberTheEditor());
        openTheFindBar(static_cast<enums::Appearance>(appearance));
        if (QTest::currentTestFailed()) {
            return;
        }

        for (const QPushButton* pButton : findBarButtons()) {
            QVERIFY2(pButton->focusPolicy() == Qt::StrongFocus,
                     qPrintable(qsl("%1 has focus policy %2, which Tab passes over on macOS unless Keyboard navigation is on").arg(nameOf(pButton), QString::number(pButton->focusPolicy()))));
        }
    }

    void test_aClickOnAFindBarButtonLeavesTheKeyboardInTheField_data()
    {
        QTest::addColumn<int>("appearance");
        QTest::addColumn<bool>("fromTheReplaceField");
        QTest::newRow("light, find field") << static_cast<int>(enums::Appearance::light) << false;
        QTest::newRow("light, replace field") << static_cast<int>(enums::Appearance::light) << true;
        QTest::newRow("dark, find field") << static_cast<int>(enums::Appearance::dark) << false;
        QTest::newRow("dark, replace field") << static_cast<int>(enums::Appearance::dark) << true;
    }

    // A click gives a StrongFocus button the keyboard, and with it the focus frame the keyboard is shown by
    void test_aClickOnAFindBarButtonLeavesTheKeyboardInTheField()
    {
        QFETCH(int, appearance);
        QFETCH(bool, fromTheReplaceField);
        const auto restore = qScopeGuard(rememberTheEditor());
        openTheFindBar(static_cast<enums::Appearance>(appearance));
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
        const auto restore = qScopeGuard(rememberTheEditor());
        openTheFindBar(enums::Appearance::light);
        if (QTest::currentTestFailed()) {
            return;
        }
        const QString before = mpEditor->mpSourceEditorEdbeeDocument->text();
        const auto restoreTheCode = qScopeGuard([this, before]() {
            mpEditor->mpSourceEditorEdbeeDocument->setText(before);
        });

        mpEditor->mpSourceEditorEdbeeDocument->setText(qsl("foo x foo\n"));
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
        QCOMPARE(mpEditor->mpSourceEditorEdbeeDocument->text(), qsl("foo x z\n"));
        QCOMPARE(findBar()->lineEdit_findText->text(), qsl("foo"));
    }

    // With nowhere left to go back to, the keyboard goes to the field it was last in, not onto the button
    void test_aClickOnAFindBarButtonWithItsLastPlaceGoneGoesToTheField()
    {
        const auto restore = qScopeGuard(rememberTheEditor());
        openTheFindBar(enums::Appearance::light);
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

    void test_theFindBarFollowsTheAppearance_data() { addAppearances(); }

    // The editor restyles the bar from its own StyleChange and PaletteChange, which a system theme switch sends too
    void test_theFindBarFollowsTheAppearance()
    {
        QFETCH(int, appearance);
        const auto restore = qScopeGuard(rememberTheEditor());
        openTheFindBar(static_cast<enums::Appearance>(appearance));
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

    void test_aSearchThatLeftVariablesOutOffersToSearchThemToo()
    {
        mpEditor->slot_showScripts();
        search(qsl("qaSearchVariable"));
        QVERIFY2(!topLevelResultFor(qsl("Variable")), "a variable was searched without the option being set");
        QTreeWidgetItem* offer = offerToSearchVariables();
        QVERIFY2(offer, "finding nothing with variables left out did not offer to search them");

        mpEditor->slot_itemSelectedInSearchResults(offer);
        QVERIFY(mpEditor->mSearchOptions & enums::EditorSearchOptionIncludeVariables);
        QVERIFY(mpEditor->mpAction_searchIncludeVariables->isChecked());
        QVERIFY2(QTest::qWaitFor([this]() {
                     return topLevelResultFor(qsl("Variable")) != nullptr;
                 }),
                 "choosing the offer did not search the variables");
        QVERIFY2(!offerToSearchVariables(), "the offer stayed once variables were searched");
    }

    // Outside the Variables view only an empty result needs the offer; in it the variables are searched whatever the
    // option says, so there is nothing to offer
    void test_theOfferOnlyShowsWhereAVariableWasLikelySought()
    {
        // Through the profile, where taking the offer in an earlier case left the option on
        mpHost->setSearchOptions(enums::EditorSearchOptionNone);
        QVERIFY2(!mpEditor->mSearchOptions.testFlag(enums::EditorSearchOptionIncludeVariables), "SETUP: variables are already searched from every view, so the assertions below cannot fail");
        mpEditor->slot_showScripts();
        search(mLoneNeedle);
        QVERIFY(totalResultRows() > 0);
        QVERIFY2(!offerToSearchVariables(), "a search that found items elsewhere still offered to search variables");

        search(qsl("qaSearchVariable"));
        QVERIFY2(!topLevelResultFor(qsl("Variable")), "a search from another view searched variables without the option being set");
        QVERIFY2(offerToSearchVariables(), "a search from another view that found nothing did not offer to search variables");

        mpEditor->slot_showVariables();
        search(qsl("qaSearchVariable"));
        QVERIFY2(topLevelResultFor(qsl("Variable")), "a search from the Variables view left the variables out");
        QVERIFY2(!offerToSearchVariables(), "a search from the Variables view offered to search the variables it had searched");

        search(qsl("qaNothingMatchesThis"));
        QVERIFY2(!offerToSearchVariables(), "a search from the Variables view that found nothing offered to search the variables it had searched");

        QVERIFY2(!mpEditor->mSearchOptions.testFlag(enums::EditorSearchOptionIncludeVariables), "searching from the Variables view turned the option on");
        QVERIFY2(!mpEditor->mpAction_searchIncludeVariables->isChecked(), "searching from the Variables view ticked the option");
        QVERIFY2(!mpHost->mSearchOptions.testFlag(enums::EditorSearchOptionIncludeVariables), "searching from the Variables view saved the option with the profile");
    }

    void test_doubleClickingTheOfferOpensNothingElse_data()
    {
        QTest::addColumn<int>("doubleClickInterval");
        QTest::addColumn<int>("searchStallMs");
        QTest::addColumn<int>("pauseBeforeSecondClickMs");
        QTest::addColumn<bool>("secondClickOpens");

        // A minute-long interval, so a slow runner's wait for the results still keeps the second click inside it
        QTest::newRow("prompt search") << 60000 << 0 << 0 << false;
        // A search slower than a double-click must not use up the window that swallows its second click
        QTest::newRow("search slower than a double-click") << 1000 << 1200 << 0 << false;
        QTest::newRow("click after the window") << 200 << 0 << 400 << true;
    }

    // Its search fills the panel at once, so a double-click's second click would otherwise open whatever landed under it
    void test_doubleClickingTheOfferOpensNothingElse()
    {
        QFETCH(int, doubleClickInterval);
        QFETCH(int, searchStallMs);
        QFETCH(int, pauseBeforeSecondClickMs);
        QFETCH(bool, secondClickOpens);

        const int savedInterval = QApplication::doubleClickInterval();
        QApplication::setDoubleClickInterval(doubleClickInterval);
        const auto restoreInterval = qScopeGuard([savedInterval]() {
            QApplication::setDoubleClickInterval(savedInterval);
        });
        // Only a variable matches the needle and this view leaves variables out, so the search ends in the offer
        mpEditor->slot_showScripts();
        search(qsl("qaSearchVariable"));
        QTreeWidgetItem* offer = offerToSearchVariables();
        QVERIFY(offer);
        auto* tree = mpEditor->treeWidget_searchResults;
        tree->scrollToItem(offer);
        QCoreApplication::processEvents();
        const QPoint pos = tree->visualItemRect(offer).center();
        QTest::mouseClick(tree->viewport(), Qt::LeftButton, Qt::NoModifier, pos);
        // Stands in for the search itself running longer than the interval
        QThread::msleep(searchStallMs);
        QVERIFY(QTest::qWaitFor([this]() {
            return topLevelResultFor(qsl("Variable")) != nullptr;
        }));
        QTreeWidgetItem* landed = tree->itemAt(pos);
        QVERIFY2(landed && !isNotice(landed), "no result moved under the pointer, so this case tests nothing");

        QTest::qWait(pauseBeforeSecondClickMs);
        QTest::mouseClick(tree->viewport(), Qt::LeftButton, Qt::NoModifier, pos);
        QCoreApplication::processEvents();
        QCOMPARE(mpEditor->treeWidget_variables->currentItem() != mpEditor->treeWidget_variables->topLevelItem(0), secondClickOpens);
    }

    void test_theOfferCanBeTakenFromTheKeyboard()
    {
        mpEditor->slot_showScripts();
        search(qsl("qaSearchVariable"));
        QTreeWidgetItem* offer = offerToSearchVariables();
        QVERIFY(offer);
        auto* tree = mpEditor->treeWidget_searchResults;
        tree->setCurrentItem(offer);
#if defined(Q_OS_MACOS)
        // Item views there open an item with Cmd+O, Return being "edit"
        QTest::keyClick(tree, Qt::Key_O, Qt::ControlModifier);
#else
        QTest::keyClick(tree, Qt::Key_Return);
#endif
        QVERIFY2(QTest::qWaitFor([this]() {
                     return topLevelResultFor(qsl("Variable")) != nullptr;
                 }),
                 "the platform's activation key on the offer did not search the variables");
    }

    // Searching variables rereads them, which must leave the item open in another view as it was
    void test_searchingVariablesFromAnotherViewKeepsItsForm()
    {
        mpEditor->slot_showScripts();
        QTreeWidgetItem* pScriptRow = mpEditor->treeWidget_scripts->findItems(qsl("qaSearchScript"), Qt::MatchExactly | Qt::MatchRecursive).value(0);
        QVERIFY(pScriptRow);
        mpEditor->treeWidget_scripts->setCurrentItem(pScriptRow);
        QVERIFY(mpEditor->mpSourceEditorArea->isVisibleTo(mpEditor));

        mpEditor->setSearchOptions(enums::EditorSearchOptionIncludeVariables);
        search(mNeedle);

        QCOMPARE(mpEditor->mCurrentView, EditorViewType::cmScriptView);
        QVERIFY2(mpEditor->mpSourceEditorArea->isVisibleTo(mpEditor), "the open script's code was hidden by the variables being reread");
        QVERIFY2(!mpEditor->mpLabel_hiddenVariablesCount->isVisibleTo(mpEditor), "the hidden variables count showed outside the Variables view");

        QTreeWidgetItem* pVariableResult = topLevelResultFor(qsl("Variable"));
        QVERIFY(pVariableResult);
        mpEditor->slot_itemSelectedInSearchResults(pVariableResult);
        QCOMPARE(mpEditor->mCurrentView, EditorViewType::cmVarsView);
        QVERIFY2(mpEditor->mpLabel_hiddenVariablesCount->isVisibleTo(mpEditor), "the Variables view, reached from a result, did not say how many variables are hidden");
    }

    void test_anEmptyOrUnknownTermProducesNoResults()
    {
        search(qsl("qaNothingMatchesThis"));
        QCOMPARE(totalResultRows(), 0);

        search(mNeedle);
        QVERIFY(totalResultRows() > 0);

        // Emptying the field puts the panel back to the profile's own items, so the results go with it
        mpEditor->comboBox_searchTerms->lineEdit()->clear();
        QCOMPARE(totalResultRows(), 0);

        // Unlike clearing the field, the slot itself ignores an empty or missing entry
        search(mNeedle);
        const int found = totalResultRows();
        QVERIFY(found > 0);

        auto* box = mpEditor->comboBox_searchTerms;
        box->addItem(QString());
        mpEditor->slot_searchMudletItems(box->count() - 1);
        QCOMPARE(totalResultRows(), found);

        mpEditor->slot_searchMudletItems(-1);
        QCOMPARE(totalResultRows(), found);
    }
};

#include "EditorSearchTest.moc"
MUDLET_GROUPED_TEST_MAIN(EditorSearchTest)

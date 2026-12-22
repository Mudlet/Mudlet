/***************************************************************************
 *   Copyright (C) 2026 by the Mudlet development team                     *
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
 * The main command line a script takes out of the footer row with setMainCommandLineGeometry(): how it
 * grows, what goes with it, what leaves it alone, and how it comes back to the footer as it was. The Lua
 * side is in MainCommandLineGeometry_spec.lua; these are the parts a spec cannot see.
 *
 * Run with: ctest -R MainCommandLinePlacementTest -V
 */

#include <QApplication>
#include <QDockWidget>
#include <QLayout>
#include <QLineEdit>
#include <QMargins>
#include <QPointer>
#include <QScopeGuard>
#include <QScrollBar>
#include <QTextBlock>
#include <QToolButton>
#include <QtMath>
#include <QtTest/QtTest>

#include <algorithm>
#include <chrono>
#include <tuple>

#include "Host.h"
#include "HostManager.h"
#include "PixelTestHelper.h"
#include "ProfileSessionTestHelper.h"
#include "TCommandLine.h"
#include "TDockWidget.h"
#include "TLuaInterpreter.h"
#include "TMainConsole.h"
#include "TPasswordEntry.h"
#include "TTextEdit.h"
#include "TTextSelection.h"
#include "mudlet.h"
#include "uiDesign.h"

#include "GroupedTest.h"

using namespace std::chrono_literals;

class MainCommandLinePlacementTest : public QObject
{
    Q_OBJECT

private:
    TestProfile::Session mSession;
    Host* mpHost = nullptr;
    const QString mHostname = qsl("MainCommandLinePlacement-Test-Host");
    const QString mOtherHostname = qsl("MainCommandLinePlacement-Other-Host");
    const QString mUserWindowName = qsl("placementUserWindow");
    const QString mScrollBoxName = qsl("placementScrollBox");
    const QString mOtherLineName = qsl("placementOtherLine");
    const QString mLabelName = qsl("placementLabel");
    QSize mWindowSize;

    TMainConsole* console() const { return mpHost->mainConsoleView(); }
    TCommandLine* line() const { return console()->mpCommandLine; }
    QWidget* foot() const { return console()->findChild<QWidget*>(qsl("consoleFoot")); }
    QWidget* seam() const { return console()->findChild<QWidget*>(qsl("consoleFootSeam")); }
    TPasswordEntry* box() const { return console()->passwordEntry(); }

    bool runLua(const QString& script) { return mpHost->mLuaInterpreter.compileAndExecuteScript(script); }

    QString luaGlobal(const char* name) const
    {
        lua_State* L = mpHost->mLuaInterpreter.getLuaGlobalState();
        lua_getglobal(L, name);
        const QString value = lua_isstring(L, -1) ? QString::fromUtf8(lua_tostring(L, -1)) : QString();
        lua_pop(L, 1);
        return value;
    }

    // What a Lua call returns, each value through tostring() and joined by "|"
    QString luaResults(const QString& call)
    {
        runLua(qsl("mclResults = table.concat((function(...) local t = {} for i = 1, select('#', ...) do t[i] = tostring((select(i, ...))) end return t end)(%1), '|')").arg(call));
        return luaGlobal("mclResults");
    }

    QString movesSeen() { return luaResults(qsl("table.concat(mclMoves, ',')")); }

    static QString rectText(const QRect& rect) { return qsl("%1,%2 %3x%4").arg(rect.x()).arg(rect.y()).arg(rect.width()).arg(rect.height()); }

    // Where everything at the foot of the main window is, measured in the console
    QString footerSnapshot() const
    {
        TMainConsole* pConsole = console();
        const auto inConsole = [pConsole](const QWidget* pWidget) {
            return rectText(QRect(pWidget->mapTo(pConsole, QPoint()), pWidget->size()));
        };
        const QSize mainWindow = pConsole->getMainWindowSize();
        return qsl("line %1, layer %2, foot %3, display %4, main window %5x%6")
                .arg(inConsole(line()), inConsole(pConsole->layerCommandLine), inConsole(foot()), inConsole(pConsole->mpMainDisplay))
                .arg(mainWindow.width())
                .arg(mainWindow.height());
    }

    QDockWidget* userWindowDock() const { return console()->dockWidget(mUserWindowName); }

    bool openUserWindow()
    {
        if (!runLua(qsl("openUserWindow('%1', false, false)").arg(mUserWindowName))) {
            return false;
        }
        TestPixels::settle();
        return userWindowDock();
    }

    void activateMainWindow()
    {
        mudlet::self()->activateWindow();
        QVERIFY2(QTest::qWaitForWindowActive(mudlet::self()), "the main window never became active");
        line()->setFocus(Qt::OtherFocusReason);
        QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget*>(line()));
    }

    // Puts the keyboard in the footer's search field as a click does, with nothing left to take it away again.
    // TMainConsole::focusActiveCommandLine() tries twice more, 10 and 50 ms after it handed the keyboard to the
    // input line, and a test before this one can have ended on such a hand-off: the field would then lose the
    // keyboard part way through the test whenever a retry comes due late, as on a busy CI machine. Waiting for
    // the retries is no cure, since a wait on a busy machine can end before a timer that was due inside it has
    // run. So what is queued runs first, and the retries are stood down the way a later hand-off stands them down
    void focusFootSearchField()
    {
        TestPixels::settle();
        ++mpHost->mKeyboardHandOffs;
        searchField()->setFocus(Qt::MouseFocusReason);
        QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget*>(searchField()));
    }

    static void runDeferredDeletes() { QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); }

    // A row at a time, as a player starts a new one with Shift+Return
    void typeRows(const int from, const int to)
    {
        for (int row = from; row < to; ++row) {
            if (row) {
                QTest::keyClick(line(), Qt::Key_Return, Qt::ShiftModifier);
            }
            QTest::keyClicks(line(), qsl("row%1").arg(row));
        }
    }

    // Ctrl+Up and Ctrl+Down move the caret a row, plain Up and Down walk the history; macOS marks arrow keys as keypad keys
    static Qt::KeyboardModifiers caretRowKeys()
    {
#if defined(Q_OS_MACOS)
        return Qt::ControlModifier | Qt::KeypadModifier;
#else
        return Qt::ControlModifier;
#endif
    }

    static int rowsIn(const TCommandLine* pLine) { return static_cast<int>(pLine->document()->size().height()); }

    static bool caretShows(const TCommandLine* pLine)
    {
        const QRect caret = pLine->cursorRect();
        return caret.top() >= 0 && caret.bottom() < pLine->viewport()->height();
    }

    // How much shows of the row the bottom edge of the viewport runs through
    static int cutRowShown(const TCommandLine* pLine)
    {
        const int bottom = pLine->viewport()->height();
        for (QTextBlock block = pLine->document()->firstBlock(); block.isValid(); block = block.next()) {
            const QRect row = pLine->cursorRect(QTextCursor(block));
            if (row.top() < bottom && row.bottom() >= bottom) {
                return bottom - row.top();
            }
        }
        return 0;
    }

    // QPlainTextEdit scrolls whole rows, but keeps the document margins and heightForRows() a pixel more
    static int cutRowAllowed(const TCommandLine* pLine) { return qCeil(2 * pLine->document()->documentMargin()) + 1; }

    static QString describeLine(const TCommandLine* pLine)
    {
        return qsl("%1 rows in %2, viewport %3px from %4px, caret %5, scrolled %6 of %7, %8px of a cut row showing")
                .arg(QString::number(rowsIn(pLine)),
                     rectText(pLine->geometry()),
                     QString::number(pLine->viewport()->height()),
                     QString::number(pLine->viewport()->y()),
                     rectText(pLine->cursorRect()),
                     QString::number(pLine->verticalScrollBar()->value()),
                     QString::number(pLine->verticalScrollBar()->maximum()),
                     QString::number(cutRowShown(pLine)));
    }

    // One more row, with Shift+Return before it; what went wrong if the caret went out of sight, else nothing
    QString typeRowInSight(const int row)
    {
        if (row) {
            QTest::keyClick(line(), Qt::Key_Return, Qt::ShiftModifier);
            if (!caretShows(line())) {
                return qsl("Shift+Return started row %1 out of sight: %2").arg(QString::number(row), describeLine(line()));
            }
        }
        QTest::keyClicks(line(), qsl("row%1").arg(row));
        return caretShows(line()) ? QString() : qsl("row %1 was typed out of sight: %2").arg(QString::number(row), describeLine(line()));
    }

    // Every row reachable and in view as the caret goes up to the first one; what went wrong, else nothing
    QString walkTheCaretToTheFirstRow()
    {
        for (int keys = 0; line()->textCursor().blockNumber() > 0 && keys < 20; ++keys) {
            QTest::keyClick(line(), Qt::Key_Up, caretRowKeys());
            if (!caretShows(line()) || cutRowShown(line()) > cutRowAllowed(line())) {
                return qsl("on the way up: %1").arg(describeLine(line()));
            }
        }
        if (line()->textCursor().blockNumber() != 0 || line()->verticalScrollBar()->value() != 0) {
            return qsl("not at the first row: %1").arg(describeLine(line()));
        }
        return QString();
    }

    // sysMainCommandLineMoved and sysMainCommandLineHeightChanged, in the order they came, as "where" and "height:wanted"
    void recordHeights()
    {
        QVERIFY(runLua(
                qsl("mclHeights = {}\n"
                    "mclHeightHandler = registerAnonymousEventHandler('sysMainCommandLineHeightChanged', function(_, height, wanted) mclHeights[#mclHeights + 1] = height .. ':' .. wanted end)\n"
                    "mclMovedToo = registerAnonymousEventHandler('sysMainCommandLineMoved', function(_, where) mclHeights[#mclHeights + 1] = where end)")));
    }

    QStringList heightsSeen() { return luaResults(qsl("table.concat(mclHeights, ',')")).split(QLatin1Char(','), Qt::SkipEmptyParts); }

    static std::pair<int, int> heightPair(const QString& seen)
    {
        const QStringList parts = seen.split(QLatin1Char(':'));
        return parts.size() == 2 ? std::pair{parts.at(0).toInt(), parts.at(1).toInt()} : std::pair{-1, -1};
    }

    // Made the first time it is needed, so null until a case has opened it
    QWidget* findBar() const { return console()->findChild<QWidget*>(qsl("consoleFindBar")); }
    QLineEdit* searchField() const { return console()->mpBufferSearchBox; }
    QList<QWidget*> searchWidgets() const { return {console()->mpBufferSearchBox, console()->mpBufferSearchUp, console()->mpBufferSearchDown}; }
    QToolButton* matchCaseSwitch() const { return console()->findChild<QToolButton*>(qsl("consoleSearchMatchCase")); }
    // The container in the footer the search widgets stand in while the line is there
    QWidget* footSearchGroup() const { return console()->findChild<QWidget*>(qsl("consoleSearchGroup")); }

    // Where the field, the earlier and the later button stand in the footer's search group, -1 for one not in it
    QString footSearchPlaces() const
    {
        QStringList places;
        for (QWidget* pWidget : searchWidgets()) {
            places << QString::number(footSearchGroup()->layout()->indexOf(pWidget));
        }
        return places.join(QLatin1Char(','));
    }

    // The sizes the foot's restyle gives the search widgets and the foot, and the sheet it sets there
    QString footLook() const
    {
        TMainConsole* pConsole = console();
        QStringList look{qsl("field %1, narrowest %2, widest %3")
                                 .arg(TestPixels::describe(searchField()->size()), QString::number(searchField()->minimumWidth()), QString::number(searchField()->maximumWidth()))};
        for (const QString& name : {qsl("consoleSearchEarlier"), qsl("consoleSearchLater"), qsl("consoleTimeStamps"), qsl("consoleEmergencyStop")}) {
            const QToolButton* pButton = pConsole->findChild<QToolButton*>(name);
            look << qsl("%1 %2").arg(name, pButton ? TestPixels::describe(pButton->size()) : qsl("missing"));
        }
        const QWidget* pButtonLayer = pConsole->findChild<QWidget*>(qsl("buttonLayer"));
        look << qsl("row %1 to %2").arg(QString::number(pButtonLayer->minimumHeight()), QString::number(pButtonLayer->maximumHeight()));
        look << qsl("pane narrowest %1").arg(QString::number(pConsole->mpButtonMainLayer->minimumWidth()));
        look << qsl("sheet %1").arg(QString::number(qHash(pConsole->findChild<QWidget*>(qsl("consoleFootSplitter"))->styleSheet())));
        return look.join(qsl("; "));
    }

    // The part of a console grab under pWidget
    QImage grabUnder(QWidget* pWidget) const
    {
        const QImage shot = TestPixels::shot(console());
        const qreal ratio = shot.devicePixelRatio();
        QImage part = shot.copy(QRect(pWidget->mapTo(console(), QPoint()) * ratio, pWidget->size() * ratio));
        part.setDevicePixelRatio(ratio);
        return part;
    }

    // What the field's sheet paints at its top edge, between its border and its words
    QColor fieldFill() const { return TestPixels::sampled(grabUnder(searchField()), QPoint(searchField()->width() / 2, 3)); }

    static QSet<QRgb> solidInks(const QIcon& icon)
    {
        const QImage glyph = icon.pixmap(QSize(16, 16), 2.0).toImage().convertToFormat(QImage::Format_ARGB32);
        QSet<QRgb> inks;
        for (int y = 0; y < glyph.height(); ++y) {
            for (int x = 0; x < glyph.width(); ++x) {
                if (qAlpha(glyph.pixel(x, y)) == 255) {
                    inks.insert(glyph.pixel(x, y));
                }
            }
        }
        return inks;
    }

    QRect textArea() const
    {
        const QWidget* pDisplay = console()->mpMainDisplay;
        return QRect(pDisplay->mapTo(console(), QPoint()), pDisplay->size());
    }

    QRect lineInConsole() const { return QRect(line()->mapTo(console(), QPoint()), line()->size()); }

    // The part of the text the find bar keeps to, clear of the scroll bars
    QRect textBesideTheScrollBars() const
    {
        QRect text = textArea();
        if (!console()->mpScrollBar->isHidden()) {
            text.setRight(text.right() - console()->mpScrollBar->width());
        }
        if (!console()->mpHScrollBar->isHidden()) {
            text.setBottom(text.bottom() - console()->mpHScrollBar->height());
        }
        return text;
    }

    // A script's left border leaves the text this many pixels wide beside the scroll bars
    void narrowTheTextTo(const int width)
    {
        const int left = mpHost->userBorders().left() + textBesideTheScrollBars().width() - width;
        QCOMPARE(luaResults(qsl("setBorderLeft(%1)").arg(left)), qsl("true"));
        TestPixels::settle();
        QCOMPARE(textBesideTheScrollBars().width(), width);
    }

    // The earlier, later and close buttons on show at their size, each whole inside the find bar and the text, and
    // clear of the field and of one another
    void verifyTheFindBarButtonsShow(const QSize& size)
    {
        QWidget* pBar = findBar();
        const QRect text = textBesideTheScrollBars();
        const QList<QToolButton*> buttons{console()->mpBufferSearchUp, console()->mpBufferSearchDown, pBar->findChild<QToolButton*>(qsl("consoleFindBarClose"))};
        QWidget* pBefore = searchField();
        for (QToolButton* pButton : buttons) {
            QVERIFY(pButton);
            QVERIFY2(pButton->isVisible(), qPrintable(qsl("%1 is not on show").arg(pButton->objectName())));
            QCOMPARE(pButton->size(), size);
            const QRect inBar(pButton->mapTo(pBar, QPoint()), pButton->size());
            QVERIFY2(pBar->rect().contains(inBar), qPrintable(qsl("%1 at %2 is not whole inside the find bar of %3").arg(pButton->objectName(), rectText(inBar), TestPixels::describe(pBar->size()))));
            const QRect before(pBefore->mapTo(pBar, QPoint()), pBefore->size());
            QVERIFY2(before.right() < inBar.left(), qPrintable(qsl("%1 at %2 runs into %3 at %4").arg(pBefore->objectName(), rectText(before), pButton->objectName(), rectText(inBar))));
            const QRect inConsole(pButton->mapTo(console(), QPoint()), pButton->size());
            QVERIFY2(text.contains(inConsole), qPrintable(qsl("%1 at %2 is not whole inside the text at %3").arg(pButton->objectName(), rectText(inConsole), rectText(text))));
            pBefore = pButton;
        }
    }

    int markedLines() const
    {
        int lines = 0;
        for (const auto& row : console()->buffer.buffer) {
            lines += std::any_of(row.cbegin(), row.cend(), [](const TChar& character) {
                return character.isFound();
            });
        }
        return lines;
    }

    // What a case searched for stays out of the next one's way
    void forgetSearch()
    {
        console()->buffer.clearSearchHighlights();
        searchField()->clear();
        if (console()->mpAction_searchCaseSensitive->isChecked()) {
            console()->mpAction_searchCaseSensitive->trigger();
        }
    }

    // The card a theme made of the profile's input line colours gives, which the main console's find bar is drawn as
    static QColor inputLineCard(const QColor& background, const QColor& text)
    {
        QPalette palette = QApplication::palette();
        palette.setColor(QPalette::Window, background);
        palette.setColor(QPalette::Base, background);
        palette.setColor(QPalette::WindowText, text);
        palette.setColor(QPalette::Text, text);
        return uiDesign::themeTokens(palette).card;
    }

    // What the see-through card over a point of the console paints: the card over the text pane behind it
    QColor cardOver(const QColor& card, const QPoint& inConsole) const
    {
        QColor behind = mpHost->mBgColor;
        for (TTextEdit* pPane : {console()->mLowerPane, console()->mUpperPane}) {
            if (pPane && pPane->isVisible() && QRect(pPane->mapTo(console(), QPoint()), pPane->size()).contains(inConsole)) {
                behind = TestPixels::sampled(TestPixels::shot(pPane), pPane->mapFrom(console(), inConsole));
                break;
            }
        }
        return uiDesign::blend(behind, card, TConsole::scmFindBarCardOpacity);
    }

    static QWidget* topChildWidget(const QWidget* pParent)
    {
        const QObjectList& children = pParent->children();
        for (auto it = children.crbegin(); it != children.crend(); ++it) {
            if (auto pWidget = qobject_cast<QWidget*>(*it)) {
                return pWidget;
            }
        }
        return nullptr;
    }

    // Find from the input line, placed where asked in the main window
    void findWhilePlaced(const QString& placement)
    {
        activateMainWindow();
        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry(%1)").arg(placement)), qsl("true"));
        TestPixels::settle();
        QCOMPARE(QApplication::focusWidget(), static_cast<QWidget*>(line()));
        QTest::keyClick(line(), Qt::Key_F, Qt::ControlModifier);
        TestPixels::settle();
        QVERIFY2(findBar() && !findBar()->isHidden(), "Find with the input line placed brought no find bar up");
        QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget*>(searchField()));
    }

    // What putting the bar away must leave: the search widgets back in the footer's search group in their old places,
    // the keyboard back on the input line, and nothing left marked
    void verifyTheFindBarWentAway()
    {
        QVERIFY2(findBar()->isHidden(), "the find bar stayed up");
        QCOMPARE(footSearchPlaces(), qsl("0,1,2"));
        for (QWidget* pWidget : searchWidgets()) {
            QCOMPARE(pWidget->parentWidget(), footSearchGroup());
        }
        QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget*>(line()));
        QCOMPARE(markedLines(), 0);
        QVERIFY2(console()->mainCommandLinePlaced(), "putting the find bar away put the input line back in the footer");
        QVERIFY(foot()->isHidden());
    }

    // Counts the presses of one key that reach a widget, past any shortcut
    class KeyPressCounter : public QObject
    {
    public:
        explicit KeyPressCounter(const Qt::Key key)
        : mKey(key)
        {
        }

        int mCount = 0;

    protected:
        bool eventFilter(QObject* watched, QEvent* event) override
        {
            if (event->type() == QEvent::KeyPress && static_cast<QKeyEvent*>(event)->key() == mKey) {
                ++mCount;
            }
            return QObject::eventFilter(watched, event);
        }

    private:
        Qt::Key mKey;
    };

    static QString widgetName(const QWidget* pWidget) { return pWidget ? qsl("%1 %2").arg(QString::fromLatin1(pWidget->metaObject()->className()), pWidget->objectName()) : qsl("nothing"); }

    // A script's command line in the main window, put in the window's Tab order just after the search field, or just
    // before it, so that walking that order from the field reaches it rather than the input line
    TCommandLine* otherLineBesideTheField(const bool after)
    {
        TCommandLine* pOther = console()->subCommandLineWidget(mOtherLineName);
        if (!pOther && luaResults(qsl("createCommandLine('%1', 600, 300, 200, 30)").arg(mOtherLineName)) == qsl("true")) {
            pOther = console()->subCommandLineWidget(mOtherLineName);
        }
        if (!pOther) {
            return nullptr;
        }
        if (after) {
            QWidget::setTabOrder(searchField(), pOther);
        } else {
            QWidget::setTabOrder(pOther, searchField());
        }
        return pOther;
    }

    // Tab or Shift+Tab in the find bar's field, with the start of a word of the console's in the input line, which the
    // same key would complete there
    void tabOutOfTheFindBar(const Qt::Key key, const Qt::KeyboardModifiers modifiers, const QString& word)
    {
        const QString typed = word.left(7);
        console()->clearSelection();
        console()->print(qsl("%1\n").arg(word));
        activateMainWindow();
        QTest::keyClicks(line(), typed);
        findWhilePlaced(qsl("20, 40, 400, 40"));
        if (QTest::currentTestFailed()) {
            return;
        }
        QTest::keyClicks(searchField(), word);
        QTest::keyClick(searchField(), Qt::Key_Return);
        const int marked = markedLines();
        QVERIFY2(marked > 0, "the search marked nothing, so keeping the marks would prove nothing");
        TCommandLine* pOther = otherLineBesideTheField(key == Qt::Key_Tab);
        QVERIFY(pOther);
        QCOMPARE(QApplication::focusWidget(), static_cast<QWidget*>(searchField()));

        QTest::keyClick(searchField(), key, modifiers);
        QTRY_VERIFY2(QApplication::focusWidget() == line(), qPrintable(qsl("the keyboard went to %1").arg(widgetName(QApplication::focusWidget()))));
        QVERIFY2(!findBar()->isHidden(), "the key put the find bar away");
        for (QWidget* pWidget : searchWidgets()) {
            QCOMPARE(pWidget->parentWidget(), findBar());
        }
        QCOMPARE(searchField()->text(), word);
        QCOMPARE(markedLines(), marked);
        QCOMPARE(line()->toPlainText(), typed);
        QVERIFY(console()->mainCommandLinePlaced());
        // Past the retries of the hand-off to the line
        QTest::qWait(100);
        QCOMPARE(QApplication::focusWidget(), static_cast<QWidget*>(line()));
        QVERIFY(!findBar()->isHidden());

        // In the line the same key completes the word, so a press that reached it from the field would have changed the
        // text checked above
        QTest::keyClick(line(), key, modifiers);
        QCOMPARE(line()->toPlainText(), word);
        QCOMPARE(movesSeen(), qsl("placed"));
    }

    // Find from the input line placed in a user window floating as a window of its own, which has the keyboard: the
    // find bar comes up in the main window, which is activated so that the field has the keyboard
    void findFromAFloatingWindow()
    {
        activateMainWindow();
        QVERIFY(runLua(qsl("openUserWindow('%1', false, false, 'f')").arg(mUserWindowName)));
        TestPixels::settle();
        QDockWidget* pDock = userWindowDock();
        QVERIFY2(pDock && pDock->isFloating(), "SETUP: the user window is not floating");
        QVERIFY2(QTest::qWaitForWindowExposed(pDock), "SETUP: the floating user window never came up");
        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry('%1', 5, 5, 200, 40)").arg(mUserWindowName)), qsl("true"));
        TestPixels::settle();
        QVERIFY2(line()->window() == pDock, "SETUP: the input line is not in the floating user window");
        pDock->activateWindow();
        QVERIFY2(QTest::qWaitForWindowActive(pDock), "SETUP: the floating user window never became active");
        line()->setFocus(Qt::MouseFocusReason);
        QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget*>(line()));
        QVERIFY2(QApplication::activeWindow() != console()->window(), "SETUP: the main window is still the active one");

        QTest::keyClick(line(), Qt::Key_F, Qt::ControlModifier);
        TestPixels::settle();
        QVERIFY2(findBar() && !findBar()->isHidden(), "Find from the floating window brought no find bar up");
        QTRY_COMPARE(QApplication::activeWindow(), console()->window());
        QTRY_VERIFY2(QApplication::focusWidget() == searchField(), qPrintable(qsl("the keyboard is in %1").arg(widgetName(QApplication::focusWidget()))));
    }

    // Where the find bar hands the keyboard back to: the input line, in its floating window, active again
    void verifyTheFloatingLineHasTheKeyboard()
    {
        QTRY_COMPARE(QApplication::activeWindow(), static_cast<QWidget*>(userWindowDock()));
        QTRY_VERIFY2(QApplication::focusWidget() == line(), qPrintable(qsl("the keyboard is in %1").arg(widgetName(QApplication::focusWidget()))));
    }

private slots:
    void initTestCase()
    {
        if (TestProfile::Session::configCannotBeRedirected()) {
            QSKIP(TestProfile::Session::configCannotBeRedirectedReason());
        }

        QVERIFY2(mSession.start(mHostname), qPrintable(mSession.why()));
        mpHost = mSession.host();

        mWindowSize = mudlet::self()->size();
        mudlet::self()->resize(1200, 800);
        mudlet::self()->show();
        QVERIFY2(QTest::qWaitForWindowExposed(mudlet::self()), "the main window never came up");
        TestPixels::settle();
    }

    void cleanupTestCase()
    {
        mpHost = nullptr;
        if (mudlet::self()) {
            mudlet::self()->hide();
            mudlet::self()->resize(mWindowSize);
        }
        mSession.stop();
    }

    void init()
    {
        QVERIFY(mpHost);
        QVERIFY2(!console()->mainCommandLinePlaced(), "the main command line was still placed when this case started");
        QVERIFY(runLua(qsl("mclMoves = {}\n"
                           "mclHandler = registerAnonymousEventHandler('sysMainCommandLineMoved', function(_, where) mclMoves[#mclMoves + 1] = where end)")));
    }

    void cleanup()
    {
        if (!mpHost || !mpHost->mainConsoleView()) {
            return;
        }
        console()->resetMainCommandLineGeometry();
        mpHost->setRemoteEchoingActive(false);
        runLua(qsl("killAnonymousEventHandler(mclHandler)\n"
                   "for _, handler in ipairs({mclHeightHandler, mclMovedToo}) do killAnonymousEventHandler(handler) end\n"
                   "mclHeightHandler, mclMovedToo = nil, nil\n"
                   "deleteMiniConsole('%1')\n"
                   "deleteScrollBox('%2')\n"
                   "deleteCommandLine('%3')\n"
                   "clearCmdLine('main')")
                       .arg(mUserWindowName, mScrollBoxName, mOtherLineName));
        runDeferredDeletes();
        TestPixels::settle();
    }

    void test_theFooterComesBackAsItWas()
    {
        const QString before = footerSnapshot();
        const QSize mainWindowBefore = console()->getMainWindowSize();
        const int footHeight = line()->height() + (seam()->isVisible() ? seam()->height() : 0);
        QVERIFY(runLua(qsl("mclResizes = {}\n"
                           "mclResizeHandler = registerAnonymousEventHandler('sysWindowResizeEvent', function(_, width, height) mclResizes[#mclResizes + 1] = width .. 'x' .. height end)")));
        const auto stopWatchingResizes = qScopeGuard([this]() {
            runLua(qsl("killAnonymousEventHandler(mclResizeHandler)"));
        });

        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry(20, 40, 400, 40)")), qsl("true"));
        TestPixels::settle();
        QVERIFY2(foot()->isHidden(), "the footer row stayed with the command line gone from it");
        QCOMPARE(line()->parentWidget(), console()->mpMainFrame);
        QCOMPARE(line()->geometry(), QRect(20, 40, 400, 40));
        QVERIFY(line()->isVisible());
        QCOMPARE(luaResults(qsl("getMainCommandLineGeometry()")), qsl("20|40|400|40|main|nil"));
        const QSize mainWindowPlaced = console()->getMainWindowSize();
        QCOMPARE(mainWindowPlaced, QSize(mainWindowBefore.width(), mainWindowBefore.height() + footHeight));
        QCOMPARE(mpHost->mainWindowSize(), std::optional<QSize>(mainWindowPlaced));
        const QString grownTo = qsl("%1x%2").arg(mainWindowPlaced.width()).arg(mainWindowPlaced.height());
        QVERIFY2(luaResults(qsl("table.concat(mclResizes, ' ')")).split(QLatin1Char(' ')).contains(grownTo),
                 qPrintable(qsl("no sysWindowResizeEvent reported %1, only: %2").arg(grownTo, luaResults(qsl("table.concat(mclResizes, ' ')")))));
        const int textBottom = console()->mpMainDisplay->mapTo(console(), QPoint(0, console()->mpMainDisplay->height())).y();
        QCOMPARE(textBottom, console()->height() - mpHost->borders().bottom());

        QCOMPARE(luaResults(qsl("resetMainCommandLineGeometry()")), qsl("true"));
        TestPixels::settle();
        QVERIFY(!foot()->isHidden());
        QCOMPARE(line()->parentWidget(), console()->layerCommandLine);
        QCOMPARE(footerSnapshot(), before);
        QCOMPARE(luaResults(qsl("getMainCommandLineGeometry()")), qsl("nil"));

        QCOMPARE(luaResults(qsl("resetMainCommandLineGeometry()")), qsl("true"));
        TestPixels::settle();
        QCOMPARE(movesSeen(), qsl("placed,footer"));
    }

    void test_aPlacedLineGrowsUpwardFromItsBottomEdge()
    {
        const QRect asked(30, 200, 300, 40);
        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry(30, 200, 300, 40)")), qsl("true"));
        TestPixels::settle();
        QCOMPARE(line()->geometry(), asked);
        const int layerHeight = console()->layerCommandLine->minimumHeight();
        const QSize consoleSize = console()->size();
        const QSize mainWindow = console()->getMainWindowSize();

        QVERIFY(runLua(qsl("printCmdLine('main', 'one\\ntwo\\nthree\\nfour')")));
        TestPixels::settle();
        const QRect grown = line()->geometry();
        QVERIFY2(grown.height() > asked.height(), qPrintable(qsl("four rows left the line at %1").arg(rectText(grown))));
        QCOMPARE(grown.x(), asked.x());
        QCOMPARE(grown.width(), asked.width());
        QCOMPARE(grown.y() + grown.height(), asked.y() + asked.height());
        QCOMPARE(qobject_cast<QWidget*>(console()->mpMainFrame->children().constLast()), static_cast<QWidget*>(line()));
        QCOMPARE(console()->layerCommandLine->minimumHeight(), layerHeight);
        QCOMPARE(console()->size(), consoleSize);
        QCOMPARE(console()->getMainWindowSize(), mainWindow);
        QCOMPARE(luaResults(qsl("getMainCommandLineGeometry()")), qsl("30|200|300|40|main|nil"));

        QVERIFY(runLua(qsl("clearCmdLine('main')")));
        TestPixels::settle();
        QCOMPARE(line()->geometry(), asked);
    }

    void test_aShortPlacementStillShowsARow()
    {
        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry(30, 200, 300, 10)")), qsl("true"));
        TestPixels::settle();
        const QRect fitted = line()->geometry();
        QVERIFY2(fitted.height() > 10, qPrintable(qsl("a ten pixel placement left the line at %1").arg(rectText(fitted))));
        QCOMPARE(fitted.y() + fitted.height(), 210);
        QCOMPARE(luaResults(qsl("getMainCommandLineGeometry()")), qsl("30|200|300|10|main|nil"));
    }

    void test_thePasswordBoxGoesWithTheLine()
    {
        mpHost->setRemoteEchoingActive(true);
        QTRY_VERIFY2(box(), "no box opened");
        QCOMPARE(box()->parentWidget(), console()->layerCommandLine);

        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry(20, 40, 400, 40)")), qsl("true"));
        TestPixels::settle();
        QCOMPARE(box()->parentWidget(), console()->mpMainFrame);
        QCOMPARE(box()->geometry(), line()->geometry());
        QVERIFY(box()->isVisible());
        QCOMPARE(qobject_cast<QWidget*>(console()->mpMainFrame->children().constLast()), static_cast<QWidget*>(box()));

        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry(60, 80, 300, 50)")), qsl("true"));
        TestPixels::settle();
        QCOMPARE(line()->geometry(), QRect(60, 80, 300, 50));
        QCOMPARE(box()->geometry(), line()->geometry());

        QVERIFY(openUserWindow());
        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry('%1', 5, 5, 200, 40)").arg(mUserWindowName)), qsl("true"));
        TestPixels::settle();
        QCOMPARE(line()->parentWidget(), userWindowDock()->widget());
        QCOMPARE(box()->parentWidget(), line()->parentWidget());
        QCOMPARE(box()->geometry(), line()->geometry());
        QVERIFY(box()->isVisible());

        QCOMPARE(luaResults(qsl("resetMainCommandLineGeometry()")), qsl("true"));
        TestPixels::settle();
        QCOMPARE(box()->parentWidget(), console()->layerCommandLine);
        QCOMPARE(box()->geometry(), line()->geometry());
        QVERIFY(box()->isVisible());

        mpHost->setRemoteEchoingActive(false);
        runDeferredDeletes();
        QVERIFY(!box());

        // Opened while the line is placed
        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry(20, 40, 400, 40)")), qsl("true"));
        TestPixels::settle();
        mpHost->setRemoteEchoingActive(true);
        QTRY_VERIFY(box());
        QCOMPARE(box()->parentWidget(), console()->mpMainFrame);
        QCOMPARE(box()->geometry(), line()->geometry());
    }

    void test_thePasswordBoxFollowsItsUserWindowsSheet()
    {
        QVERIFY(openUserWindow());
        const auto restore = qScopeGuard([this]() {
            runLua(qsl("setUserWindowStyleSheet('%1', '')").arg(mUserWindowName));
        });
        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry('%1', 5, 5, 200, 40)").arg(mUserWindowName)), qsl("true"));
        TestPixels::settle();
        mpHost->setRemoteEchoingActive(true);
        QTRY_VERIFY2(box(), "no box opened");
        QVERIFY2(!box()->styleSheet().isEmpty(), "the password box did not take the command line's colours in a user window without a sheet");

        QVERIFY(runLua(qsl("setUserWindowStyleSheet('%1', [[QLineEdit { background-color: rgb(1, 2, 3); }]])").arg(mUserWindowName)));
        QVERIFY2(box()->styleSheet().isEmpty(), "the open password box kept a sheet of its own over its user window's sheet naming QLineEdit");
        QVERIFY(runLua(qsl("setUserWindowStyleSheet('%1', '')").arg(mUserWindowName)));
        QVERIFY2(!box()->styleSheet().isEmpty(), "the open password box did not take the command line's colours once its user window's sheet went");
    }

    void test_theKeyboardStaysWithTheLine()
    {
        activateMainWindow();
        QCOMPARE(luaResults(qsl("createCommandLine('%1', 600, 300, 200, 30)").arg(mOtherLineName)), qsl("true"));
        QPointer<TCommandLine> pOtherLine = console()->subCommandLineWidget(mOtherLineName);
        QVERIFY(pOtherLine);
        TestPixels::settle();
        QCOMPARE(QApplication::focusWidget(), static_cast<QWidget*>(line()));
        const auto recordedOtherLine = [this, pOtherLine]() {
            return console()->mLastCommandLineUsed.contains(pOtherLine);
        };
        QVERIFY(!recordedOtherLine());

        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry(20, 40, 400, 40)")), qsl("true"));
        QCOMPARE(QApplication::focusWidget(), static_cast<QWidget*>(line()));
        QVERIFY(openUserWindow());
        activateMainWindow();
        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry('%1', 5, 5, 200, 40)").arg(mUserWindowName)), qsl("true"));
        QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget*>(line()));
        QCOMPARE(luaResults(qsl("resetMainCommandLineGeometry()")), qsl("true"));
        QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget*>(line()));
        QVERIFY2(!recordedOtherLine(), "the focus passed through the other command line on the way");

        mpHost->setRemoteEchoingActive(true);
        QTRY_VERIFY(box());
        QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget*>(box()));
        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry(20, 40, 400, 40)")), qsl("true"));
        QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget*>(box()));
        QCOMPARE(luaResults(qsl("resetMainCommandLineGeometry()")), qsl("true"));
        QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget*>(box()));
        QVERIFY(!recordedOtherLine());
    }

    void test_findWhilePlacedLeavesTheFooterAndCompactModeAlone()
    {
        activateMainWindow();
        const bool compactBefore = mpHost->getCompactInputLine();
        const auto restore = qScopeGuard([this, compactBefore]() {
            mpHost->setCompactInputLine(compactBefore);
            mudlet::self()->dactionInputLine->setChecked(compactBefore);
        });
        mpHost->setCompactInputLine(true);
        mudlet::self()->dactionInputLine->setChecked(true);

        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry(20, 40, 400, 40)")), qsl("true"));
        TestPixels::settle();
        QCOMPARE(QApplication::focusWidget(), static_cast<QWidget*>(line()));

        QTest::keyClick(line(), Qt::Key_F, Qt::ControlModifier);
        TestPixels::settle();
        QVERIFY(console()->mainCommandLinePlaced());
        QVERIFY2(foot()->isHidden(), "Find brought the footer back");
        QVERIFY2(mpHost->getCompactInputLine(), "Find switched the compact input line off");
        QVERIFY(mudlet::self()->dactionInputLine->isChecked());
        QVERIFY2(findBar() && !findBar()->isHidden(), "Find brought no find bar up");
        QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget*>(searchField()));
        QCOMPARE(movesSeen(), qsl("placed"));
    }

    void test_findWhilePlacedShowsTheFindBarOverTheText()
    {
        const auto forget = qScopeGuard([this]() {
            console()->clearSelection();
            forgetSearch();
        });
        activateMainWindow();
        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry(20, 40, 400, 40)")), qsl("true"));
        TestPixels::settle();
        console()->clear();
        console()->print(qsl("qzxfindbarword\n"));
        console()->mUpperPane->slot_selectAll();
        QVERIFY(!console()->mUpperPane->mpSelection->mSelectedRegion.isEmpty());
        QVERIFY2(!findBar() || findBar()->isHidden(), "the find bar was up before Find");

        QTest::keyClick(line(), Qt::Key_F, Qt::ControlModifier);
        TestPixels::settle();
        QWidget* pBar = findBar();
        QVERIFY2(pBar && !pBar->isHidden(), "Find with the input line placed brought no find bar up");
        QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget*>(searchField()));
        QCOMPARE(pBar->parentWidget(), static_cast<QWidget*>(console()));
        QCOMPARE(topChildWidget(console()), pBar);
        QVERIFY(pBar->isVisible());
        QVERIFY(pBar->findChild<QToolButton*>(qsl("consoleFindBarClose")));
        for (QWidget* pWidget : searchWidgets()) {
            QCOMPARE(pWidget->parentWidget(), pBar);
            QVERIFY(pWidget->isVisible());
        }
        QCOMPARE(footSearchPlaces(), qsl("-1,-1,-1"));

        const QRect text = textArea();
        const QRect bar = pBar->geometry();
        QVERIFY2(text.contains(bar), qPrintable(qsl("the find bar at %1 is not inside the text at %2").arg(rectText(bar), rectText(text))));
        QVERIFY2(bar.center().x() > text.center().x() && bar.center().y() > text.center().y(),
                 qPrintable(qsl("the find bar at %1 is not in the lower right of the text at %2").arg(rectText(bar), rectText(text))));

        QCOMPARE(searchField()->text(), qsl("qzxfindbarword"));
        QCOMPARE(searchField()->selectedText(), qsl("qzxfindbarword"));
        QVERIFY(foot()->isHidden());
        QCOMPARE(movesSeen(), qsl("placed"));
    }

    void test_escapeInTheFindBarPutsItAway()
    {
        const auto forget = qScopeGuard([this]() {
            forgetSearch();
        });
        console()->print(qsl("qzxescapeword\n"));
        findWhilePlaced(qsl("20, 40, 400, 40"));
        if (QTest::currentTestFailed()) {
            return;
        }
        QTest::keyClicks(searchField(), qsl("qzxescapeword"));
        QTest::keyClick(searchField(), Qt::Key_Return);
        QVERIFY2(markedLines() > 0, "the search marked nothing, so clearing it would prove nothing");

        QTest::keyClick(searchField(), Qt::Key_Escape);
        TestPixels::settle();
        verifyTheFindBarWentAway();
        QCOMPARE(movesSeen(), qsl("placed"));
    }

    void test_findInTheFindBarPutsItAway()
    {
        const auto forget = qScopeGuard([this]() {
            forgetSearch();
        });
        console()->print(qsl("qzxfindagainword\n"));
        findWhilePlaced(qsl("20, 40, 400, 40"));
        if (QTest::currentTestFailed()) {
            return;
        }
        QTest::keyClicks(searchField(), qsl("qzxfindagainword"));
        QTest::keyClick(searchField(), Qt::Key_Return);
        QVERIFY2(markedLines() > 0, "the search marked nothing, so clearing it would prove nothing");

        QTest::keyClick(searchField(), Qt::Key_F, Qt::ControlModifier);
        TestPixels::settle();
        verifyTheFindBarWentAway();
        QCOMPARE(movesSeen(), qsl("placed"));
    }

    // The player clicked back into the input line with the bar still up
    void test_findFromTheLineGoesBackToTheOpenFindBar()
    {
        const auto forget = qScopeGuard([this]() {
            console()->clearSelection();
            forgetSearch();
        });
        console()->clear();
        // Selected before the line ends, so the selection stops at the word and leaves out the split screen's notice
        // that the search can print below it
        console()->print(qsl("qzxbacktothebarword"));
        console()->mUpperPane->slot_selectAll();
        QVERIFY(!console()->mUpperPane->mpSelection->mSelectedRegion.isEmpty());
        console()->print(qsl("\n"));
        findWhilePlaced(qsl("20, 40, 400, 40"));
        if (QTest::currentTestFailed()) {
            return;
        }
        QTest::keyClicks(searchField(), qsl("qzxbacktothebar"));
        QTest::keyClick(searchField(), Qt::Key_Return);
        const int marked = markedLines();
        QVERIFY2(marked > 0, "the search marked nothing, so keeping the marks would prove nothing");
        line()->setFocus(Qt::MouseFocusReason);
        QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget*>(line()));
        QVERIFY(!findBar()->isHidden());
        QCOMPARE(searchField()->text(), qsl("qzxbacktothebar"));

        QTest::keyClick(line(), Qt::Key_F, Qt::ControlModifier);
        TestPixels::settle();
        QVERIFY2(!findBar()->isHidden(), "Find from the input line put the open find bar away");
        QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget*>(searchField()));
        for (QWidget* pWidget : searchWidgets()) {
            QCOMPARE(pWidget->parentWidget(), findBar());
        }
        // The console's selection, as Find with the bar down brings it
        QCOMPARE(searchField()->text(), qsl("qzxbacktothebarword"));
        QCOMPARE(searchField()->selectedText(), qsl("qzxbacktothebarword"));
        QVERIFY2(markedLines() == marked, "the marks went, as they do when the bar is put away");
        QVERIFY(console()->mainCommandLinePlaced());
        QVERIFY(foot()->isHidden());
        QCOMPARE(movesSeen(), qsl("placed"));
    }

    void test_tabInTheFindBarGoesToTheInputLine()
    {
        const auto forget = qScopeGuard([this]() {
            forgetSearch();
        });
        tabOutOfTheFindBar(Qt::Key_Tab, Qt::NoModifier, qsl("qzxtabinbarword"));
    }

    void test_shiftTabInTheFindBarGoesToTheInputLine()
    {
        const auto forget = qScopeGuard([this]() {
            forgetSearch();
        });
        tabOutOfTheFindBar(Qt::Key_Backtab, Qt::ShiftModifier, qsl("qzxshifttabinbarword"));
    }

    void test_findAfterTabComesBackToTheSameSearch()
    {
        const auto forget = qScopeGuard([this]() {
            forgetSearch();
        });
        const QString word = qsl("qzxtabandbackword");
        console()->clearSelection();
        console()->clear();
        console()->print(qsl("%1\nqzxbetweenword\n%1\n").arg(word));
        QList<int> lines;
        const QStringList& text = console()->buffer.lineBuffer;
        for (int i = 0; i < static_cast<int>(text.size()); ++i) {
            if (text.at(i).contains(word)) {
                lines << i;
            }
        }
        QCOMPARE(lines.size(), 2);
        findWhilePlaced(qsl("20, 40, 400, 40"));
        if (QTest::currentTestFailed()) {
            return;
        }
        QTest::keyClicks(searchField(), word);
        QTest::keyClick(searchField(), Qt::Key_Return);
        QCOMPARE(console()->mCurrentSearchResult, lines.last());
        QCOMPARE(markedLines(), 1);
        QVERIFY(otherLineBesideTheField(true));
        QCOMPARE(QApplication::focusWidget(), static_cast<QWidget*>(searchField()));

        QTest::keyClick(searchField(), Qt::Key_Tab);
        QTRY_VERIFY2(QApplication::focusWidget() == line(), qPrintable(qsl("the keyboard went to %1").arg(widgetName(QApplication::focusWidget()))));
        // At once, while the hand-off to the line may still try again
        QTest::keyClick(line(), Qt::Key_F, Qt::ControlModifier);
        QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget*>(searchField()));
        QTest::qWait(100);
        QVERIFY2(QApplication::focusWidget() == searchField(), qPrintable(qsl("the keyboard went on to %1 after Find brought it to the field").arg(widgetName(QApplication::focusWidget()))));
        QVERIFY(!findBar()->isHidden());
        QCOMPARE(searchField()->selectedText(), word);

        QTest::keyClick(searchField(), Qt::Key_Return);
        QCOMPARE(console()->mCurrentSearchResult, lines.first());
        QCOMPARE(markedLines(), 2);
        QCOMPARE(movesSeen(), qsl("placed"));
    }

    void test_theCloseButtonPutsTheFindBarAway()
    {
        const auto forget = qScopeGuard([this]() {
            forgetSearch();
        });
        console()->print(qsl("qzxcloseword\n"));
        findWhilePlaced(qsl("20, 40, 400, 40"));
        if (QTest::currentTestFailed()) {
            return;
        }
        searchField()->setText(qsl("qzxcloseword"));
        console()->slot_searchBufferUp();
        QVERIFY2(markedLines() > 0, "the search marked nothing, so clearing it would prove nothing");

        auto* pClose = findBar()->findChild<QToolButton*>(qsl("consoleFindBarClose"));
        QVERIFY(pClose);
        QVERIFY(!pClose->accessibleName().isEmpty());
        QVERIFY(pClose->toolTip().contains(QKeySequence(Qt::Key_Escape).toString(QKeySequence::NativeText)));
        QTest::mouseClick(pClose, Qt::LeftButton);
        TestPixels::settle();
        verifyTheFindBarWentAway();
    }

    void test_findFromAFloatingWindowGivesTheFindBarTheKeyboard()
    {
        const auto forget = qScopeGuard([this]() {
            forgetSearch();
        });
        findFromAFloatingWindow();
        if (QTest::currentTestFailed()) {
            return;
        }

        QTest::keyClick(searchField(), Qt::Key_Tab);
        verifyTheFloatingLineHasTheKeyboard();
        if (QTest::currentTestFailed()) {
            return;
        }
        QVERIFY2(!findBar()->isHidden(), "Tab put the find bar away");

        // Back to the bar that is still open
        QTest::keyClick(line(), Qt::Key_F, Qt::ControlModifier);
        QTRY_COMPARE(QApplication::activeWindow(), console()->window());
        QTRY_VERIFY2(QApplication::focusWidget() == searchField(), qPrintable(qsl("the keyboard is in %1").arg(widgetName(QApplication::focusWidget()))));
        QCOMPARE(movesSeen(), qsl("placed"));
    }

    void test_theFindBarGivesTheKeyboardBackToAFloatingWindow()
    {
        const auto forget = qScopeGuard([this]() {
            forgetSearch();
        });
        findFromAFloatingWindow();
        if (QTest::currentTestFailed()) {
            return;
        }

        QTest::keyClick(searchField(), Qt::Key_Escape);
        QVERIFY2(findBar()->isHidden(), "Escape left the find bar up");
        verifyTheFloatingLineHasTheKeyboard();
        if (QTest::currentTestFailed()) {
            return;
        }

        QTest::keyClick(line(), Qt::Key_F, Qt::ControlModifier);
        QTRY_VERIFY2(QApplication::focusWidget() == searchField(), qPrintable(qsl("the keyboard is in %1").arg(widgetName(QApplication::focusWidget()))));
        auto* pClose = findBar()->findChild<QToolButton*>(qsl("consoleFindBarClose"));
        QVERIFY(pClose);
        QTest::mouseClick(pClose, Qt::LeftButton);
        QVERIFY2(findBar()->isHidden(), "the close button left the find bar up");
        verifyTheFloatingLineHasTheKeyboard();
        if (QTest::currentTestFailed()) {
            return;
        }
        QCOMPARE(movesSeen(), qsl("placed"));
    }

    void test_theSearchGoesBackToTheFooterWithTheLine()
    {
        const auto forget = qScopeGuard([this]() {
            forgetSearch();
        });
        const int fieldWidthBefore = searchField()->maximumWidth();
        const QString lookBefore = footLook();
        findWhilePlaced(qsl("20, 40, 400, 40"));
        if (QTest::currentTestFailed()) {
            return;
        }
        QVERIFY2(searchField()->maximumWidth() != fieldWidthBefore,
                 "the field had the same width limit before Find as in the bar: the bar did not cap it, or an earlier trip back to the footer kept the cap");
        QTest::keyClicks(searchField(), qsl("qzxfooterword"));
        console()->mpAction_searchCaseSensitive->trigger();
        QVERIFY(console()->mpAction_searchCaseSensitive->isChecked());

        QCOMPARE(luaResults(qsl("resetMainCommandLineGeometry()")), qsl("true"));
        TestPixels::settle();
        QVERIFY(!console()->mainCommandLinePlaced());
        QVERIFY2(findBar()->isHidden(), "the find bar stayed up with the input line back in the footer");
        QVERIFY(!foot()->isHidden());
        QCOMPARE(footSearchPlaces(), qsl("0,1,2"));
        for (QWidget* pWidget : searchWidgets()) {
            QVERIFY2(pWidget->isVisible(), qPrintable(qsl("%1 is not on show in the footer").arg(QString::fromLatin1(pWidget->metaObject()->className()))));
        }
        QCOMPARE(searchField()->maximumWidth(), fieldWidthBefore);
        // As the foot's restyle leaves it, with the field under its sheet again
        QCOMPARE(footLook(), lookBefore);
        QCOMPARE(searchField()->text(), qsl("qzxfooterword"));
        QVERIFY2(console()->mpAction_searchCaseSensitive->isChecked(), "the case option was lost on the way back");
        QToolButton* pMatchCase = matchCaseSwitch();
        QVERIFY(pMatchCase);
        QVERIFY2(searchField()->isAncestorOf(pMatchCase) && pMatchCase->isVisible(), "the search field came back without its Match case switch");
        QVERIFY2(pMatchCase->isChecked(), "the Match case switch came back off");
        // It had the keyboard in the bar, so it keeps it rather than the input line taking it
        QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget*>(searchField()));
        QCOMPARE(movesSeen(), qsl("placed,footer"));

        console()->print(qsl("qzxfooterword\n"));
        console()->slot_searchBufferUp();
        QCOMPARE(markedLines(), 1);
    }

    void test_theCompactToggleFromTheFindBarGivesTheKeyboardToTheLine()
    {
        const bool compactBefore = mpHost->getCompactInputLine();
        const auto restore = qScopeGuard([this, compactBefore]() {
            forgetSearch();
            mpHost->setCompactInputLine(compactBefore);
            mudlet::self()->dactionInputLine->setChecked(compactBefore);
        });
        mpHost->setCompactInputLine(true);
        mudlet::self()->dactionInputLine->setChecked(true);
        TestPixels::settle();
        findWhilePlaced(qsl("20, 40, 400, 40"));
        if (QTest::currentTestFailed()) {
            return;
        }
        console()->print(qsl("qzxcompactword\n"));
        QTest::keyClicks(searchField(), qsl("qzxcompactword"));
        console()->slot_searchBufferUp();
        QCOMPARE(markedLines(), 1);
        QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget*>(searchField()));

        mudlet::self()->dactionInputLine->trigger();
        TestPixels::settle();
        QVERIFY(!console()->mainCommandLinePlaced());
        QVERIFY2(!searchField()->isVisible(), "the Compact input line showed the footer's search field");
        QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget*>(line()));
        QCOMPARE(markedLines(), 1);
    }

    void test_theFindBarFollowsTheTextAndKeepsOffThePlacedLine()
    {
        const QSize windowBefore = mudlet::self()->size();
        const auto restore = qScopeGuard([windowBefore]() {
            mudlet::self()->resize(windowBefore);
            TestPixels::settle();
        });
        findWhilePlaced(qsl("20, 40, 400, 40"));
        if (QTest::currentTestFailed()) {
            return;
        }
        QWidget* pBar = findBar();
        // From the text's lower right corner, which the bar hangs off
        const auto offset = [this, pBar]() {
            return textArea().bottomRight() - pBar->geometry().bottomRight();
        };
        const QPoint cornerOffset = offset();
        const QRect barBefore = pBar->geometry();
        mudlet::self()->resize(windowBefore.width() - 200, windowBefore.height() - 150);
        TestPixels::settle();
        QVERIFY2(pBar->geometry() != barBefore, "the find bar stayed where it was as the window shrank round it");
        QCOMPARE(offset(), cornerOffset);
        QVERIFY(textArea().contains(pBar->geometry()));

        // Across the bar's corner, from the text's right edge to well past the bar's left one
        const QRect text = console()->mpMainDisplay->geometry();
        const int width = pBar->width() + 200;
        const int x = text.right() + 1 - width;
        const int y = text.bottom() + 1 - 50;
        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry(%1, %2, %3, 40)").arg(QString::number(x), QString::number(y), QString::number(width))), qsl("true"));
        TestPixels::settle();
        QVERIFY2(!pBar->isHidden(), "moving the placed line put the find bar away");
        QVERIFY2(!pBar->geometry().intersects(lineInConsole()), qPrintable(qsl("the find bar at %1 covers the line at %2").arg(rectText(pBar->geometry()), rectText(lineInConsole()))));
        QCOMPARE(pBar->geometry().bottom() + 1 + 6, lineInConsole().top());
        // Straight up, not along
        QCOMPARE(offset().x(), cornerOffset.x());

        // Growing upward from its bottom edge, the line pushes the bar up with it
        QVERIFY(runLua(qsl("printCmdLine('main', 'one\\ntwo\\nthree\\nfour')")));
        TestPixels::settle();
        QVERIFY(line()->height() > 40);
        QVERIFY2(!pBar->geometry().intersects(lineInConsole()), qPrintable(qsl("the find bar at %1 covers the grown line at %2").arg(rectText(pBar->geometry()), rectText(lineInConsole()))));
        QCOMPARE(pBar->geometry().bottom() + 1 + 6, lineInConsole().top());
        QVERIFY(runLua(qsl("clearCmdLine('main')")));
        TestPixels::settle();

        // Out of the bar's way again, the bar goes back to its corner
        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry(20, 40, 400, 40)")), qsl("true"));
        TestPixels::settle();
        QCOMPARE(offset(), cornerOffset);
    }

    // A script's borders can leave the text narrower than the bar: the field gives up width and the buttons none, and
    // where the field at its least does not fit either, the buttons stay in the text and the start of the field goes
    void test_theFindBarFitsNarrowText()
    {
        const int leftBefore = mpHost->userBorders().left();
        const auto restore = qScopeGuard([this, leftBefore]() {
            runLua(qsl("setBorderLeft(%1)").arg(leftBefore));
            forgetSearch();
            TestPixels::settle();
        });
        findWhilePlaced(qsl("20, 40, 400, 40"));
        if (QTest::currentTestFailed()) {
            return;
        }
        QWidget* pBar = findBar();
        const QRect barBefore = pBar->geometry();
        const int fieldBefore = searchField()->width();
        const int fieldLeast = searchField()->minimumWidth();
        const QSize buttonSize = console()->mpBufferSearchUp->size();
        const QPoint cornerOffset = textBesideTheScrollBars().bottomRight() - barBefore.bottomRight();
        QVERIFY2(fieldBefore > fieldLeast, "SETUP: the field has no width to give up");
        QVERIFY2(textBesideTheScrollBars().contains(barBefore), "SETUP: the find bar is not inside the text to begin with");
        // The bar with the field at its least
        const int barLeast = barBefore.width() - (fieldBefore - fieldLeast);

        // Room for more than the least bar and less than the whole one
        narrowTheTextTo((barLeast + barBefore.width()) / 2 + 2 * cornerOffset.x());
        if (QTest::currentTestFailed()) {
            return;
        }
        QVERIFY2(!pBar->isHidden(), "narrowing the text put the find bar away");
        QRect text = textBesideTheScrollBars();
        QVERIFY2(text.contains(pBar->geometry()), qPrintable(qsl("the find bar at %1 is not inside the text at %2").arg(rectText(pBar->geometry()), rectText(text))));
        QCOMPARE(text.bottomRight() - pBar->geometry().bottomRight(), cornerOffset);
        // The field gives up as much as the bar needs, no more
        QCOMPARE(pBar->x() - text.left(), cornerOffset.x());
        QVERIFY2(searchField()->width() < fieldBefore, qPrintable(qsl("the field kept its width of %1").arg(fieldBefore)));
        QVERIFY2(searchField()->width() >= fieldLeast, qPrintable(qsl("the field is %1 wide, below its least of %2").arg(searchField()->width()).arg(fieldLeast)));
        verifyTheFindBarButtonsShow(buttonSize);
        if (QTest::currentTestFailed()) {
            return;
        }

        // Room for the buttons and half the field at its least
        narrowTheTextTo(barLeast - fieldLeast / 2 + 2 * cornerOffset.x());
        if (QTest::currentTestFailed()) {
            return;
        }
        text = textBesideTheScrollBars();
        QCOMPARE(pBar->width(), barLeast);
        QVERIFY2(searchField()->width() >= fieldLeast, qPrintable(qsl("the field is %1 wide, below its least of %2").arg(searchField()->width()).arg(fieldLeast)));
        QCOMPARE(text.bottomRight() - pBar->geometry().bottomRight(), cornerOffset);
        verifyTheFindBarButtonsShow(buttonSize);
        if (QTest::currentTestFailed()) {
            return;
        }
        QVERIFY2(pBar->x() < text.left(), qPrintable(qsl("the find bar at %1 is whole inside the text at %2, too narrow for it").arg(rectText(pBar->geometry()), rectText(text))));

        // With the room back, so is the bar as it was
        QCOMPARE(luaResults(qsl("setBorderLeft(%1)").arg(leftBefore)), qsl("true"));
        TestPixels::settle();
        QCOMPARE(pBar->geometry(), barBefore);
        QCOMPARE(searchField()->width(), fieldBefore);
        verifyTheFindBarButtonsShow(buttonSize);
    }

    // No script can set these colours; import and the settings dialog write the two members and restyle the main
    // console, which has to carry the change to the bar over its text
    void test_theFindBarTakesItsTonesFromTheInputLineColours()
    {
        const QColor priorBackground = mpHost->mCommandLineBgColor;
        const QColor priorText = mpHost->mCommandLineFgColor;
        const auto restore = qScopeGuard([this, priorBackground, priorText]() {
            mpHost->mCommandLineBgColor = priorBackground;
            mpHost->mCommandLineFgColor = priorText;
            mpHost->applyMainConsoleColors();
            forgetSearch();
            TestPixels::settle();
        });
        findWhilePlaced(qsl("20, 40, 400, 40"));
        if (QTest::currentTestFailed()) {
            return;
        }
        QWidget* pBar = findBar();
        // Inside the hairline, left of the search field
        const auto spot = [this, pBar]() {
            return pBar->mapTo(console(), QPoint(3, pBar->height() / 2));
        };
        const auto verifyTheCard = [this, pBar, &spot](const QColor& card) {
            const QString cardRule = uiDesign::rgba(card, TConsole::scmFindBarCardOpacity);
            QVERIFY2(pBar->styleSheet().contains(qsl("background-color: %1;").arg(cardRule)), qPrintable(qsl("the find bar's sheet does not have the card %1: %2").arg(cardRule, pBar->styleSheet())));
            const QColor shown = TestPixels::sampled(TestPixels::shot(console()), spot());
            const QColor expected = cardOver(card, spot());
            QVERIFY2(TestPixels::readsAs(shown, expected, 2), qPrintable(qsl("the find bar is painted %1, not its card over the text %2").arg(shown.name(), expected.name())));
        };

        const QColor cardBefore = inputLineCard(priorBackground, priorText);
        QVERIFY2(cardBefore != uiDesign::themeTokens().card, "the profile's input line colours make the app's own card, so the case proves nothing");
        verifyTheCard(cardBefore);
        if (QTest::currentTestFailed()) {
            return;
        }

        mpHost->mCommandLineBgColor = QColor(250, 240, 220);
        mpHost->mCommandLineFgColor = QColor(20, 40, 120);
        mpHost->applyMainConsoleColors();
        TestPixels::settle();
        const QColor cardAfter = inputLineCard(mpHost->mCommandLineBgColor, mpHost->mCommandLineFgColor);
        QVERIFY2(cardAfter != cardBefore, "the new colours make the old card, so nothing is tested");
        QVERIFY2(!pBar->isHidden(), "changing the colours put the find bar away");
        verifyTheCard(cardAfter);
    }

    // The foot's sheet does not reach the search widgets in the bar, so the bar carries the same recipes in the same
    // tokens: the field, its Match case switch and the buttons look there as they do in the foot
    void test_theFindBarDrawsItsControlsAsTheFootDoes()
    {
        const QColor priorBackground = mpHost->mCommandLineBgColor;
        const QColor priorText = mpHost->mCommandLineFgColor;
        const auto restore = qScopeGuard([this, priorBackground, priorText]() {
            mpHost->mCommandLineBgColor = priorBackground;
            mpHost->mCommandLineFgColor = priorText;
            mpHost->applyMainConsoleColors();
            forgetSearch();
            TestPixels::settle();
        });
        // Far from the application's own colours, so a control the recipes miss stands out
        mpHost->mCommandLineBgColor = QColor(250, 240, 220);
        mpHost->mCommandLineFgColor = QColor(20, 40, 120);
        mpHost->applyMainConsoleColors();
        console()->clearSelection();
        forgetSearch();
        QToolButton* pMatchCase = matchCaseSwitch();
        QVERIFY(pMatchCase);
        QToolButton* pEarlier = console()->mpBufferSearchUp;
        QToolButton* pLater = console()->mpBufferSearchDown;
        QList<QToolButton*> buttons{pEarlier, pLater, pMatchCase};
        // The pointer rests wherever it was when the window came up, and a button under it is washed
        const auto awayFromThePointer = [&buttons]() {
            for (QToolButton* pButton : std::as_const(buttons)) {
                pButton->setAttribute(Qt::WA_UnderMouse, false);
            }
        };
        awayFromThePointer();
        TestPixels::settle();
        const QColor footFill = fieldFill();
        const QColor footWords = searchField()->palette().color(QPalette::Text);
        const QColor footPlaceholder = searchField()->palette().color(QPalette::PlaceholderText);
        const int footHeight = searchField()->height();
        const QImage footSwitch = grabUnder(pMatchCase);
        const QSet<QRgb> footInks = solidInks(pEarlier->icon());
        QCOMPARE(footInks.size(), 1);

        findWhilePlaced(qsl("20, 40, 400, 40"));
        if (QTest::currentTestFailed()) {
            return;
        }
        QWidget* pBar = findBar();
        auto* pClose = pBar->findChild<QToolButton*>(qsl("consoleFindBarClose"));
        QVERIFY(pClose);
        buttons << pClose;
        // Off the field, so neither its focus frame nor its caret is in the pictures
        line()->setFocus(Qt::OtherFocusReason);
        QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget*>(line()));
        awayFromThePointer();
        TestPixels::settle();
        QVERIFY2(!pBar->isHidden(), "moving the keyboard to the input line put the find bar away");
        QCOMPARE(searchField()->parentWidget(), pBar);

        const QColor barFill = fieldFill();
        QVERIFY2(TestPixels::readsAs(barFill, footFill, 2), qPrintable(qsl("the field is filled %1 in the bar, %2 in the foot").arg(barFill.name(), footFill.name())));
        QCOMPARE(searchField()->palette().color(QPalette::Text), footWords);
        QCOMPARE(searchField()->palette().color(QPalette::PlaceholderText), footPlaceholder);
        QCOMPARE(searchField()->height(), footHeight);
        QVERIFY2(grabUnder(pMatchCase) == footSwitch, "the Match case switch is drawn otherwise in the bar than in the foot");

        // Flat at rest, so the bar's card shows above each glyph, and each glyph in the foot's one ink
        const QColor card = inputLineCard(mpHost->mCommandLineBgColor, mpHost->mCommandLineFgColor);
        for (QToolButton* pButton : {pEarlier, pLater, pClose}) {
            QCOMPARE(pButton->size(), QSize(footHeight, footHeight));
            const QColor rest = TestPixels::sampled(grabUnder(pButton), QPoint(pButton->width() / 2, 3));
            const QColor expected = cardOver(card, pButton->mapTo(console(), QPoint(pButton->width() / 2, 3)));
            QVERIFY2(TestPixels::readsAs(rest, expected, 2),
                     qPrintable(qsl("%1 is painted %2 above its glyph at rest, not the bar's card %3").arg(pButton->objectName(), rest.name(), expected.name())));
            QCOMPARE(solidInks(pButton->icon()), footInks);
        }
    }

    // The foot's restyle gives the field the input line's font wherever it stands, so the bar grows round it
    void test_theFieldInTheFindBarIsSetInTheInputLinesFont()
    {
        const QFont before = console()->font();
        const auto restore = qScopeGuard([this, before]() {
            console()->setCmdLineStyleSheet(qsl("main"), QString());
            console()->setFont(before, true);
            forgetSearch();
            TestPixels::settle();
        });
        findWhilePlaced(qsl("20, 40, 400, 40"));
        if (QTest::currentTestFailed()) {
            return;
        }
        QWidget* pBar = findBar();
        auto* pClose = pBar->findChild<QToolButton*>(qsl("consoleFindBarClose"));
        QVERIFY(pClose);
        // In the input line's font, every control whole inside the bar and every button a square of the field's height
        const auto verifyTheBar = [this, pBar, pClose](const int points) {
            QCOMPARE(line()->font().pointSize(), points);
            QCOMPARE(searchField()->font().family(), line()->font().family());
            QCOMPARE(searchField()->font().pointSize(), points);
            QVERIFY2(!pBar->isHidden(), "the font change put the find bar away");
            const int side = searchField()->height();
            QList<QWidget*> widgets = searchWidgets();
            widgets << pClose;
            for (QWidget* pWidget : std::as_const(widgets)) {
                const QRect inBar(pWidget->mapTo(pBar, QPoint()), pWidget->size());
                QVERIFY2(pBar->rect().contains(inBar),
                         qPrintable(qsl("%1 at %2 is not whole inside the find bar of %3").arg(pWidget->objectName(), rectText(inBar), TestPixels::describe(pBar->size()))));
                if (pWidget != searchField()) {
                    QCOMPARE(pWidget->size(), QSize(side, side));
                }
            }
            QVERIFY2(textArea().contains(pBar->geometry()), qPrintable(qsl("the find bar at %1 is not inside the text at %2").arg(rectText(pBar->geometry()), rectText(textArea()))));
        };
        verifyTheBar(before.pointSize());
        if (QTest::currentTestFailed()) {
            return;
        }
        const int fieldHeight = searchField()->height();

        QFont larger = before;
        larger.setPointSize(before.pointSize() + 12);
        console()->setFont(larger, true);
        TestPixels::settle();
        verifyTheBar(before.pointSize() + 12);
        if (QTest::currentTestFailed()) {
            return;
        }
        QVERIFY2(searchField()->height() > fieldHeight, "the font is not large enough to make the field taller");

        console()->setFont(before, true);
        TestPixels::settle();
        verifyTheBar(before.pointSize());
        if (QTest::currentTestFailed()) {
            return;
        }

        // A script's sheet gives the input line a font with no setFont() call to follow, and none for the console round it
        QVERIFY(console()->setCmdLineStyleSheet(qsl("main"), qsl("QPlainTextEdit { font-size: %1pt; }").arg(before.pointSize() + 12)).first);
        TestPixels::settle();
        verifyTheBar(before.pointSize() + 12);
        if (QTest::currentTestFailed()) {
            return;
        }

        // Back in the foot, which was measured without the field while it stood in the bar, the field and every button
        // are one height again
        QCOMPARE(luaResults(qsl("resetMainCommandLineGeometry()")), qsl("true"));
        TestPixels::settle();
        QCOMPARE(searchField()->parentWidget(), footSearchGroup());
        QCOMPARE(searchField()->font().pointSize(), before.pointSize() + 12);
        const int footSide = searchField()->height();
        QVERIFY2(footSide > fieldHeight, "the field in the foot is no taller than at the console's own font");
        for (const QString& name : {qsl("consoleSearchEarlier"), qsl("consoleSearchLater"), qsl("consoleTimeStamps"), qsl("consoleEmergencyStop")}) {
            const QToolButton* pButton = console()->findChild<QToolButton*>(name);
            QVERIFY(pButton);
            QVERIFY2(pButton->size() == QSize(footSide, footSide), qPrintable(qsl("%1 is %2 beside a field %3 tall").arg(name, TestPixels::describe(pButton->size()), QString::number(footSide))));
        }
    }

    // A profile's sheet can give the search field a font of its own, which reaches it in the bar with nothing under the
    // foot changing, so the bar measures its own height again, as the foot does
    void test_theFindBarGrowsWithAFontASheetGivesTheField()
    {
        const auto restore = qScopeGuard([this]() {
            mpHost->setProfileStyleSheet(QString());
            forgetSearch();
            TestPixels::settle();
        });
        findWhilePlaced(qsl("20, 40, 400, 40"));
        if (QTest::currentTestFailed()) {
            return;
        }
        QWidget* pBar = findBar();
        const int heightBefore = searchField()->height();
        QVERIFY(mpHost->setProfileStyleSheet(qsl("QLineEdit#consoleSearchField { font-size: %1pt; }").arg(line()->font().pointSize() + 12)));
        TestPixels::settle();
        QVERIFY2(!pBar->isHidden(), "the profile's sheet put the find bar away");
        const int fieldLine = searchField()->fontMetrics().height();
        QVERIFY2(fieldLine > uiDesign::scmInputContentHeight, "the sheet's font is not large enough to need a taller field");
        // The field's words have their whole line inside its frame and padding
        QVERIFY2(searchField()->height() >= fieldLine + 2 * (uiDesign::scmInputPaddingVertical + uiDesign::scmInputBorderWidth),
                 qPrintable(qsl("the field is %1 pixels tall for a line of %2").arg(QString::number(searchField()->height()), QString::number(fieldLine))));
        QVERIFY(searchField()->height() > heightBefore);
        const QRect fieldInBar(searchField()->mapTo(pBar, QPoint()), searchField()->size());
        QVERIFY2(pBar->rect().contains(fieldInBar), qPrintable(qsl("the field at %1 is not whole inside the find bar of %2").arg(rectText(fieldInBar), TestPixels::describe(pBar->size()))));
        QCOMPARE(console()->mpBufferSearchUp->size(), QSize(searchField()->height(), searchField()->height()));
    }

    void test_findWithTheLineInTheFooterBringsNoFindBar()
    {
        activateMainWindow();
        const bool barBefore = findBar();
        const bool compactBefore = mpHost->getCompactInputLine();
        const auto restore = qScopeGuard([this, compactBefore]() {
            mpHost->setCompactInputLine(compactBefore);
            mudlet::self()->dactionInputLine->setChecked(compactBefore);
        });
        mpHost->setCompactInputLine(true);
        mudlet::self()->dactionInputLine->setChecked(true);

        QTest::keyClick(line(), Qt::Key_F, Qt::ControlModifier);
        TestPixels::settle();
        QCOMPARE(static_cast<bool>(findBar()), barBefore);
        QVERIFY2(!findBar() || findBar()->isHidden(), "Find with the input line in the footer brought the find bar up");
        QCOMPARE(footSearchPlaces(), qsl("0,1,2"));
        QVERIFY2(!mpHost->getCompactInputLine(), "Find left the compact input line on, hiding the search field it went to");
        QVERIFY(!mudlet::self()->dactionInputLine->isChecked());
        QVERIFY(searchField()->isVisible());
        QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget*>(searchField()));

        QTest::keyClick(searchField(), Qt::Key_Escape);
        QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget*>(line()));
        QCOMPARE(footSearchPlaces(), qsl("0,1,2"));
        QCOMPARE(movesSeen(), QString());
    }

    // Find there did nothing before the find bar, and still does
    void test_findInTheFootersFieldLeavesItAsItWas()
    {
        const auto forget = qScopeGuard([this]() {
            console()->clearSelection();
            forgetSearch();
            line()->setFocus(Qt::OtherFocusReason);
        });
        activateMainWindow();
        const bool barBefore = findBar();
        QVERIFY(searchField()->isVisible());
        // What Find from the input line copies into the field
        console()->clear();
        console()->print(qsl("qzxfooterselectionword\n"));
        console()->mUpperPane->slot_selectAll();
        QVERIFY(!console()->mUpperPane->mpSelection->mSelectedRegion.isEmpty());
        focusFootSearchField();
        QCOMPARE(QApplication::focusWidget(), static_cast<QWidget*>(searchField()));
        searchField()->setText(qsl("qzxfooterkept"));
        searchField()->setCursorPosition(4);
        KeyPressCounter presses(Qt::Key_F);
        searchField()->installEventFilter(&presses);

        QTest::keyClick(searchField(), Qt::Key_F, Qt::ControlModifier);
        TestPixels::settle();
        searchField()->removeEventFilter(&presses);
        QCOMPARE(static_cast<bool>(findBar()), barBefore);
        QVERIFY2(!findBar() || findBar()->isHidden(), "Find in the footer's search field brought the find bar up");
        QCOMPARE(footSearchPlaces(), qsl("0,1,2"));
        QVERIFY(!foot()->isHidden());
        QCOMPARE(QApplication::focusWidget(), static_cast<QWidget*>(searchField()));
        QCOMPARE(searchField()->text(), qsl("qzxfooterkept"));
        QCOMPARE(searchField()->selectedText(), QString());
        QCOMPARE(searchField()->cursorPosition(), 4);
        QVERIFY2(presses.mCount == 1, "Find in the footer's search field went to a shortcut rather than on to the field");
        QCOMPARE(movesSeen(), QString());
    }

    // Tab in the footer's field is no shortcut of the find bar's: the press goes on to the field, which walks the
    // window's Tab order with it as before. Where that order leads is the window's and the platform's, so it is not
    // looked at here
    void test_tabInTheFootersFieldGoesOnToTheField()
    {
        const auto backToTheLine = qScopeGuard([this]() {
            forgetSearch();
            line()->setFocus(Qt::OtherFocusReason);
        });
        activateMainWindow();
        QVERIFY(searchField()->isVisible());
        QTest::keyClicks(line(), qsl("qzxfoot"));
        searchField()->setText(qsl("qzxfooterfieldtab"));

        for (const bool forwards : {true, false}) {
            const Qt::Key key = forwards ? Qt::Key_Tab : Qt::Key_Backtab;
            focusFootSearchField();
            QCOMPARE(QApplication::focusWidget(), static_cast<QWidget*>(searchField()));
            KeyPressCounter presses(key);
            searchField()->installEventFilter(&presses);

            QTest::keyClick(searchField(), key, forwards ? Qt::NoModifier : Qt::ShiftModifier);
            TestPixels::settle();
            searchField()->removeEventFilter(&presses);
            QVERIFY2(presses.mCount == 1, qPrintable(qsl("%1 in the footer's search field went to a shortcut rather than on to the field").arg(forwards ? qsl("Tab") : qsl("Shift+Tab"))));
            QCOMPARE(searchField()->text(), qsl("qzxfooterfieldtab"));
            QCOMPARE(line()->toPlainText(), qsl("qzxfoot"));
            QVERIFY2(!findBar() || findBar()->isHidden(), "Tab in the footer's search field brought the find bar up");
            QCOMPARE(footSearchPlaces(), qsl("0,1,2"));
            QVERIFY(!foot()->isHidden());
        }
        QCOMPARE(movesSeen(), QString());
    }

    void test_theCompactToggleOnlyBringsAPlacedLineBack()
    {
        const bool compactBefore = mpHost->getCompactInputLine();
        const auto restore = qScopeGuard([this, compactBefore]() {
            mpHost->setCompactInputLine(compactBefore);
            mudlet::self()->dactionInputLine->setChecked(compactBefore);
        });
        mudlet::self()->dactionInputLine->setChecked(compactBefore);

        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry(20, 40, 400, 40)")), qsl("true"));
        TestPixels::settle();
        mudlet::self()->dactionInputLine->trigger();
        TestPixels::settle();
        QVERIFY(!console()->mainCommandLinePlaced());
        QCOMPARE(line()->parentWidget(), console()->layerCommandLine);
        QVERIFY(!foot()->isHidden());
        QCOMPARE(mpHost->getCompactInputLine(), compactBefore);
        QCOMPARE(mudlet::self()->dactionInputLine->isChecked(), compactBefore);
        QCOMPARE(movesSeen(), qsl("placed,footer"));

        mudlet::self()->dactionInputLine->trigger();
        TestPixels::settle();
        QCOMPARE(mpHost->getCompactInputLine(), !compactBefore);
        QCOMPARE(mudlet::self()->dactionInputLine->isChecked(), !compactBefore);
    }

    void test_deletingTheUserWindowHoldingTheLineLeavesItInTheFooter()
    {
        const QString before = footerSnapshot();
        QVERIFY(openUserWindow());
        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry('%1', 5, 5, 200, 40)").arg(mUserWindowName)), qsl("true"));
        TestPixels::settle();
        QPointer<TCommandLine> pLine = line();
        QCOMPARE(pLine->parentWidget(), userWindowDock()->widget());

        // As resetMainConsole() takes windows down, and with nothing hidden first
        console()->deregisterSubConsole(mUserWindowName);
        QPointer<TDockWidget> pDock = console()->deregisterDockWidget(mUserWindowName);
        QVERIFY(pDock);
        delete pDock.data();
        QVERIFY2(pLine, "the main command line went with the user window it was placed in");
        QCOMPARE(pLine->parentWidget(), console()->layerCommandLine);
        QVERIFY(!console()->mainCommandLinePlaced());

        TestPixels::settle();
        QVERIFY(!foot()->isHidden());
        QCOMPARE(movesSeen(), qsl("placed,footer"));
        QCOMPARE(footerSnapshot(), before);
    }

    void test_deletingItsWindowFromAScriptBringsTheLineBackAtOnce()
    {
        QVERIFY(openUserWindow());
        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry('%1', 5, 5, 200, 40)").arg(mUserWindowName)), qsl("true"));
        QVERIFY(runLua(qsl("deleteMiniConsole('%1') mclAfter = tostring(getMainCommandLineGeometry())").arg(mUserWindowName)));
        QCOMPARE(luaGlobal("mclAfter"), qsl("nil"));

        QCOMPARE(luaResults(qsl("createScrollBox('%1', 10, 10, 300, 100)").arg(mScrollBoxName)), qsl("true"));
        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry('%1', 5, 5, 200, 40)").arg(mScrollBoxName)), qsl("true"));
        QVERIFY(runLua(qsl("deleteScrollBox('%1') mclAfter = tostring(getMainCommandLineGeometry())").arg(mScrollBoxName)));
        QCOMPARE(luaGlobal("mclAfter"), qsl("nil"));
        QCOMPARE(line()->parentWidget(), console()->layerCommandLine);
        QCOMPARE(movesSeen(), qsl("placed,footer,placed,footer"));
    }

    void test_hidingOrClosingItsWindowBringsTheLineBack()
    {
        QVERIFY(openUserWindow());
        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry('%1', 5, 5, 200, 40)").arg(mUserWindowName)), qsl("true"));
        QVERIFY(runLua(qsl("hideWindow('%1')").arg(mUserWindowName)));
        QTRY_VERIFY(!console()->mainCommandLinePlaced());
        QCOMPARE(line()->parentWidget(), console()->layerCommandLine);
        QVERIFY(!foot()->isHidden());

        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry('%1', 5, 5, 200, 40)").arg(mUserWindowName)), qsl("window '%1' is hidden").prepend(qsl("nil|")).arg(mUserWindowName));
        QVERIFY(runLua(qsl("showWindow('%1')").arg(mUserWindowName)));
        TestPixels::settle();
        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry('%1', 5, 5, 200, 40)").arg(mUserWindowName)), qsl("true"));
        // The title bar's close button
        userWindowDock()->close();
        QTRY_VERIFY(!console()->mainCommandLinePlaced());
        QCOMPARE(line()->parentWidget(), console()->layerCommandLine);

        QCOMPARE(luaResults(qsl("createScrollBox('%1', 10, 10, 300, 100)").arg(mScrollBoxName)), qsl("true"));
        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry('%1', 5, 5, 200, 40)").arg(mScrollBoxName)), qsl("true"));
        QVERIFY(runLua(qsl("hideWindow('%1')").arg(mScrollBoxName)));
        QTRY_VERIFY(!console()->mainCommandLinePlaced());
        QCOMPARE(movesSeen(), qsl("placed,footer,placed,footer,placed,footer"));
    }

    // A profile tab switch hides the main console, which is not the player hiding the line's window
    void test_aConsoleHiddenByATabSwitchKeepsItsPlacedLine()
    {
        QCOMPARE(luaResults(qsl("createScrollBox('%1', 10, 10, 300, 100)").arg(mScrollBoxName)), qsl("true"));
        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry('%1', 5, 5, 200, 40)").arg(mScrollBoxName)), qsl("true"));
        TestPixels::settle();
        console()->hide();
        TestPixels::settle();
        QTest::qWait(50ms);
        const bool placedWhileHidden = console()->mainCommandLinePlaced();
        console()->show();
        TestPixels::settle();
        QVERIFY2(placedWhileHidden, "hiding the main console put the line back in the footer");
        QVERIFY(console()->mainCommandLinePlaced());
        QCOMPARE(movesSeen(), qsl("placed"));
    }

    void test_aLineNearTheTopOfItsWindowGrowsNoHigherThanItsTopEdge()
    {
        QVERIFY(openUserWindow());
        // It opens docked and narrower than the line, which would be narrowed to fit
        QVERIFY(runLua(qsl("resizeWindow('%1', 400, 300)").arg(mUserWindowName)));
        TestPixels::settle();
        const QRect asked(5, 30, 200, 40);
        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry('%1', 5, 30, 200, 40)").arg(mUserWindowName)), qsl("true"));
        TestPixels::settle();
        QCOMPARE(line()->geometry(), asked);

        for (int row = 0; row < 8; ++row) {
            const QString outOfSight = typeRowInSight(row);
            QVERIFY2(outOfSight.isEmpty(), qPrintable(outOfSight));
            const QRect grown = line()->geometry();
            QVERIFY2(grown.top() >= 0, qPrintable(qsl("row %1 took the line above its window: %2").arg(QString::number(row), describeLine(line()))));
            QCOMPARE(grown.bottom(), asked.bottom());
            QVERIFY2(cutRowShown(line()) <= cutRowAllowed(line()), qPrintable(describeLine(line())));
        }
        QCOMPARE(rowsIn(line()), 8);
        QVERIFY2(line()->height() > asked.height(), qPrintable(describeLine(line())));
        QVERIFY2(line()->verticalScrollBar()->maximum() > 0, qPrintable(qsl("nothing to scroll, so nothing was measured: %1").arg(describeLine(line()))));

        const QString walk = walkTheCaretToTheFirstRow();
        QVERIFY2(walk.isEmpty(), qPrintable(walk));
        for (int keys = 0; line()->textCursor().blockNumber() < 7 && keys < 20; ++keys) {
            QTest::keyClick(line(), Qt::Key_Down, caretRowKeys());
            QVERIFY2(caretShows(line()), qPrintable(qsl("the caret went out of sight on its way down: %1").arg(describeLine(line()))));
        }
        QCOMPARE(line()->verticalScrollBar()->value(), line()->verticalScrollBar()->maximum());

        QVERIFY(runLua(qsl("printCmdLine('main', 'one\\ntwo')")));
        TestPixels::settle();
        QCOMPARE(line()->geometry().bottom(), asked.bottom());
        QCOMPARE(line()->verticalScrollBar()->maximum(), 0);
        QCOMPARE(line()->verticalScrollBar()->value(), 0);
        QVERIFY(runLua(qsl("clearCmdLine('main')")));
        TestPixels::settle();
        QCOMPARE(line()->geometry(), asked);
    }

    void test_aMaximumHeightHoldsTheLineDown()
    {
        const QRect asked(30, 300, 300, 40);
        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry(30, 300, 300, 40, 90)")), qsl("true"));
        TestPixels::settle();
        QCOMPARE(luaResults(qsl("getMainCommandLineGeometry()")), qsl("30|300|300|40|main|90"));

        for (int row = 0; row < 8; ++row) {
            const QString outOfSight = typeRowInSight(row);
            QVERIFY2(outOfSight.isEmpty(), qPrintable(outOfSight));
            QVERIFY2(line()->height() <= 90, qPrintable(describeLine(line())));
            QCOMPARE(line()->geometry().bottom(), asked.bottom());
            QVERIFY2(cutRowShown(line()) <= cutRowAllowed(line()), qPrintable(describeLine(line())));
        }
        QVERIFY2(line()->height() > asked.height(), qPrintable(describeLine(line())));
        QVERIFY2(line()->verticalScrollBar()->maximum() > 0, qPrintable(describeLine(line())));
        const QString walk = walkTheCaretToTheFirstRow();
        QVERIFY2(walk.isEmpty(), qPrintable(walk));

        // The maximum height alone changes
        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry(30, 300, 300, 40, 300)")), qsl("true"));
        TestPixels::settle();
        QVERIFY2(line()->height() > 90, qPrintable(describeLine(line())));
        QCOMPARE(line()->geometry().bottom(), asked.bottom());
        QCOMPARE(line()->verticalScrollBar()->maximum(), 0);
        QCOMPARE(movesSeen(), qsl("placed,placed"));

        QVERIFY(runLua(qsl("clearCmdLine('main')")));
        TestPixels::settle();
        QCOMPARE(line()->geometry(), asked);
    }

    void test_aMaximumHeightShortOfAnotherRowLeavesTheLineAtItsHeight()
    {
        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry(30, 300, 300, 40)")), qsl("true"));
        TestPixels::settle();
        const int oneRow = line()->heightForRows(1);
        const int twoRows = line()->heightForRows(2);
        const int height = oneRow + (twoRows - oneRow) / 2;
        const int maxHeight = twoRows - 1;
        QVERIFY2(maxHeight > height, qPrintable(qsl("rows %1px apart leave no room between them").arg(twoRows - oneRow)));
        const QRect asked(30, 300, 300, height);
        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry(30, 300, 300, %1, %2)").arg(QString::number(height), QString::number(maxHeight))), qsl("true"));
        TestPixels::settle();

        for (int row = 0; row < 4; ++row) {
            const QString outOfSight = typeRowInSight(row);
            QVERIFY2(outOfSight.isEmpty(), qPrintable(outOfSight));
        }
        QCOMPARE(line()->geometry(), asked);
        QVERIFY2(cutRowShown(line()) <= cutRowAllowed(line()), qPrintable(describeLine(line())));
        QVERIFY2(line()->verticalScrollBar()->maximum() > 0, qPrintable(describeLine(line())));
        const QString walk = walkTheCaretToTheFirstRow();
        QVERIFY2(walk.isEmpty(), qPrintable(walk));
    }

    void test_theLineAnnouncesItsHeightOnlyWhilePlaced()
    {
        recordHeights();
        typeRows(0, 3);
        QCOMPARE(heightsSeen(), QStringList());
        QVERIFY(runLua(qsl("clearCmdLine('main')")));

        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry(30, 300, 300, 40)")), qsl("true"));
        QStringList seen = heightsSeen();
        QCOMPARE(seen.size(), 2);
        QCOMPARE(seen.at(0), qsl("placed"));
        int height = 0;
        int wanted = 0;
        std::tie(height, wanted) = heightPair(seen.at(1));
        QCOMPARE(height, line()->height());
        QCOMPARE(height, 40);
        QVERIFY2(wanted > 0 && wanted <= 40, qPrintable(seen.at(1)));

        QTest::keyClicks(line(), qsl("row0"));
        QCOMPARE(heightsSeen().size(), 2);
        int lastWanted = wanted;
        for (int row = 1; row < 6; ++row) {
            typeRows(row, row + 1);
            seen = heightsSeen();
            QCOMPARE(seen.size(), row + 2);
            std::tie(height, wanted) = heightPair(seen.constLast());
            QCOMPARE(height, line()->height());
            QCOMPARE(height, std::max(40, wanted));
            QVERIFY2(wanted > lastWanted, qPrintable(seen.join(QLatin1Char(','))));
            lastWanted = wanted;
        }

        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry(30, 300, 300, 40, 60)")), qsl("true"));
        seen = heightsSeen();
        QCOMPARE(seen.at(seen.size() - 2), qsl("placed"));
        std::tie(height, wanted) = heightPair(seen.constLast());
        const QString capped = seen.constLast();
        QCOMPARE(height, line()->height());
        QVERIFY2(height <= 60 && wanted > height, qPrintable(capped));
        QCOMPARE(wanted, lastWanted);

        // Held at its height, it still says what its rows want
        typeRows(6, 7);
        seen = heightsSeen();
        std::tie(height, wanted) = heightPair(seen.constLast());
        QCOMPARE(height, line()->height());
        QVERIFY2(wanted > lastWanted, qPrintable(seen.join(QLatin1Char(','))));
        QVERIFY(runLua(qsl("printCmdLine('main', 'row0\\nrow1\\nrow2\\nrow3\\nrow4\\nrow5')")));
        QCOMPARE(heightsSeen().constLast(), capped);

        QCOMPARE(luaResults(qsl("resetMainCommandLineGeometry()")), qsl("true"));
        QCOMPARE(heightsSeen().constLast(), qsl("footer"));
        typeRows(6, 7);
        QCOMPARE(heightsSeen().constLast(), qsl("footer"));
        QVERIFY(runLua(qsl("printCmdLine('main', 'row0\\nrow1\\nrow2\\nrow3\\nrow4\\nrow5')")));

        // Placed afresh, it announces its height even where it is the same as before it went back to the footer
        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry(30, 300, 300, 40, 60)")), qsl("true"));
        seen = heightsSeen();
        QCOMPARE(seen.mid(seen.size() - 3), (QStringList{qsl("footer"), qsl("placed"), capped}));

        for (int entry = 1; entry < seen.size(); ++entry) {
            QVERIFY2(seen.at(entry) != seen.at(entry - 1), qPrintable(qsl("the same twice in a row: %1").arg(seen.join(QLatin1Char(',')))));
        }
    }

    // As the player types, from inside the key press
    void test_aHeightHandlerCanMakeRoomForTheRows()
    {
        QVERIFY(runLua(qsl("mclHeights = {}\n"
                           "mclHeightHandler = registerAnonymousEventHandler('sysMainCommandLineHeightChanged', function(_, height, wanted)\n"
                           "  mclHeights[#mclHeights + 1] = height .. ':' .. wanted\n"
                           "  if wanted > height then setMainCommandLineGeometry(30, 300, 300, 40, wanted) end\n"
                           "end)")));
        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry(30, 300, 300, 40, 40)")), qsl("true"));
        TestPixels::settle();

        for (int row = 0; row < 6; ++row) {
            typeRows(row, row + 1);
            const QStringList seen = heightsSeen();
            QVERIFY2(seen.size() <= 2 * row + 2, qPrintable(seen.join(QLatin1Char(','))));
            const auto [height, wanted] = heightPair(seen.constLast());
            QCOMPARE(line()->height(), height);
            QCOMPARE(height, std::max(40, wanted));
            QCOMPARE(line()->geometry().bottom(), 339);
            QVERIFY2(caretShows(line()), qPrintable(describeLine(line())));
        }
        QCOMPARE(line()->toPlainText(), qsl("row0\nrow1\nrow2\nrow3\nrow4\nrow5"));
        QCOMPARE(line()->verticalScrollBar()->maximum(), 0);
    }

    // The window cuts off whatever lies outside it, which left the line out of sight
    void test_aLineOutsideTheMainWindowIsShownInsideIt()
    {
        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry(-420, -60, 400, 40)")), qsl("true"));
        TestPixels::settle();
        QCOMPARE(line()->geometry(), QRect(0, 0, 400, 40));
        QVERIFY(line()->isVisible());
        QCOMPARE(luaResults(qsl("getMainCommandLineGeometry()")), qsl("-420|-60|400|40|main|nil"));

        const QSize frame = console()->mpMainFrame->size();
        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry(%1, %2, 400, 40)").arg(frame.width() + 100).arg(frame.height() + 100)), qsl("true"));
        TestPixels::settle();
        QCOMPARE(line()->geometry(), QRect(frame.width() - 400, frame.height() - 40, 400, 40));
        QCOMPARE(luaResults(qsl("getMainCommandLineGeometry()")), qsl("%1|%2|400|40|main|nil").arg(frame.width() + 100).arg(frame.height() + 100));

        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry(20, 40, %1, 40)").arg(frame.width() + 300)), qsl("true"));
        TestPixels::settle();
        QCOMPARE(line()->geometry(), QRect(0, 40, frame.width(), 40));
        QCOMPARE(luaResults(qsl("getMainCommandLineGeometry()")), qsl("20|40|%1|40|main|nil").arg(frame.width() + 300));
        QCOMPARE(movesSeen(), qsl("placed,placed,placed"));
    }

    void test_aLineShownInsideItsWindowGrowsFromWhereItIsShown()
    {
        // Above the top edge: shown along it, with no room above to grow into
        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry(20, -60, 400, 40)")), qsl("true"));
        TestPixels::settle();
        const QRect atTheTop(20, 0, 400, 40);
        QCOMPARE(line()->geometry(), atTheTop);
        for (int row = 0; row < 4; ++row) {
            const QString outOfSight = typeRowInSight(row);
            QVERIFY2(outOfSight.isEmpty(), qPrintable(outOfSight));
            QCOMPARE(line()->geometry(), atTheTop);
        }
        QVERIFY2(line()->verticalScrollBar()->maximum() > 0, qPrintable(describeLine(line())));
        QVERIFY(runLua(qsl("clearCmdLine('main')")));

        // Below the bottom edge: shown along it, and growing up from there
        const QSize frame = console()->mpMainFrame->size();
        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry(20, %1, 400, 40)").arg(frame.height() + 100)), qsl("true"));
        TestPixels::settle();
        const QRect atTheBottom(20, frame.height() - 40, 400, 40);
        QCOMPARE(line()->geometry(), atTheBottom);
        for (int row = 0; row < 4; ++row) {
            const QString outOfSight = typeRowInSight(row);
            QVERIFY2(outOfSight.isEmpty(), qPrintable(outOfSight));
            QCOMPARE(line()->geometry().bottom(), atTheBottom.bottom());
        }
        QVERIFY2(line()->height() > atTheBottom.height(), qPrintable(describeLine(line())));
        QVERIFY(runLua(qsl("clearCmdLine('main')")));
        TestPixels::settle();
        QCOMPARE(line()->geometry(), atTheBottom);
    }

    void test_aPlacedLineStaysInsideTheMainWindowAsItShrinks()
    {
        const QSize windowSize = mudlet::self()->size();
        const auto restoreTheWindow = qScopeGuard([windowSize]() {
            mudlet::self()->resize(windowSize);
            TestPixels::settle();
        });
        // Placed once first, so the main window has the footer row's room
        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry(20, 40, 400, 40)")), qsl("true"));
        TestPixels::settle();
        const QSize frame = console()->mpMainFrame->size();
        const QRect asked(frame.width() - 420, frame.height() - 60, 400, 40);
        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry(%1, %2, 400, 40)").arg(asked.x()).arg(asked.y())), qsl("true"));
        TestPixels::settle();
        QCOMPARE(line()->geometry(), asked);
        mpHost->setRemoteEchoingActive(true);
        QTRY_VERIFY2(box(), "no box opened");

        mudlet::self()->resize(windowSize - QSize(300, 200));
        TestPixels::settle();
        const QSize shrunk = console()->mpMainFrame->size();
        QVERIFY2(shrunk.width() <= asked.right() && shrunk.height() <= asked.bottom(),
                 qPrintable(qsl("the main window shrank to %1x%2, which leaves the line at %3 inside it anyway").arg(shrunk.width()).arg(shrunk.height()).arg(rectText(asked))));
        QTRY_COMPARE(line()->geometry(), QRect(shrunk.width() - 400, shrunk.height() - 40, 400, 40));
        QCOMPARE(box()->geometry(), line()->geometry());

        mudlet::self()->resize(windowSize);
        TestPixels::settle();
        QCOMPARE(console()->mpMainFrame->size(), frame);
        QTRY_COMPARE(line()->geometry(), asked);
        QCOMPARE(box()->geometry(), line()->geometry());
        QCOMPARE(luaResults(qsl("getMainCommandLineGeometry()")), qsl("%1|%2|400|40|main|nil").arg(asked.x()).arg(asked.y()));
        QCOMPARE(movesSeen(), qsl("placed,placed"));
    }

    void test_aPlacedLineStaysInsideItsUserWindowAsItShrinks()
    {
        QVERIFY(openUserWindow());
        QVERIFY(runLua(qsl("resizeWindow('%1', 500, 400)").arg(mUserWindowName)));
        TestPixels::settle();
        QWidget* pWindow = userWindowDock()->widget();
        const QSize size = pWindow->size();
        const QRect asked(size.width() - 220, size.height() - 50, 200, 40);
        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry('%1', %2, %3, 200, 40)").arg(mUserWindowName).arg(asked.x()).arg(asked.y())), qsl("true"));
        TestPixels::settle();
        QCOMPARE(line()->parentWidget(), pWindow);
        QCOMPARE(line()->geometry(), asked);

        QVERIFY(runLua(qsl("resizeWindow('%1', 300, 250)").arg(mUserWindowName)));
        TestPixels::settle();
        const QSize shrunk = pWindow->size();
        QVERIFY2(shrunk.width() <= asked.right() && shrunk.height() <= asked.bottom(),
                 qPrintable(qsl("the user window shrank to %1x%2, which leaves the line at %3 inside it anyway").arg(shrunk.width()).arg(shrunk.height()).arg(rectText(asked))));
        QTRY_COMPARE(line()->geometry(), QRect(shrunk.width() - 200, shrunk.height() - 40, 200, 40));

        QVERIFY(runLua(qsl("resizeWindow('%1', 500, 400)").arg(mUserWindowName)));
        TestPixels::settle();
        QCOMPARE(pWindow->size(), size);
        QTRY_COMPARE(line()->geometry(), asked);

        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry('%1', -30, -30, %2, 40)").arg(mUserWindowName).arg(size.width() + 100)), qsl("true"));
        TestPixels::settle();
        QCOMPARE(line()->geometry(), QRect(0, 0, size.width(), 40));
        QCOMPARE(luaResults(qsl("getMainCommandLineGeometry()")), qsl("-30|-30|%1|40|%2|nil").arg(QString::number(size.width() + 100), mUserWindowName));
        QCOMPARE(movesSeen(), qsl("placed,placed"));
    }

    // A scroll box's content grows to the right and down to take in what it holds, so only above and to the left of
    // it is outside
    void test_aScrollBoxTakesInALinePlacedPastWhatItHolds()
    {
        QCOMPARE(luaResults(qsl("createScrollBox('%1', 10, 10, 300, 100)").arg(mScrollBoxName)), qsl("true"));
        QCOMPARE(luaResults(qsl("createLabel('%1', '%2', 0, 0, 100, 100, 1)").arg(mScrollBoxName, mLabelName)), qsl("true"));
        const auto deleteTheLabel = qScopeGuard([this]() {
            runLua(qsl("deleteLabel('%1')").arg(mLabelName));
        });
        TestPixels::settle();

        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry('%1', 0, 120, 400, 40)").arg(mScrollBoxName)), qsl("true"));
        TestPixels::settle();
        QCOMPARE(line()->geometry(), QRect(0, 120, 400, 40));
        QVERIFY2(line()->parentWidget()->rect().contains(line()->geometry()),
                 qPrintable(qsl("the scroll box content is %1, the line %2").arg(rectText(line()->parentWidget()->rect()), rectText(line()->geometry()))));

        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry('%1', -50, -20, 200, 40)").arg(mScrollBoxName)), qsl("true"));
        TestPixels::settle();
        QCOMPARE(line()->geometry(), QRect(0, 0, 200, 40));
        QCOMPARE(luaResults(qsl("getMainCommandLineGeometry()")), qsl("-50|-20|200|40|%1|nil").arg(mScrollBoxName));
    }

    // A click on an Adjustable.Container's label raises the container and everything in it, which raises the label
    // above the line; the line's own raise() puts it back on top
    void test_raisingAnAdjustableContainerLeavesTheLineOnTop()
    {
        const auto deleteTheContainer = qScopeGuard([this]() {
            runLua(qsl("if mclAdjustable then mclLine:hide() mclAdjustable:hide() mclAdjustable, mclLine = nil, nil end"));
            TestPixels::settle();
        });
        QVERIFY(runLua(qsl("mclAdjustable = Adjustable.Container:new({name = 'mclAdjustable', x = 20, y = 20, width = 400, height = 200, autoLoad = false, autoSave = false})\n"
                           "mclLine = Geyser.MainCommandLine:new({x = 10, y = 40, width = 300, height = 30}, mclAdjustable)")));
        TestPixels::settle();
        QVERIFY(console()->mainCommandLinePlaced());

        // What the label's click handler runs
        QVERIFY(runLua(qsl("mclAdjustable:raiseAll()")));
        TestPixels::settle();
        QWidget* pParent = line()->parentWidget();
        QWidget* pOnTop = pParent->childAt(line()->geometry().center());
        QVERIFY2(pOnTop == line() || line()->isAncestorOf(pOnTop), qPrintable(qsl("after raiseAll() the line's middle shows %1, not the line").arg(pOnTop ? pOnTop->objectName() : qsl("nothing"))));
    }

    // Last: it opens a second profile and closes it
    void test_closingAProfileWithItsLinePlacedInAUserWindow()
    {
        QCOMPARE(luaResults(qsl("createScrollBox('%1', 10, 10, 300, 100)").arg(mScrollBoxName)), qsl("true"));
        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry('%1', 5, 5, 200, 40)").arg(mScrollBoxName)), qsl("true"));

        QVERIFY2(mSession.openProfile(mOtherHostname), qPrintable(mSession.why()));
        Host* pOther = mSession.host();
        QVERIFY(pOther && pOther != mpHost);
        TestPixels::settle();
        QVERIFY2(console()->mainCommandLinePlaced(), "switching to another profile put this one's line back in its footer");

        QVERIFY(pOther->mLuaInterpreter.compileAndExecuteScript(qsl("openUserWindow('%1', false, false)\n"
                                                                    "setMainCommandLineGeometry('%1', 5, 5, 200, 40)")
                                                                        .arg(mUserWindowName)));
        TestPixels::settle();
        QPointer<TMainConsole> pOtherConsole = pOther->mainConsoleView();
        QVERIFY(pOtherConsole->mainCommandLinePlaced());
        // Its console's QPointer is still set while ~QWidget deletes the console's children
        QPointer<TCommandLine> pOtherLine = pOtherConsole->mpCommandLine;
        bool outlivedItsConsole = false;
        QObject watching;
        connect(pOtherLine, &QObject::destroyed, &watching, [&outlivedItsConsole, pOtherConsole]() {
            outlivedItsConsole = !pOtherConsole;
        });

        pOther->forceClose();
        QVERIFY2(pOther->requestClose(), "closing the other profile was refused");
        HostManager::self()->deleteHost(mOtherHostname);
        runDeferredDeletes();
        TestPixels::settle();
        QVERIFY(!HostManager::self()->getHost(mOtherHostname));
        QVERIFY(!pOtherLine);
        QVERIFY2(!outlivedItsConsole, "the closed profile's command line stayed behind in its user window");
        QVERIFY(console()->mainCommandLinePlaced());
    }
};

#include "MainCommandLinePlacementTest.moc"
MUDLET_GROUPED_TEST_MAIN(MainCommandLinePlacementTest)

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
 * The profile strip's tabs share the bar's width evenly, or in multi-view stand
 * each over its profile's console, each name centred between its tab's leading
 * edge and its cross. TTabBar::sharedTabWidths() and columnWidthsFor() are the
 * arithmetic and are read here on their own; the rest is read off the geometry
 * of a real TTabBar, which the main window and every detached window share.
 * How the main window feeds its consoles' widths in is
 * DetachedWindowTabActivityTest's to cover, as it has the profiles.
 *
 * Run with: ctest -R ProfileTabWidthTest -V
 */

#include <QAbstractButton>
#include <QApplication>
#include <QMouseEvent>
#include <QResizeEvent>
#include <QSplitter>
#include <QStyleOptionTab>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWidget>
#include <QtTest/QtTest>

#include "TTabBar.h"
#include "uiDesign.h"
#include "utils.h"

#include "GroupedTest.h"

#include <algorithm>
#include <cstdlib>
#include <utility>

namespace {
// initStyleOption() is protected, and the option it fills is the only source of the word's rectangle
class MeasuredTabBar : public TTabBar
{
public:
    using QTabBar::initStyleOption;
    using TTabBar::TTabBar;
};
} // namespace

class ProfileTabWidthTest : public QObject
{
    Q_OBJECT

private:
    // Wider than two or three short names need, so there is spare width to share
    static constexpr int scmWideBar = 600;
    // TAB_REORDER_DELAY_MS in TTabBar.cpp, which TTabBar waits out before it considers a detach
    static constexpr int scmReorderDelayMs = 150;

    // In mudlet.cpp's order: the crosses have to exist before the tabs, or QTabBar silently makes its own
    static void addProfiles(TTabBar& bar, const QStringList& profileNames)
    {
        bar.setMovable(true);
        bar.setTabsClosable(true);
        for (const QString& profileName : profileNames) {
            bar.setTabData(bar.addTab(profileName), profileName);
        }
    }

    // A never-shown widget keeps its resize pending until rendered, and QTabBar lays out its tabs on that event
    static void layOutAt(TTabBar& bar, const int width)
    {
        bar.resize(width, bar.sizeHint().height());
        QResizeEvent resized(bar.size(), QSize());
        QApplication::sendEvent(&bar, &resized);
        QCoreApplication::processEvents();
    }

    static int naturalTotal(const TTabBar& bar)
    {
        int total = 0;
        for (int i = 0; i < bar.count(); ++i) {
            total += bar.naturalTabSizeHint(i).width();
        }
        return total;
    }

    static QString tabRects(const TTabBar& bar)
    {
        QStringList rects;
        for (int i = 0; i < bar.count(); ++i) {
            const QRect rect = bar.tabRect(i);
            rects << qsl("%1-%2").arg(QString::number(rect.left()), QString::number(rect.right()));
        }
        return rects.join(qsl(", "));
    }

    // Every tab abutting the next, from one end of the bar to the other, and none more than a pixel wider than another
    static bool sharesTheBar(const TTabBar& bar, QString* pWhy)
    {
        const bool leftToRight = bar.layoutDirection() == Qt::LeftToRight;
        const int count = bar.count();
        const QRect leading = bar.tabRect(0);
        const QRect trailing = bar.tabRect(count - 1);
        if ((leftToRight ? leading.left() : trailing.left()) != 0 || (leftToRight ? trailing.right() : leading.right()) != bar.width() - 1) {
            *pWhy = qsl("on a %1px bar the tabs stand at %2, not from one end of it to the other").arg(QString::number(bar.width()), tabRects(bar));
            return false;
        }
        int narrowest = bar.width();
        int widest = 0;
        for (int i = 0; i < count; ++i) {
            const QRect tab = bar.tabRect(i);
            narrowest = std::min(narrowest, tab.width());
            widest = std::max(widest, tab.width());
            if (i > 0) {
                const QRect before = bar.tabRect(i - 1);
                if (leftToRight ? tab.left() != before.right() + 1 : tab.right() != before.left() - 1) {
                    *pWhy = qsl("tab %1 does not start where the tab before it ends: %2").arg(QString::number(i), tabRects(bar));
                    return false;
                }
            }
        }
        if (widest - narrowest > 1) {
            *pWhy = qsl("on a %1px bar the tabs are %2 to %3px wide rather than sharing it evenly: %4")
                            .arg(QString::number(bar.width()), QString::number(narrowest), QString::number(widest), tabRects(bar));
            return false;
        }
        return true;
    }

    // Qt's scroll buttons are QToolButtons; the crosses are not
    static bool showsScrollButtons(const TTabBar& bar)
    {
        const QList<QToolButton*> buttons = bar.findChildren<QToolButton*>();
        return std::any_of(buttons.cbegin(), buttons.cend(), [](const QToolButton* pButton) {
            return !pButton->isHidden();
        });
    }

    static QRect wordBoxOf(MeasuredTabBar& bar, const int index)
    {
        QStyleOptionTab option;
        bar.initStyleOption(&option, index);
        return bar.style()->subElementRect(QStyle::SE_TabBarTabText, &option, &bar);
    }

    static QAbstractButton* crossOf(const TTabBar& bar, const int index) { return qobject_cast<QAbstractButton*>(bar.tabButton(index, QTabBar::RightSide)); }

    // Mirrors TStyle::layoutTab(): each tab leads with scmTabStripInset of the gap and trails the rest, or the cross's
    // square in its place
    static QRect contentOf(const TTabBar& bar, const int index)
    {
        const QRect tab = bar.tabRect(index);
        const bool crossed = bar.tabButton(index, QTabBar::RightSide);
        const QRect logical = tab.adjusted(uiDesign::scmTabStripInset, 0, crossed ? 0 : uiDesign::scmTabStripInset - uiDesign::scmTabGap, 0);
        return QStyle::visualRect(bar.layoutDirection(), tab, logical);
    }

    // How far the indicator and word stand from the content's leading edge, and from the room the cross leaves at the
    // trailing end, in the bar's own reading direction
    static std::pair<int, int> leadAndTrail(MeasuredTabBar& bar, const int index)
    {
        const QRect content = contentOf(bar, index);
        const QRect word = wordBoxOf(bar, index);
        const QRect cross = crossOf(bar, index)->geometry();
        const int indicator = bar.tabConnectionIndicator(index) == TabConnectionIndicator::None ? 0 : TStyle::sIndicatorReservedWidth;
        if (bar.layoutDirection() == Qt::LeftToRight) {
            return {word.left() - indicator - content.left(), cross.left() - 1 - uiDesign::scmTabCloseGap - word.right()};
        }
        return {content.right() - (word.right() + indicator), word.left() - (cross.right() + 1 + uiDesign::scmTabCloseGap)};
    }

    static void sendMouse(TTabBar& bar, QEvent::Type type, Qt::MouseButton button, Qt::MouseButtons buttons, const QPoint& localPos)
    {
        QMouseEvent event(type, QPointF(localPos), QPointF(bar.mapToGlobal(localPos)), button, buttons, Qt::NoModifier);
        QApplication::sendEvent(&bar, &event);
    }

private slots:
    void test_sharedTabWidths_data()
    {
        QTest::addColumn<QList<int>>("natural");
        QTest::addColumn<int>("available");
        QTest::addColumn<QList<int>>("columns");
        QTest::addColumn<QList<int>>("expected");

        QTest::newRow("short names share the bar equally") << QList<int>{50, 60, 70} << 600 << QList<int>{} << QList<int>{200, 200, 200};
        QTest::newRow("a name longer than the share keeps its width") << QList<int>{50, 300, 60} << 600 << QList<int>{} << QList<int>{150, 300, 150};
        // 140 is over the first share of 100, which leaves 80 each for the rest, and then 100 is over that
        QTest::newRow("a long name can push another out of the share") << QList<int>{100, 140, 10} << 300 << QList<int>{} << QList<int>{100, 140, 60};
        QTest::newRow("names wider than the bar are left alone") << QList<int>{300, 400} << 600 << QList<int>{} << QList<int>{300, 400};
        QTest::newRow("names exactly as wide as the bar are left alone") << QList<int>{250, 350} << 600 << QList<int>{} << QList<int>{250, 350};
        QTest::newRow("the odd pixel goes to the leading tab") << QList<int>{10, 10, 10} << 100 << QList<int>{} << QList<int>{34, 33, 33};
        QTest::newRow("the odd pixels go to the leading tabs, one each") << QList<int>{10, 10, 10, 10} << 102 << QList<int>{} << QList<int>{26, 26, 25, 25};
        QTest::newRow("a single tab takes the whole bar") << QList<int>{80} << 600 << QList<int>{} << QList<int>{600};
        QTest::newRow("no tabs") << QList<int>{} << 600 << QList<int>{} << QList<int>{};

        QTest::newRow("tabs follow their columns") << QList<int>{80, 90, 70} << 600 << QList<int>{250, 180, 170} << QList<int>{250, 180, 170};
        QTest::newRow("columns narrower than the bar leave the rest of it empty") << QList<int>{80, 90} << 600 << QList<int>{200, 250} << QList<int>{200, 250};
        QTest::newRow("a column narrower than its name gives the name its width") << QList<int>{80, 150, 70} << 600 << QList<int>{300, 120, 150} << QList<int>{300, 150, 150};
        // 250 + 150 + 230 is 630, over the 600px bar, so the tabs share it as if there were no columns
        QTest::newRow("columns that no longer fit once every name has its width share the bar") << QList<int>{80, 150, 70} << 600 << QList<int>{250, 120, 230} << QList<int>{200, 200, 200};
        QTest::newRow("a tab with no column shares the bar") << QList<int>{80, 90} << 600 << QList<int>{300, 0} << QList<int>{300, 300};
        QTest::newRow("columns for some other count of tabs share the bar") << QList<int>{80, 90} << 600 << QList<int>{100, 100, 400} << QList<int>{300, 300};
        QTest::newRow("names wider than the bar are left alone whatever the columns") << QList<int>{300, 400} << 600 << QList<int>{300, 300} << QList<int>{300, 400};
    }

    void test_sharedTabWidths()
    {
        QFETCH(QList<int>, natural);
        QFETCH(int, available);
        QFETCH(QList<int>, columns);
        QFETCH(QList<int>, expected);

        const QList<int> shared = TTabBar::sharedTabWidths(natural, available, columns);
        QCOMPARE(shared, expected);
        for (qsizetype i = 0; i < natural.size(); ++i) {
            QVERIFY2(shared.at(i) >= natural.at(i),
                     qPrintable(qsl("tab %1 was given %2px, less than the %3px its name needs").arg(QString::number(i), QString::number(shared.at(i)), QString::number(natural.at(i)))));
        }
    }

    void test_twoTabsShareAWideBarEvenly()
    {
        MeasuredTabBar bar(nullptr);
        addProfiles(bar, {qsl("Alpha"), qsl("Bravo")});
        layOutAt(bar, scmWideBar);
        QVERIFY2(naturalTotal(bar) < scmWideBar, "SETUP: the names already fill the bar, so there is nothing to share");

        QString why;
        QVERIFY2(sharesTheBar(bar, &why), qPrintable(why));
        QVERIFY2(!showsScrollButtons(bar), "tabs sharing the bar's width show Qt's scroll buttons, as if they did not fit");
        QVERIFY2(!bar.expanding(), "the designed strip handed the sharing to Qt's expanding, which cannot give each tab the width of its console in multi-view");
    }

    void test_theTabsShareTheBarAgainAfterAResize()
    {
        MeasuredTabBar bar(nullptr);
        addProfiles(bar, {qsl("Alpha"), qsl("Bravo"), qsl("Delta")});
        for (const int width : {scmWideBar, 900, 400}) {
            layOutAt(bar, width);
            QVERIFY2(naturalTotal(bar) < width, qPrintable(qsl("SETUP: the names already fill a %1px bar, so there is nothing to share").arg(QString::number(width))));
            QString why;
            QVERIFY2(sharesTheBar(bar, &why), qPrintable(why));
        }
    }

    // The bar is as wide as its window, so if what it asks for grew with the width it was given the window could
    // never be made narrower again
    void test_theBarCanBeMadeNarrowerThanItsSharedWidth()
    {
        QWidget window;
        auto* pLayout = new QVBoxLayout(&window);
        pLayout->setContentsMargins(0, 0, 0, 0);
        auto* pBar = new MeasuredTabBar(&window);
        pLayout->addWidget(pBar);
        addProfiles(*pBar, {qsl("Alpha"), qsl("Bravo")});
        // A window that is not on show lays itself out only when asked, and its children keep their resize pending
        const auto layOutTheWindow = [&window, pLayout, pBar](const int width) {
            window.resize(width, 200);
            pLayout->invalidate();
            pLayout->activate();
            QResizeEvent resized(pBar->size(), QSize());
            QApplication::sendEvent(pBar, &resized);
            QCoreApplication::processEvents();
        };

        layOutTheWindow(scmWideBar);
        QCOMPARE(pBar->width(), scmWideBar);
        QString why;
        QVERIFY2(sharesTheBar(*pBar, &why), qPrintable(why));
        const QSize wideHint = pBar->sizeHint();
        const QSize wideMinimum = pBar->minimumSizeHint();
        QCOMPARE(wideHint.width(), naturalTotal(*pBar));
        QVERIFY2(wideMinimum.width() < scmWideBar,
                 qPrintable(qsl("the bar's minimum is %1px, the width it was given, so the window cannot be made narrower").arg(QString::number(wideMinimum.width()))));

        const int narrower = (naturalTotal(*pBar) + scmWideBar) / 2;
        layOutTheWindow(narrower);
        QVERIFY2(window.width() == narrower, qPrintable(qsl("the window asked to be %1px wide stayed at %2px, held by its tab bar").arg(QString::number(narrower), QString::number(window.width()))));
        QCOMPARE(pBar->width(), narrower);
        QVERIFY2(sharesTheBar(*pBar, &why), qPrintable(why));
        QCOMPARE(pBar->sizeHint(), wideHint);
        QCOMPARE(pBar->minimumSizeHint(), wideMinimum);

        // Without scroll buttons, as a style may prefer, the tabs' own minimums are the bar's
        pBar->setUsesScrollButtons(false);
        layOutTheWindow(scmWideBar);
        QVERIFY2(sharesTheBar(*pBar, &why), qPrintable(why));
        QVERIFY2(pBar->minimumSizeHint().width() <= naturalTotal(*pBar),
                 qPrintable(qsl("with no scroll buttons the bar's minimum is %1px, more than its names need, %2px")
                                    .arg(QString::number(pBar->minimumSizeHint().width()), QString::number(naturalTotal(*pBar)))));
        layOutTheWindow(narrower);
        QVERIFY2(window.width() == narrower, qPrintable(qsl("with no scroll buttons the window asked to be %1px wide stayed at %2px").arg(QString::number(narrower), QString::number(window.width()))));
    }

    void test_aScriptSheetKeepsQtsOwnSharing()
    {
        MeasuredTabBar bar(nullptr);
        addProfiles(bar, {qsl("Alpha"), qsl("Bravo")});
        bar.setStyleSheet(qsl("QTabBar::tab { background: rgb(250, 250, 250); color: black; }"));
        QTRY_VERIFY2(bar.expanding(), "a script's sheet took the tabs, yet Qt does not share the bar's width out among them as it did before the design");
        layOutAt(bar, scmWideBar);
        // As multi-view would give them
        bar.setColumnWidths({{qsl("Alpha"), 450}, {qsl("Bravo"), 150}});

        for (int i = 0; i < bar.count(); ++i) {
            QVERIFY2(bar.tabSizeHint(i) == bar.naturalTabSizeHint(i),
                     qPrintable(qsl("under a script's sheet tab %1 asks for %2px rather than what its name needs, %3px")
                                        .arg(QString::number(i), QString::number(bar.tabSizeHint(i).width()), QString::number(bar.naturalTabSizeHint(i).width()))));
        }
        QCOMPARE(bar.sizeHint(), bar.QTabBar::sizeHint());
        qInfo().noquote() << qsl("  under a script's sheet Qt lays the tabs out at %1 on a %2px bar").arg(tabRects(bar), QString::number(bar.width()));
    }

    void test_theNameIsCentredBetweenTheEdgeAndTheCross()
    {
        MeasuredTabBar bar(nullptr);
        addProfiles(bar, {qsl("Alpha"), qsl("Bravo the Long")});
        layOutAt(bar, scmWideBar);
        bar.setTabConnectionIndicator(1, TabConnectionIndicator::Connected);
        QCoreApplication::processEvents();

        QList<QRect> words;
        for (int i = 0; i < bar.count(); ++i) {
            const QRect word = wordBoxOf(bar, i);
            const auto [lead, trail] = leadAndTrail(bar, i);
            qInfo().noquote() << qsl("  tab %1: %2px before its word and %3px after it").arg(QString::number(i), QString::number(lead), QString::number(trail));
            QVERIFY2(lead > 0, qPrintable(qsl("tab %1 starts its word at its leading edge, though the tab is wider than the word needs").arg(QString::number(i))));
            QVERIFY2(std::abs(lead - trail) <= 1,
                     qPrintable(qsl("tab %1 leaves %2px before its word and %3px between it and the cross, so the word is not centred")
                                        .arg(QString::number(i), QString::number(lead), QString::number(trail))));
            QVERIFY2(crossOf(bar, i)->geometry().right() == contentOf(bar, i).right(), qPrintable(qsl("the cross on tab %1 does not stand at the end of the tab's content").arg(QString::number(i))));
            words << word;
        }

        // Every word is measured bold, so neither the choice nor new output moves it
        bar.setCurrentIndex(1);
        bar.markActivity(qsl("Alpha"), false);
        QCoreApplication::processEvents();
        QVERIFY(bar.tabBold(0));
        for (int i = 0; i < bar.count(); ++i) {
            QVERIFY2(wordBoxOf(bar, i) == words.at(i), qPrintable(qsl("the word on tab %1 moved when the choice moved or new output marked a tab").arg(QString::number(i))));
        }

        // At the width it was measured at a tab is laid out as it was before tabs shared the bar
        layOutAt(bar, bar.sizeHint().width());
        for (int i = 0; i < bar.count(); ++i) {
            QCOMPARE(bar.tabRect(i).width(), bar.naturalTabSizeHint(i).width());
            const auto [lead, trail] = leadAndTrail(bar, i);
            QVERIFY2(lead == 0 && trail == 0,
                     qPrintable(qsl("at its measured width tab %1 leaves %2px before its word and %3px after it").arg(QString::number(i), QString::number(lead), QString::number(trail))));
        }
    }

    void test_rightToLeftTabsShareTheBarFromTheRight()
    {
        MeasuredTabBar bar(nullptr);
        bar.setLayoutDirection(Qt::RightToLeft);
        addProfiles(bar, {qsl("Alpha"), qsl("Bravo")});
        layOutAt(bar, scmWideBar);

        QString why;
        QVERIFY2(sharesTheBar(bar, &why), qPrintable(why));
        QVERIFY2(bar.tabRect(0).right() == bar.width() - 1, "the first tab of a right-to-left bar does not stand at its right-hand end");
        for (int i = 0; i < bar.count(); ++i) {
            const auto [lead, trail] = leadAndTrail(bar, i);
            QVERIFY2(lead > 0 && std::abs(lead - trail) <= 1,
                     qPrintable(qsl("right to left, tab %1 leaves %2px before its word and %3px between it and the cross").arg(QString::number(i), QString::number(lead), QString::number(trail))));
        }
    }

    // Multi-view gives each tab the width of its profile's console, by name
    void test_tabsFollowTheColumnsTheyAreGiven()
    {
        MeasuredTabBar bar(nullptr);
        addProfiles(bar, {qsl("Alpha"), qsl("Bravo"), qsl("Delta")});
        layOutAt(bar, scmWideBar);
        const auto widthsAre = [&bar](const QList<int>& wanted) {
            QList<int> widths;
            for (int i = 0; i < bar.count(); ++i) {
                widths << bar.tabRect(i).width();
            }
            return widths == wanted && bar.tabRect(0).left() == 0;
        };

        bar.setColumnWidths({{qsl("Alpha"), 250}, {qsl("Bravo"), 180}, {qsl("Delta"), 170}});
        QVERIFY2(widthsAre({250, 180, 170}), qPrintable(qsl("given columns of 250, 180 and 170px the tabs stand at %1").arg(tabRects(bar))));

        bar.setColumnWidths({{qsl("Alpha"), 150}, {qsl("Bravo"), 300}, {qsl("Delta"), 150}});
        QVERIFY2(widthsAre({150, 300, 150}), qPrintable(qsl("given new columns of 150, 300 and 150px the tabs stand at %1").arg(tabRects(bar))));

        // Keyed by the profile, so a tab moved to another place keeps its own width until the consoles follow it
        bar.moveTab(0, 2);
        QCOMPARE(bar.tabNames(), (QStringList{qsl("Bravo"), qsl("Delta"), qsl("Alpha")}));
        QVERIFY2(widthsAre({300, 150, 150}), qPrintable(qsl("after a tab was moved the tabs stand at %1").arg(tabRects(bar))));

        bar.setColumnWidths({});
        QString why;
        QVERIFY2(sharesTheBar(bar, &why), qPrintable(qsl("with the columns cleared: %1").arg(why)));
    }

    // QSplitter lays its first widget out at the right-hand end under a right-to-left layout, as QTabBar does its
    // first tab, so each tab stands over the console of the same profile either way. Read against what shows of each
    // widget, as such a splitter lays every widget a pixel further right, its first one past its own edge.
    void test_columnsComeFromWhereTheSplitterPutsItsWidgets()
    {
        for (const Qt::LayoutDirection direction : {Qt::LeftToRight, Qt::RightToLeft}) {
            const QString where = direction == Qt::LeftToRight ? qsl("left to right") : qsl("right to left");
            QSplitter splitter(Qt::Horizontal);
            splitter.setLayoutDirection(direction);
            const QStringList names{qsl("Alpha"), qsl("Bravo"), qsl("Delta")};
            for (qsizetype i = 0; i < names.size(); ++i) {
                splitter.addWidget(new QWidget);
            }
            splitter.resize(scmWideBar, 100);
            splitter.setSizes({250, 150, 200});

            QList<std::pair<QString, QRect>> columns;
            QStringList placed;
            for (int i = 0; i < splitter.count(); ++i) {
                columns.append({names.at(i), splitter.widget(i)->geometry()});
                placed << qsl("%1 %2-%3").arg(names.at(i), QString::number(splitter.widget(i)->geometry().left()), QString::number(splitter.widget(i)->geometry().right()));
            }
            qInfo().noquote() << qsl("  %1, a %2px splitter with %3px handles puts its widgets at %4")
                                         .arg(where, QString::number(splitter.width()), QString::number(splitter.handleWidth()), placed.join(qsl(", ")));
            const QHash<QString, int> widths = TTabBar::columnWidthsFor(columns, splitter.rect(), direction);

            int total = 0;
            QRect span;
            for (int i = 0; i < splitter.count(); ++i) {
                const QRect shown = splitter.widget(i)->geometry() & splitter.rect();
                const int wanted = shown.width() + (i + 1 < splitter.count() ? splitter.handleWidth() : 0);
                QVERIFY2(widths.value(names.at(i)) == wanted,
                         qPrintable(qsl("%1, %2's column is %3px rather than its widget's %4px and the handle after it")
                                            .arg(where, names.at(i), QString::number(widths.value(names.at(i))), QString::number(shown.width()))));
                total += widths.value(names.at(i));
                span |= shown;
            }
            QCOMPARE(total, span.width());

            MeasuredTabBar bar(nullptr);
            bar.setLayoutDirection(direction);
            addProfiles(bar, names);
            layOutAt(bar, scmWideBar);
            bar.setColumnWidths(widths);
            for (int i = 0; i < bar.count(); ++i) {
                const QRect tab = bar.tabRect(i);
                const QRect column = splitter.widget(i)->geometry() & splitter.rect();
                const int off = direction == Qt::LeftToRight ? tab.left() - column.left() : tab.right() - column.right();
                qInfo().noquote()
                        << qsl("  %1, tab %2 stands at %3-%4 over its widget at %5-%6")
                                   .arg(where, QString::number(i), QString::number(tab.left()), QString::number(tab.right()), QString::number(column.left()), QString::number(column.right()));
                QVERIFY2(off == 0, qPrintable(qsl("%1, tab %2 starts %3px off where its widget does").arg(where, QString::number(i), QString::number(off))));
            }
        }
    }

    // Qt reorders a dragged tab by its neighbour's width, which sharing changes
    void test_aTabDraggedPastItsNeighbourLeavesTheTabsSharingTheBar()
    {
        MeasuredTabBar bar(nullptr);
        addProfiles(bar, {qsl("Alpha"), qsl("Bravo"), qsl("Delta")});
        layOutAt(bar, scmWideBar);
        const QPoint press = bar.tabRect(0).center();
        const int across = bar.tabRect(1).center().x() - press.x();

        sendMouse(bar, QEvent::MouseButtonPress, Qt::LeftButton, Qt::LeftButton, press);
        QTest::qWait(scmReorderDelayMs + 50);
        for (int step = 1; step <= 8; ++step) {
            sendMouse(bar, QEvent::MouseMove, Qt::NoButton, Qt::LeftButton, press + QPoint(across * step / 8, 0));
        }
        sendMouse(bar, QEvent::MouseButtonRelease, Qt::LeftButton, Qt::NoButton, press + QPoint(across, 0));

        QTRY_COMPARE(bar.tabNames(), (QStringList{qsl("Bravo"), qsl("Alpha"), qsl("Delta")}));
        QString why;
        QTRY_VERIFY2(sharesTheBar(bar, &why), qPrintable(why));
    }
};

#include "ProfileTabWidthTest.moc"
MUDLET_GROUPED_TEST_MAIN(ProfileTabWidthTest)

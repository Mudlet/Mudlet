/***************************************************************************
 *   Copyright (C) 2026 by Morquin - morquin@morquin.dk                    *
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

// Arabic and Hebrew turn the interface right to left, where Qt's own layouts mirror their items and these two have to
// as well. Neither needs a profile, so this links the two layouts alone.

#include "FlowLayout.h"
#include "PairGridLayout.h"

#include <QHash>
#include <QStyle>
#include <QtTest/QtTest>

// A fixed hint, so no font or style moves the numbers
class Block : public QWidget
{
public:
    Block(QWidget* pParent, const QSize& hint)
    : QWidget(pParent)
    , mHint(hint)
    {
    }
    QSize sizeHint() const override { return mHint; }

private:
    QSize mHint;
};

class LayoutMirrorTest : public QObject
{
    Q_OBJECT

private slots:
    void test_aFlowStartsAtTheRightEdgeRightToLeft()
    {
        QWidget row;
        auto* pFlow = new uiDesign::FlowLayout(&row, 10, 10);
        pFlow->setContentsMargins(0, 0, 0, 0);
        const QList<QWidget*> blocks{new Block(&row, {50, 20}), new Block(&row, {70, 20}), new Block(&row, {60, 20})};
        for (QWidget* pBlock : blocks) {
            pFlow->addWidget(pBlock);
        }
        row.resize(400, 200);
        // A layout skips the children of a window never shown, which count as hidden
        row.show();
        QVERIFY(QTest::qWaitForWindowExposed(&row));
        // Offset and narrower than the window, so mirroring around the window's rectangle would fail
        const QRect area(5, 0, 190, pFlow->heightForWidth(190));
        pFlow->setGeometry(area);
        QHash<QWidget*, QRect> leftToRight;
        for (QWidget* pBlock : blocks) {
            leftToRight.insert(pBlock, pBlock->geometry());
        }

        row.setLayoutDirection(Qt::RightToLeft);
        pFlow->setGeometry(area);
        QCOMPARE(blocks.at(0)->geometry().right(), area.right());
        QVERIFY2(blocks.at(1)->geometry().right() < blocks.at(0)->geometry().left(), "the second block is not to the left of the first");
        QVERIFY2(blocks.at(2)->geometry().top() > blocks.at(0)->geometry().bottom(), "SETUP: the third block did not wrap onto a line of its own");
        QCOMPARE(blocks.at(2)->geometry().right(), area.right());
        for (auto it = leftToRight.cbegin(); it != leftToRight.cend(); ++it) {
            QCOMPARE(it.key()->geometry(), QStyle::visualRect(Qt::RightToLeft, area, it.value()));
        }
    }

    void test_aPairGridLeadsFromTheRightEdgeRightToLeft()
    {
        QWidget grid;
        grid.setLayoutDirection(Qt::RightToLeft);
        auto* pGrid = new uiDesign::PairGridLayout(&grid, 6, 6);
        pGrid->setContentsMargins(0, 0, 0, 0);
        auto* pLabel1 = new Block(&grid, {40, 20});
        auto* pControl1 = new Block(&grid, {30, 20});
        auto* pLabel2 = new Block(&grid, {50, 20});
        auto* pControl2 = new Block(&grid, {30, 20});
        auto* pReset = new Block(&grid, {45, 20});
        pGrid->addPair(pLabel1, pControl1);
        pGrid->addPair(pLabel2, pControl2);
        pGrid->addFooter(nullptr, pReset);
        grid.resize(400, 200);
        grid.show();
        QVERIFY(QTest::qWaitForWindowExposed(&grid));

        // Two pairs to a row, with an odd pixel to share
        const int wide = pGrid->sizeHint().width() + 1;
        const QRect area(7, 0, wide, pGrid->heightForWidth(wide));
        pGrid->setGeometry(area);
        QVERIFY2(pLabel2->geometry().top() == pLabel1->geometry().top(), "SETUP: the two pairs are not on one row");
        QCOMPARE(pLabel1->geometry().right(), area.right());
        QVERIFY2(pControl1->geometry().right() < pLabel1->geometry().left(), "the first control is not to the left of its label");
        QVERIFY2(pLabel2->geometry().right() < pControl1->geometry().left(), "the second pair is not to the left of the first");
        QCOMPARE(pControl2->geometry().left(), area.left());
        QCOMPARE(pReset->geometry().left(), area.left());
        QCOMPARE(pReset->geometry().right(), pLabel2->geometry().right());

        // One pair to a row: the button keeps its width at the trailing edge, the left one
        const int narrow = pGrid->sizeHint().width() - 1;
        pGrid->setGeometry(QRect(7, 0, narrow, pGrid->heightForWidth(narrow)));
        QVERIFY2(pLabel2->geometry().top() > pLabel1->geometry().bottom(), "SETUP: the pairs still share a row");
        QCOMPARE(pLabel2->geometry().right(), 7 + narrow - 1);
        QCOMPARE(pReset->geometry().left(), 7);
        QCOMPARE(pReset->width(), 45);
    }

    // Boxes for a short number stay beside their labels however wide the grid is
    // given, each control column only as wide as its widest control and the width
    // left over at the trailing edge, in either direction and with one pair to a
    // row as with two
    void test_aPairGridWhoseControlsKeepTheirWidthLeavesTheRestAtTheTrailingEdge()
    {
        for (const Qt::LayoutDirection direction : {Qt::LeftToRight, Qt::RightToLeft}) {
            QWidget grid;
            grid.setLayoutDirection(direction);
            auto* pGrid = new uiDesign::PairGridLayout(&grid, 6, 6);
            pGrid->setContentsMargins(0, 0, 0, 0);
            pGrid->setPairSpacing(20);
            pGrid->setControlsKeepTheirWidth(true);
            auto* pLabel1 = new Block(&grid, {40, 20});
            auto* pControl1 = new Block(&grid, {30, 20});
            auto* pLabel2 = new Block(&grid, {50, 20});
            auto* pControl2 = new Block(&grid, {35, 20});
            pGrid->addPair(pLabel1, pControl1);
            pGrid->addPair(pLabel2, pControl2);
            grid.resize(600, 200);
            grid.show();
            QVERIFY(QTest::qWaitForWindowExposed(&grid));

            // 200px more than two pairs to a row need, offset so mirroring around the window's rectangle would fail
            const int wide = pGrid->sizeHint().width() + 200;
            const QRect area(7, 0, wide, pGrid->heightForWidth(wide));
            pGrid->setGeometry(area);
            QVERIFY2(pLabel2->geometry().top() == pLabel1->geometry().top(), "SETUP: the two pairs are not on one row");
            const QHash<QWidget*, QRect> twoToARow{{pLabel1, QRect(7, 0, 40, 20)}, {pControl1, QRect(7 + 46, 0, 30, 20)}, {pLabel2, QRect(7 + 96, 0, 50, 20)}, {pControl2, QRect(7 + 152, 0, 35, 20)}};
            for (auto it = twoToARow.cbegin(); it != twoToARow.cend(); ++it) {
                QCOMPARE(it.key()->geometry(), QStyle::visualRect(direction, area, it.value()));
            }

            // One pair to a row: the controls line up after the longer label, one column as wide as the wider of them
            const int narrow = pGrid->sizeHint().width() - 1;
            const QRect narrowArea(7, 0, narrow, pGrid->heightForWidth(narrow));
            pGrid->setGeometry(narrowArea);
            QVERIFY2(pLabel2->geometry().top() > pLabel1->geometry().bottom(), "SETUP: the pairs still share a row");
            QCOMPARE(pControl1->geometry(), QStyle::visualRect(direction, narrowArea, QRect(7 + 56, 0, 35, 20)));
            QCOMPARE(pControl2->geometry(), QStyle::visualRect(direction, narrowArea, QRect(7 + 56, 26, 35, 20)));
        }
    }

    // A footer wider than its pair, as a long translation of Reset or of a check box
    // under the pairs, widens that pair's control column when the controls keep their
    // width: the label column stays as wide as its labels, so no gap opens between a
    // label and its control
    void test_aPairGridWhoseControlsKeepTheirWidthMakesAWideFootersRoomInItsControlColumn()
    {
        for (const Qt::LayoutDirection direction : {Qt::LeftToRight, Qt::RightToLeft}) {
            QWidget grid;
            grid.setLayoutDirection(direction);
            auto* pGrid = new uiDesign::PairGridLayout(&grid, 6, 6);
            pGrid->setContentsMargins(0, 0, 0, 0);
            pGrid->setPairSpacing(20);
            pGrid->setControlsKeepTheirWidth(true);
            auto* pLabel1 = new Block(&grid, {40, 20});
            auto* pControl1 = new Block(&grid, {30, 20});
            auto* pLabel2 = new Block(&grid, {50, 20});
            auto* pControl2 = new Block(&grid, {35, 20});
            auto* pFooterLeading = new Block(&grid, {100, 20});
            auto* pFooterTrailing = new Block(&grid, {120, 20});
            pGrid->addPair(pLabel1, pControl1);
            pGrid->addPair(pLabel2, pControl2);
            pGrid->addFooter(pFooterLeading, pFooterTrailing);
            grid.resize(600, 200);
            grid.show();
            QVERIFY(QTest::qWaitForWindowExposed(&grid));

            // The leading footer needs 100 = 40 + 6 + 54, the trailing one 120 = 50 + 6 + 64
            const int wide = pGrid->sizeHint().width() + 200;
            const QRect area(7, 0, wide, pGrid->heightForWidth(wide));
            pGrid->setGeometry(area);
            QVERIFY2(pLabel2->geometry().top() == pLabel1->geometry().top(), "SETUP: the two pairs are not on one row");
            const QHash<QWidget*, QRect> twoToARow{{pLabel1, QRect(7, 0, 40, 20)},
                                                   {pControl1, QRect(7 + 46, 0, 54, 20)},
                                                   {pLabel2, QRect(7 + 120, 0, 50, 20)},
                                                   {pControl2, QRect(7 + 176, 0, 64, 20)},
                                                   {pFooterLeading, QRect(7, 26, 100, 20)},
                                                   {pFooterTrailing, QRect(7 + 120, 26, 120, 20)}};
            for (auto it = twoToARow.cbegin(); it != twoToARow.cend(); ++it) {
                QCOMPARE(it.key()->geometry(), QStyle::visualRect(direction, area, it.value()));
            }
        }
    }
};

QTEST_MAIN(LayoutMirrorTest)
#include "LayoutMirrorTest.moc"

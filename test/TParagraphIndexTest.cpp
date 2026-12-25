/***************************************************************************
 *   Copyright (C) 2026 by Mike Conley - mike.conley@stickmud.com          *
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

#include "GroupedTest.h"
#include "TParagraphIndex.h"

#include <QtTest/QtTest>

class TParagraphIndexTest : public QObject
{
    Q_OBJECT

private:
    // Rows of 10, 0, 20 and 5 pixels: the second is one word wrapping split off the first
    static TParagraphIndex fourRows()
    {
        TParagraphIndex index;
        for (const int height : {10, 0, 20, 5}) {
            index.append(1, height);
        }
        return index;
    }

private slots:
    void test_topsAreRunningSums()
    {
        const TParagraphIndex index = fourRows();
        QCOMPARE(index.rowCount(), 4);
        QCOMPARE(index.top(0), 0);
        QCOMPARE(index.top(1), 10);
        QCOMPARE(index.top(2), 10);
        QCOMPARE(index.top(3), 30);
        QCOMPARE(index.top(4), 35);
        QCOMPARE(index.totalHeight(), 35);
    }

    void test_rowAtSkipsRowsOfNoHeight()
    {
        const TParagraphIndex index = fourRows();
        QCOMPARE(index.rowAt(0), 0);
        QCOMPARE(index.rowAt(9), 0);
        QCOMPARE(index.rowAt(10), 2);
        QCOMPARE(index.rowAt(29), 2);
        QCOMPARE(index.rowAt(30), 3);
        QCOMPARE(index.rowAt(1000), 3);
        QCOMPARE(index.rowAt(-5), 0);
        QCOMPARE(TParagraphIndex().rowAt(0), -1);
    }

    void test_setHeightMovesWhatIsBelow()
    {
        TParagraphIndex index = fourRows();
        index.setHeight(0, 25);
        QCOMPARE(index.height(0), 25);
        QCOMPARE(index.top(2), 25);
        QCOMPARE(index.totalHeight(), 50);
    }

    void test_removeFirstRenumbers()
    {
        TParagraphIndex index = fourRows();
        index.removeFirst(2);
        QCOMPARE(index.rowCount(), 2);
        QCOMPARE(index.height(0), 20);
        QCOMPARE(index.top(1), 20);
        QCOMPARE(index.totalHeight(), 25);
        index.removeFirst(10);
        QCOMPARE(index.rowCount(), 0);
        QCOMPARE(index.totalHeight(), 0);
    }

    void test_clearEmptiesIt()
    {
        TParagraphIndex index = fourRows();
        index.clear();
        QCOMPARE(index.rowCount(), 0);
        QCOMPARE(index.rowAt(0), -1);
        index.append(2, 7);
        QCOMPARE(index.totalHeight(), 14);
    }

    void test_aHundredThousandRows()
    {
        TParagraphIndex index;
        index.append(100000, 16);
        index.setHeight(50000, 40);
        QCOMPARE(index.top(50001), qint64(50000) * 16 + 40);
        QCOMPARE(index.rowAt(index.top(77777) + 3), 77777);
        index.removeFirst(1000);
        QCOMPARE(index.rowAt(index.top(76777) + 3), 76777);
        index.append(5, 16);
        QCOMPARE(index.rowCount(), 99005);
        QCOMPARE(index.totalHeight(), qint64(99004) * 16 + 40);
    }
};

#include "TParagraphIndexTest.moc"
MUDLET_GROUPED_TEST_MAIN(TParagraphIndexTest)

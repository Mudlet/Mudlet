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
#include "TTableColumns.h"

#include <QtTest/QtTest>

class TTableColumnsTest : public QObject
{
    Q_OBJECT

private slots:
    void test_columnsThatFitKeepTheirWidths() { QCOMPARE(TTableColumns::fit({80, 120, 40}, 400, 30), QList<int>({80, 120, 40})); }

    void test_wideColumnsShareWhatTheNarrowLeave() { QCOMPARE(TTableColumns::fit({80, 900, 400}, 600, 30), QList<int>({80, 260, 260})); }

    void test_theSharingIsRepeated() { QCOMPARE(TTableColumns::fit({50, 160, 900, 900}, 600, 30), QList<int>({50, 160, 195, 195})); }

    void test_theOrderOfColumnsIsKept() { QCOMPARE(TTableColumns::fit({900, 50}, 300, 30), QList<int>({250, 50})); }

    void test_theLastSharedColumnTakesTheOddPixels() { QCOMPARE(TTableColumns::fit({500, 500, 500}, 100, 30), QList<int>({33, 33, 34})); }

    void test_theOddPixelsDoNotTakeAColumnPastItsNaturalWidth() { QCOMPARE(TTableColumns::fit(QList<int>(8, 40), 319, 30), QList<int>({39, 40, 40, 40, 40, 40, 40, 40})); }

    void test_aColumnNarrowerThanTheMinimumKeepsItsWidth() { QCOMPARE(TTableColumns::fit({10, 500}, 100, 30), QList<int>({10, 90})); }

    void test_columnsBelowTheMinimumDoNotFit()
    {
        QVERIFY(TTableColumns::fit({500, 500, 500}, 80, 30).isEmpty());
        QVERIFY(TTableColumns::fit({80, 120}, 0, 30).isEmpty());
        QVERIFY(TTableColumns::fit({}, 400, 30).isEmpty());
    }
};

#include "TTableColumnsTest.moc"
MUDLET_GROUPED_TEST_MAIN(TTableColumnsTest)

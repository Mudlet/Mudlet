#ifndef MUDLET_TTABLECOLUMNS_H
#define MUDLET_TTABLECOLUMNS_H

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

#include "TMarkdown.h"

#include <QList>

// The columns of one table as a document view draws it, shared by the layouts of its rows
struct TTableColumns
{
    // Changes whenever the widths, alignments, hints or the header's emptiness do, so a row laid out in the old ones can
    // tell; 0 until fitted
    quint32 serial = 0;
    // Empty until the table's header is taken in
    QList<TMarkdownBlock::Align> align;
    // Of each column's text in pixels, without padding; empty when the table does not fit and is drawn as sent
    QList<int> widths;
    TMarkdownTableHints hints;
    // A header row with no text means the table has none, so a box closes over its first row instead
    bool headerEmpty = false;

    // Fits columns that want these widths into the pixels available. Empty when sharing would leave a column
    // narrower than minimum.
    static QList<int> fit(const QList<int>& natural, int available, int minimum);
};

#endif // MUDLET_TTABLECOLUMNS_H

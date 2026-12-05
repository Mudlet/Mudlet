#ifndef MUDLET_TDOCUMENTSECTIONS_H
#define MUDLET_TDOCUMENTSECTIONS_H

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

#include <QHash>
#include <QObject>
#include <QString>

class TBuffer;

// Which collapsible sections of a buffer are folded, for the views that draw it. It knows a section from its
// summary line, so a section whose summary is gone is never folded. Every question first takes in what the buffer
// has gained at its end and lost off its top since the last one, so a caller only has to say when rows moved some
// other way. One record serves one buffer, whose section ids never repeat while it lives.
class TDocumentSections : public QObject
{
    Q_OBJECT

public:
    explicit TDocumentSections(QObject* parent = nullptr);

    // Rows were removed or renumbered other than off the top: all of it is read again at the next question, and
    // what the player folded is kept
    void rowsRenumbered();
    void clear();
    // These rows' characters changed where they stand: a summary an edit took the tag from no longer folds its section
    void rowsChanged(const TBuffer& buffer, int firstRow, int lastRow);

    // Whether the buffer holds any summary, so a view with none need not look for one
    bool any(const TBuffer& buffer);
    // The row is the first row of the summary of a section
    bool summary(const TBuffer& buffer, int row);
    // The row is the first row of a summary whose section is folded
    bool folded(const TBuffer& buffer, int row);
    // The row is inside a folded section, and so not drawn; a summary is hidden only by a section around its own
    bool hidden(const TBuffer& buffer, int row);
    // The last row of the summary's section
    int lastRowOf(const TBuffer& buffer, int summaryRow) const;

    void setFolded(const TBuffer& buffer, int summaryRow, bool folded);
    // Unfolds every section that hides the row, outermost first; true when it unfolded one
    bool reveal(const TBuffer& buffer, int row);

    // How many summaries the scrollback has trimmed, each of which may have shown lines its section hid, and the
    // line (a row plus the lines trimmed) the furthest of those sections reached down to; -1 for none
    int summariesTrimmed(const TBuffer& buffer);
    qint64 shownByTrimTo() const { return mShownByTrimTo; }

    // What a screen reader says of a section that has just folded or unfolded
    static QString spokenState(bool folded);
    // A folded section's summary as it is read out with arriving text: the line, then that it is collapsed
    static QString spokenFoldedSummary(const QString& line);
    // What it says when the caret reaches a summary: that it can be worked, and which way it stands
    static QString spokenControl(bool folded);

signals:
    // The section whose summary is on this line (its row plus the lines trimmed) folded or unfolded
    void foldChanged(qint64 summaryLineId);
    // An edit took a summary away where it stood, so its section's lines show
    void summaryLost();

private:
    friend class DocumentSectionsTest;

    struct Section
    {
        // -1 until its summary is read, and for a section whose summary the buffer no longer has
        qint64 summaryLine = -1;
        // The last of its own lines read, which says when one with no summary has left the buffer
        qint64 lastLine = -1;
        bool startsOpen = false;
        // The section around it, 0 for none
        quint32 parent = 0;
        quint8 depth = 0;
    };

    void takeIn(const TBuffer& buffer);
    void dropTrimmedSummaries(const TBuffer& buffer);
    // The section the row is the summary of, 0 for a row that is no known section's summary
    quint32 summarySectionAt(const TBuffer& buffer, int row) const;
    bool sectionFolded(const TBuffer& buffer, quint32 id) const;
    bool hiddenAsRead(const TBuffer& buffer, int row) const;

    QHash<quint32, Section> mSections;
    // What the player last chose for a section: true for folded
    QHash<quint32, bool> mChoices;
    // The sections by the line their summary is on
    QHash<qint64, quint32> mSummaryAt;
    // The line after the last one read, and the lines the scrollback had trimmed when it was
    qint64 mReadTo = 0;
    qint64 mTrimmedSeen = 0;
    int mSummariesTrimmed = 0;
    qint64 mShownByTrimTo = -1;
};

#endif // MUDLET_TDOCUMENTSECTIONS_H

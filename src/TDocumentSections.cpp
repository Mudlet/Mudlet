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

#include "TDocumentSections.h"

#include "TBuffer.h"
#include "TMarkdown.h"

#include <QList>

#include <algorithm>

namespace {

// The tag of a row that heads a paragraph; a row wrapped off the one before has none of its own
const TMarkdownBlock* headBlock(const TBuffer& buffer, const int row)
{
    return buffer.markdownBuffer.value(row) != 0 ? buffer.markdownBlock(row) : nullptr;
}

// What is left of a summary whose first row is gone keeps the tag
bool wholeSummary(const TMarkdownBlock& block)
{
    return block.kind == TMarkdownBlock::Kind::Summary && block.sectionId != 0 && !block.firstRowGone;
}

} // namespace

TDocumentSections::TDocumentSections(QObject* parent)
: QObject(parent)
{
}

void TDocumentSections::takeIn(const TBuffer& buffer)
{
    const qint64 trimmedLines = buffer.linesTrimmedTotal();
    if (trimmedLines > mTrimmedSeen) {
        mTrimmedSeen = trimmedLines;
        dropTrimmedSummaries(buffer);
    }
    // Not the empty last row, where the next line will go: it may yet be given a tag
    int end = static_cast<int>(std::min(buffer.lineBuffer.size(), static_cast<qsizetype>(buffer.buffer.size())));
    if (end > 0 && buffer.lineBuffer.at(end - 1).isEmpty()) {
        --end;
    }
    for (int row = static_cast<int>(std::max<qint64>(0, mReadTo - trimmedLines)); row < end; ++row) {
        const TMarkdownBlock* block = headBlock(buffer, row);
        if (!block || block->sectionId == 0) {
            continue;
        }
        Section& section = mSections[block->sectionId];
        section.parent = block->sectionParent;
        section.depth = block->section;
        section.lastLine = row + trimmedLines;
        if (wholeSummary(*block)) {
            section.summaryLine = row + trimmedLines;
            section.startsOpen = block->open;
            mSummaryAt.insert(section.summaryLine, block->sectionId);
        }
    }
    mReadTo = std::max(mReadTo, end + trimmedLines);
}

void TDocumentSections::dropTrimmedSummaries(const TBuffer& buffer)
{
    const qint64 trimmedLines = buffer.linesTrimmedTotal();
    for (auto section = mSections.begin(); section != mSections.end();) {
        if (section->summaryLine < 0) {
            // Kept while it has lines, as one of them may be inside a folded section around it
            if (section->lastLine < trimmedLines) {
                section = mSections.erase(section);
            } else {
                ++section;
            }
            continue;
        }
        if (section->summaryLine >= trimmedLines) {
            ++section;
            continue;
        }
        // What is left of it is at the top: every row down to the first tagged one that is outside it
        int last = -1;
        for (int row = 0, rows = static_cast<int>(buffer.lineBuffer.size()); row < rows; ++row) {
            const TMarkdownBlock* block = buffer.markdownBlock(row);
            if (!block) {
                continue;
            }
            if (block->section < section->depth || (block->section == section->depth && block->sectionId != section.key())) {
                break;
            }
            last = row;
        }
        mShownByTrimTo = std::max(mShownByTrimTo, last + trimmedLines);
        ++mSummariesTrimmed;
        mSummaryAt.remove(section->summaryLine);
        mChoices.remove(section.key());
        section = mSections.erase(section);
    }
}

void TDocumentSections::rowsRenumbered()
{
    mSections.clear();
    mSummaryAt.clear();
    mReadTo = 0;
}

void TDocumentSections::clear()
{
    rowsRenumbered();
    mChoices.clear();
    mShownByTrimTo = -1;
}

int TDocumentSections::summariesTrimmed(const TBuffer& buffer)
{
    takeIn(buffer);
    return mSummariesTrimmed;
}

void TDocumentSections::rowsChanged(const TBuffer& buffer, const int firstRow, const int lastRow)
{
    takeIn(buffer);
    if (mSummaryAt.isEmpty()) {
        return;
    }
    const qint64 trimmedLines = buffer.linesTrimmedTotal();
    bool lost = false;
    for (int row = std::max(0, firstRow), last = std::min(lastRow, static_cast<int>(buffer.lineBuffer.size()) - 1); row <= last; ++row) {
        const auto recorded = mSummaryAt.constFind(row + trimmedLines);
        if (recorded == mSummaryAt.constEnd() || summarySectionAt(buffer, row) == *recorded) {
            continue;
        }
        mSections[*recorded].summaryLine = -1;
        mChoices.remove(*recorded);
        mSummaryAt.erase(recorded);
        lost = true;
    }
    if (lost) {
        emit summaryLost();
    }
}

quint32 TDocumentSections::summarySectionAt(const TBuffer& buffer, const int row) const
{
    const TMarkdownBlock* block = headBlock(buffer, row);
    if (!block || !wholeSummary(*block)) {
        return 0;
    }
    const auto section = mSections.constFind(block->sectionId);
    return section != mSections.constEnd() && section->summaryLine == row + buffer.linesTrimmedTotal() ? block->sectionId : 0;
}

bool TDocumentSections::sectionFolded(const TBuffer& buffer, const quint32 id) const
{
    const auto section = mSections.constFind(id);
    if (section == mSections.constEnd() || section->summaryLine < 0) {
        return false;
    }
    const qint64 row = section->summaryLine - buffer.linesTrimmedTotal();
    if (row < 0 || row >= buffer.lineBuffer.size() || summarySectionAt(buffer, static_cast<int>(row)) != id) {
        return false;
    }
    const auto choice = mChoices.constFind(id);
    return choice != mChoices.constEnd() ? *choice : !section->startsOpen;
}

bool TDocumentSections::any(const TBuffer& buffer)
{
    takeIn(buffer);
    return !mSummaryAt.isEmpty();
}

bool TDocumentSections::summary(const TBuffer& buffer, const int row)
{
    takeIn(buffer);
    return summarySectionAt(buffer, row) != 0;
}

bool TDocumentSections::folded(const TBuffer& buffer, const int row)
{
    takeIn(buffer);
    const quint32 id = summarySectionAt(buffer, row);
    return id != 0 && sectionFolded(buffer, id);
}

bool TDocumentSections::hidden(const TBuffer& buffer, const int row)
{
    takeIn(buffer);
    return hiddenAsRead(buffer, row);
}

bool TDocumentSections::hiddenAsRead(const TBuffer& buffer, const int row) const
{
    const TMarkdownBlock* block = buffer.markdownBlock(row);
    if (!block || block->sectionId == 0) {
        return false;
    }
    const auto own = mSections.constFind(block->sectionId);
    if (own == mSections.constEnd()) {
        return false;
    }
    const bool ownSummary = own->summaryLine == buffer.paragraphHead(row) + buffer.linesTrimmedTotal();
    if (!ownSummary && sectionFolded(buffer, block->sectionId)) {
        return true;
    }
    for (auto around = mSections.constFind(own->parent); around != mSections.constEnd(); around = mSections.constFind(around->parent)) {
        if (sectionFolded(buffer, around.key())) {
            return true;
        }
    }
    return false;
}

int TDocumentSections::lastRowOf(const TBuffer& buffer, const int summaryRow) const
{
    const TMarkdownBlock* summaryBlock = buffer.markdownBlock(summaryRow);
    int last = buffer.paragraphLast(summaryRow);
    if (!summaryBlock) {
        return last;
    }
    for (int row = last + 1, rows = static_cast<int>(buffer.lineBuffer.size()); row < rows; ++row) {
        const TMarkdownBlock* block = buffer.markdownBlock(row);
        if (!block) {
            continue;
        }
        if (block->section < summaryBlock->section || (block->section == summaryBlock->section && block->sectionId != summaryBlock->sectionId)) {
            break;
        }
        last = row;
    }
    return last;
}

void TDocumentSections::setFolded(const TBuffer& buffer, const int summaryRow, const bool folded)
{
    takeIn(buffer);
    const quint32 id = summarySectionAt(buffer, summaryRow);
    if (id == 0 || sectionFolded(buffer, id) == folded) {
        return;
    }
    mChoices.insert(id, folded);
    emit foldChanged(summaryRow + buffer.linesTrimmedTotal());
}

QString TDocumentSections::spokenState(const bool folded)
{
    if (folded) {
        //: Said on its own by a screen reader when the player hides the lines of a collapsible section of the game's text
        return tr("collapsed");
    }
    //: Said by a screen reader when the player shows the hidden lines of a collapsible section of the game's text, before it reads them
    return tr("expanded");
}

QString TDocumentSections::spokenFoldedSummary(const QString& line)
{
    //: Read out by a screen reader when a collapsible section of the game's text arrives with its lines hidden. %1 is the text of the section's summary line.
    return tr("%1, collapsed").arg(line);
}

QString TDocumentSections::spokenControl(const bool folded)
{
    if (folded) {
        //: Said by a screen reader when the caret reaches the summary line of a collapsible section of the game's text whose lines are hidden; Enter or Space shows them
        return tr("button, collapsed");
    }
    //: Said by a screen reader when the caret reaches the summary line of a collapsible section of the game's text whose lines are showing; Enter or Space hides them
    return tr("button, expanded");
}

bool TDocumentSections::reveal(const TBuffer& buffer, const int row)
{
    takeIn(buffer);
    const TMarkdownBlock* block = buffer.markdownBlock(row);
    if (!block || block->sectionId == 0) {
        return false;
    }
    // The row's own section, unless the row is its summary, and each one around it
    QList<quint32> around;
    const auto own = mSections.constFind(block->sectionId);
    if (own == mSections.constEnd()) {
        return false;
    }
    if (own->summaryLine != buffer.paragraphHead(row) + buffer.linesTrimmedTotal()) {
        around.append(block->sectionId);
    }
    for (auto outer = mSections.constFind(own->parent); outer != mSections.constEnd(); outer = mSections.constFind(outer->parent)) {
        around.append(outer.key());
    }
    bool unfolded = false;
    // Outermost first, so each is told of with the ones inside it still as they were
    for (auto id = around.crbegin(); id != around.crend(); ++id) {
        if (!sectionFolded(buffer, *id)) {
            continue;
        }
        mChoices.insert(*id, false);
        unfolded = true;
        emit foldChanged(mSections.value(*id).summaryLine);
    }
    return unfolded;
}

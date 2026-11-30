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

#include <algorithm>

namespace {

// The tag of a row that heads a paragraph; a row wrapped off the one before has none of its own
const TMarkdownBlock* headBlock(const TBuffer& buffer, const int row)
{
    return buffer.markdownBuffer.value(row) != 0 ? buffer.markdownBlock(row) : nullptr;
}

// A summary whose first row the scrollback trimmed still carries the tag, on what is left of it
bool wholeSummary(const TMarkdownBlock& block)
{
    return block.kind == TMarkdownBlock::Kind::Summary && block.sectionId != 0 && block.contentStart >= block.textColumn;
}

} // namespace

TDocumentSections::TDocumentSections(QObject* parent)
: QObject(parent)
{
}

void TDocumentSections::noteUpTo(const TBuffer& buffer, const int lastRow)
{
    const qint64 trimmedLines = buffer.linesTrimmedTotal();
    const int last = std::min(lastRow, static_cast<int>(buffer.lineBuffer.size()) - 1);
    for (int row = static_cast<int>(std::max<qint64>(0, mReadTo - trimmedLines)); row <= last; ++row) {
        const TMarkdownBlock* block = headBlock(buffer, row);
        if (!block || block->sectionId == 0 || block->section == 0) {
            continue;
        }
        const int depth = block->section;
        if (mLatest.size() < depth) {
            mLatest.resize(depth);
        }
        mLatest[depth - 1] = block->sectionId;
        Section& section = mSections[block->sectionId];
        section.parent = depth > 1 ? mLatest.at(depth - 2) : 0;
        section.depth = block->section;
        if (wholeSummary(*block)) {
            section.summaryLine = row + trimmedLines;
            section.startsOpen = block->open;
            mSummaryAt.insert(section.summaryLine, block->sectionId);
        }
    }
    mReadTo = std::max(mReadTo, last + 1 + trimmedLines);
}

void TDocumentSections::rowsRenumbered()
{
    mSections.clear();
    mSummaryAt.clear();
    mLatest.clear();
    mReadTo = 0;
}

void TDocumentSections::clear()
{
    rowsRenumbered();
    mChoices.clear();
    mShownByTrimTo = -1;
}

void TDocumentSections::trimmed(const TBuffer& buffer)
{
    const qint64 trimmedLines = buffer.linesTrimmedTotal();
    for (auto section = mSections.begin(); section != mSections.end(); ++section) {
        if (section->summaryLine < 0 || section->summaryLine >= trimmedLines) {
            continue;
        }
        mSummaryAt.remove(section->summaryLine);
        section->summaryLine = -1;
        mChoices.remove(section.key());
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
    }
    mReadTo = std::max(mReadTo, trimmedLines);
}

void TDocumentSections::rowsChanged(const TBuffer& buffer, const int firstRow, const int lastRow)
{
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

bool TDocumentSections::summary(const TBuffer& buffer, const int row) const
{
    return summarySectionAt(buffer, row) != 0;
}

bool TDocumentSections::folded(const TBuffer& buffer, const int row) const
{
    const quint32 id = summarySectionAt(buffer, row);
    return id != 0 && sectionFolded(buffer, id);
}

bool TDocumentSections::hidden(const TBuffer& buffer, const int row) const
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
    // Bounded by the depth a section can have, so a parent recorded wrongly cannot loop
    quint32 around = own->parent;
    for (int level = 0; around != 0 && level < TMarkdownParser::csmMaxSectionLevels; ++level) {
        if (sectionFolded(buffer, around)) {
            return true;
        }
        const auto parent = mSections.constFind(around);
        around = parent != mSections.constEnd() ? parent->parent : 0;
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
    //: Read out by a screen reader when a collapsible section of the game's text arrives with its lines hidden. %1 is the section's summary line as the game sent it.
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
    bool unfolded = false;
    // One level at a time, outermost last: each pass unfolds the innermost section still hiding the row
    for (int level = 0; level <= TMarkdownParser::csmMaxSectionLevels && hidden(buffer, row); ++level) {
        const TMarkdownBlock* block = buffer.markdownBlock(row);
        quint32 id = block->sectionId;
        const bool ownSummary = mSections.value(id).summaryLine == buffer.paragraphHead(row) + buffer.linesTrimmedTotal();
        if (ownSummary || !sectionFolded(buffer, id)) {
            id = mSections.value(id).parent;
            while (id != 0 && !sectionFolded(buffer, id)) {
                id = mSections.value(id).parent;
            }
        }
        if (id == 0) {
            break;
        }
        mChoices.insert(id, false);
        unfolded = true;
        emit foldChanged(mSections.value(id).summaryLine);
    }
    return unfolded;
}

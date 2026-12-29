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

#include "VariableTreeDelegate.h"

#include "ChipRow.h"
#include "EditorTreeRowMetrics.h"
#include "TTreeWidget.h"
#include "TVar.h"
#include "VarUnit.h"
#include "uiDesign.h"
#include "utils.h"

#include <QApplication>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QPainter>
#include <QStyle>
#include <QStyleOptionViewItem>
#include <QToolTip>
#include <QTreeWidgetItem>

#include <algorithm>

namespace uiDesign {

namespace {
// The drawing elides anyway; this stops a row carrying a megabyte string around
constexpr int scmPreviewCharacterLimit = 80;
constexpr int scmPreviewMinimumCharacters = 6;
} // namespace

VariableTreeDelegate::VariableTreeDelegate(TTreeWidget* pTree)
: EditorTreeRowDelegate(pTree)
{
    restyle();
}

void VariableTreeDelegate::restyleInks(const ThemeTokens& tokens)
{
    mChromeInk = tokens.mutedText;
    mSelectedInk = tokens.accentText;
    mDisabledInk = tokens.disabledText;
}

void VariableTreeDelegate::clearGlyphs() const
{
    for (auto& cached : mTypeGlyphs) {
        cached = QPixmap();
    }
    for (auto& cached : mHiddenGlyphs) {
        cached = QPixmap();
    }
    for (auto& cached : mKeptGlyphs) {
        cached = QPixmap();
    }
}

void VariableTreeDelegate::syncPreviewFont() const
{
    if (!mpTree) {
        return;
    }
    const QFont wanted = mpTree->font();
    if (!mPreviewFont.family().isEmpty() && wanted == mMeasuredFrom) {
        return;
    }
    mMeasuredFrom = wanted;
    mPreviewFont = chipFont(mpTree);
    mPreviewMetrics = QFontMetrics(mPreviewFont);
}

QString VariableTreeDelegate::variablePreview(TVar* pVar)
{
    if (!pVar) {
        return {};
    }

    switch (pVar->getValueType()) {
    case LUA_TSTRING: {
        // A row is one line tall, so a paragraph shows its first line, marked as cut short
        const QString whole = pVar->getValue().trimmed();
        const qsizetype lineEnd = whole.indexOf(QChar('\n'));
        QString value = whole.left(lineEnd).simplified();
        if (lineEnd >= 0 || value.length() > scmPreviewCharacterLimit) {
            value = value.left(scmPreviewCharacterLimit) + QChar(0x2026);
        }
        return qsl("\"%1\"").arg(value);
    }
    case LUA_TNUMBER:
        [[fallthrough]];
    case LUA_TBOOLEAN:
        // Not translated: true and false are values, not descriptions of one
        return pVar->getValue();
    case LUA_TTABLE: {
        if (pVar->sameTableAs) {
            //: Shown at the trailing edge of a row in the editor's Variables view for a table member that holds the table it sits in or one enclosing that, such as t.self = t. %1 is that table's dotted path, such as t or t.inner.
            return tr("same table as %1").arg(VarUnit::shortVarPath(pVar->sameTableAs));
        }
        if (pVar->contentsUnread) {
            //: Shown at the trailing edge of a row in the editor's Variables view for a table nested so deep inside other tables that its contents were not read.
            return tr("too deep to read");
        }
        // A bare count, in no language: "keys" against "items" read as two kinds of table
        const qsizetype members = pVar->getChildren(false).size();
        return members ? qsl("(%1)").arg(members) : QString();
    }
    case LUA_TFUNCTION:
        //: Shown at the trailing edge of a row in the editor's Variables view where the variable holds a Lua function rather than a value that can be shown.
        return tr("function");
    case LUA_TNIL:
        // Lua's own type names, not translated either
        return qsl("nil");
    case LUA_TLIGHTUSERDATA:
        [[fallthrough]];
    case LUA_TUSERDATA:
        return qsl("userdata");
    case LUA_TTHREAD:
        return qsl("thread");
    default:
        // LUA_TNONE: a variable just made in the editor, with no value yet
        return {};
    }
}

void VariableTreeDelegate::setVariableRowData(QTreeWidgetItem* pItem, TVar* pVar, const bool hidden)
{
    if (!pItem || !pVar) {
        return;
    }
    pItem->setData(0, Qt::UserRole, pVar->getValueType());
    pItem->setData(0, scmRole_variablePreview, variablePreview(pVar));
    pItem->setData(0, scmRole_variableKeyIsIndex, pVar->getKeyType() == LUA_TNUMBER);
    pItem->setData(0, scmRole_variableHidden, hidden);
}

VariableTreeDelegate::RowState VariableTreeDelegate::stateOf(const QModelIndex& index) const
{
    RowState state;
    if (!index.isValid()) {
        return state;
    }
    const QVariant typeData = index.data(Qt::UserRole);
    if (!typeData.isValid()) {
        // The tree's heading row, which stands for nothing Lua holds
        return state;
    }

    state.known = true;
    switch (typeData.toInt()) {
    case LUA_TTABLE:
        state.type = TypeMark::Table;
        break;
    case LUA_TSTRING:
        state.type = TypeMark::String;
        break;
    case LUA_TNUMBER:
        state.type = TypeMark::Number;
        break;
    case LUA_TBOOLEAN:
        state.type = TypeMark::Boolean;
        break;
    case LUA_TFUNCTION:
        state.type = TypeMark::Function;
        break;
    default:
        state.type = TypeMark::Other;
        break;
    }

    // Read off the flags, not asked of Lua: the places that build a row strip
    // ItemIsUserCheckable, and they are the ones that know why
    state.unavailable = !(index.flags() & Qt::ItemIsUserCheckable);
    const QVariant keptData = index.data(Qt::CheckStateRole);
    if (state.unavailable || !keptData.isValid()) {
        state.kept = KeptState::None;
        return state;
    }
    switch (static_cast<Qt::CheckState>(keptData.toInt())) {
    case Qt::Checked:
        state.kept = KeptState::All;
        break;
    case Qt::PartiallyChecked:
        state.kept = KeptState::Some;
        break;
    default:
        state.kept = KeptState::Off;
        break;
    }
    return state;
}

bool VariableTreeDelegate::carriesDot(const QModelIndex& index) const
{
    return stateOf(index).kept != KeptState::None;
}

int VariableTreeDelegate::dotSlotSize() const
{
    return scmTreeKeptMarkSize;
}

void VariableTreeDelegate::dotAboutToBePressed(const QModelIndex& index)
{
    mKeptWhenPressed = static_cast<Qt::CheckState>(index.data(Qt::CheckStateRole).toInt());
}

void VariableTreeDelegate::dotPressed()
{
    emit keptToggleRequested(mKeptWhenPressed);
}

// Handed on, Space would reach QStyledItemDelegate, which sets the box's state straight on the row without what the
// editor does for a click on it
bool VariableTreeDelegate::editorEvent(QEvent* pEvent, QAbstractItemModel* pModel, const QStyleOptionViewItem& option, const QModelIndex& index)
{
    if (pEvent->type() == QEvent::KeyPress) {
        const int key = static_cast<QKeyEvent*>(pEvent)->key();
        const Qt::ItemFlags flags = index.flags();
        if ((key == Qt::Key_Space || key == Qt::Key_Select) && (flags & Qt::ItemIsUserCheckable) && (flags & Qt::ItemIsEnabled) && index.data(Qt::CheckStateRole).isValid()) {
            dotAboutToBePressed(index);
            dotPressed();
            return true;
        }
    }
    return EditorTreeRowDelegate::editorEvent(pEvent, pModel, option, index);
}

QString VariableTreeDelegate::displayNameFor(const QModelIndex& index) const
{
    const QString name = index.data(Qt::DisplayRole).toString();
    if (!index.data(scmRole_variableKeyIsIndex).toBool()) {
        return name;
    }
    return qsl("[%1]").arg(name);
}

QString VariableTreeDelegate::typeGlyphFile(const QModelIndex& index) const
{
    return typeGlyphFileFor(stateOf(index).type);
}

QString VariableTreeDelegate::typeGlyphFileFor(const TypeMark type)
{
    switch (type) {
    case TypeMark::Table:
        // A table is braces wherever it is drawn, the sidebar's Variables row included
        return qsl(":/icons/editor-variables.svg");
    case TypeMark::String:
        return qsl(":/icons/editor-type-string.svg");
    case TypeMark::Number:
        return qsl(":/icons/editor-type-number.svg");
    case TypeMark::Boolean:
        return qsl(":/icons/editor-type-boolean.svg");
    case TypeMark::Function:
        return qsl(":/icons/editor-type-function.svg");
    case TypeMark::Other:
        return qsl(":/icons/editor-type-other.svg");
    case TypeMark::None:
        return {};
    }
    return {};
}

QColor VariableTreeDelegate::rowInk(const QModelIndex& index, const bool selected) const
{
    return inkForSlot(inkSlotFor(stateOf(index), selected));
}

bool VariableTreeDelegate::carriesHiddenMark(const QModelIndex& index) const
{
    return index.isValid() && index.column() == 0 && index.data(scmRole_variableHidden).toBool();
}

// Selection wins: the accent is the one ink that holds on the selection wash
int VariableTreeDelegate::inkSlotFor(const RowState& state, const bool selected) const
{
    if (selected) {
        return 1;
    }
    return state.unavailable ? 2 : 0;
}

QColor VariableTreeDelegate::inkForSlot(const int slot) const
{
    switch (slot) {
    case 1:
        return mSelectedInk;
    case 2:
        return mDisabledInk;
    default:
        return mChromeInk;
    }
}

// Drawn by the tree's own ::indicator rule, itemCheckMarkStyleSheet(), so the box is the one choiceStyleSheet()
// gives a check box on a form rather than a second drawing of it
QPixmap VariableTreeDelegate::keptGlyph(const KeptState kept) const
{
    QPixmap& glyph = mKeptGlyphs[static_cast<int>(kept)];
    if (!glyph.isNull() || kept == KeptState::None || !mpTree) {
        return glyph;
    }

    QStyleOptionViewItem option;
    option.rect = QRect(0, 0, scmTreeKeptMarkSize, scmTreeKeptMarkSize);
    option.palette = mpTree->palette();
    option.direction = mpTree->layoutDirection();
    option.features = QStyleOptionViewItem::HasCheckIndicator;
    // Neither hover nor focus: one picture stands for every row, and either would light its hairline in the accent
    option.state = QStyle::State_Enabled;
    switch (kept) {
    case KeptState::All:
        option.checkState = Qt::Checked;
        option.state |= QStyle::State_On;
        break;
    case KeptState::Some:
        option.checkState = Qt::PartiallyChecked;
        option.state |= QStyle::State_NoChange;
        break;
    default:
        option.checkState = Qt::Unchecked;
        option.state |= QStyle::State_Off;
        break;
    }

    glyph = QPixmap(QSize(scmTreeKeptMarkSize, scmTreeKeptMarkSize) * mGlyphRatio);
    glyph.setDevicePixelRatio(mGlyphRatio);
    glyph.fill(Qt::transparent);
    QPainter painter(&glyph);
    mpTree->style()->drawPrimitive(QStyle::PE_IndicatorItemViewItemCheck, &option, &painter, mpTree);
    // A copy taken while a painter is still active is a copy of something mid-write
    painter.end();
    return glyph;
}

QPixmap VariableTreeDelegate::typeGlyph(const TypeMark type, const QColor& ink, const int cacheSlot) const
{
    QPixmap& glyph = mTypeGlyphs[scmTypeMarkCount * cacheSlot + static_cast<int>(type)];
    if (!glyph.isNull() || type == TypeMark::None) {
        return glyph;
    }
    glyph = tintedGlyph(uiDesign::glyphPixmap(typeGlyphFileFor(type)), ink).scaled(QSize(scmTreeMarkSize, scmTreeMarkSize) * mGlyphRatio, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    glyph.setDevicePixelRatio(mGlyphRatio);
    return glyph;
}

QPixmap VariableTreeDelegate::hiddenGlyph(const QColor& ink, const int cacheSlot) const
{
    QPixmap& glyph = mHiddenGlyphs[cacheSlot];
    if (!glyph.isNull()) {
        return glyph;
    }
    glyph = tintedGlyph(uiDesign::glyphPixmap(qsl(":/icons/editor-hidden.svg")), ink).scaled(QSize(scmTreeMarkSize, scmTreeMarkSize) * mGlyphRatio, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    glyph.setDevicePixelRatio(mGlyphRatio);
    return glyph;
}

VariableTreeDelegate::Decoration VariableTreeDelegate::decorationFor(const RowState& state, const int level, const ChevronState chevron, const bool selected) const
{
    syncGlyphRatio();

    const int inkSlot = inkSlotFor(state, selected);
    const int key = (state.known ? 1 : 0) | (static_cast<int>(state.kept) << 1) | (static_cast<int>(chevron) << 3) | (static_cast<int>(state.type) << 5) | (inkSlot << 8) | (level << 10);
    if (const auto cached = mDecorations.constFind(key); cached != mDecorations.constEnd()) {
        return cached.value();
    }
    // The box's room is left even where it is not drawn, so an unkeepable row's
    // name lines up with its siblings'
    return composeDecoration(key, level, chevron, state.known, keptGlyph(state.kept), typeGlyph(state.type, inkForSlot(inkSlot), inkSlot));
}

void VariableTreeDelegate::initStyleOption(QStyleOptionViewItem* pOption, const QModelIndex& index) const
{
    QStyledItemDelegate::initStyleOption(pOption, index);

    // The kept box is drawn in the decoration, so no room is reserved for a check indicator
    pOption->features &= ~QStyleOptionViewItem::HasCheckIndicator;

    const RowState state = stateOf(index);
    const int level = rowLevelOf(index);
    const ChevronState chevron = chevronOf(index, level);
    // The heading row keeps the icon restyleEditorTreeHeadingIcons() set, at mark
    // size so the heading is as tall as the rows it heads
    if (!state.known && level < 1 && chevron == ChevronState::None) {
        pOption->decorationSize = QSize(scmTreeMarkSize, scmTreeMarkSize);
        return;
    }

    const bool selected = pOption->state & QStyle::State_Selected;
    const Decoration decoration = decorationFor(state, level, chevron, selected);
    pOption->decorationSize = decoration.size;
    pOption->icon = decoration.icon;
    pOption->features |= QStyleOptionViewItem::HasDecoration;

    pOption->text = displayNameFor(index);

    // The tree's stylesheet inks only the chosen row
    if (!selected) {
        const QColor ink = inkForSlot(inkSlotFor(state, false));
        pOption->palette.setColor(QPalette::Text, ink);
        pOption->palette.setColor(QPalette::WindowText, ink);
    }
}

void VariableTreeDelegate::paint(QPainter* pPainter, const QStyleOptionViewItem& option, const QModelIndex& index) const
{
    if (index.column() != 0 || option.rect.isEmpty()) {
        QStyledItemDelegate::paint(pPainter, option, index);
        return;
    }

    QStyleOptionViewItem opt(option);
    initStyleOption(&opt, index);
    const QWidget* pWidget = opt.widget;
    QStyle* pStyle = pWidget ? pWidget->style() : QApplication::style();

    syncGlyphRatio();
    syncPreviewFont();

    const bool selected = opt.state & QStyle::State_Selected;
    const QColor ink = inkForSlot(inkSlotFor(stateOf(index), selected));
    const RowLayout layout = layoutOf(opt, index);
    opt.text = layout.name;

    pPainter->save();
    pStyle->drawControl(QStyle::CE_ItemViewItem, &opt, pPainter, pWidget);
    pPainter->restore();

    if (selected) {
        paintAccentBar(pPainter, opt.rect, mAccentBar);
    }

    if (layout.hidden.isEmpty() && layout.preview.isEmpty()) {
        return;
    }

    pPainter->save();
    pPainter->setClipRect(opt.rect);
    if (!layout.hidden.isEmpty()) {
        pPainter->drawPixmap(layout.hidden.topLeft(), hiddenGlyph(ink, inkSlotFor(stateOf(index), selected)));
    }
    if (!layout.preview.isEmpty()) {
        pPainter->setFont(mPreviewFont);
        pPainter->setPen(ink);
        pPainter->drawText(layout.previewRect, Qt::AlignRight | Qt::AlignVCenter, layout.preview);
    }
    pPainter->restore();
}

// Asked of the style: the tree carries a stylesheet, so QStyleSheetStyle decides a row's padding
VariableTreeDelegate::RowLayout VariableTreeDelegate::layoutOf(const QStyleOptionViewItem& option, const QModelIndex& index) const
{
    syncPreviewFont();

    RowLayout layout;
    const QWidget* pWidget = option.widget;
    QStyle* pStyle = pWidget ? pWidget->style() : QApplication::style();
    const QRect textRect = pStyle->subElementRect(QStyle::SE_ItemViewItemText, &option, pWidget);
    if (textRect.isEmpty()) {
        layout.name = option.text;
        return layout;
    }

    const QFontMetrics nameMetrics(option.font);
    const bool hidden = carriesHiddenMark(index);
    const int hiddenRoom = hidden ? scmTreeMarkSize + scmTreeDotGap : 0;
    layout.name = nameMetrics.elidedText(option.text, Qt::ElideRight, std::max(0, textRect.width() - hiddenRoom));
    layout.nameWidth = nameMetrics.horizontalAdvance(layout.name);
    if (hidden) {
        layout.hidden = QRect(textRect.left() + layout.nameWidth + scmTreeDotGap, textRect.top() + (textRect.height() - scmTreeMarkSize) / 2, scmTreeMarkSize, scmTreeMarkSize);
    }

    const QString preview = index.data(scmRole_variablePreview).toString();
    const int previewRoom = textRect.width() - layout.nameWidth - hiddenRoom - scmTreeDotGap;
    const int previewFloor = scmPreviewMinimumCharacters * std::max(1, mPreviewMetrics.horizontalAdvance(QChar('0')));
    if (preview.isEmpty() || previewRoom < previewFloor) {
        return layout;
    }
    layout.preview = mPreviewMetrics.elidedText(preview, Qt::ElideRight, previewRoom);
    layout.previewRect = QRect(textRect.right() - previewRoom + 1, textRect.top(), previewRoom, textRect.height());
    return layout;
}

QString VariableTreeDelegate::keptTooltip(const QModelIndex& index) const
{
    switch (stateOf(index).kept) {
    case KeptState::All:
        //: Tooltip on the check box at the head of a row in the editor's Variables view, where the profile keeps this variable
        return tr("Kept with the profile - click to change");
    case KeptState::Some:
        //: Tooltip on the check box at the head of a table's row in the editor's Variables view, where the profile keeps some of the table's members
        return tr("Some of this table is kept with the profile - click to keep all of it");
    case KeptState::Off:
        //: Tooltip on the check box at the head of a row in the editor's Variables view, where the profile does not keep this variable
        return tr("Not kept with the profile - click to keep it");
    case KeptState::None:
        break;
    }
    return {};
}

bool VariableTreeDelegate::helpEvent(QHelpEvent* pEvent, QAbstractItemView* pView, const QStyleOptionViewItem& option, const QModelIndex& index)
{
    if (!pEvent || pEvent->type() != QEvent::ToolTip) {
        return QStyledItemDelegate::helpEvent(pEvent, pView, option, index);
    }

    QString note;
    if (dotHitRect(option, index).contains(pEvent->pos())) {
        note = keptTooltip(index);
    } else {
        QStyleOptionViewItem rowOption(option);
        initStyleOption(&rowOption, index);
        if (layoutOf(rowOption, index).hidden.contains(pEvent->pos())) {
            //: Tooltip on the mark beside the name of a variable in the editor's Variables view that is only listed while hidden variables are being shown
            note = tr("Hidden unless hidden variables are shown");
        }
    }
    if (!note.isEmpty()) {
        QToolTip::showText(pEvent->globalPos(), utils::richText(note), pView);
        return true;
    }
    return QStyledItemDelegate::helpEvent(pEvent, pView, option, index);
}

} // namespace uiDesign

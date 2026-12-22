/***************************************************************************
 *   Copyright (C) 2026 by Jens Wegener - code@jenswegener.net             *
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


#include "AreaComboBox.h"

#include "TRoomDB.h"

#include <QApplication>
#include <QKeyEvent>
#include <QLayout>
#include <QListView>
#include <QMouseEvent>
#include <QPainter>
#include <QScreen>
#include <QScrollBar>
#include <QStyledItemDelegate>
#include <QStylePainter>

#include <algorithm>

namespace {
// Indents a row by its depth, with a branch arrow in front of an area that has others nested in it
class AreaTreeDelegate : public QStyledItemDelegate
{
public:
    explicit AreaTreeDelegate(AreaComboBox* pComboBox)
    : QStyledItemDelegate(pComboBox)
    , mpComboBox(pComboBox)
    {
    }

    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override
    {
        const int indent = index.data(AreaComboBox::scmDepthRole).toInt() * AreaComboBox::scmIndentPerLevel;
        // The selection highlight spans the whole row, as in the plain list
        QStyleOptionViewItem background = option;
        initStyleOption(&background, index);
        background.text.clear();
        background.icon = QIcon();
        QStyle* style = option.widget ? option.widget->style() : mpComboBox->style();
        style->drawControl(QStyle::CE_ItemViewItem, &background, painter, option.widget);

        if (index.data(AreaComboBox::scmHasChildrenRole).toBool()) {
            QStyleOption arrow;
            arrow.rect = QRect(option.rect.left() + indent, option.rect.top(), AreaComboBox::scmBranchWidth, option.rect.height());
            arrow.palette = option.palette;
            arrow.state = option.state;
            const bool expanded = mpComboBox->isAreaExpanded(index.data(AreaComboBox::scmAreaIdRole).toInt());
            style->drawPrimitive(expanded ? QStyle::PE_IndicatorArrowDown : QStyle::PE_IndicatorArrowRight, &arrow, painter, option.widget);
        }

        // The text on its own: a second CE_ItemViewItem would paint a background of its own over part of the row
        QStyleOptionViewItem text = option;
        initStyleOption(&text, index);
        text.rect.setLeft(option.rect.left() + indent + AreaComboBox::scmBranchWidth);
        const QRect textRect = style->subElementRect(QStyle::SE_ItemViewItemText, &text, option.widget);
        const QString shown = text.fontMetrics.elidedText(text.text, text.textElideMode, textRect.width());
        const QPalette::ColorRole role = option.state.testFlag(QStyle::State_Selected) ? QPalette::HighlightedText : QPalette::Text;
        painter->save();
        painter->setFont(text.font);
        style->drawItemText(painter, textRect, text.displayAlignment, text.palette, option.state.testFlag(QStyle::State_Enabled), shown, role);
        painter->restore();
    }

    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override
    {
        QSize size = QStyledItemDelegate::sizeHint(option, index);
        size.rwidth() += index.data(AreaComboBox::scmDepthRole).toInt() * AreaComboBox::scmIndentPerLevel + AreaComboBox::scmBranchWidth;
        return size;
    }

private:
    AreaComboBox* mpComboBox;
};
} // namespace

AreaComboBox::AreaComboBox(QWidget* parent)
: QComboBox(parent)
, mpTreeDelegate(new AreaTreeDelegate(this))
, mpFilteredView(view())
, mpFilteredViewport(view()->viewport())
{
    // Installed after QComboBox's own filters, so these see the list's clicks and keys first
    mpFilteredView->installEventFilter(this);
    mpFilteredViewport->installEventFilter(this);
    connect(this, &QComboBox::currentIndexChanged, this, &AreaComboBox::updatePathToolTip);
}

void AreaComboBox::setAreas(const TRoomDB& roomDB, const bool showDefaultArea)
{
    const QMap<int, QString>& names = roomDB.getAreaNamesMap();
    const QList<TRoomDB::AreaListEntry> entries = roomDB.areasInListOrder(showDefaultArea);
    clear();
    mRowOfArea.clear();
    mNested = std::any_of(entries.cbegin(), entries.cend(), [](const TRoomDB::AreaListEntry& entry) {
        return entry.hasChildren;
    });
    for (const TRoomDB::AreaListEntry& entry : entries) {
        const int row = count();
        addItem(names.value(entry.areaId));
        setItemData(row, entry.areaId, scmAreaIdRole);
        setItemData(row, entry.depth, scmDepthRole);
        setItemData(row, entry.parentId, scmParentIdRole);
        setItemData(row, entry.hasChildren, scmHasChildrenRole);
        mRowOfArea.insert(entry.areaId, row);
    }
    useTreeDelegate(mNested);
    updateHiddenRows();
    updatePathToolTip();
}

QString AreaComboBox::areaPath(const int row) const
{
    return areaPathNames(row).join(scmPathSeparator);
}

QStringList AreaComboBox::areaPathNames(const int row) const
{
    QStringList names{itemText(row)};
    int parentRow = rowOfArea(itemData(row, scmParentIdRole).toInt());
    // Bounded by the number of rows, so that parent ids describing a loop cannot hang it
    for (int steps = 0; parentRow >= 0 && steps < count(); ++steps) {
        names.prepend(itemText(parentRow));
        parentRow = rowOfArea(itemData(parentRow, scmParentIdRole).toInt());
    }
    return names;
}

int AreaComboBox::displayedTextWidth() const
{
    QStyleOptionComboBox option;
    initStyleOption(&option);
    // QCommonStyle's label keeps a pixel off either side of the edit field
    return style()->subControlRect(QStyle::CC_ComboBox, &option, QStyle::SC_ComboBoxEditField, this).width() - 2;
}

QString AreaComboBox::displayedText() const
{
    const int row = currentIndex();
    if (!mNested || row < 0) {
        return currentText();
    }
    // From the rows, not split from areaPath(): a name may hold the separator itself
    const QStringList names = areaPathNames(row);
    const QFontMetrics metrics = fontMetrics();
    const int available = displayedTextWidth();
    const QString path = names.join(scmPathSeparator);
    if (metrics.horizontalAdvance(path) <= available) {
        return path;
    }
    // Otherwise the name alone, after an ellipsis that says it is nested; a name too long even for that is cut at its
    // end, as its start is what tells it from the others
    const QString prefix = names.size() > 1 ? QString(QChar(0x2026)) + scmPathSeparator : QString();
    return prefix + metrics.elidedText(names.constLast(), Qt::ElideRight, std::max(0, available - metrics.horizontalAdvance(prefix)));
}

void AreaComboBox::updatePathToolTip()
{
    const int row = currentIndex();
    const bool nestedArea = mNested && row >= 0 && rowOfArea(itemData(row, scmParentIdRole).toInt()) >= 0;
    setToolTip(nestedArea ? areaPath(row) : QString());
}

void AreaComboBox::paintEvent(QPaintEvent*)
{
    QStylePainter painter(this);
    QStyleOptionComboBox option;
    initStyleOption(&option);
    painter.drawComplexControl(QStyle::CC_ComboBox, option);
    option.currentText = displayedText();
    painter.drawControl(QStyle::CE_ComboBoxLabel, option);
}

// Set on the view, as QComboBox::setItemDelegate() may delete the delegate it replaces
void AreaComboBox::useTreeDelegate(const bool tree)
{
    if (tree == (itemDelegate() == mpTreeDelegate)) {
        return;
    }
    if (tree) {
        mpStyleDelegate = itemDelegate();
        view()->setItemDelegate(mpTreeDelegate);
    } else if (mpStyleDelegate) {
        view()->setItemDelegate(mpStyleDelegate);
    }
}

void AreaComboBox::changeEvent(QEvent* event)
{
    // QComboBox picks the new style's delegate only in place of one it picked itself
    if (event->type() == QEvent::StyleChange && itemDelegate() == mpTreeDelegate) {
        useTreeDelegate(false);
        QComboBox::changeEvent(event);
        useTreeDelegate(true);
        return;
    }
    QComboBox::changeEvent(event);
}

void AreaComboBox::setAreaExpanded(const int areaId, const bool expanded)
{
    if (expanded) {
        mExpandedAreaIds.insert(areaId);
    } else {
        mExpandedAreaIds.remove(areaId);
    }
    updateHiddenRows();
    // A closed branch must not keep the list's current row out of sight
    const int current = view()->currentIndex().row();
    if (!expanded && current >= 0 && !isRowShown(current)) {
        selectRow(rowOfArea(areaId));
    }
    view()->viewport()->update();
}

bool AreaComboBox::isRowShown(const int row) const
{
    if (!mNested) {
        return true;
    }
    int parentId = itemData(row, scmParentIdRole).toInt();
    // Bounded by the number of rows, so that parent ids describing a loop cannot hang it
    for (int steps = 0; parentId && steps < count(); ++steps) {
        if (!mExpandedAreaIds.contains(parentId)) {
            return false;
        }
        const int parentRow = rowOfArea(parentId);
        if (parentRow < 0) {
            return true;
        }
        parentId = itemData(parentRow, scmParentIdRole).toInt();
    }
    return true;
}

void AreaComboBox::updateHiddenRows()
{
    auto* pView = qobject_cast<QListView*>(view());
    if (!pView) {
        return;
    }
    for (int row = 0; row < count(); ++row) {
        pView->setRowHidden(row, !isRowShown(row));
    }
    placePopup();
}

void AreaComboBox::placePopup()
{
    // Without nesting the list is QComboBox's own, as it always was
    QWidget* pContainer = view()->parentWidget();
    if (!mNested || !pContainer || !pContainer->isVisible()) {
        return;
    }
    // One rule for the height, whatever the style does on opening: macOS, for one, makes it as tall as the screen
    int shownRows = 0;
    int contentHeight = 0;
    for (int row = 0; row < count() && shownRows < scmMaxShownRows; ++row) {
        if (isRowShown(row)) {
            ++shownRows;
            contentHeight += view()->sizeHintForRow(row);
        }
    }
    const QScreen* pScreen = screen();
    const QRect box(mapToGlobal(QPoint(0, 0)), size());
    const QRect available = pScreen ? pScreen->availableGeometry() : box;
    // The frame around the rows, from margins rather than from what is laid out: some styles put scroll arrows above
    // and below the list, which come and go with the scroll position and are laid out late, so they take a row when
    // shown rather than make the height change
    const QMargins frame = pContainer->contentsMargins() + (pContainer->layout() ? pContainer->layout()->contentsMargins() : QMargins());
    const int chrome = frame.top() + frame.bottom() + view()->height() - view()->viewport()->height();
    QRect geometry(box.left(), box.bottom() + 1, std::min(popupWidthHint(), available.width()), std::min(contentHeight + chrome, available.height()));
    // At the box: below it, or above it where there is more room there
    if (geometry.bottom() > available.bottom() && box.top() - available.top() > available.bottom() - box.bottom()) {
        geometry.moveBottom(box.top() - 1);
    }
    if (geometry.bottom() > available.bottom()) {
        geometry.moveBottom(available.bottom());
    }
    if (geometry.top() < available.top()) {
        geometry.moveTop(available.top());
    }
    if (geometry.right() > available.right()) {
        geometry.moveRight(available.right());
    }
    if (geometry.left() < available.left()) {
        geometry.moveLeft(available.left());
    }
    pContainer->setGeometry(geometry);
}

void AreaComboBox::expandAncestorsOf(const int row)
{
    if (row < 0 || row >= count()) {
        return;
    }
    int parentId = itemData(row, scmParentIdRole).toInt();
    // Not stopping at an open ancestor: a branch closed above it keeps its own state, but hides it all the same
    for (int steps = 0; parentId && steps < count(); ++steps) {
        mExpandedAreaIds.insert(parentId);
        const int parentRow = rowOfArea(parentId);
        parentId = parentRow < 0 ? 0 : itemData(parentRow, scmParentIdRole).toInt();
    }
}

void AreaComboBox::selectRow(const int row)
{
    if (row < 0 || row >= count()) {
        return;
    }
    const QModelIndex index = model()->index(row, modelColumn(), rootModelIndex());
    view()->setCurrentIndex(index);
    view()->scrollTo(index);
}

int AreaComboBox::popupWidthHint() const
{
    // The delegate's own size for each row, so that whatever a style adds to a row is counted
    QStyleOptionViewItem option;
    option.initFrom(view());
    option.widget = view();
    int widest = 0;
    for (int row = 0; row < count(); ++row) {
        widest = std::max(widest, itemDelegate()->sizeHint(option, model()->index(row, modelColumn(), rootModelIndex())).width());
    }
    // The list's frame, measured where it is open, and room for a scroll bar either way
    const QWidget* pContainer = view()->parentWidget();
    const QScrollBar* pScrollBar = view()->verticalScrollBar();
    int chrome = 2 * view()->frameWidth() + pScrollBar->sizeHint().width();
    if (pContainer && pContainer->isVisible()) {
        chrome = pContainer->width() - view()->viewport()->width() + (pScrollBar->isVisible() ? 0 : pScrollBar->sizeHint().width());
    }
    return std::max(width(), widest + chrome);
}

void AreaComboBox::showPopup()
{
    mExpandedAreaIds.clear();
    expandAncestorsOf(currentIndex());
    updateHiddenRows();
    mSearch.clear();
    QComboBox::showPopup();
    // Its width is set here once, from every row, so that opening and closing branches leaves it as it is
    placePopup();
    // Only on opening, as a branch opened or closed must leave the row clicked where it is
    if (mNested) {
        view()->scrollTo(view()->currentIndex(), QAbstractItemView::PositionAtCenter);
    }
}

bool AreaComboBox::isBranchClick(const QPoint& viewportPos, int* row) const
{
    const QModelIndex index = view()->indexAt(viewportPos);
    if (!index.isValid() || !index.data(scmHasChildrenRole).toBool()) {
        return false;
    }
    const QRect rowRect = view()->visualRect(index);
    const int left = rowRect.left() + index.data(scmDepthRole).toInt() * scmIndentPerLevel;
    if (viewportPos.x() < left || viewportPos.x() >= left + scmBranchWidth) {
        return false;
    }
    *row = index.row();
    return true;
}

void AreaComboBox::searchFor(const QString& text)
{
    if (!mSearchTimer.isValid() || mSearchTimer.elapsed() > QApplication::keyboardInputInterval()) {
        mSearch.clear();
    }
    mSearchTimer.start();
    mSearch += text;
    // A name that starts with what was typed comes first, then one that has it anywhere
    int found = -1;
    for (int row = 0; row < count() && found < 0; ++row) {
        if (itemText(row).startsWith(mSearch, Qt::CaseInsensitive)) {
            found = row;
        }
    }
    for (int row = 0; row < count() && found < 0; ++row) {
        if (itemText(row).contains(mSearch, Qt::CaseInsensitive)) {
            found = row;
        }
    }
    if (found < 0) {
        return;
    }
    expandAncestorsOf(found);
    updateHiddenRows();
    selectRow(found);
    view()->viewport()->update();
}

bool AreaComboBox::handleKey(const QKeyEvent* event)
{
    const Qt::KeyboardModifiers modifiers = event->modifiers() & ~(Qt::KeypadModifier | Qt::ShiftModifier);
    if (modifiers != Qt::NoModifier) {
        return false;
    }
    const int row = view()->currentIndex().row();
    int key = event->key();
    // Right goes into a branch and left out of it, whichever way the text runs
    if (layoutDirection() == Qt::RightToLeft && (key == Qt::Key_Left || key == Qt::Key_Right)) {
        key = key == Qt::Key_Left ? Qt::Key_Right : Qt::Key_Left;
    }
    if (key == Qt::Key_Right) {
        if (row >= 0 && itemData(row, scmHasChildrenRole).toBool()) {
            const int areaId = itemData(row, scmAreaIdRole).toInt();
            if (!isAreaExpanded(areaId)) {
                setAreaExpanded(areaId, true);
            } else if (row + 1 < count()) {
                // The first child, as the list is in tree order
                selectRow(row + 1);
            }
        }
        return true;
    }
    if (key == Qt::Key_Left) {
        if (row < 0) {
            return true;
        }
        const int areaId = itemData(row, scmAreaIdRole).toInt();
        if (itemData(row, scmHasChildrenRole).toBool() && isAreaExpanded(areaId)) {
            setAreaExpanded(areaId, false);
        } else if (const int parentRow = rowOfArea(itemData(row, scmParentIdRole).toInt()); parentRow >= 0) {
            selectRow(parentRow);
        }
        return true;
    }
    if (key == Qt::Key_Backspace) {
        if (!mSearch.isEmpty()) {
            mSearch.chop(1);
            mSearchTimer.start();
        }
        return true;
    }
    const QString text = event->text();
    // A space belongs to a name only once a search is running; before that, it is the list's to pick the row
    const bool searching = !mSearch.isEmpty() && mSearchTimer.isValid() && mSearchTimer.elapsed() <= QApplication::keyboardInputInterval();
    if (!text.isEmpty() && text.at(0).isPrint() && (searching || !text.at(0).isSpace())) {
        searchFor(text);
        return true;
    }
    return false;
}

bool AreaComboBox::eventFilter(QObject* watched, QEvent* event)
{
    // A map that nests nothing keeps the plain list's behaviour in full
    if (mNested && watched == mpFilteredViewport) {
        const auto type = event->type();
        if (type == QEvent::MouseButtonPress || type == QEvent::MouseButtonRelease || type == QEvent::MouseButtonDblClick) {
            int row = -1;
            // Ahead of the list, which would otherwise take the click as picking the area
            if (isBranchClick(static_cast<QMouseEvent*>(event)->position().toPoint(), &row)) {
                if (type == QEvent::MouseButtonRelease) {
                    const int areaId = itemData(row, scmAreaIdRole).toInt();
                    setAreaExpanded(areaId, !isAreaExpanded(areaId));
                }
                return true;
            }
        }
    } else if (mNested && watched == mpFilteredView && event->type() == QEvent::KeyPress) {
        if (handleKey(static_cast<QKeyEvent*>(event))) {
            return true;
        }
    }
    return QComboBox::eventFilter(watched, event);
}

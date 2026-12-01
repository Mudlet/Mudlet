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
#include <QListView>
#include <QMouseEvent>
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
        if (!mpComboBox->isNested()) {
            QStyledItemDelegate::paint(painter, option, index);
            return;
        }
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

        QStyleOptionViewItem text = option;
        text.rect.setLeft(option.rect.left() + indent + AreaComboBox::scmBranchWidth);
        initStyleOption(&text, index);
        text.backgroundBrush = Qt::NoBrush;
        text.state &= ~QStyle::State_Selected;
        if (option.state.testFlag(QStyle::State_Selected)) {
            text.palette.setColor(QPalette::Text, option.palette.color(QPalette::HighlightedText));
        }
        style->drawControl(QStyle::CE_ItemViewItem, &text, painter, option.widget);
    }

    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override
    {
        QSize size = QStyledItemDelegate::sizeHint(option, index);
        if (mpComboBox->isNested()) {
            size.rwidth() += index.data(AreaComboBox::scmDepthRole).toInt() * AreaComboBox::scmIndentPerLevel + AreaComboBox::scmBranchWidth;
        }
        return size;
    }

private:
    AreaComboBox* mpComboBox;
};
} // namespace

AreaComboBox::AreaComboBox(QWidget* parent)
: QComboBox(parent)
{
    setItemDelegate(new AreaTreeDelegate(this));
    // Installed after QComboBox's own filters, so these see the list's clicks and keys first
    view()->installEventFilter(this);
    view()->viewport()->installEventFilter(this);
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
    QStringList names = areaPathNames(row);
    const QFontMetrics metrics = fontMetrics();
    const int available = displayedTextWidth();
    QString text = names.join(scmPathSeparator);
    while (metrics.horizontalAdvance(text) > available && names.size() > 1) {
        names.removeFirst();
        text = QString(QChar(0x2026)) + scmPathSeparator + names.join(scmPathSeparator);
    }
    if (metrics.horizontalAdvance(text) > available) {
        text = metrics.elidedText(names.constLast(), Qt::ElideLeft, available);
    }
    return text;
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
    fitPopupHeight();
}

void AreaComboBox::fitPopupHeight()
{
    // QComboBox sizes its list only when it opens, so rows a branch brings into sight would stay behind the scroller
    QWidget* pContainer = view()->parentWidget();
    if (!mNested || !pContainer || !pContainer->isVisible()) {
        return;
    }
    int shownRows = 0;
    int contentHeight = 0;
    for (int row = 0; row < count() && shownRows < maxVisibleItems(); ++row) {
        if (isRowShown(row)) {
            ++shownRows;
            contentHeight += view()->sizeHintForRow(row);
        }
    }
    const int chrome = pContainer->height() - view()->viewport()->height();
    QRect geometry = pContainer->geometry();
    const QScreen* pScreen = pContainer->screen();
    const QRect available = pScreen ? pScreen->availableGeometry() : geometry;
    const int newHeight = std::min(contentHeight + chrome, available.height());
    if (newHeight == geometry.height()) {
        return;
    }
    // A list that opened above the box grows upwards, so that it stays attached to it
    const bool opensUpwards = geometry.center().y() < mapToGlobal(rect().center()).y();
    if (opensUpwards) {
        geometry.setTop(geometry.bottom() - newHeight + 1);
    } else {
        geometry.setHeight(newHeight);
    }
    if (geometry.bottom() > available.bottom()) {
        geometry.moveBottom(available.bottom());
    }
    if (geometry.top() < available.top()) {
        geometry.moveTop(available.top());
    }
    pContainer->setGeometry(geometry);
    view()->scrollTo(view()->currentIndex());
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
    const QFontMetrics metrics = view()->fontMetrics();
    int widest = 0;
    for (int row = 0; row < count(); ++row) {
        int rowWidth = metrics.horizontalAdvance(itemText(row));
        if (mNested) {
            rowWidth += itemData(row, scmDepthRole).toInt() * scmIndentPerLevel + scmBranchWidth;
        }
        widest = std::max(widest, rowWidth);
    }
    // The item's own text margins, the frame around the list, and room for a scroll bar
    const int textMargins = 2 * (style()->pixelMetric(QStyle::PM_FocusFrameHMargin, nullptr, view()) + 1) + 8;
    const int frame = 2 * view()->frameWidth();
    const int scrollBar = view()->verticalScrollBar()->sizeHint().width();
    return std::max(width(), widest + textMargins + frame + scrollBar);
}

void AreaComboBox::showPopup()
{
    mExpandedAreaIds.clear();
    expandAncestorsOf(currentIndex());
    updateHiddenRows();
    mSearch.clear();
    QComboBox::showPopup();

    // Wider than the box if the names need it, to the right as far as the screen goes; set once, so that opening
    // and closing branches leaves it as it is
    QWidget* pContainer = view()->parentWidget();
    if (!pContainer) {
        return;
    }
    const int wanted = popupWidthHint();
    if (wanted <= pContainer->width()) {
        return;
    }
    QRect geometry = pContainer->geometry();
    const QScreen* pScreen = pContainer->screen();
    const QRect available = pScreen ? pScreen->availableGeometry() : geometry;
    const int newWidth = std::min(wanted, available.width());
    if (geometry.left() + newWidth - 1 > available.right()) {
        geometry.moveLeft(std::max(available.left(), available.right() - newWidth + 1));
    }
    geometry.setWidth(newWidth);
    pContainer->setGeometry(geometry);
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
    if (mNested && watched == view()->viewport()) {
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
    } else if (mNested && watched == view() && event->type() == QEvent::KeyPress) {
        if (handleKey(static_cast<QKeyEvent*>(event))) {
            return true;
        }
    }
    return QComboBox::eventFilter(watched, event);
}

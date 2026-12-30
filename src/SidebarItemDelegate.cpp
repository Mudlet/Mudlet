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

#include "SidebarItemDelegate.h"

#include "uiDesign.h"
#include "utils.h"

#include <QApplication>
#include <QFontMetrics>
#include <QListWidget>
#include <QPainter>
#include <QPen>
#include <QStyle>
#include <QStyleOptionViewItem>

namespace uiDesign {

SidebarItemDelegate::SidebarItemDelegate(QListWidget* pList)
: QStyledItemDelegate(pList)
, mpList(pList)
{
}

void SidebarItemDelegate::initStyleOption(QStyleOptionViewItem* pOption, const QModelIndex& index) const
{
    QStyledItemDelegate::initStyleOption(pOption, index);
    // Not in the sheet: a stylesheet font on ::item never reaches the painter.
    // sidebarRowWidth() measures every row in this bold.
    if (pOption->state & QStyle::State_Selected) {
        pOption->font.setBold(true);
        pOption->fontMetrics = QFontMetrics(pOption->font);
    }
    if (!mpList->property(scmProp_rail).toBool()) {
        return;
    }
    pOption->text.clear();
    pOption->features &= ~QStyleOptionViewItem::HasDisplay;
    pOption->decorationAlignment = Qt::AlignCenter;
}

void SidebarItemDelegate::paint(QPainter* pPainter, const QStyleOptionViewItem& option, const QModelIndex& index) const
{
    QStyledItemDelegate::paint(pPainter, option, index);
    const int count = index.data(scmRole_sidebarBadgeCount).toInt();
    if (count <= 0) {
        return;
    }

    QStyleOptionViewItem itemOption(option);
    initStyleOption(&itemOption, index);
    const QWidget* pWidget = itemOption.widget;
    QStyle* pStyle = pWidget ? pWidget->style() : QApplication::style();
    const QRect iconRect = pStyle->subElementRect(QStyle::SE_ItemViewItemDecoration, &itemOption, pWidget);

    QFont font = itemOption.font;
    font.setBold(true);
    font.setPointSizeF(std::max(6.0, font.pointSizeF() * 0.75));
    const QFontMetrics metrics(font);
    const QString text = count > 99 ? qsl("99+") : QString::number(count);
    const int height = metrics.height();
    const int width = std::max(height, metrics.horizontalAdvance(text) + height / 2);
    QRect badge(0, 0, width, height);
    badge.moveCenter(QPoint(iconRect.right(), iconRect.top() + height / 4));
    badge.moveRight(std::min(badge.right(), itemOption.rect.right()));
    badge.moveTop(std::max(badge.top(), itemOption.rect.top()));

    const ThemeTokens tokens = themeTokens();
    const QColor fill = stateColor(scmStateHue_error, tokens.darkPage);
    pPainter->save();
    pPainter->setRenderHint(QPainter::Antialiasing);
    // Ringed in the page's colour, as it sits on the icon's own red
    pPainter->setPen(QPen(tokens.page, 1.5));
    pPainter->setBrush(fill);
    pPainter->drawRoundedRect(badge, height / 2.0, height / 2.0);
    pPainter->setFont(font);
    pPainter->setPen(readableOn(fill, tokens.page, tokens.text, scmTextMinimumRatio));
    pPainter->drawText(badge, Qt::AlignCenter, text);
    pPainter->restore();
}

} // namespace uiDesign

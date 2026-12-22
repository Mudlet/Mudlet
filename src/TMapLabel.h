#ifndef MUDLET_TMAPLABEL_H
#define MUDLET_TMAPLABEL_H

/***************************************************************************
 *   Copyright (C) 2008-2013 by Heiko Koehn - KoehnHeiko@googlemail.com    *
 *   Copyright (C) 2014 by Ahmed Charles - acharles@outlook.com            *
 *   Copyright (C) 2014-2016, 2018-2022 by Stephen Lyons - slysven1@pm.me  *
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


#include <QtGlobal>
#include <QColor>
#include <QFont>
#include <QPixmap>
#include <QSizeF>
#include <QVector3D>


class TMapLabel
{
public:
    QByteArray base64EncodePixmap() const;
    // svg rendered to a transparent pixmap of pixelSize, or a null pixmap for a document the renderer refuses
    static QPixmap renderSvg(const QByteArray& svg, const QSize& pixelSize);
    // Whether the document names no file: one in a map from elsewhere could have any file opened, and one linked to by
    // a relative path is found only when the document is read by its own path. A gzipped one is not looked into.
    static bool standsAlone(const QByteArray& svg);

    QVector3D pos;
    QSizeF size;
    QSizeF clickSize;
    QString text;
    QColor fgColor = QColorConstants::Black;
    QColor bgColor = QColorConstants::Black;
    QColor outlineColor = QColorConstants::Black;
    QFont font;
    QPixmap pix;
    // An SVG document the label is drawn from at every size; pix is then its rendering at the size it was made
    QByteArray svg;
    bool highlight = false;
    bool showOnTop = false;
    bool noScaling = false;
    bool temporary = false;
};

#endif // MUDLET_TMAPLABEL_H

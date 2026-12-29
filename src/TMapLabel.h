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
#include <QImage>
#include <QPointer>
#include <QVector3D>

#include <memory>
#include <optional>

class TLuaInterpreter;
class TMapLabel;

// What a script gave a label to answer the mouse with. Held in memory only, shared by the label's copies, and its
// functions are let go with the last of them.
class TMapLabelScript
{
public:
    explicit TMapLabelScript(TLuaInterpreter* lua);
    ~TMapLabelScript();
    TMapLabelScript(const TMapLabelScript&) = delete;
    TMapLabelScript& operator=(const TMapLabelScript&) = delete;

    // Takes func, a Lua registry reference or 0, in place of what slot held
    void setFunction(int& slot, int func);
    bool takesClicks() const { return click || doubleClick; }
    bool answersHover() const { return takesClicks() || onEnter || onLeave || !toolTip.isEmpty() || cursor || hasHoverPicture(); }
    bool hasHoverPicture() const { return !hoverSvg.isEmpty() || !hoverPix.isNull(); }
    // Whether the label is drawn at this point of it, given as a fraction of its size. One with text is all over.
    bool drawnAt(const TMapLabel& label, const QPointF& fraction);

    int click = 0;
    int doubleClick = 0;
    int onEnter = 0;
    int onLeave = 0;
    QString toolTip;
    std::optional<Qt::CursorShape> cursor;
    // An addMapMenu() menu that a right click opens
    QString menu;
    // Drawn in place of the label's picture while the pointer is over it
    QByteArray hoverSvg;
    QPixmap hoverPix;

private:
    QPointer<TLuaInterpreter> mpLua;
    // The label's hitImage(), kept as making it on every mouse move costs as much as drawing the label
    QImage mHitImage;
    qint64 mHitImageKey = 0;
};

class TMapLabel
{
public:
    QByteArray base64EncodePixmap() const;
    // svg rendered to a transparent pixmap of pixelSize, or a null pixmap for a document the renderer refuses
    static QPixmap renderSvg(const QByteArray& svg, const QSize& pixelSize);
    // Whether the document names no file: one in a map from elsewhere could have any file opened, and one linked to by
    // a relative path is found only when the document is read by its own path. A gzipped one is not looked into.
    static bool standsAlone(const QByteArray& svg);
    // Whether the document is bounded in what it takes to draw. One of a few lines can take minutes, and a map from
    // elsewhere can hold it.
    static bool drawsQuickly(const QByteArray& svg);
    // Whether a label may be drawn from the document. One that may not is shown by its picture.
    static bool usableSvg(const QByteArray& svg);
    // Tells the saved picture from another label's, also after a save and a load
    QString pictureFingerprint() const;
    // The picture to look a click up in, fine enough also for an SVG that was made small
    QImage hitImage() const;
    static bool isDrawnAt(const QImage& hitImage, const QPointF& fraction);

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
    // A script's name for the label, unique within its area, which outlives the id being reused
    QString name;
    bool highlight = false;
    bool showOnTop = false;
    bool noScaling = false;
    bool temporary = false;
    std::shared_ptr<TMapLabelScript> script;
};

#endif // MUDLET_TMAPLABEL_H

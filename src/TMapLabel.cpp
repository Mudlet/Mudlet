/***************************************************************************
 *   Copyright (C) 2008-2013 by Heiko Koehn - KoehnHeiko@googlemail.com    *
 *   Copyright (C) 2014-2017 by Ahmed Charles - acharles@outlook.com       *
 *   Copyright (C) 2014-2020 by Stephen Lyons - slysven1@pm.me             *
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


#include "TMapLabel.h"

#include "TLuaInterpreter.h"
#include "utils.h"

#include <QBuffer>
#include <QDebug>
#include <QPainter>
#include <QImageReader>
#include <QSvgRenderer>
#include <QXmlStreamReader>

TMapLabelScript::TMapLabelScript(TLuaInterpreter* lua)
: mpLua(lua)
{
}

TMapLabelScript::~TMapLabelScript()
{
    for (int* slot : {&click, &doubleClick, &onEnter, &onLeave}) {
        setFunction(*slot, 0);
    }
}

void TMapLabelScript::setFunction(int& slot, const int func)
{
    if (slot && slot != func && mpLua) {
        mpLua->freeLuaRegistryIndex(slot);
    }
    slot = func;
}

bool TMapLabelScript::drawnAt(const TMapLabel& label, const QPointF& fraction)
{
    if (label.pix.isNull() || !label.text.isEmpty()) {
        return true;
    }
    if (mHitImageKey != label.pix.cacheKey()) {
        mHitImage = label.hitImage();
        mHitImageKey = label.pix.cacheKey();
    }
    return TMapLabel::isDrawnAt(mHitImage, fraction);
}

QPixmap TMapLabel::renderSvg(const QByteArray& svg, const QSize& pixelSize)
{
    QSvgRenderer renderer(svg);
    if (!renderer.isValid() || pixelSize.isEmpty()) {
        return {};
    }
    QPixmap pixmap(pixelSize);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    renderer.render(&painter, QRectF(QPointF(), QSizeF(pixelSize)));
    return pixmap;
}

// An embedded picture counts only as a raster image, since an embedded SVG could name a file in turn
static bool isEmbeddedImage(const QString& href)
{
    const qsizetype start = href.lastIndexOf(QLatin1String("base64,"));
    if (!href.startsWith(QLatin1String("data:")) || start < 0) {
        return false;
    }
    QByteArray data = QByteArray::fromBase64(href.mid(start + 7).toLatin1());
    QBuffer buffer(&data);
    buffer.open(QIODevice::ReadOnly);
    const QByteArray format = QImageReader::imageFormat(&buffer);
    return !format.isEmpty() && !format.startsWith("svg");
}

bool TMapLabel::standsAlone(const QByteArray& svg)
{
    // Read as the renderer reads it, so that entities and encodings hide nothing
    QXmlStreamReader reader(svg);
    reader.setNamespaceProcessing(false);
    while (!reader.atEnd()) {
        const QXmlStreamReader::TokenType token = reader.readNext();
        // The renderer opens the file a stylesheet instruction names
        if (token == QXmlStreamReader::ProcessingInstruction && reader.processingInstructionTarget() == QLatin1String("xml-stylesheet")) {
            return false;
        }
        if (token != QXmlStreamReader::StartElement || reader.name() == QLatin1String("a")) {
            continue;
        }
        for (const QXmlStreamAttribute& attribute : reader.attributes()) {
            if (attribute.qualifiedName().endsWith(QLatin1String("href"), Qt::CaseInsensitive)) {
                const QString href = attribute.value().toString();
                if (!href.startsWith(QLatin1Char('#')) && !isEmbeddedImage(href)) {
                    return false;
                }
            }
        }
    }
    return !reader.hasError();
}

QImage TMapLabel::hitImage() const
{
    constexpr int fineSide = 512;
    const QSizeF shape(qAbs(size.width()), qAbs(size.height()));
    if (!svg.isEmpty() && !shape.isEmpty() && qMax(pix.width(), pix.height()) < fineSide) {
        const QSize fine = shape.scaled(fineSide, fineSide, Qt::KeepAspectRatio).toSize().expandedTo(QSize(16, 16));
        if (const QPixmap picture = renderSvg(svg, fine); !picture.isNull()) {
            return picture.toImage();
        }
    }
    return pix.toImage();
}

bool TMapLabel::isDrawnAt(const QImage& hitImage, const QPointF& fraction)
{
    const QPoint pixel(qBound(0, static_cast<int>(fraction.x() * hitImage.width()), hitImage.width() - 1), qBound(0, static_cast<int>(fraction.y() * hitImage.height()), hitImage.height() - 1));
    return qAlpha(hitImage.pixel(pixel)) > 0;
}

QByteArray TMapLabel::base64EncodePixmap() const
{
    QBuffer buffer;
    if (!buffer.open(QIODevice::WriteOnly)) {
        qWarning() << "TMapLabel::base64EncodePixmap() ERROR: failed to open buffer for writing";
        return {};
    }
    pix.save(&buffer, "PNG");
    return buffer.data().toBase64();
}

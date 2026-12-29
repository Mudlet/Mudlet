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
#include <QCryptographicHash>
#include <QDebug>
#include <QHash>
#include <QPainter>
#include <QImageReader>
#include <QRegularExpression>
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

namespace {

// How much an SVG document gives the renderer to do, by the length of its markup, that which <use> repeats counted anew
// each time
class SvgWork
{
public:
    void open(const QXmlStreamReader& reader)
    {
        Element element;
        // An element is work however short it is
        element.length = 64;
        for (const QXmlStreamAttribute& attribute : reader.attributes()) {
            const QStringView value = attribute.value().trimmed();
            // What an embedded picture takes goes by its pixels, and a few hundred bytes can hold millions
            element.length += value.startsWith(QLatin1StringView("data:")) ? 16 * 1024 : attribute.value().size();
            // Qt has its own order of precedence for more than one of these, so all count
            if (attribute.name().compare(QLatin1StringView("id"), Qt::CaseInsensitive) == 0) {
                mElementsById[value.toString()].append(mElements.size());
            } else if (attribute.qualifiedName().endsWith(QLatin1StringView("href"), Qt::CaseInsensitive) && value.startsWith(QLatin1Char('#'))) {
                element.repeated.append(value.mid(1).trimmed().toString());
            }
        }
        mOpen.append(mElements.size());
        mTotalDepth += mOpen.size();
        mElements.append(element);
    }
    void addText(const qint64 length)
    {
        if (!mOpen.isEmpty()) {
            mElements[mOpen.last()].length += length;
        }
    }
    void addStyle(const qint64 length) { mStyleLength += length; }
    void close() { mElements[mOpen.takeLast()].end = mElements.size(); }

    bool withinLimit()
    {
        // Each rule of a stylesheet is tried on each element, and can be on all that are around it
        constexpr qint64 styleLimit = 20 * 1000 * 1000;
        return !mElements.isEmpty() && mStyleLength * mTotalDepth <= styleLimit && lengthFrom(0, 0) <= scmLimit;
    }

private:
    static constexpr qint64 scmLimit = 256 * 1024;

    struct Element
    {
        qint64 length = 0;
        // Past its last descendant
        qsizetype end = 0;
        QStringList repeated;
    };

    // Past the limit a length is only known to be past it
    qint64 lengthFrom(const qsizetype start, const int depth)
    {
        qint64 total = 0;
        for (qsizetype i = start; i < mElements.at(start).end && total <= scmLimit; ++i) {
            total += mElements.at(i).length;
            for (const QString& id : mElements.at(i).repeated) {
                total += lengthOf(id, depth + 1);
            }
        }
        return total;
    }
    qint64 lengthOf(const QString& id, const int depth)
    {
        // Also ends one that repeats itself
        constexpr int deepest = 50;
        if (depth > deepest) {
            return scmLimit + 1;
        }
        if (const auto known = mLengths.constFind(id); known != mLengths.cend()) {
            return *known;
        }
        qint64 total = 0;
        for (const qsizetype start : mElementsById.value(id)) {
            total += lengthFrom(start, depth);
        }
        mLengths.insert(id, total);
        return total;
    }

    QList<Element> mElements;
    QList<qsizetype> mOpen;
    qint64 mTotalDepth = 0;
    qint64 mStyleLength = 0;
    QHash<QString, QList<qsizetype>> mElementsById;
    QHash<QString, qint64> mLengths;
};

} // namespace

bool TMapLabel::drawsQuickly(const QByteArray& svg)
{
    // A line of any length can be cut into as many dashes as its author likes. Drawing programs write "none" on every
    // shape. A backslash can spell the property's name in CSS without it being readable here.
    static const QRegularExpression dashed(qsl(R"(\\|dasharray(?!\s*:\s*none\s*(?:[;!}]|$)))"), QRegularExpression::CaseInsensitiveOption);
    auto dashes = [](const QStringView text) {
        return dashed.matchView(text).hasMatch();
    };
    SvgWork work;
    bool stylesheet = false;
    QXmlStreamReader reader(svg);
    reader.setNamespaceProcessing(false);
    while (!reader.atEnd()) {
        switch (reader.readNext()) {
        case QXmlStreamReader::StartElement:
            // Each of these draws a picture of its own, up to as large as the label and larger, for every shape it is on
            for (const QLatin1StringView slow : {QLatin1StringView("filter"), QLatin1StringView("mask"), QLatin1StringView("pattern"), QLatin1StringView("marker")}) {
                if (reader.name().compare(slow, Qt::CaseInsensitive) == 0) {
                    return false;
                }
            }
            for (const QXmlStreamAttribute& attribute : reader.attributes()) {
                const bool ownDashes = attribute.name() == QLatin1StringView("stroke-dasharray") && attribute.value().trimmed() != QLatin1StringView("none");
                if (ownDashes || dashes(attribute.value())) {
                    return false;
                }
            }
            work.open(reader);
            stylesheet = reader.name().compare(QLatin1StringView("style"), Qt::CaseInsensitive) == 0;
            break;
        case QXmlStreamReader::Characters:
            if (dashes(reader.text())) {
                return false;
            }
            work.addText(reader.text().size());
            if (stylesheet) {
                work.addStyle(reader.text().size());
            }
            break;
        case QXmlStreamReader::EndElement:
            work.close();
            stylesheet = false;
            break;
        default:
            break;
        }
    }
    return !reader.hasError() && work.withinLimit();
}

bool TMapLabel::usableSvg(const QByteArray& svg)
{
    // The renderer opens the files a document names and measures all it draws, so it comes last
    return standsAlone(svg) && drawsQuickly(svg) && QSvgRenderer(svg).isValid();
}

QString TMapLabel::pictureFingerprint() const
{
    // The pixels, as the format they are held in differs between a picture made here and one loaded
    const QImage image = pix.toImage().convertToFormat(QImage::Format_ARGB32);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    hash.addData(QByteArray::number(image.width()) + 'x' + QByteArray::number(image.height()));
    for (int y = 0; y < image.height(); ++y) {
        hash.addData(QByteArrayView(image.constScanLine(y), image.width() * qsizetype(sizeof(QRgb))));
    }
    return QString::fromLatin1(hash.result().toHex());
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

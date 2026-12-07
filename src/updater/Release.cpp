/***************************************************************************
 *   Copyright (C) 2017 by Philipp Medien - hello@dblsqd.com               *
 *   Copyright (C) 2026 by Vadim Peretokin - vperetokin@gmail.com          *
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

#include "Release.h"

#include "SemVer.h"

#include "../utils.h"

#include <QDebug>
#include <QJsonArray>
#include <QJsonObject>
#include <QRegularExpression>
#include <QTextDocument>

namespace dblsqd {

/*!
 * \class Release
 * \brief This class is used to represent information about a single Release
 * from a Feed.
 */

/*!
 * \brief Constructs a new Release from a GitHub Releases API JSON object.
 */
Release::Release(const QJsonObject& releaseInfo, const QString& os, const QString& arch)
{
    const QString tagName = releaseInfo.value(qsl("tag_name")).toString();
    if (tagName.isEmpty()) {
        qWarning() << "Release missing tag_name field";
    }
    mVersion = tagName.startsWith(qsl("Mudlet-")) ? tagName.mid(7) : tagName;

    mDate = QDateTime::fromString(releaseInfo.value(qsl("published_at")).toString(), Qt::ISODate);
    if (!mDate.isValid()) {
        qWarning() << "Release" << mVersion << "has invalid or missing published_at date";
    }

    const QString body = releaseInfo.value(qsl("body")).toString();
    if (!body.isEmpty()) {
        mChangelog = body;
    }

    const QJsonArray assets = releaseInfo.value(qsl("assets")).toArray();
    const QString assetPattern = buildAssetPattern(os, arch);

    for (const auto& assetVal : assets) {
        const QJsonObject asset = assetVal.toObject();
        const QString name = asset.value(qsl("name")).toString();

        if (name == qsl("SHA256SUMS.txt")) {
            mChecksumsUrl = QUrl(asset.value(qsl("browser_download_url")).toString());
            continue;
        }

        if (mDownloadUrl.isEmpty() && !assetPattern.isEmpty() && name.contains(assetPattern, Qt::CaseInsensitive)) {
            mDownloadUrl = QUrl(asset.value(qsl("browser_download_url")).toString());
            mDownloadSize = static_cast<qint64>(asset.value(qsl("size")).toDouble());
        }
    }

    if (mDownloadUrl.isEmpty() && !mVersion.isEmpty() && !os.isEmpty()) {
        qWarning() << "No matching asset found for" << os << arch << "in release" << mVersion;
    }
}

/*!
 * \brief Constructs a new Release from a version string and a date.
 *
 * This method is useful when constructing a "virtual" Release for comparing
 * it with Releases retrieved from a Feed.
 */
Release::Release(const QString& version, const QDateTime& date)
: mVersion(version)
, mDate(date)
{
}

bool operator<(const Release& one, const Release& other)
{
    SemVer v1(one.mVersion);
    SemVer v2(other.mVersion);

    // Both valid SemVer: use semantic version comparison
    if (v1.isValid() && v2.isValid()) {
        return (v1 < v2);
    }

    // Mixed validity: valid SemVer sorts after invalid to ensure total ordering
    // (required by std::sort's strict weak ordering contract)
    if (v1.isValid() != v2.isValid()) {
        return v2.isValid();
    }

    // Both invalid SemVer (e.g. PTB releases): fall back to date comparison
    return (one.mDate < other.mDate);
}

bool operator==(const Release& one, const Release& other)
{
    SemVer v1(one.mVersion);
    SemVer v2(other.mVersion);

    if (v1.isValid() && v2.isValid()) {
        return v1 == v2;
    }

    return one.mVersion.compare(other.mVersion, Qt::CaseInsensitive) == 0;
}

bool operator<=(const Release& one, const Release& other)
{
    return one == other || one < other;
}

QString Release::getVersion() const
{
    return mVersion;
}

QString Release::getChangelog() const
{
    return mChangelog;
}

void Release::renderChangelog(QTextDocument* document, QString markdown)
{
    static const QRegularExpression summaryTag(qsl("<details>\\s*<summary>(.*?)</summary>"));
    static const QRegularExpression videoTag(qsl("<video\\b[^>]*>\\s*</video>"));
    markdown.replace(summaryTag, qsl("#### \\1"));
    markdown.remove(qsl("</details>"));
    markdown.remove(videoTag);
    // Notes name things like <DC2> or <map> as plain text; read as HTML, such a tag never closes and hides every note after it
    document->setMarkdown(markdown, QTextDocument::MarkdownFeatures(QTextDocument::MarkdownDialectGitHub) | QTextDocument::MarkdownNoHTML);
}

QDateTime Release::getDate() const
{
    return mDate;
}

QUrl Release::getDownloadUrl() const
{
    return mDownloadUrl;
}

QString Release::getDownloadSHA256() const
{
    return mDownloadSHA256;
}

void Release::setDownloadSHA256(const QString& sha256)
{
    mDownloadSHA256 = sha256;
}

qint64 Release::getDownloadSize() const
{
    return mDownloadSize;
}

QUrl Release::getChecksumsUrl() const
{
    return mChecksumsUrl;
}

/*!
 * \brief Returns the GitHub ref for a Mudlet version string.
 *
 * Development and PTB versions embed a short commit SHA as the last
 * hyphen-separated token; that SHA is returned directly. Otherwise the
 * version maps to a release tag name.
 */
QString Release::gitHubRef(const QString& version)
{
    const int lastHyphen = version.lastIndexOf(QLatin1Char('-'));
    if (lastHyphen != -1) {
        static const QRegularExpression shaRx(qsl("^[0-9a-f]{7,40}$"));
        const QString sha = version.mid(lastHyphen + 1);
        if (shaRx.match(sha).hasMatch()) {
            return sha;
        }
    }
    return qsl("Mudlet-") + version;
}

QString Release::buildAssetPattern(const QString& os, const QString& arch)
{
    if (os == qsl("linux")) {
        return qsl("-linux-x64.AppImage.tar");
    } else if (os == qsl("win")) {
        return qsl("-windows-64");
    } else if (os == qsl("mac")) {
        if (arch == qsl("arm64") || arch == qsl("aarch64")) {
            return qsl("-arm64.dmg");
        }
        return qsl("-x86_64.dmg");
    }
    if (!os.isEmpty()) {
        qWarning() << "No asset pattern defined for OS:" << os << "arch:" << arch;
    }
    return QString();
}

} // namespace dblsqd

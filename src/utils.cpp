/***************************************************************************
 *   Copyright (C) 2013-2026 by Stephen Lyons - slysven@virginmedia.com    *
 *   Copyright (C) 2016-2018 by Ian Adkins - ieadkins@gmail.com            *
 *   Copyright (C) 2011-2021 by Vadim Peretokin - vperetokin@gmail.com     *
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

#include "utils.h"

#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>

#include <zip.h>

// We are now using code that won't work with really old versions of libzip;
// some of the error handling was improved in 1.0 . Unfortunately libzip 1.7.0
// (and one or two other recent versions) forgot to include the version defines
// and thus broke a test depending on them:
#if defined(LIBZIP_VERSION_MAJOR) && (LIBZIP_VERSION_MAJOR < 1)
#error Mudlet requires a version of libzip of at least 1.0
#endif

bool utils::unzip(const QString& archivePath, const QString& destination, const QDir& tmpDir)
{
    int err = 0;
    //from: https://gist.github.com/mobius/1759816
    struct zip_stat zs;
    struct zip_file* zf;
    zip_uint64_t bytesRead = 0;
    zip* archive = zip_open(archivePath.toUtf8().constData(), 0, &err);
    if (!archive) {
        zip_error_t error;
        zip_error_init_with_code(&error, err);
        qWarning().noquote().nospace() << "utils::unzip(\"" << archivePath << "\", \"" << destination << "\", \"" << tmpDir.absolutePath() << "\") WARNING - failed to unzip file, error: \""
                                       << zip_error_strerror(&error) << "\"";
        zip_error_fini(&error);
        return false;
    }

    // An entry such as "../x" would otherwise be written outside the destination ("Zip Slip"). Each entry
    // is written to exactly the cleaned path checked here, so a name the check and the filesystem split
    // differently ("a\b/../../x" on Linux) can't slip through.
    const QString root = QDir(destination).absolutePath();
    // absolutePath() keeps the trailing separator of a filesystem root ("/", "C:/")
    const QString rootWithSeparator = root.endsWith(QLatin1Char('/')) ? root : root + QLatin1Char('/');
    // Resolved on first need: the destination may not exist until the folders are made
    QString resolvedRootWithSeparator;
    auto targetInsideDestination = [&root, &rootWithSeparator, &resolvedRootWithSeparator](const QString& entryInArchive) -> QString {
        const QString target = QDir::cleanPath(rootWithSeparator + entryInArchive);
        // A file can't take the place of the destination itself ("sub/..")
        if (target == root ? !entryInArchive.endsWith(QLatin1Char('/')) : !target.startsWith(rootWithSeparator)) {
            return {};
        }
        // A symbolic link already in the destination would carry the write out of it, so what exists
        // of the target must resolve inside the destination too
        QFileInfo existing(target);
        while (existing.filePath() != root && !existing.exists() && !existing.isSymLink()) {
            existing = QFileInfo(existing.path());
        }
        if (existing.filePath() == root && !existing.exists()) {
            return target;
        }
        if (resolvedRootWithSeparator.isEmpty()) {
            const QString resolvedRoot = QFileInfo(root).canonicalFilePath();
            if (resolvedRoot.isEmpty()) {
                return {};
            }
            resolvedRootWithSeparator = resolvedRoot.endsWith(QLatin1Char('/')) ? resolvedRoot : resolvedRoot + QLatin1Char('/');
        }
        const QString resolved = existing.canonicalFilePath();
        if (resolved.isEmpty()) {
            return {};
        }
        return (resolved + QLatin1Char('/')).startsWith(resolvedRootWithSeparator) ? target : QString();
    };
    // Windows takes a backslash as a separator, so it is one everywhere
    auto nameInArchive = [](const char* name) {
        return QString::fromUtf8(name).replace(QLatin1Char('\\'), QLatin1Char('/'));
    };
    auto refuseEscapingEntry = [&](const char* nameStoredInArchive) {
        qWarning().noquote().nospace() << "utils::unzip(\"" << archivePath << "\", \"" << destination << "\", \"" << tmpDir.absolutePath() << "\") WARNING - refusing the archive, its entry \""
                                       << QString::fromUtf8(nameStoredInArchive) << "\" would be written outside the destination";
        zip_close(archive);
        return false;
    };

    // Gather the needed directories first rather than relying on (zero length) entries ending in '/',
    // which some archive building libraries omit.
    QSet<QString> directoriesNeeded;
    for (zip_int64_t i = 0, total = zip_get_num_entries(archive, 0); i < total; ++i) {
        // Only fields zs.valid marks as filled may be read, so skip an entry libzip couldn't name rather
        // than read the previous entry's leftovers
        if (!zip_stat_index(archive, static_cast<zip_uint64_t>(i), 0, &zs) && (zs.valid & ZIP_STAT_NAME)) {
            const QString entryInArchive = nameInArchive(zs.name);
            const QString target = targetInsideDestination(entryInArchive);
            if (target.isEmpty()) {
                return refuseEscapingEntry(zs.name);
            }
            const QString folder = entryInArchive.endsWith(QLatin1Char('/')) ? target : QFileInfo(target).path();
            if (folder != root) {
                directoriesNeeded.insert(folder);
            }
        }
    }

    for (const QString& folderToCreate : std::as_const(directoriesNeeded)) {
        if (!tmpDir.exists(folderToCreate)) {
            if (!tmpDir.mkpath(folderToCreate)) {
                qWarning().noquote().nospace() << "utils::unzip(\"" << archivePath << "\", \"" << destination << "\", \"" << tmpDir.absolutePath() << "\") WARNING - could not create the folder \""
                                               << folderToCreate << "\"";
                zip_close(archive);
                return false;
            }
            tmpDir.refresh();
        }
    }

    for (zip_int64_t i = 0, total = zip_get_num_entries(archive, 0); i < total; ++i) {
        // Unlike above, a failure can't be skipped: zs would still hold the previous entry's name and size,
        // so that file would be extracted again, from this entry's data. An archive libzip can't describe
        // isn't extractable.
        constexpr zip_uint64_t neededFields = ZIP_STAT_NAME | ZIP_STAT_SIZE;
        if (zip_stat_index(archive, static_cast<zip_uint64_t>(i), 0, &zs) || (zs.valid & neededFields) != neededFields) {
            zip_close(archive);
            return false;
        }
        const QString entryInArchive = nameInArchive(zs.name);
        // Checked again because the folders could have been swapped for links since the first pass
        const QString target = targetInsideDestination(entryInArchive);
        if (target.isEmpty()) {
            return refuseEscapingEntry(zs.name);
        }
        if (!entryInArchive.endsWith(QLatin1Char('/'))) {
            zf = zip_fopen_index(archive, static_cast<zip_uint64_t>(i), 0);
            if (!zf) {
                zip_close(archive);
                return false;
            }

            QFile fd(target);

            if (!fd.open(QIODevice::ReadWrite | QIODevice::Truncate)) {
                qWarning().noquote().nospace() << "utils::unzip(\"" << archivePath << "\", \"" << destination << "\", \"" << tmpDir.absolutePath() << "\") WARNING - could not create \""
                                               << fd.fileName() << "\", error: \"" << fd.errorString() << "\"";
                zip_fclose(zf);
                zip_close(archive);
                return false;
            }

            bytesRead = 0;
            zip_uint64_t const bytesExpected = zs.size;
            while (bytesRead < bytesExpected && fd.error() == QFileDevice::NoError) {
                char buf[4096];
                zip_int64_t const len = zip_fread(zf, buf, sizeof(buf));
                // zip_fread() reports end of data as 0, not an error, so a declared size larger than the data
                // would spin forever on unzipAsync()'s worker thread, where nothing can interrupt it
                if (len <= 0) {
                    fd.close();
                    zip_fclose(zf);
                    zip_close(archive);
                    return false;
                }

                if (fd.write(buf, len) == -1) {
                    qWarning().noquote().nospace() << "utils::unzip(\"" << archivePath << "\", \"" << destination << "\", \"" << tmpDir.absolutePath() << "\") WARNING - could not write \""
                                                   << fd.fileName() << "\", error: \"" << fd.errorString() << "\"";
                    fd.close();
                    zip_fclose(zf);
                    zip_close(archive);
                    return false;
                }
                bytesRead += static_cast<zip_uint64_t>(len);
            }
            fd.close();
            zip_fclose(zf);
        }
    }

    err = zip_close(archive);
    if (err) {
        zip_error_t* error = zip_get_error(archive);
        qWarning().noquote().nospace() << "utils::unzip(\"" << archivePath << "\", \"" << destination << "\", \"" << tmpDir.absolutePath() << "\") Warning - " << zip_error_strerror(error);
        zip_error_fini(error);
        zip_discard(archive);
        return false;
    }

    return true;
}

static QChar charAt(const QString& text, const qsizetype index)
{
    return index < text.size() ? text.at(index) : QChar();
}

// The zone tells nothing in the list of saves, and formatting it looks the zone up for every entry - on Windows
// through ICU, which has crashed there (#12984). Any unquoted run of t's is a zone field, the offset as well as the name.
QString utils::dateTimeFormatWithoutZone(const QString& format)
{
    QString result;
    result.reserve(format.size());
    bool quoted = false;
    for (qsizetype i = 0; i < format.size(); ++i) {
        const QChar c = format.at(i);
        if (c == u'\'') {
            quoted = !quoted;
        }
        if (quoted || c != u't') {
            result.append(c);
            continue;
        }

        while (charAt(format, i + 1) == u't') {
            ++i;
        }
        const QChar after = charAt(format, i + 1);
        const bool bracketed = (result.endsWith(u'(') || result.endsWith(u'[')) && (after == u')' || after == u']');
        if (bracketed) {
            result.chop(1);
            ++i;
        }
        while (!result.isEmpty() && result.back().isSpace()) {
            result.chop(1);
        }
        if (result.endsWith(u',')) {
            result.chop(1);
        }
        if (result.isEmpty()) {
            while (charAt(format, i + 1).isSpace()) {
                ++i;
            }
        }
    }
    return result;
}

QRegularExpression utils::wholeWordSearch(const QString& needle, const bool caseSensitive)
{
    QRegularExpression::PatternOptions options = QRegularExpression::UseUnicodePropertiesOption;
    if (!caseSensitive) {
        options |= QRegularExpression::CaseInsensitiveOption;
    }
    static const QString wordChar = qsl("[\\w\\p{M}]");
    static const QRegularExpression startsWithWordChar(qsl("^%1").arg(wordChar), QRegularExpression::UseUnicodePropertiesOption);
    static const QRegularExpression endsWithWordChar(qsl("%1$").arg(wordChar), QRegularExpression::UseUnicodePropertiesOption);
    const QString leading = startsWithWordChar.match(needle).hasMatch() ? qsl("(?<!%1)").arg(wordChar) : QString();
    const QString trailing = endsWithWordChar.match(needle).hasMatch() ? qsl("(?!%1)").arg(wordChar) : QString();
    return QRegularExpression(leading + QRegularExpression::escape(needle) + trailing, options);
}

int utils::wholeWordSearchMatch(const QRegularExpression& regex, const QString& haystack, int from)
{
    // Callers resume one code unit on, which can land inside a surrogate pair where PCRE2 finds nothing
    if (from > 0 && from < haystack.size() && haystack.at(from).isLowSurrogate()) {
        ++from;
    }
    const QRegularExpressionMatch match = regex.match(haystack, from);
    return match.hasMatch() ? match.capturedStart() : -1;
}

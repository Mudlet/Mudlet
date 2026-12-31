/***************************************************************************
 *   Copyright (C) 2008-2013 by Heiko Koehn - KoehnHeiko@googlemail.com    *
 *   Copyright (C) 2014 by Ahmed Charles - acharles@outlook.com            *
 *   Copyright (C) 2016-2018, 2020-2023, 2025-2026 by Stephen Lyons        *
 *                                                        - slysven1@pm.me *
 *   Copyright (C) 2025 by Lecker Kebap - Leris@mudlet.org                 *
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


#include "dlgConnectionProfiles.h"

#include <pugixml.hpp>

#include "ChipRow.h"
#include "FlowLayout.h"
#include "GMCPAuthenticator.h"
#include "GripSplitter.h"
#include "Host.h"
#include "HostManager.h"
#include "LuaInterface.h"
#include "MudletApp.h"
#include "MudletWebImport.h"
#include "TGameDetails.h"
#include "TelnetUri.h"
#include "XMLexport.h"
#include "XMLimport.h"
#include "discord.h"
#include "mudlet.h"
#include "CredentialManager.h"
#include "SecureStringUtils.h"
#include "uiDesign.h"
#include "widgetutils.h"
#include "utils.h"

#include <QRegularExpression>
#include <QDataStream>
#include <QSaveFile>
#include <QScopeGuard>
#include <QScopedValueRollback>
#include <QScrollArea>
#include <QScrollBar>
#include <QtConcurrentRun>
#include <QtMath>
#include <QtUiTools>
#include <QAccessible>
#include <QApplication>
#include <QButtonGroup>
#include <QCollator>
#include <QColorDialog>
#include <QComboBox>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QDirIterator>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QElapsedTimer>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontMetrics>
#include <QHostAddress>
#include <QFrame>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QListView>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPlainTextEdit>
#include <QPointer>
#include <QRandomGenerator>
#include <QSettings>
#include <QShortcut>
#include <QSignalBlocker>
#if !defined(QT_NO_SSL)
#include <QSslSocket>
#endif
#include <QStyle>
#include <QTabBar>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTime>
#include <QTimeZone>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>
#include <array>
#include <zip.h>
#include <chrono>
#include <functional>

using namespace std::chrono_literals;

static constexpr char scmProp_fieldState[] = "connectionFieldState";
static constexpr char scmProp_filterChip[] = "connectionFilterChip";
static constexpr char scmProp_inspectorCard[] = "connectionInspectorCard";
static constexpr char scmProp_cardTitle[] = "connectionCardTitle";
static constexpr char scmProp_densitySegment[] = "connectionDensitySegment";
static constexpr char scmProp_dropActive[] = "connectionDropActive";
static constexpr char scmProp_inlineError[] = "connectionInlineError";
static constexpr char scmProp_noteLinkChip[] = "connectionNoteLinkChip";

static constexpr char scmSettingsKey_sortMy[] = "connectionDialogSortMy";
static constexpr char scmSettingsKey_sortAll[] = "connectionDialogSortAll";
static constexpr char scmSettingsKey_viewModeMy[] = "connectionDialogViewModeMy";
static constexpr char scmSettingsKey_viewModeAll[] = "connectionDialogViewModeAll";
static constexpr char scmSettingsKey_pinnedProfiles[] = "connectionDialogPinnedProfiles";
static constexpr char scmSettingsKey_groupByServer[] = "connectionDialogGroupByServer";
static constexpr char scmSettingsKey_expandedServers[] = "connectionDialogExpandedServers";
static constexpr char scmSettingsKey_temporaryProfiles[] = "connectionDialogTemporaryProfiles";
static constexpr char scmSettingsKey_showSelfTest[] = "connectionDialogShowSelfTest";
static constexpr char scmSettingsKey_dialogGeometry[] = "connectionDialogGeometry";
static constexpr char scmSettingsKey_splitterState[] = "connectionDialogSplitterState";
static constexpr char scmSettingsKey_archivedProfiles[] = "connectionDialogArchivedProfiles";
static constexpr char scmSettingsKey_hiddenCatalogGames[] = "connectionDialogHiddenCatalogGames";
static constexpr char scmSettingsKey_liveServerStatus[] = "connectionDialogLiveServerStatus";
static constexpr char scmSettingsGroup_lastPlayed[] = "connectionDialogLastPlayed";
static constexpr char scmSettingsGroup_playCount[] = "connectionDialogPlayCount";

static constexpr int scmProfileChipWidth = 120;
static constexpr int scmProfileChipHeight = 30;
static constexpr int scmListRowGutter = 12;
static constexpr int scmListThumbWidth = 56;
static constexpr int scmListThumbHeight = 26;
static constexpr int scmListMonogramSize = 32;
static constexpr int scmListStarBox = 22;
static constexpr int scmCatalogSubtitleMetaRole = Qt::UserRole + 32;
static constexpr int scmDraftProfileRole = Qt::UserRole + 33;
static_assert(scmCatalogSubtitleMetaRole > dlgConnectionProfiles::csmLiveLatencyMsRole);
static_assert(scmDraftProfileRole > scmCatalogSubtitleMetaRole);

#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
static constexpr Qt::CaseSensitivity scmProfileFsCase = Qt::CaseInsensitive;
#else
static constexpr Qt::CaseSensitivity scmProfileFsCase = Qt::CaseSensitive;
#endif

// Twelve balanced hues distributed around the wheel so generated monogram badges stay
// visually distinct without harsh neon saturation.
static constexpr std::array<qreal, 12> scmMonogramBadgeHues{0.03, 0.08, 0.13, 0.28, 0.38, 0.48, 0.56, 0.62, 0.70, 0.79, 0.88, 0.96};

static QColor monogramHueColorFor(const QString& profileName, const bool darkPage)
{
    const size_t bucket = static_cast<size_t>(qHash(profileName.trimmed().toLower())) % scmMonogramBadgeHues.size();
    return QColor::fromHslF(scmMonogramBadgeHues.at(bucket), 0.52, darkPage ? 0.50 : 0.45);
}

struct ParsedQuickEndpoint
{
    QString host;
    int port = 0;
    std::optional<bool> useTls;
    QString username;
};

static bool isPlausibleMudHost(const QString& host)
{
    if (host.isEmpty() || host.size() > 253) {
        return false;
    }
    if (QHostAddress().setAddress(host)) {
        return true;
    }
    if (host.startsWith(QLatin1Char('.')) || host.endsWith(QLatin1Char('.')) || host.contains(qsl(".."))) {
        return false;
    }
    static const QRegularExpression validHostRx(qsl("^[A-Za-z0-9](?:[A-Za-z0-9.-]*[A-Za-z0-9])?$"));
    return validHostRx.match(host).hasMatch();
}

static std::optional<ParsedQuickEndpoint> parseQuickConnectEndpoint(const QString& raw, const bool allowBareHost)
{
    const QString trimmed = raw.trimmed();
    if (trimmed.isEmpty()) {
        return std::nullopt;
    }

    // URI scheme forms: telnet://, telnets://, tls://, ssl://
    if (const int schemeIdx = trimmed.indexOf(qsl("://")); schemeIdx > 0) {
        const QString scheme = trimmed.left(schemeIdx).toLower();
        QString uriToParse = trimmed;
        std::optional<bool> forcedTls;
        if (scheme == qsl("tls") || scheme == qsl("ssl")) {
            uriToParse = qsl("telnets://") + trimmed.mid(schemeIdx + 3);
            forcedTls = true;
        } else if (scheme != qsl("telnet") && scheme != qsl("telnets")) {
            return std::nullopt;
        }
        const auto parsed = parseTelnetUri(uriToParse);
        if (!parsed) {
            return std::nullopt;
        }
        return ParsedQuickEndpoint{parsed->host, parsed->port, forcedTls.value_or(parsed->useTls), parsed->username};
    }

    // Bracketed IPv6 with port: [::1]:4000
    static const QRegularExpression ipv6PortRx(qsl("^\\[([^\\]]+)\\]:(\\d{1,5})$"));
    if (const auto m = ipv6PortRx.match(trimmed); m.hasMatch()) {
        const QString host = m.captured(1).trimmed();
        bool ok = false;
        const int port = m.captured(2).toInt(&ok);
        QHostAddress addr;
        if (ok && port >= 1 && port <= 65535 && addr.setAddress(host) && addr.protocol() == QAbstractSocket::IPv6Protocol) {
            return ParsedQuickEndpoint{host, port, std::nullopt, QString()};
        }
        return std::nullopt;
    }

    // Do not split raw unbracketed IPv6 literals like "::1" or "2001:db8::1"
    if (QHostAddress addr; addr.setAddress(trimmed)) {
        if (!allowBareHost) {
            return std::nullopt;
        }
        return ParsedQuickEndpoint{trimmed, 23, std::nullopt, QString()};
    }

    // Single-colon host:port (e.g., aardmud.org:4000)
    static const QRegularExpression hostPortRx(qsl("^([^\\s:/]+):(\\d{1,5})$"));
    if (const auto m = hostPortRx.match(trimmed); m.hasMatch()) {
        const QString host = m.captured(1);
        bool ok = false;
        const int port = m.captured(2).toInt(&ok);
        if (ok && port >= 1 && port <= 65535 && isPlausibleMudHost(host)) {
            return ParsedQuickEndpoint{host, port, std::nullopt, QString()};
        }
        return std::nullopt;
    }

    // Space-separated "host port" (with optional trailing "tls"/"ssl"), common on MUD listings
    static const QRegularExpression hostSpacePortRx(qsl("^([^\\s:/]+)\\s+(\\d{1,5})(?:\\s+(tls|ssl))?$"), QRegularExpression::CaseInsensitiveOption);
    if (const auto m = hostSpacePortRx.match(trimmed); m.hasMatch()) {
        const QString host = m.captured(1);
        bool ok = false;
        const int port = m.captured(2).toInt(&ok);
        if (ok && port >= 1 && port <= 65535 && isPlausibleMudHost(host)) {
            const std::optional<bool> tls = m.captured(3).isEmpty() ? std::nullopt : std::optional<bool>(true);
            return ParsedQuickEndpoint{host, port, tls, QString()};
        }
        return std::nullopt;
    }

    // Bare host (only for Quick Connect bar, never for smart paste in Server Address)
    if (allowBareHost && (trimmed.contains(QLatin1Char('.')) || trimmed.compare(qsl("localhost"), Qt::CaseInsensitive) == 0) && isPlausibleMudHost(trimmed)) {
        return ParsedQuickEndpoint{trimmed, 23, std::nullopt, QString()};
    }

    return std::nullopt;
}

static QString canonicalHostForEndpoint(const QString& host)
{
    const QString lower = host.trimmed().toLower();
    if (lower.isEmpty()) {
        return lower;
    }
    for (const auto& game : TGameDetails::scmDefaultGames) {
        if (game.hostUrl.compare(lower, Qt::CaseInsensitive) == 0 || game.alternateHostUrls.contains(lower, Qt::CaseInsensitive)) {
            return game.hostUrl.trimmed().toLower();
        }
    }
    return lower;
}

static QString findExistingProfileForEndpoint(const QString& host, const int port)
{
    const QString targetHost = canonicalHostForEndpoint(host);
    if (targetHost.isEmpty()) {
        return {};
    }
    const QString targetPort = port > 0 ? QString::number(port) : QString();
    const QStringList onDisk = QDir(MudletApp::getMudletPath(enums::profilesPath)).entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    QString firstMatch;
    for (const QString& prof : onDisk) {
        if (prof == dlgConnectionProfiles::scmSelfTestProfile) {
            continue;
        }
        QString savedHost = MudletApp::readProfileData(prof, qsl("url")).trimmed();
        QString savedPort = MudletApp::readProfileData(prof, qsl("port")).trimmed();
        if (const auto it = TGameDetails::findGame(prof, Qt::CaseInsensitive); it != TGameDetails::scmDefaultGames.end()) {
            if (savedHost.isEmpty()) {
                savedHost = it->hostUrl;
            }
            if (savedPort.isEmpty()) {
                savedPort = QString::number(it->port);
            }
        }
        if (canonicalHostForEndpoint(savedHost) != targetHost) {
            continue;
        }
        if (!targetPort.isEmpty() && !savedPort.isEmpty() && savedPort != targetPort) {
            continue;
        }
        if (HostManager::self() && HostManager::self()->getHost(prof)) {
            return prof;
        }
        if (firstMatch.isEmpty()) {
            firstMatch = prof;
        }
    }
    return firstMatch;
}

static QString cleanProfileNameForHost(const QString& host, const QStringList& takenNames)
{
    QString base = host.trimmed();
    if (QHostAddress addr; addr.setAddress(base)) {
        addr.setScopeId(QString());
        base = addr.toString();
        for (QChar& c : base) {
            if (!MudletApp::scmAllowedProfileNameChars.contains(c)) {
                c = QLatin1Char('-');
            }
        }
    } else {
        QStringList labels = base.split(QLatin1Char('.'), Qt::SkipEmptyParts);
        static const QStringList genericPrefixes{qsl("mud"), qsl("www"), qsl("play"), qsl("game"), qsl("telnet")};
        while (labels.size() >= 3 && genericPrefixes.contains(labels.first().toLower())) {
            labels.removeFirst();
        }
        base = labels.isEmpty() ? qsl("QuickConnect") : labels.first();
    }

    QString sanitized;
    sanitized.reserve(base.size());
    for (const QChar ch : base) {
        if (MudletApp::scmAllowedProfileNameChars.contains(ch)) {
            sanitized.append(ch);
        } else if (!sanitized.isEmpty() && sanitized.back() != QLatin1Char('-')) {
            sanitized.append(QLatin1Char('-'));
        }
    }
    sanitized = sanitized.trimmed();
    if (sanitized.isEmpty() || !MudletApp::profileNameUsableAsIs(sanitized)) {
        sanitized = qsl("QuickConnect");
    }
    sanitized[0] = sanitized[0].toUpper();

    const auto isTaken = [&takenNames](const QString& candidate) {
        return takenNames.contains(candidate, Qt::CaseInsensitive) || dlgConnectionProfiles::signInRemovalPending(candidate);
    };

    QString result = sanitized;
    for (int suffix = 2; suffix < 100 && isTaken(result); ++suffix) {
        result = qsl("%1-%2").arg(sanitized).arg(suffix);
    }
    return isTaken(result) ? QString() : result;
}

static QFont chipCaptionFont(const QFont& base)
{
    QFont caption = base;
    caption.setPointSize(uiDesign::typeSize(uiDesign::TypeStep::Caption));
    return caption;
}

QString dlgConnectionProfiles::monogramForProfile(const QString& profileName)
{
    const QString trimmed = profileName.trimmed();
    if (trimmed.isEmpty()) {
        return qsl("?");
    }

    static const QRegularExpression wordSplit(qsl("[^\\p{L}\\p{N}]+"));
    const QStringList words = trimmed.split(wordSplit, Qt::SkipEmptyParts);
    if (words.isEmpty()) {
        return trimmed.left(1).toUpper();
    }

    if (words.size() >= 2) {
        return (words.at(0).left(1) + words.at(1).left(1)).toUpper();
    }

    const QString& single = words.first();
    // CamelCase or digit-to-letter boundary like "DarkMists", "StickMUD", or "3Kingdoms"
    for (qsizetype i = 1; i < single.size(); ++i) {
        const QChar prev = single.at(i - 1);
        const QChar curr = single.at(i);
        if ((curr.isUpper() && (prev.isLower() || prev.isDigit())) || (curr.isLetter() && prev.isDigit())) {
            return (single.left(1) + QString(curr)).toUpper();
        }
    }

    return single.left(2).toUpper();
}

QColor dlgConnectionProfiles::badgeBackgroundFor(const QString& profileName, const std::optional<QColor>& customColor, const uiDesign::ThemeTokens& tokens)
{
    if (customColor.has_value() && customColor->isValid()) {
        // Keep custom user colors theme-harmonious and out of the mid-luminance contrast dead zone
        const qreal targetLightness = tokens.darkPage ? qMin(customColor->lightnessF(), 0.45) : qMax(customColor->lightnessF(), 0.40);
        const QColor toned =
                customColor->hslHueF() >= 0.0 ? QColor::fromHslF(customColor->hslHueF(), qMin(customColor->hslSaturationF(), 0.65), targetLightness) : QColor::fromHslF(0.0, 0.0, targetLightness);
        return uiDesign::blend(tokens.field, toned, tokens.darkPage ? 0.32 : 0.20);
    }
    const QColor tint = monogramHueColorFor(profileName, tokens.darkPage);
    return uiDesign::blend(tokens.field, tint, tokens.darkPage ? 0.28 : 0.16);
}

QColor dlgConnectionProfiles::badgeForegroundFor(const QColor& badgeBackground, const std::optional<QColor>& accentHint, const uiDesign::ThemeTokens& tokens)
{
    const QColor wanted = (accentHint.has_value() && accentHint->isValid()) ? uiDesign::blend(tokens.text, *accentHint, 0.30) : tokens.text;
    const QColor darkEnd = QColor::fromHslF(0.0, 0.0, 0.0);
    const QColor lightEnd = QColor::fromHslF(0.0, 0.0, 1.0);
    const QColor fallback = uiDesign::contrastRatio(badgeBackground, darkEnd) >= uiDesign::contrastRatio(badgeBackground, lightEnd) ? darkEnd : lightEnd;
    return uiDesign::readableOn(badgeBackground, wanted, fallback, uiDesign::scmTextMinimumRatio);
}

QPixmap
dlgConnectionProfiles::monogramBadgePixmap(const QString& profileName, const std::optional<QColor>& customColor, const QSize& logicalSize, const qreal ratio, const uiDesign::ThemeTokens& tokens)
{
    const qreal effectiveRatio = qMax(1.0, ratio);
    const QSize physicalSize(qMax(1, qRound(logicalSize.width() * effectiveRatio)), qMax(1, qRound(logicalSize.height() * effectiveRatio)));
    QPixmap badge(physicalSize);
    badge.setDevicePixelRatio(effectiveRatio);
    badge.fill(Qt::transparent);

    const QColor bg = badgeBackgroundFor(profileName, customColor, tokens);
    const std::optional<QColor> tint = (customColor.has_value() && customColor->isValid()) ? customColor : std::optional<QColor>(monogramHueColorFor(profileName, tokens.darkPage));
    const QColor fg = badgeForegroundFor(bg, tint, tokens);
    const QColor frame = uiDesign::blend(tokens.border, fg, 0.22);

    QPainter painter(&badge);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::TextAntialiasing, true);

    const qreal radius = qMin(static_cast<qreal>(uiDesign::scmRadiusChip), logicalSize.height() / 4.0);
    const QRectF bounds(0.0, 0.0, logicalSize.width(), logicalSize.height());
    QPainterPath clipPath;
    clipPath.addRoundedRect(bounds, radius, radius);
    painter.setClipPath(clipPath);
    painter.fillRect(bounds, bg);

    painter.setPen(QPen(frame, 1.0));
    painter.setBrush(Qt::NoBrush);
    painter.drawRoundedRect(bounds.adjusted(0.5, 0.5, -0.5, -0.5), qMax(0.0, radius - 0.5), qMax(0.0, radius - 0.5));

    QFont font = QApplication::font();
    font.setWeight(QFont::DemiBold);
    font.setPixelSize(qMax(9, qRound(logicalSize.height() * 0.46)));
    painter.setFont(font);
    painter.setPen(fg);
    painter.drawText(bounds, Qt::AlignCenter, monogramForProfile(profileName));
    return badge;
}

QPixmap dlgConnectionProfiles::framedBannerPixmap(const QPixmap& source, const QSize& logicalSize, const qreal ratio, const QColor& borderColor)
{
    const qreal effectiveRatio = qMax(1.0, ratio);
    const QSize physicalSize(qMax(1, qRound(logicalSize.width() * effectiveRatio)), qMax(1, qRound(logicalSize.height() * effectiveRatio)));
    QPixmap chip(physicalSize);
    chip.setDevicePixelRatio(effectiveRatio);
    chip.fill(Qt::transparent);

    if (source.isNull()) {
        return chip;
    }

    // Aspect-safe center-crop so non-4:1 custom images never stretch or distort
    const QPixmap scaled = source.scaled(physicalSize, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
    const QRect cropRect((scaled.width() - physicalSize.width()) / 2, (scaled.height() - physicalSize.height()) / 2, physicalSize.width(), physicalSize.height());
    const QPixmap cropped = scaled.copy(cropRect);

    QPainter painter(&chip);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
    const QRectF bounds(0.0, 0.0, logicalSize.width(), logicalSize.height());
    QPainterPath corner;
    corner.addRoundedRect(bounds, uiDesign::scmRadiusChip, uiDesign::scmRadiusChip);
    painter.setClipPath(corner);
    painter.drawPixmap(QRect(0, 0, logicalSize.width(), logicalSize.height()), cropped);

    if (borderColor.isValid()) {
        painter.setPen(QPen(borderColor, 1.0));
        painter.setBrush(Qt::NoBrush);
        painter.drawRoundedRect(bounds.adjusted(0.5, 0.5, -0.5, -0.5), uiDesign::scmRadiusChip - 0.5, uiDesign::scmRadiusChip - 0.5);
    }
    return chip;
}

static QColor sampledEdgeBackdropColor(const QImage& img, const QColor& fallback)
{
    if (img.isNull() || img.width() <= 0 || img.height() <= 0) {
        return fallback;
    }
    const int w = img.width();
    const int h = img.height();
    const QList<QPoint> probes{
            {0, 0},
            {w - 1, 0},
            {0, h - 1},
            {w - 1, h - 1},
            {w / 4, 0},
            {w / 2, 0},
            {(3 * w) / 4, 0},
            {w / 4, h - 1},
            {w / 2, h - 1},
            {(3 * w) / 4, h - 1},
            {0, h / 2},
            {w - 1, h / 2},
    };
    int rSum = 0;
    int gSum = 0;
    int bSum = 0;
    int count = 0;
    for (const QPoint& pt : probes) {
        const QColor c = img.pixelColor(qBound(0, pt.x(), w - 1), qBound(0, pt.y(), h - 1));
        if (c.alpha() >= 200) {
            rSum += c.red();
            gSum += c.green();
            bSum += c.blue();
            ++count;
        }
    }
    if (count < 4) {
        return fallback;
    }
    return QColor(rSum / count, gSum / count, bSum / count);
}

// Renders game artwork completely uncropped (Qt::KeepAspectRatio) centered inside a rounded
// framed container whose backdrop matches the artwork's opaque edge color (or fallbackBg for
// transparent logos), capping upscaling so classic 120x30/240x60 game logos stay sharp on wide panes.
static QPixmap containedBannerPixmap(const QPixmap& source,
                                     const QSize& logicalSize,
                                     const qreal ratio,
                                     const QColor& borderColor,
                                     const QColor& fallbackBg,
                                     const int cornerRadius,
                                     const qreal maxUpscale,
                                     const int padX,
                                     const int padY)
{
    const qreal effectiveRatio = qMax(1.0, ratio);
    const QSize physicalSize(qMax(1, qRound(logicalSize.width() * effectiveRatio)), qMax(1, qRound(logicalSize.height() * effectiveRatio)));
    QPixmap chip(physicalSize);
    chip.setDevicePixelRatio(effectiveRatio);
    chip.fill(Qt::transparent);

    if (source.isNull()) {
        return chip;
    }

    const QImage srcImg = source.toImage().convertToFormat(QImage::Format_ARGB32);
    const QColor backdrop = sampledEdgeBackdropColor(srcImg, fallbackBg);

    const qreal srcLogicalW = qMax(1.0, source.width() / qMax(1.0, source.devicePixelRatio()));
    const qreal srcLogicalH = qMax(1.0, source.height() / qMax(1.0, source.devicePixelRatio()));
    const int innerW = qMax(1, logicalSize.width() - padX * 2);
    const int innerH = qMax(1, logicalSize.height() - padY * 2);
    const int capW = maxUpscale > 0.0 ? qMin(innerW, qMax(1, qRound(srcLogicalW * maxUpscale))) : innerW;
    const int capH = maxUpscale > 0.0 ? qMin(innerH, qMax(1, qRound(srcLogicalH * maxUpscale))) : innerH;

    const QSize targetLogical = QSize(qMax(1, qRound(srcLogicalW)), qMax(1, qRound(srcLogicalH))).scaled(QSize(capW, capH), Qt::KeepAspectRatio);
    const QSize targetPhysical(qMax(1, qRound(targetLogical.width() * effectiveRatio)), qMax(1, qRound(targetLogical.height() * effectiveRatio)));
    const QPixmap scaled = source.scaled(targetPhysical, Qt::KeepAspectRatio, Qt::SmoothTransformation);

    QPainter painter(&chip);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
    const QRectF bounds(0.0, 0.0, logicalSize.width(), logicalSize.height());
    QPainterPath corner;
    corner.addRoundedRect(bounds, cornerRadius, cornerRadius);
    painter.setClipPath(corner);
    painter.fillRect(bounds, backdrop);

    const QRect drawRect((logicalSize.width() - targetLogical.width()) / 2, (logicalSize.height() - targetLogical.height()) / 2, targetLogical.width(), targetLogical.height());
    painter.drawPixmap(drawRect, scaled);

    if (borderColor.isValid()) {
        painter.setPen(QPen(borderColor, 1.0));
        painter.setBrush(Qt::NoBrush);
        painter.drawRoundedRect(bounds.adjusted(0.5, 0.5, -0.5, -0.5), qMax(0.0, cornerRadius - 0.5), qMax(0.0, cornerRadius - 0.5));
    }
    return chip;
}

static QIcon chipIcon(const QPixmap& source, const qreal ratio)
{
    const uiDesign::ThemeTokens tokens = uiDesign::themeTokens();
    return QIcon(dlgConnectionProfiles::framedBannerPixmap(source, QSize(scmProfileChipWidth, scmProfileChipHeight), ratio, tokens.border));
}

struct ProfileChipDelegate::Impl
{
    enum class Density : int {
        List = 0,
        Compact = 1,
        Cards = 2,
    };

    Density density = Density::List;
    uiDesign::ThemeTokens tokens;
    QColor accentBar;
    QColor chosenTextInk;
    QColor chosenMutedInk;
    QColor separatorInk;
    QColor openPillBg;
    QColor openPillInk;
    QColor savedPillBg;
    QColor savedPillInk;
    QColor subtlePillBg;
    QColor subtlePillInk;
    QColor pinInkSelected;
    QColor selectedSurface;
    mutable QHash<QString, QPixmap> pixmapCache;
};

ProfileChipDelegate::ProfileChipDelegate(QObject* parent)
: QStyledItemDelegate(parent)
, mpImpl(std::make_unique<Impl>())
{
    restyle(uiDesign::themeTokens());
}

ProfileChipDelegate::~ProfileChipDelegate() = default;

void ProfileChipDelegate::restyle(const uiDesign::ThemeTokens& tokens)
{
    mpImpl->tokens = tokens;
    mpImpl->pixmapCache.clear();
    mpImpl->selectedSurface = uiDesign::blend(tokens.field, tokens.accent, uiDesign::scmAccentWashStrength);
    mpImpl->accentBar = tokens.accent;
    mpImpl->chosenTextInk = tokens.accentText;
    mpImpl->chosenMutedInk = uiDesign::readableOn(mpImpl->selectedSurface, tokens.mutedText, tokens.accentText, uiDesign::scmTextMinimumRatio);
    mpImpl->separatorInk = tokens.separator;

    // Walked to the quiet floor: on the light appearance the platform's accent is a pale
    // selection highlight, which on a white list is no ring at all
    mHaloInk = uiDesign::readableOn(tokens.field, tokens.accent, tokens.text, uiDesign::scmQuietMinimumRatio);
    mChosenInk = uiDesign::readableOn(tokens.field, uiDesign::stateColor(uiDesign::scmStateHue_update, tokens.darkPage), tokens.text, uiDesign::scmQuietMinimumRatio);
    mTextInk = tokens.text;
    mMutedTextInk = tokens.mutedText;
    mDisabledTextInk = tokens.disabledText;
    const QColor warnHue = uiDesign::stateColor(uiDesign::scmStateHue_warning, tokens.darkPage);
    mPinInk = uiDesign::readableOn(tokens.field, warnHue, tokens.text, uiDesign::scmTextMinimumRatio);
    mpImpl->pinInkSelected = uiDesign::readableOn(mpImpl->selectedSurface, warnHue, tokens.accentText, uiDesign::scmTextMinimumRatio);

    const QColor okHue = uiDesign::stateColor(uiDesign::scmStateHue_ok, tokens.darkPage);
    mpImpl->openPillBg = uiDesign::blend(tokens.field, okHue, tokens.darkPage ? 0.24 : 0.14);
    mpImpl->openPillInk = uiDesign::readableOn(mpImpl->openPillBg, okHue, tokens.text, uiDesign::scmTextMinimumRatio);
    mOpenInk = mpImpl->openPillInk;

    mpImpl->savedPillBg = uiDesign::blend(tokens.field, tokens.accent, tokens.darkPage ? 0.22 : 0.12);
    mpImpl->savedPillInk = uiDesign::readableOn(mpImpl->savedPillBg, tokens.accentText, tokens.text, uiDesign::scmTextMinimumRatio);
    mAccentInk = mpImpl->savedPillInk;

    mpImpl->subtlePillBg = uiDesign::blend(tokens.field, tokens.border, tokens.darkPage ? 0.35 : 0.45);
    mpImpl->subtlePillInk = uiDesign::readableOn(mpImpl->subtlePillBg, tokens.mutedText, tokens.text, uiDesign::scmTextMinimumRatio);

    mCardFill = tokens.card;
    mBorderInk = tokens.border;
    mMarkerFill = uiDesign::blend(tokens.field, tokens.marker, tokens.darkPage ? 0.42 : 0.35);
}

void ProfileChipDelegate::setHighlightQuery(const QString& query)
{
    mHighlightQuery = query.trimmed();
}

QString ProfileChipDelegate::highlightQuery() const
{
    return mHighlightQuery;
}

void ProfileChipDelegate::clearPixmapCache()
{
    if (mpImpl) {
        mpImpl->pixmapCache.clear();
    }
}

QColor ProfileChipDelegate::haloInk() const
{
    return mHaloInk;
}

QColor ProfileChipDelegate::chosenInk() const
{
    return mChosenInk;
}

static constexpr int scmChipHaloRoom = ProfileChipDelegate::scmChipHaloGap + ProfileChipDelegate::scmChipHaloWidth;

// Not the style's decoration rectangle: that lays the picture against the top of a
// taller row, leaving no room under it for the halo and plain-text caption
static QRect chipRectIn(const QRect& item)
{
    if (item.width() < scmProfileChipWidth || item.height() < scmProfileChipHeight + 2 * scmChipHaloRoom) {
        return {};
    }
    return QRect(item.left() + (item.width() - scmProfileChipWidth) / 2, item.top() + scmChipHaloRoom, scmProfileChipWidth, scmProfileChipHeight);
}

static QRect cardStarRectIn(const QRect& item)
{
    constexpr int starBox = 20;
    return QRect(item.right() - starBox - 8, item.top() + 8, starBox, starBox);
}

QRect ProfileChipDelegate::chipRect(const QListView* pView, const QModelIndex& index) const
{
    if (!pView || !index.isValid()) {
        return {};
    }
    const QRect item = pView->visualRect(index);
    const auto density = static_cast<Impl::Density>(qBound(0, property("density").toInt(), 2));
    if (density == Impl::Density::Cards) {
        const int bannerW = qMax(40, item.width() - 12);
        const int bannerH = qBound(38, bannerW / 4, 62);
        return QRect(item.left() + 6, item.top() + 6, bannerW, bannerH);
    }
    if (density == Impl::Density::Compact) {
        return QRect(item.left() + scmListRowGutter, item.top() + (item.height() - 18) / 2, 40, 18);
    }
    return QRect(item.left() + scmListRowGutter, item.top() + (item.height() - scmListThumbHeight) / 2, scmListThumbWidth, scmListThumbHeight);
}

QRect ProfileChipDelegate::pinHitRect(const QRect& itemRect) const
{
    if (itemRect.isEmpty()) {
        return {};
    }
    const auto density = static_cast<Impl::Density>(qBound(0, property("density").toInt(), 2));
    if (density == Impl::Density::Cards) {
        return cardStarRectIn(itemRect);
    }
    return QRect(itemRect.right() - scmListStarBox - 8, itemRect.top() + (itemRect.height() - scmListStarBox) / 2, scmListStarBox, scmListStarBox);
}

static void drawHighlightedText(QPainter* painter, const QRect& rect, const QFont& font, const QColor& ink, const QColor& markerFill, const QString& elided, const QString& query)
{
    const QFontMetrics fm(font);
    if (!query.isEmpty()) {
        const int matchPos = elided.indexOf(query, 0, Qt::CaseInsensitive);
        if (matchPos >= 0) {
            const int matchX = rect.left() + fm.horizontalAdvance(elided.left(matchPos));
            const int matchW = fm.horizontalAdvance(elided.mid(matchPos, query.size()));
            const QRect highlightRect(qMax(rect.left(), matchX - 1), rect.top() + 1, qMin(rect.right() - matchX + 2, matchW + 2), qMax(1, rect.height() - 2));
            painter->fillRect(highlightRect, markerFill);
        }
    }
    painter->setFont(font);
    painter->setPen(ink);
    painter->drawText(rect, Qt::AlignLeft | Qt::AlignVCenter, elided);
}

static int drawPillBadge(QPainter* painter, const int x, const int centerY, const QFont& font, const QString& text, const QColor& bg, const QColor& fg, const QColor& border, const int maxRight)
{
    const QFontMetrics fm(font);
    const int w = fm.horizontalAdvance(text) + 10;
    const int h = qMax(16, fm.height() + 2);
    if (x + w > maxRight) {
        return x;
    }
    const QRect pillRect(x, centerY - h / 2, w, h);
    painter->save();
    painter->setPen(border.isValid() ? QPen(border, 1.0) : Qt::NoPen);
    painter->setBrush(bg);
    painter->drawRoundedRect(pillRect, uiDesign::scmRadiusChip, uiDesign::scmRadiusChip);
    painter->setFont(font);
    painter->setPen(fg);
    painter->drawText(pillRect, Qt::AlignCenter, text);
    painter->restore();
    return x + w + 5;
}

QSize ProfileChipDelegate::sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const
{
    const auto density = static_cast<Impl::Density>(qBound(0, property("density").toInt(), 2));
    const auto rowKind = static_cast<dlgConnectionProfiles::RowKind>(index.data(dlgConnectionProfiles::csmRowKindRole).toInt());
    if (rowKind == dlgConnectionProfiles::RowKind::SectionHeader || rowKind == dlgConnectionProfiles::RowKind::ArchivedHeader) {
        const int headerH = qMax(24, QFontMetrics(chipCaptionFont(option.font)).height() + 10);
        return {option.rect.width(), headerH};
    }
    if (rowKind == dlgConnectionProfiles::RowKind::ServerGroupHeader) {
        const int groupH = qMax(36, QFontMetrics(option.font).height() + 16);
        return {option.rect.width(), groupH};
    }

    QFont titleFont = option.font;
    titleFont.setWeight(QFont::DemiBold);
    const QFont subFont = chipCaptionFont(option.font);
    const bool invisibleEntry = index.data(Qt::DecorationRole).value<QIcon>().isNull();

    if (density == Impl::Density::Cards) {
        const int requestedW = property("cardWidth").toInt();
        const int cardW = qBound(148, requestedW > 0 ? requestedW : 176, 320);
        const int bannerH = qBound(38, (cardW - 12) / 4, 62);
        const int pillH = qMax(16, QFontMetrics(subFont).height() + 2);
        const int cardH = 6 + bannerH + 8 + QFontMetrics(titleFont).height() + 3 + QFontMetrics(subFont).height() + 6 + pillH + 8;
        if (invisibleEntry) {
            // An entry with no icon, such as the self-test one, is invisible, so it takes no width either -
            // not even a style sheet's padding. It keeps a row's height so grid scrolling stays a row per step
            return {0, cardH};
        }
        return {cardW, cardH};
    }

    if (invisibleEntry) {
        // In vertical list modes an invisible entry takes neither width nor height so it leaves no blank row
        return {0, 0};
    }

    if (density == Impl::Density::Compact) {
        const int rowH = qMax(30, QFontMetrics(titleFont).height() + 10);
        return {option.rect.width(), rowH};
    }

    // Default structured 2-line list row sized dynamically from font metrics
    const int textBlockHeight = QFontMetrics(titleFont).height() + 3 + QFontMetrics(subFont).height();
    const int rowHeight = qMax(48, textBlockHeight + 14);
    return {option.rect.width(), rowHeight};
}

void ProfileChipDelegate::paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const
{
    if (!index.isValid() || option.rect.isEmpty()) {
        return;
    }

    const auto rowKind = static_cast<dlgConnectionProfiles::RowKind>(index.data(dlgConnectionProfiles::csmRowKindRole).toInt());
    if (rowKind == dlgConnectionProfiles::RowKind::SectionHeader || rowKind == dlgConnectionProfiles::RowKind::ArchivedHeader) {
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing, true);
        const bool isArchivedHeader = (rowKind == dlgConnectionProfiles::RowKind::ArchivedHeader);
        const bool hovered = (option.state & QStyle::State_MouseOver) != 0;
        if (isArchivedHeader && hovered) {
            painter->setPen(Qt::NoPen);
            painter->setBrush(uiDesign::blend(mpImpl->tokens.field, mpImpl->tokens.accent, uiDesign::scmHoverWashStrength));
            painter->drawRoundedRect(QRectF(option.rect).adjusted(2, 2, -2, -1), uiDesign::scmRadiusChip, uiDesign::scmRadiusChip);
        }
        QFont headerFont = chipCaptionFont(option.font);
        headerFont.setWeight(QFont::DemiBold);
        const QFontMetrics fm(headerFont);
        const QString heading = index.data(Qt::DisplayRole).toString();
        int textX = option.rect.left() + scmListRowGutter;
        if (isArchivedHeader) {
            const bool collapsed = index.data(dlgConnectionProfiles::csmGroupCollapsedRole).toBool();
            const qreal ratio = painter->device() ? qMax(1.0, painter->device()->devicePixelRatioF()) : 1.0;
            const QString chevronPath = collapsed ? qsl(":/icons/about-chevron-right.svg") : qsl(":/icons/about-chevron-down.svg");
            const QPixmap chevron = uiDesign::themedGlyphPixmap(chevronPath, mMutedTextInk, 12, 10, ratio);
            painter->drawPixmap(QRect(textX, option.rect.top() + (option.rect.height() - 12) / 2 + 2, 12, 12), chevron);
            textX += 16;
        }
        const int textW = fm.horizontalAdvance(heading);
        const QRect textRect(textX, option.rect.top() + 4, qMin(textW + 4, option.rect.right() - textX - 8), option.rect.height() - 4);
        painter->setFont(headerFont);
        painter->setPen(mMutedTextInk);
        painter->drawText(textRect, Qt::AlignLeft | Qt::AlignVCenter, heading);

        const int lineX = textRect.right() + 8;
        const int lineY = textRect.center().y();
        if (lineX < option.rect.right() - 8) {
            painter->setPen(QPen(mpImpl->separatorInk, 1.0));
            painter->drawLine(lineX, lineY, option.rect.right() - 8, lineY);
        }
        painter->restore();
        return;
    }

    if (rowKind == dlgConnectionProfiles::RowKind::ServerGroupHeader) {
        const bool collapsed = index.data(dlgConnectionProfiles::csmGroupCollapsedRole).toBool();
        const bool hasOpen = index.data(dlgConnectionProfiles::csmGroupHasOpenRole).toBool();
        const int groupCount = index.data(dlgConnectionProfiles::csmGroupCountRole).toInt();
        const QString serverTitle = index.data(Qt::DisplayRole).toString();
        const QString endpoint = index.data(dlgConnectionProfiles::csmHostRole).toString();
        const QString iconPath = index.data(dlgConnectionProfiles::csmIconPathRole).toString();
        const bool hovered = option.state & QStyle::State_MouseOver;
        const qreal ratio = painter->device() ? qMax(1.0, painter->device()->devicePixelRatioF()) : 1.0;

        painter->save();
        painter->setRenderHint(QPainter::Antialiasing, true);
        painter->setRenderHint(QPainter::SmoothPixmapTransform, true);

        const QRectF bgRect = QRectF(option.rect).adjusted(2, 2, -2, -1);
        const QColor fill = hovered ? uiDesign::blend(mCardFill, mpImpl->tokens.accent, uiDesign::scmHoverWashStrength) : mCardFill;
        painter->setPen(QPen(mpImpl->separatorInk, 1.0));
        painter->setBrush(fill);
        painter->drawRoundedRect(bgRect, uiDesign::scmRadiusInput, uiDesign::scmRadiusInput);

        // Expand/collapse chevron glyph
        const QString chevronPath = collapsed ? qsl(":/icons/about-chevron-right.svg") : qsl(":/icons/about-chevron-down.svg");
        const QPixmap chevron = uiDesign::themedGlyphPixmap(chevronPath, mMutedTextInk, 14, 12, ratio);
        const int chevX = option.rect.left() + 10;
        painter->drawPixmap(QRect(chevX, option.rect.top() + (option.rect.height() - 14) / 2, 14, 14), chevron);

        // Compact 44x20 framed server banner or 22x22 monogram badge
        int x = chevX + 18;
        constexpr int grpBannerW = 44;
        constexpr int grpBannerH = 20;
        if (!iconPath.isEmpty()) {
            const QString cacheKey = qsl("gb|%1|%2").arg(iconPath).arg(qRound(ratio * 100));
            QPixmap thumb = mpImpl->pixmapCache.value(cacheKey);
            if (thumb.isNull()) {
                const QPixmap source(iconPath);
                if (!source.isNull()) {
                    thumb = containedBannerPixmap(source, QSize(grpBannerW, grpBannerH), ratio, mBorderInk, mpImpl->tokens.card, uiDesign::scmRadiusChip, 2.0, 2, 2);
                    mpImpl->pixmapCache.insert(cacheKey, thumb);
                }
            }
            if (!thumb.isNull()) {
                painter->drawPixmap(QRect(x, option.rect.top() + (option.rect.height() - grpBannerH) / 2, grpBannerW, grpBannerH), thumb);
                x += grpBannerW + 8;
            }
        } else {
            constexpr int grpBadge = 22;
            const QString cacheKey = qsl("gm|%1|%2").arg(serverTitle).arg(qRound(ratio * 100));
            QPixmap badge = mpImpl->pixmapCache.value(cacheKey);
            if (badge.isNull()) {
                badge = dlgConnectionProfiles::monogramBadgePixmap(serverTitle, std::nullopt, QSize(grpBadge, grpBadge), ratio, mpImpl->tokens);
                mpImpl->pixmapCache.insert(cacheKey, badge);
            }
            painter->drawPixmap(QRect(x, option.rect.top() + (option.rect.height() - grpBadge) / 2, grpBadge, grpBadge), badge);
            x += grpBadge + 8;
        }

        // Right-aligned count pill + optional live reachability pill + optional blue dot if any alt inside is currently open
        const QFont subFont = chipCaptionFont(option.font);
        QFont pillFont = subFont;
        pillFont.setPointSize(qMax(7, subFont.pointSize() - 1));
        pillFont.setWeight(QFont::DemiBold);
        const QFontMetrics pillFm(pillFont);
        QString countLabel;
        if (groupCount == 1) {
            //: Badge on a collapsed/expanded server stack header showing a single matching profile
            countLabel = dlgConnectionProfiles::tr("1 profile");
        } else {
            //: Badge on a collapsed/expanded server stack header showing how many profiles belong to that server
            countLabel = dlgConnectionProfiles::tr("%1 profiles").arg(groupCount);
        }
        const int countW = pillFm.horizontalAdvance(countLabel) + 10;
        int rightX = option.rect.right() - 10;
        drawPillBadge(painter, rightX - countW, option.rect.center().y(), pillFont, countLabel, mpImpl->subtlePillBg, mpImpl->subtlePillInk, QColor(), rightX + 1);
        rightX -= (countW + 6);

        const int liveReachState = index.data(dlgConnectionProfiles::csmLiveReachStateRole).toInt();
        const int liveLatencyMs = index.data(dlgConnectionProfiles::csmLiveLatencyMsRole).toInt();
        if (liveReachState == 1) {
            QString reachLabel;
            if (liveLatencyMs > 0) {
                //: Live server reachability pill badge on a grouped server header showing latency in milliseconds; %1 is ms
                reachLabel = dlgConnectionProfiles::tr("\u25cf %1ms").arg(liveLatencyMs);
            } else {
                //: Live server reachability pill badge on a grouped server header when reachable without measured latency
                reachLabel = dlgConnectionProfiles::tr("\u25cf Online");
            }
            const int reachW = pillFm.horizontalAdvance(reachLabel) + 10;
            if (rightX - reachW > x + 48) {
                drawPillBadge(painter, rightX - reachW, option.rect.center().y(), pillFont, reachLabel, mpImpl->openPillBg, mpImpl->openPillInk, mpImpl->openPillInk, rightX + 1);
                rightX -= (reachW + 6);
            }
        } else if (liveReachState < 0) {
            //: Live server reachability pill badge on a grouped server header when the server did not respond
            const QString reachLabel = dlgConnectionProfiles::tr("\u25cb Offline");
            const int reachW = pillFm.horizontalAdvance(reachLabel) + 10;
            if (rightX - reachW > x + 48) {
                drawPillBadge(painter, rightX - reachW, option.rect.center().y(), pillFont, reachLabel, mpImpl->subtlePillBg, mpImpl->subtlePillInk, QColor(), rightX + 1);
                rightX -= (reachW + 6);
            }
        }

        if (hasOpen) {
            constexpr int dotSize = 8;
            painter->setPen(Qt::NoPen);
            painter->setBrush(mpImpl->openPillInk);
            painter->drawEllipse(QRect(rightX - dotSize, option.rect.center().y() - dotSize / 2, dotSize, dotSize));
            rightX -= (dotSize + 8);
        }

        QFont titleFont = option.font;
        titleFont.setWeight(QFont::DemiBold);
        const QFontMetrics titleFm(titleFont);
        const QFontMetrics subFm(subFont);
        const int titleNaturalW = titleFm.horizontalAdvance(serverTitle);
        const int maxTitleW = qMax(40, rightX - x);
        const QString elidedTitle = titleFm.elidedText(serverTitle, Qt::ElideRight, maxTitleW);
        const int drawnTitleW = titleFm.horizontalAdvance(elidedTitle);
        painter->setFont(titleFont);
        painter->setPen(mTextInk);
        painter->drawText(QRect(x, option.rect.top(), drawnTitleW + 2, option.rect.height()), Qt::AlignLeft | Qt::AlignVCenter, elidedTitle);

        const int epX = x + drawnTitleW + 8;
        if (!endpoint.isEmpty() && epX + 32 < rightX) {
            painter->setFont(subFont);
            painter->setPen(mMutedTextInk);
            painter->drawText(QRect(epX, option.rect.top(), rightX - epX, option.rect.height()), Qt::AlignLeft | Qt::AlignVCenter, subFm.elidedText(endpoint, Qt::ElideRight, rightX - epX));
        }

        painter->restore();
        return;
    }

    // An entry with no icon, such as the self-test one, is deliberately invisible
    if (index.data(Qt::DecorationRole).value<QIcon>().isNull()) {
        return;
    }

    // Let the itemRowStyleSheet() paint only the rounded hover / selected row pill surface
    // without QStyledItemDelegate::paint() re-reading DisplayRole/DecorationRole underneath us.
    QStyleOptionViewItem bgOption(option);
    initStyleOption(&bgOption, index);
    bgOption.text.clear();
    bgOption.icon = QIcon();
    bgOption.features &= ~(QStyleOptionViewItem::HasDecoration | QStyleOptionViewItem::HasDisplay);
    const QStyle* pStyle = option.widget ? option.widget->style() : QApplication::style();
    pStyle->drawControl(QStyle::CE_ItemViewItem, &bgOption, painter, option.widget);

    const bool chosen = option.state & QStyle::State_Selected;
    const bool hovered = option.state & QStyle::State_MouseOver;
    const bool enabled = option.state & QStyle::State_Enabled;

    const bool isDraft = index.data(scmDraftProfileRole).toBool();
    const QString title = index.data(dlgConnectionProfiles::csmNameRole).toString();
    if (title.isEmpty()) {
        return;
    }
    //: Display title in the profile list while a newly created profile draft has not yet been named and saved
    const QString effectiveTitle = isDraft ? dlgConnectionProfiles::tr("New profile") : title;

    const QString iconPath = index.data(dlgConnectionProfiles::csmIconPathRole).toString();
    const QVariant colorVar = index.data(dlgConnectionProfiles::csmCustomColorRole);
    const std::optional<QColor> customColor = (colorVar.canConvert<QColor>() && colorVar.value<QColor>().isValid()) ? std::optional<QColor>(colorVar.value<QColor>()) : std::nullopt;
    const bool pinned = index.data(dlgConnectionProfiles::csmPinnedRole).toBool();
    const bool saved = index.data(dlgConnectionProfiles::csmHasSavedFolderRole).toBool();
    const bool isOpen = index.data(dlgConnectionProfiles::csmIsOpenRole).toBool();
    const bool tls = index.data(dlgConnectionProfiles::csmTlsRole).toBool();
    const bool autoLogin = index.data(dlgConnectionProfiles::csmAutoLoginRole).toBool();
    const bool ownUi = index.data(dlgConnectionProfiles::csmOwnUiRole).toBool();
    const int liveReachState = index.data(dlgConnectionProfiles::csmLiveReachStateRole).toInt();
    const int liveLatencyMs = index.data(dlgConnectionProfiles::csmLiveLatencyMsRole).toInt();
    const int savedCount = index.data(dlgConnectionProfiles::csmSavedCountRole).toInt();
    const QString host = index.data(dlgConnectionProfiles::csmHostRole).toString();
    const QString port = index.data(dlgConnectionProfiles::csmPortRole).toString();
    const QString login = index.data(dlgConnectionProfiles::csmLoginRole).toString();
    const QDateTime lastPlayed = index.data(dlgConnectionProfiles::csmLastPlayedRole).toDateTime();

    const bool indentedChild = index.data(dlgConnectionProfiles::csmIndentedChildRole).toBool();
    const auto density = static_cast<Impl::Density>(qBound(0, property("density").toInt(), 2));
    const qreal ratio = painter->device() ? qMax(1.0, painter->device()->devicePixelRatioF()) : 1.0;

    // Shared pill specifications across List, Compact, and Visual Cards
    struct PillSpec
    {
        QString label;
        QColor bg;
        QColor fg;
        QColor border;
    };
    QList<PillSpec> pills;
    if (isOpen) {
        pills.append({dlgConnectionProfiles::tr("\u25cf Open"), mpImpl->openPillBg, mpImpl->openPillInk, mpImpl->openPillInk});
    } else if (liveReachState == 1) {
        //: Live server reachability pill badge on a profile row showing latency in milliseconds; %1 is ms
        const QString reachLabel = liveLatencyMs > 0 ? dlgConnectionProfiles::tr("\u25cf %1ms").arg(liveLatencyMs) : dlgConnectionProfiles::tr("\u25cf Online");
        pills.append({reachLabel, mpImpl->openPillBg, mpImpl->openPillInk, mpImpl->openPillInk});
    } else if (liveReachState < 0) {
        //: Live server reachability pill badge on a profile row when the server did not respond
        pills.append({dlgConnectionProfiles::tr("\u25cb Offline"), mpImpl->subtlePillBg, mpImpl->subtlePillInk, QColor()});
    }
    if (savedCount > 0) {
        //: Pill badge on a Featured Games entry showing the user already has 1 saved profile for this game
        const QString savedText = savedCount == 1 ? dlgConnectionProfiles::tr("\u2713 Saved")
                                                  //: Pill badge on a Featured Games entry showing how many saved profiles the user has for this game; %1 is count
                                                  : dlgConnectionProfiles::tr("\u2713 %1 saved").arg(savedCount);
        pills.append({savedText, mpImpl->savedPillBg, mpImpl->savedPillInk, mpImpl->savedPillInk});
    }
    if (tls) {
        pills.append({dlgConnectionProfiles::tr("TLS"), mpImpl->subtlePillBg, mpImpl->subtlePillInk, QColor()});
    }
    if (autoLogin) {
        pills.append({dlgConnectionProfiles::tr("Auto"), mpImpl->subtlePillBg, mpImpl->subtlePillInk, QColor()});
    }
    if (ownUi) {
        pills.append({dlgConnectionProfiles::tr("GUI"), mpImpl->subtlePillBg, mpImpl->subtlePillInk, QColor()});
    }

    QFont titleFont = option.font;
    titleFont.setWeight(QFont::DemiBold);
    const QFontMetrics titleFm(titleFont);
    const QFont subFont = chipCaptionFont(option.font);
    const QFontMetrics subFm(subFont);
    QFont pillFont = subFont;
    pillFont.setPointSize(qMax(7, subFont.pointSize() - 1));
    pillFont.setWeight(QFont::DemiBold);
    const QColor titleInk = !enabled ? mDisabledTextInk : (chosen ? mpImpl->chosenTextInk : mTextInk);
    const QColor subInk = !enabled ? mDisabledTextInk : (chosen ? mpImpl->chosenMutedInk : mMutedTextInk);
    const QString relTime = lastPlayed.isValid() ? dlgConnectionProfiles::formatRelativeTimestamp(lastPlayed) : QString();
    const QString catalogMeta = index.data(scmCatalogSubtitleMetaRole).toString();

    // --- Visual Cards density (spacious 4:1 banner over high-contrast title, metadata & pills) ---
    if (density == Impl::Density::Cards) {
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing, true);
        painter->setRenderHint(QPainter::SmoothPixmapTransform, true);

        const QRectF cardRect = QRectF(option.rect).adjusted(1.5, 1.5, -1.5, -1.5);
        const QColor fill = chosen ? mpImpl->selectedSurface : (hovered ? uiDesign::blend(mCardFill, mpImpl->tokens.accent, uiDesign::scmHoverWashStrength) : mCardFill);
        painter->setBrush(fill);
        painter->setPen(chosen ? QPen(mpImpl->accentBar, 2.0) : QPen(mBorderInk, 1.0));
        painter->drawRoundedRect(cardRect, uiDesign::scmRadiusPanel, uiDesign::scmRadiusPanel);

        const int bannerW = qMax(40, option.rect.width() - 12);
        const int bannerH = qBound(38, bannerW / 4, 62);
        const QRect bannerRect(option.rect.left() + 6, option.rect.top() + 6, bannerW, bannerH);
        bool drewBanner = false;
        if (!iconPath.isEmpty()) {
            const QString cacheKey = qsl("cb|%1|%2x%3|%4").arg(iconPath).arg(bannerW).arg(bannerH).arg(qRound(ratio * 100));
            QPixmap banner = mpImpl->pixmapCache.value(cacheKey);
            if (banner.isNull()) {
                const QPixmap source(iconPath);
                if (!source.isNull()) {
                    banner = containedBannerPixmap(source, QSize(bannerW, bannerH), ratio, mBorderInk, mpImpl->tokens.card, uiDesign::scmRadiusChip, 2.0, 4, 3);
                    mpImpl->pixmapCache.insert(cacheKey, banner);
                }
            }
            if (!banner.isNull()) {
                painter->drawPixmap(bannerRect, banner);
                drewBanner = true;
            }
        }
        if (!drewBanner) {
            const QColor washBg = dlgConnectionProfiles::badgeBackgroundFor(title, customColor, mpImpl->tokens);
            const QColor washFg = dlgConnectionProfiles::badgeForegroundFor(washBg, customColor, mpImpl->tokens);
            painter->setPen(QPen(mBorderInk, 1.0));
            painter->setBrush(washBg);
            painter->drawRoundedRect(bannerRect, uiDesign::scmRadiusChip, uiDesign::scmRadiusChip);
            QFont monoFont = titleFont;
            monoFont.setPointSize(qMax(12, titleFont.pointSize() + 3));
            painter->setFont(monoFont);
            painter->setPen(washFg);
            painter->drawText(bannerRect, Qt::AlignCenter, dlgConnectionProfiles::monogramForProfile(title));
        }

        const bool showStar = (pinned || (hovered && saved)) && title != dlgConnectionProfiles::scmSelfTestProfile;
        if (showStar) {
            const QRect starRect = cardStarRectIn(option.rect);
            painter->setPen(Qt::NoPen);
            painter->setBrush(mpImpl->tokens.field);
            painter->drawRoundedRect(starRect, uiDesign::scmRadiusChip, uiDesign::scmRadiusChip);
            QFont starFont = option.font;
            starFont.setWeight(QFont::Bold);
            painter->setFont(starFont);
            painter->setPen(pinned ? mPinInk : mMutedTextInk);
            painter->drawText(starRect, Qt::AlignCenter, pinned ? QStringLiteral("\u2605") : QStringLiteral("\u2606"));
        }

        // On Featured Games cards, surface a crisp top-left checkmark badge when the user already has saved profile(s)
        if (savedCount > 0 && title != dlgConnectionProfiles::scmSelfTestProfile) {
            const QString cornerLabel = savedCount == 1 ? dlgConnectionProfiles::tr("\u2713 Saved") : dlgConnectionProfiles::tr("\u2713 %1").arg(savedCount);
            const QFontMetrics cornerFm(pillFont);
            const int badgeW = qMin(bannerRect.width() - (showStar ? 30 : 8), cornerFm.horizontalAdvance(cornerLabel) + 12);
            const int badgeH = qMax(16, cornerFm.height() + 4);
            const QRectF savedCornerRect(bannerRect.left() + 4, bannerRect.top() + 4, badgeW, badgeH);
            painter->setPen(QPen(mpImpl->savedPillInk, 1.0));
            painter->setBrush(mpImpl->savedPillBg);
            painter->drawRoundedRect(savedCornerRect, uiDesign::scmRadiusChip, uiDesign::scmRadiusChip);
            painter->setFont(pillFont);
            painter->setPen(mpImpl->savedPillInk);
            painter->drawText(savedCornerRect, Qt::AlignCenter, cornerLabel);
        }

        const int contentLeft = option.rect.left() + 8;
        const int contentRight = option.rect.right() - 8;
        const int contentW = qMax(0, contentRight - contentLeft);
        int y = bannerRect.bottom() + 7;

        const QRect titleRect(contentLeft, y, contentW, titleFm.height());
        drawHighlightedText(painter, titleRect, titleFont, titleInk, mMarkerFill, titleFm.elidedText(effectiveTitle, Qt::ElideRight, contentW), mHighlightQuery);
        y += titleFm.height() + 3;

        QStringList cardSubParts;
        if (isDraft) {
            //: Card subtitle shown in the profile list for an unsaved new profile draft
            cardSubParts << dlgConnectionProfiles::tr("Draft");
        } else if (!catalogMeta.isEmpty()) {
            cardSubParts << catalogMeta;
        } else if (!host.isEmpty()) {
            cardSubParts << (!port.isEmpty() && port != qsl("0") ? qsl("%1:%2").arg(host, port) : host);
        }
        if (!relTime.isEmpty()) {
            cardSubParts << relTime;
        }
        const QString cardSub = cardSubParts.join(qsl(" \u00b7 "));
        if (!cardSub.isEmpty()) {
            const QRect subRect(contentLeft, y, contentW, subFm.height());
            drawHighlightedText(painter, subRect, subFont, subInk, mMarkerFill, subFm.elidedText(cardSub, Qt::ElideRight, contentW), mHighlightQuery);
        }
        y += subFm.height() + 6;

        int pillX = contentLeft;
        const int pillCenterY = y + qMax(16, subFm.height() + 2) / 2;
        for (const auto& pill : pills) {
            pillX = drawPillBadge(painter, pillX, pillCenterY, pillFont, pill.label, pill.bg, pill.fg, pill.border, contentRight);
        }

        painter->restore();
        return;
    }

    // --- Compact single-line dense row (~30px tall) ---
    if (density == Impl::Density::Compact) {
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing, true);
        painter->setRenderHint(QPainter::SmoothPixmapTransform, true);

        if (indentedChild) {
            painter->setPen(QPen(mpImpl->separatorInk, 1.0));
            const int guideX = option.rect.left() + scmListRowGutter + 8;
            painter->drawLine(guideX, option.rect.top(), guideX, option.rect.bottom());
        }

        const int leadingX = option.rect.left() + scmListRowGutter + (indentedChild ? 20 : 0);
        constexpr int compactBannerW = 40;
        constexpr int compactBannerH = 18;
        constexpr int compactBadge = 20;
        const int visualSlotW = indentedChild ? compactBadge : compactBannerW;

        bool drewThumb = false;
        if (!iconPath.isEmpty() && !indentedChild) {
            const QString cacheKey = qsl("b|%1|%2x%3|%4").arg(iconPath).arg(compactBannerW).arg(compactBannerH).arg(qRound(ratio * 100));
            QPixmap thumb = mpImpl->pixmapCache.value(cacheKey);
            if (thumb.isNull()) {
                const QPixmap source(iconPath);
                if (!source.isNull()) {
                    thumb = containedBannerPixmap(source, QSize(compactBannerW, compactBannerH), ratio, mBorderInk, mpImpl->tokens.card, uiDesign::scmRadiusChip, 2.0, 2, 1);
                    mpImpl->pixmapCache.insert(cacheKey, thumb);
                }
            }
            if (!thumb.isNull()) {
                painter->drawPixmap(QRect(leadingX, option.rect.top() + (option.rect.height() - compactBannerH) / 2, compactBannerW, compactBannerH), thumb);
                drewThumb = true;
            }
        }
        if (!drewThumb) {
            const QString badgeSeed = (indentedChild && !login.isEmpty()) ? login : title;
            const QString colorKey = customColor.has_value() ? customColor->name() : QString();
            const QString cacheKey = qsl("m|%1|%2|%3|%4").arg(badgeSeed, colorKey).arg(compactBadge).arg(qRound(ratio * 100));
            QPixmap badge = mpImpl->pixmapCache.value(cacheKey);
            if (badge.isNull()) {
                badge = dlgConnectionProfiles::monogramBadgePixmap(badgeSeed, customColor, QSize(compactBadge, compactBadge), ratio, mpImpl->tokens);
                mpImpl->pixmapCache.insert(cacheKey, badge);
            }
            painter->drawPixmap(QRect(leadingX + (visualSlotW - compactBadge) / 2, option.rect.top() + (option.rect.height() - compactBadge) / 2, compactBadge, compactBadge), badge);
        }

        const QRect starRect = pinHitRect(option.rect);
        int rightEdge = option.rect.right() - 10;
        const bool showStar = (pinned || (hovered && saved)) && title != dlgConnectionProfiles::scmSelfTestProfile;
        if (showStar) {
            QFont starFont = option.font;
            starFont.setWeight(QFont::Bold);
            painter->setFont(starFont);
            painter->setPen(pinned ? (chosen ? mpImpl->pinInkSelected : mPinInk) : (chosen ? mpImpl->chosenMutedInk : mMutedTextInk));
            painter->drawText(starRect, Qt::AlignCenter, pinned ? QStringLiteral("\u2605") : QStringLiteral("\u2606"));
        }
        if (saved && title != dlgConnectionProfiles::scmSelfTestProfile) {
            rightEdge = starRect.left() - 6;
        }

        const QString trailingMeta = !relTime.isEmpty() ? relTime : (!host.isEmpty() ? (!port.isEmpty() && port != qsl("0") ? qsl("%1:%2").arg(host, port) : host) : QString());
        if (!trailingMeta.isEmpty()) {
            const QFontMetricsF subFmF(subFont);
            const int rawMetaW = qCeil(qMax(subFmF.horizontalAdvance(trailingMeta), subFmF.boundingRect(trailingMeta).width())) + 6;
            const int maxMetaW = qMin(260, qMax(140, option.rect.width() / 3));
            const int metaW = qMin(maxMetaW, rawMetaW);
            const QString drawnMeta = (rawMetaW > maxMetaW) ? subFm.elidedText(trailingMeta, Qt::ElideRight, metaW) : trailingMeta;
            const QRect metaRect(rightEdge - metaW, option.rect.top(), metaW, option.rect.height());
            painter->setFont(subFont);
            painter->setPen(subInk);
            painter->drawText(metaRect, Qt::AlignRight | Qt::AlignVCenter, drawnMeta);
            rightEdge = metaRect.left() - 8;
        }

        const int textLeft = leadingX + visualSlotW + 8;
        const QString displayTitle = (indentedChild && !login.isEmpty() && !effectiveTitle.contains(login, Qt::CaseInsensitive)) ? qsl("%1 \u00b7 %2").arg(login, effectiveTitle) : effectiveTitle;
        const int available = qMax(0, rightEdge - textLeft);
        int pillsW = 0;
        const QFontMetrics pillFm(pillFont);
        for (const auto& pill : pills) {
            pillsW += pillFm.horizontalAdvance(pill.label) + 15;
        }
        const int titleMaxW = pills.isEmpty() ? available : qMax(qMin(available, 90), available - pillsW - 6);
        const QString elidedTitle = titleFm.elidedText(displayTitle, Qt::ElideRight, qMax(0, titleMaxW));
        const int drawnTitleW = qCeil(QFontMetricsF(titleFont).horizontalAdvance(elidedTitle)) + 4;
        const QRect titleRect(textLeft, option.rect.top(), drawnTitleW, option.rect.height());
        drawHighlightedText(painter, titleRect, titleFont, titleInk, mMarkerFill, elidedTitle, mHighlightQuery);

        int pillX = titleRect.right() + 6;
        for (const auto& pill : pills) {
            pillX = drawPillBadge(painter, pillX, option.rect.center().y(), pillFont, pill.label, pill.bg, pill.fg, pill.border, rightEdge);
        }

        painter->restore();
        if (chosen && !option.rect.isEmpty()) {
            uiDesign::paintAccentBar(painter, option.rect, mpImpl->accentBar, uiDesign::scmRadiusPanel);
        }
        return;
    }

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setRenderHint(QPainter::SmoothPixmapTransform, true);

    // Subtle vertical thread guide linking sibling alt profiles under a server stack header
    if (indentedChild) {
        painter->setPen(QPen(mpImpl->separatorInk, 1.0));
        const int guideX = option.rect.left() + scmListRowGutter + 8;
        painter->drawLine(guideX, option.rect.top(), guideX, option.rect.bottom());
    }

    // 1. Leading thumbnail (48x26 framed banner artwork) or 32x32 muted WCAG monogram badge
    const int leadingX = option.rect.left() + scmListRowGutter + (indentedChild ? 20 : 0);
    const int visualSlotW = indentedChild ? 32 : scmListThumbWidth;
    const auto drawLeadingVisual = [&](const int slotW, const int bannerW, const int bannerH, const int badgeSize) {
        if (!iconPath.isEmpty() && !indentedChild) {
            const QString cacheKey = qsl("b|%1|%2x%3|%4").arg(iconPath).arg(bannerW).arg(bannerH).arg(qRound(ratio * 100));
            QPixmap thumb = mpImpl->pixmapCache.value(cacheKey);
            if (thumb.isNull()) {
                const QPixmap source(iconPath);
                if (!source.isNull()) {
                    thumb = containedBannerPixmap(source, QSize(bannerW, bannerH), ratio, mBorderInk, mpImpl->tokens.card, uiDesign::scmRadiusChip, 2.0, 2, 2);
                    mpImpl->pixmapCache.insert(cacheKey, thumb);
                }
            }
            if (!thumb.isNull()) {
                const QRect thumbRect(leadingX + (slotW - bannerW) / 2, option.rect.top() + (option.rect.height() - bannerH) / 2, bannerW, bannerH);
                painter->drawPixmap(thumbRect, thumb);
                return;
            }
        }
        // Fallback / custom profile / nested alt: calm theme-aware monogram badge
        const QString badgeSeed = (indentedChild && !login.isEmpty()) ? login : title;
        const QString colorKey = customColor.has_value() ? customColor->name() : QString();
        const QString cacheKey = qsl("m|%1|%2|%3|%4").arg(badgeSeed, colorKey).arg(badgeSize).arg(qRound(ratio * 100));
        QPixmap badge = mpImpl->pixmapCache.value(cacheKey);
        if (badge.isNull()) {
            badge = dlgConnectionProfiles::monogramBadgePixmap(badgeSeed, customColor, QSize(badgeSize, badgeSize), ratio, mpImpl->tokens);
            mpImpl->pixmapCache.insert(cacheKey, badge);
        }
        const QRect badgeRect(leadingX + (slotW - badgeSize) / 2, option.rect.top() + (option.rect.height() - badgeSize) / 2, badgeSize, badgeSize);
        painter->drawPixmap(badgeRect, badge);
    };

    drawLeadingVisual(visualSlotW, scmListThumbWidth, scmListThumbHeight, indentedChild ? 26 : scmListMonogramSize);

    // 2. Trailing star hit-target + relative timestamp
    const QRect starRect = pinHitRect(option.rect);
    int rightEdge = option.rect.right() - 10;
    const bool showStar = (pinned || (hovered && saved)) && title != dlgConnectionProfiles::scmSelfTestProfile;
    if (showStar) {
        QFont starFont = option.font;
        starFont.setWeight(QFont::Bold);
        painter->setFont(starFont);
        painter->setPen(pinned ? (chosen ? mpImpl->pinInkSelected : mPinInk) : (chosen ? mpImpl->chosenMutedInk : mMutedTextInk));
        painter->drawText(starRect, Qt::AlignCenter, pinned ? QStringLiteral("\u2605") : QStringLiteral("\u2606"));
    }
    if (saved && title != dlgConnectionProfiles::scmSelfTestProfile) {
        rightEdge = starRect.left() - 6;
    }

    const int textLeft = leadingX + visualSlotW + 10;
    const int totalTextHeight = titleFm.height() + 3 + subFm.height();
    const int topY = option.rect.top() + (option.rect.height() - totalTextHeight) / 2;

    int line1Right = rightEdge;
    if (!relTime.isEmpty()) {
        const QFontMetricsF subFmF(subFont);
        const int timeW = qCeil(qMax(subFmF.horizontalAdvance(relTime), subFmF.boundingRect(relTime).width())) + 6;
        const QRect timeRect(rightEdge - timeW, topY, timeW, titleFm.height());
        painter->setFont(subFont);
        painter->setPen(subInk);
        painter->drawText(timeRect, Qt::AlignRight | Qt::AlignVCenter, relTime);
        line1Right = timeRect.left() - 8;
    }

    int pillsTotalWidth = 0;
    const QFontMetrics pillFm(pillFont);
    for (const auto& pill : pills) {
        pillsTotalWidth += pillFm.horizontalAdvance(pill.label) + 15;
    }

    const QString displayTitle = (indentedChild && !login.isEmpty() && !title.contains(login, Qt::CaseInsensitive)) ? qsl("%1 \u00b7 %2").arg(login, title) : title;
    const int availableLine1 = qMax(0, line1Right - textLeft);
    const int titleMaxW = pills.isEmpty() ? availableLine1 : qMax(qMin(availableLine1, 100), availableLine1 - pillsTotalWidth - 6);
    const QString elidedTitle = titleFm.elidedText(displayTitle, Qt::ElideRight, qMax(0, titleMaxW));
    const int drawnTitleW = qCeil(QFontMetricsF(titleFont).horizontalAdvance(elidedTitle)) + 4;
    const QRect titleRect(textLeft, topY, drawnTitleW, titleFm.height());
    drawHighlightedText(painter, titleRect, titleFont, titleInk, mMarkerFill, elidedTitle, mHighlightQuery);

    int pillX = titleRect.right() + 8;
    const int pillCenterY = titleRect.center().y();
    for (const auto& pill : pills) {
        pillX = drawPillBadge(painter, pillX, pillCenterY, pillFont, pill.label, pill.bg, pill.fg, pill.border, line1Right);
    }

    // 3. Quiet secondary subtitle line: host:port · character (character/profile focused when nested under server)
    QStringList subParts;
    if (isDraft) {
        //: Subtitle shown in the profile list for an unsaved new profile draft
        subParts << dlgConnectionProfiles::tr("Draft \u2014 finish setup in the details panel");
    } else if (indentedChild) {
        subParts << title;
    } else if (!host.isEmpty()) {
        subParts << (!port.isEmpty() && port != qsl("0") ? qsl("%1:%2").arg(host, port) : host);
    } else if (saved && title != dlgConnectionProfiles::scmSelfTestProfile) {
        //: Subtitle shown on a saved profile that has no server address configured
        subParts << dlgConnectionProfiles::tr("Offline profile");
    }
    if (!indentedChild && !login.isEmpty()) {
        subParts << login;
    }
    if (!indentedChild && !catalogMeta.isEmpty()) {
        subParts << catalogMeta;
    }
    const QStringList rowTags = index.data(dlgConnectionProfiles::csmTagsRole).toStringList();
    if (!indentedChild && !rowTags.isEmpty()) {
        QStringList hashTags;
        hashTags.reserve(qMin(static_cast<int>(rowTags.size()), 3));
        for (int t = 0; t < qMin(static_cast<int>(rowTags.size()), 3); ++t) {
            hashTags << qsl("#%1").arg(rowTags.at(t));
        }
        subParts << hashTags.join(QLatin1Char(' '));
    }
    const QString subtitle = subParts.join(qsl(" \u00b7 "));
    if (!subtitle.isEmpty() && rightEdge > textLeft) {
        const QRect subRect(textLeft, topY + titleFm.height() + 3, rightEdge - textLeft, subFm.height());
        const QString elidedSub = subFm.elidedText(subtitle, Qt::ElideRight, subRect.width());
        drawHighlightedText(painter, subRect, subFont, subInk, mMarkerFill, elidedSub, mHighlightQuery);
    }

    painter->restore();

    // Crisp 3px leading accent bar over the selected row's wash (matches Settings & Package Manager)
    if (chosen && !option.rect.isEmpty()) {
        uiDesign::paintAccentBar(painter, option.rect, mpImpl->accentBar, uiDesign::scmRadiusPanel);
    }
}

// Listing what is expected rather than what to watch out for keeps an
// unrecognised file - a stored password, a character name the user typed - on
// the side of asking. ProfileDeletionSafetyTest fails if the connection form
// comes to write anything this does not name:
const QStringList dlgConnectionProfiles::scmConnectionDetailFiles{qsl("url"), qsl("port"), qsl("ssl_tsl"), qsl("description"), qsl("website"), qsl("autologin"), qsl("autoreconnect"), qsl("tags")};

static QStringList parseProfileTags(const QString& raw)
{
    QStringList result;
    QSet<QString> seen;
    const QStringList lines = raw.split(QRegularExpression(qsl("[\\r\\n]+")), Qt::SkipEmptyParts);
    for (const QString& line : lines) {
        const QString clean = line.trimmed();
        if (clean.isEmpty()) {
            continue;
        }
        const QString lower = clean.toLower();
        if (!seen.contains(lower)) {
            seen.insert(lower);
            result.append(clean);
        }
    }
    return result;
}

static QStringList readProfileTags(const QString& profileName)
{
    if (profileName.isEmpty() || profileName == dlgConnectionProfiles::scmSelfTestProfile) {
        return {};
    }
    return parseProfileTags(MudletApp::readProfileData(profileName, qsl("tags")));
}

static QString serializeProfileTags(const QStringList& tags)
{
    QStringList cleaned;
    QSet<QString> seen;
    for (const QString& tag : tags) {
        const QString trimmed = tag.trimmed();
        if (trimmed.isEmpty()) {
            continue;
        }
        const QString lower = trimmed.toLower();
        if (!seen.contains(lower)) {
            seen.insert(lower);
            cleaned.append(trimmed);
        }
    }
    return cleaned.join(QLatin1Char('\n'));
}

static QStringList archivedProfilesList()
{
    auto* pSettings = MudletApp::getQSettings();
    return pSettings ? pSettings->value(QLatin1String(scmSettingsKey_archivedProfiles)).toStringList() : QStringList();
}

static bool isProfileArchivedOnDisk(const QString& profileName)
{
    return !profileName.isEmpty() && archivedProfilesList().contains(profileName, Qt::CaseInsensitive);
}

static QStringList hiddenCatalogGamesList()
{
    auto* pSettings = MudletApp::getQSettings();
    return pSettings ? pSettings->value(QLatin1String(scmSettingsKey_hiddenCatalogGames)).toStringList() : QStringList();
}

static bool isCatalogGameHidden(const QString& gameName)
{
    return !gameName.isEmpty() && hiddenCatalogGamesList().contains(gameName, Qt::CaseInsensitive);
}

static bool catalogGameHasCardArt(const GameDetail& game)
{
    return !game.icon.isEmpty() && QFileInfo::exists(game.icon);
}

const QString dlgConnectionProfiles::scmSelfTestProfile = qsl("Mudlet self-test");

std::optional<QColor> getCustomColor(const QString& profileName);

// Resolved textually rather than with QDir::canonicalPath() so that the answer
// does not depend on the folder existing - a predefined game has none until it
// is saved - and so that a symlinked profile folder still resolves.
QString dlgConnectionProfiles::profileFolderPath(const QString& profilesPath, const QString& profile)
{
    // Must precede the parent check below, which QDir::cleanPath() would
    // otherwise satisfy by collapsing "../profiles/Foo" straight back in:
    if (profile.isEmpty() || profile.contains(QLatin1Char('/')) || profile.contains(QLatin1Char('\\'))) {
        return {};
    }

    const QString profilesDir = QDir::cleanPath(profilesPath);
    const QString candidate = QDir::cleanPath(qsl("%1/%2").arg(profilesDir, profile));
    if (candidate == profilesDir || QFileInfo(candidate).path() != profilesDir) {
        return {};
    }
    return candidate;
}

static bool isExportExcludedRelativePath(const QString& relativePath)
{
    const QString top = relativePath.section(QLatin1Char('/'), 0, 0);
    if (relativePath == top) {
        return MudletApp::profileDataItemHoldsSecret(top) || top == qsl("encryption_key") || top == qsl("reconnect");
    }
    return top == qsl("passwords");
}

static bool isAlreadyCompressedSuffix(const QString& fileName)
{
    static const QStringList suffixes{qsl("mp3"),
                                      qsl("ogg"),
                                      qsl("opus"),
                                      qsl("m4a"),
                                      qsl("aac"),
                                      qsl("flac"),
                                      qsl("png"),
                                      qsl("jpg"),
                                      qsl("jpeg"),
                                      qsl("gif"),
                                      qsl("webp"),
                                      qsl("mp4"),
                                      qsl("webm"),
                                      qsl("zip"),
                                      qsl("mpackage"),
                                      qsl("woff2")};
    return suffixes.contains(QFileInfo(fileName).suffix(), Qt::CaseInsensitive);
}

static QString suggestedProfileExportFileName(const QString& profileName)
{
    static const QRegularExpression unsafeChars(qsl(R"([\\/:*?"<>|])"));
    QString sanitized = profileName;
    sanitized.replace(unsafeChars, qsl("_"));
    return qsl("%1-mudlet-profile.zip").arg(sanitized);
}

static bool xmlFileNeedsProxyPasswordSanitizing(const QString& path, bool* pReadOk, QString* pError)
{
    QFile xmlFile(path);
    if (!xmlFile.open(QIODevice::ReadOnly)) {
        if (pReadOk) {
            *pReadOk = false;
        }
        if (pError) {
            *pError = xmlFile.errorString();
        }
        return false;
    }
    if (pReadOk) {
        *pReadOk = true;
    }
    static constexpr qsizetype chunkSize = 64 * 1024;
    static constexpr qsizetype overlap = 128;
    static const QRegularExpression emptyAttrRx(qsl(R"(^mProxyPassword\s*=\s*(?:""|''))"));
    QByteArray tail;
    while (!xmlFile.atEnd()) {
        const QByteArray chunk = xmlFile.read(chunkSize);
        if (chunk.isEmpty() && xmlFile.error() != QFile::NoError) {
            if (pReadOk) {
                *pReadOk = false;
            }
            if (pError) {
                *pError = xmlFile.errorString();
            }
            return false;
        }
        const QByteArray window = tail + chunk;
        qsizetype pos = 0;
        while ((pos = window.indexOf("mProxyPassword", pos)) >= 0) {
            const QByteArray slice = window.mid(pos, qMin<qsizetype>(window.size() - pos, 64));
            if (!emptyAttrRx.match(QString::fromLatin1(slice)).hasMatch()) {
                return true;
            }
            pos += 14;
        }
        tail = window.size() > overlap ? window.right(overlap) : window;
    }
    return false;
}

static QByteArray stripLegacyXmlSecrets(const QByteArray& rawXml)
{
    if (!rawXml.contains("mProxyPassword")) {
        return rawXml;
    }
    QString text = QString::fromUtf8(rawXml);
    static const QRegularExpression proxyPassAttrRx(qsl(R"(\bmProxyPassword\s*=\s*(?:"[^"]*"|'[^']*'))"));
    text.replace(proxyPassAttrRx, qsl(R"(mProxyPassword="")"));
    return text.toUtf8();
}

static QString profileBackupDirectoryPath(const QString& profileName)
{
    const QString backupsRoot = QDir(MudletApp::getMudletPath(enums::mainPath)).filePath(qsl("profile-backups"));
    const QString encodedName = QString::fromLatin1(QUrl::toPercentEncoding(profileName));
    return QDir(backupsRoot).filePath(qsl("profile-%1").arg(encodedName));
}

static bool exportProfileFolderToZip(const QString& profileName, const QString& archivePathFileName, QString* pErrorMessage)
{
    const QString profilesPath = MudletApp::getMudletPath(enums::profilesPath);
    const QString homePath = dlgConnectionProfiles::profileFolderPath(profilesPath, profileName);
    if (homePath.isEmpty() || !QDir(homePath).exists()) {
        if (pErrorMessage) {
            //: Error message when exporting a profile .zip fails because the profile folder does not exist on disk
            *pErrorMessage = dlgConnectionProfiles::tr("No saved profile folder was found for \"%1\".").arg(profileName);
        }
        return false;
    }

    const QDir home(homePath);
    const QString archiveCanonical = QFileInfo(archivePathFileName).canonicalFilePath();
    const QString profilesCanonical = QFileInfo(profilesPath).canonicalFilePath();

    QMap<QString, QString> files;
    QDirIterator walk(homePath, QDir::Files | QDir::Hidden | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    while (walk.hasNext()) {
        const QString path = walk.next();
        const QString relative = home.relativeFilePath(path);
        const QString canonical = walk.fileInfo().canonicalFilePath();
        if (canonical.isEmpty() || isExportExcludedRelativePath(relative) || (!archiveCanonical.isEmpty() && canonical == archiveCanonical)) {
            continue;
        }
        if (walk.fileInfo().isSymLink() && !profilesCanonical.isEmpty() && canonical.startsWith(profilesCanonical + QLatin1Char('/'))
            && isExportExcludedRelativePath(canonical.mid(profilesCanonical.size() + 1).section(QLatin1Char('/'), 1))) {
            continue;
        }
        files.insert(relative, path);
    }

    const bool hasSavedXml = std::any_of(files.keyBegin(), files.keyEnd(), [](const QString& relative) {
        const QStringList segments = relative.split(QLatin1Char('/'));
        return segments.size() == 2 && segments.at(0) == qsl("current") && segments.at(1).endsWith(qsl(".xml"), Qt::CaseInsensitive);
    });
    if (!hasSavedXml) {
        if (pErrorMessage) {
            //: Error message when exporting or backing up a profile that has never been opened and saved (no current/*.xml exists yet); %1 is profile name
            *pErrorMessage = dlgConnectionProfiles::tr("Open \"%1\" and save it at least once before exporting or backing up (no saved profile XML exists yet).").arg(profileName);
        }
        return false;
    }

    int zipError = 0;
    zip* archive = zip_open(archivePathFileName.toUtf8().constData(), ZIP_CREATE | ZIP_TRUNCATE, &zipError);
    if (!archive) {
        zip_error_t err;
        zip_error_init_with_code(&err, zipError);
        if (pErrorMessage) {
            //: Error message when exporting a profile .zip archive cannot create the file; %1 is file path, %2 is error detail
            *pErrorMessage = dlgConnectionProfiles::tr("Could not create \"%1\": %2").arg(archivePathFileName, QString::fromUtf8(zip_error_strerror(&err)));
        }
        zip_error_fini(&err);
        return false;
    }

    // Keeps sanitized copies of legacy XML files containing non-empty mProxyPassword
    // file-backed until zip_close() completes, avoiding holding all XML saves in RAM.
    std::unique_ptr<QTemporaryDir> sanitizedDir;
    int sanitizedCounter = 0;

    const QString root = profileName + QLatin1Char('/');
    for (const auto& [relative, path] : files.asKeyValueRange()) {
        QString sourcePath = path;
        if (relative.endsWith(qsl(".xml"), Qt::CaseInsensitive)) {
            bool readOk = false;
            QString readErr;
            const bool needsSanitizing = xmlFileNeedsProxyPasswordSanitizing(path, &readOk, &readErr);
            if (!readOk) {
                if (pErrorMessage) {
                    *pErrorMessage = readErr;
                }
                zip_discard(archive);
                return false;
            }
            if (needsSanitizing) {
                if (!sanitizedDir) {
                    sanitizedDir = std::make_unique<QTemporaryDir>();
                    if (!sanitizedDir->isValid()) {
                        if (pErrorMessage) {
                            *pErrorMessage = sanitizedDir->errorString();
                        }
                        zip_discard(archive);
                        return false;
                    }
                }
                QFile xmlFile(path);
                if (!xmlFile.open(QIODevice::ReadOnly)) {
                    if (pErrorMessage) {
                        *pErrorMessage = xmlFile.errorString();
                    }
                    zip_discard(archive);
                    return false;
                }
                const QByteArray rawBytes = xmlFile.readAll();
                if (xmlFile.error() != QFile::NoError) {
                    if (pErrorMessage) {
                        *pErrorMessage = xmlFile.errorString();
                    }
                    zip_discard(archive);
                    return false;
                }
                const QByteArray sanitized = stripLegacyXmlSecrets(rawBytes);
                const QString tempFilePath = sanitizedDir->filePath(qsl("sanitized-%1.xml").arg(++sanitizedCounter));
                QSaveFile outFile(tempFilePath);
                if (!outFile.open(QIODevice::WriteOnly) || outFile.write(sanitized) != sanitized.size() || !outFile.commit()) {
                    if (pErrorMessage) {
                        *pErrorMessage = outFile.errorString();
                    }
                    zip_discard(archive);
                    return false;
                }
                sourcePath = tempFilePath;
            }
        }
        zip_source* source = zip_source_file(archive, sourcePath.toUtf8().constData(), 0, -1);
        if (!source) {
            if (pErrorMessage) {
                *pErrorMessage = QString::fromUtf8(zip_strerror(archive));
            }
            zip_discard(archive);
            return false;
        }
        const zip_int64_t index = zip_file_add(archive, (root + relative).toUtf8().constData(), source, ZIP_FL_ENC_UTF_8 | ZIP_FL_OVERWRITE);
        if (index < 0) {
            zip_source_free(source);
            if (pErrorMessage) {
                *pErrorMessage = QString::fromUtf8(zip_strerror(archive));
            }
            zip_discard(archive);
            return false;
        }
        if (sourcePath != path) {
            // Preserve the original save's mtime so sanitized legacy XMLs do not outrank newer saves on restore
            const QDateTime originalMtime = QFileInfo(path).lastModified();
            if (originalMtime.isValid()) {
                zip_file_set_mtime(archive, static_cast<zip_uint64_t>(index), static_cast<time_t>(originalMtime.toSecsSinceEpoch()), 0);
            }
        }
        const bool store = isAlreadyCompressedSuffix(relative);
        zip_set_file_compression(archive, static_cast<zip_uint64_t>(index), store ? ZIP_CM_STORE : ZIP_CM_DEFLATE, store ? 0 : 9);
    }

    if (zip_close(archive) != 0) {
        if (pErrorMessage) {
            *pErrorMessage = QString::fromUtf8(zip_strerror(archive));
        }
        zip_discard(archive);
        return false;
    }
    return true;
}

struct dlgConnectionProfiles::RedesignState
{
    QLineEdit* pSearchInput = nullptr;
    QAction* pSearchIconAction = nullptr;
    QAction* pSearchClearAction = nullptr;
    QLabel* pSearchCountLabel = nullptr;
    QToolButton* pOpenFilterChip = nullptr;
    bool filterOpenOnly = false;
    QToolButton* pRecentWeekFilterChip = nullptr;
    bool filterPlayedThisWeek = false;
    QToolButton* pLiveStatusChip = nullptr;
    bool liveServerStatusEnabled = false;
    struct LiveProbeCacheEntry
    {
        int state = 0; // 1 = online, -1 = offline
        int latencyMs = 0;
        QDateTime checkedUtc;
    };
    struct LiveProbeTarget
    {
        QString cacheKey;
        QString host;
        quint16 port = 0;
        bool tls = false;
    };
    struct ActiveLiveProbe
    {
        QString cacheKey;
        QPointer<QTcpSocket> socket;
        QPointer<QTimer> timer;
        QElapsedTimer elapsed;
    };
    QHash<QString, LiveProbeCacheEntry> liveProbeCache;
    QList<LiveProbeTarget> liveProbeQueue;
    QList<std::shared_ptr<ActiveLiveProbe>> activeLiveProbes;
    quint64 liveProbeGeneration = 0;
    std::function<void()> pumpLiveProbesFn;
    QToolButton* pGroupByServerChip = nullptr;
    bool groupByServer = true;
    QSet<QString> expandedServerGroups;
    QSet<QString> collapsedDuringFilter;
    bool archivedCollapsedDuringFilter = false;
    QString lastFilterSearchQuery;

    bool expandServerGroupForItem(const QListWidgetItem* pItem)
    {
        if (!pItem || !pItem->data(dlgConnectionProfiles::csmIndentedChildRole).toBool()) {
            return false;
        }
        const QString groupKey = pItem->data(dlgConnectionProfiles::csmGroupKeyRole).toString();
        if (groupKey.isEmpty()) {
            return false;
        }
        bool changed = collapsedDuringFilter.remove(groupKey);
        if (!expandedServerGroups.contains(groupKey)) {
            expandedServerGroups.insert(groupKey);
            if (auto* pSettings = MudletApp::getQSettings()) {
                pSettings->setValue(QLatin1String(scmSettingsKey_expandedServers), QStringList(expandedServerGroups.cbegin(), expandedServerGroups.cend()));
            }
            changed = true;
        }
        return changed;
    }
    QWidget* pDiscoverFacetsBar = nullptr;
    QList<QPair<QString, QToolButton*>> languageFacetChips;
    QToolButton* pFacetOwnUiChip = nullptr;
    QToolButton* pFacetTlsChip = nullptr;
    QList<QPair<QString, QToolButton*>> playstyleFacetChips;
    QList<QPair<QString, QToolButton*>> genreFacetChips;
    QToolButton* pFacetScreenReaderChip = nullptr;
    QToolButton* pResetFacetsButton = nullptr;
    QString lastBannerProfileName;
    QString lastBannerIconPath;
    QSet<QString> activeLanguages;
    bool filterOwnUi = false;
    bool filterTls = false;
    QSet<QString> activePlaystyles;
    QSet<QString> activeGenres;
    bool filterScreenReader = false;

    bool hasDiscoverFacets() const { return !activeLanguages.isEmpty() || filterOwnUi || filterTls || !activePlaystyles.isEmpty() || !activeGenres.isEmpty() || filterScreenReader; }

    void clearDiscoverFacets()
    {
        for (const auto& entry : languageFacetChips) {
            if (entry.second) {
                const QSignalBlocker blocker(entry.second);
                entry.second->setChecked(false);
            }
        }
        activeLanguages.clear();
        if (pFacetOwnUiChip) {
            const QSignalBlocker blocker(pFacetOwnUiChip);
            pFacetOwnUiChip->setChecked(false);
        }
        filterOwnUi = false;
        if (pFacetTlsChip) {
            const QSignalBlocker blocker(pFacetTlsChip);
            pFacetTlsChip->setChecked(false);
        }
        filterTls = false;
        for (const auto& entry : playstyleFacetChips) {
            if (entry.second) {
                const QSignalBlocker blocker(entry.second);
                entry.second->setChecked(false);
            }
        }
        activePlaystyles.clear();
        for (const auto& entry : genreFacetChips) {
            if (entry.second) {
                const QSignalBlocker blocker(entry.second);
                entry.second->setChecked(false);
            }
        }
        activeGenres.clear();
        if (pFacetScreenReaderChip) {
            const QSignalBlocker blocker(pFacetScreenReaderChip);
            pFacetScreenReaderChip->setChecked(false);
        }
        filterScreenReader = false;
    }
    QFrame* pEmptyFilterFrame = nullptr;
    QLabel* pEmptyFilterLabel = nullptr;
    QPushButton* pClearFiltersButton = nullptr;
    QPushButton* pCreateFromSearchButton = nullptr;
    QFrame* pSavedBannerFrame = nullptr;
    QLabel* pSavedBannerLabel = nullptr;
    QPushButton* pJumpToSavedButton = nullptr;
    QStringList jumpTargetProfiles;
    QList<QShortcut*> pinnedShortcuts;
    QShortcut* pFocusSearchShortcut = nullptr;
    QShortcut* pMyTabShortcut = nullptr;
    QShortcut* pFeaturedTabShortcut = nullptr;
    QHash<QString, QStringList> catalogSavedProfiles;
    QString lastUrlText;
    QFrame* pQuickConnectBar = nullptr;
    QLineEdit* pQuickConnectInput = nullptr;
    QAction* pQuickConnectIconAction = nullptr;
    QPushButton* pQuickConnectButton = nullptr;
    QCheckBox* pQuickConnectSave = nullptr;
    QToolButton* pQuickConnectDuplicateChip = nullptr;
    QString quickConnectDuplicateProfile;
    QString pendingQuickConnectProfile;
    std::optional<bool> pendingLaunchAfterDraftSave;
    bool pendingDraftSaveInFlight = false;
    std::function<void(bool)> setDraftSaveLockedFn;
    QScrollArea* pInspectorScroll = nullptr;
    QWidget* pInspectorContent = nullptr;
    QWidget* pInspectorHeader = nullptr;
    QLabel* pInspectorTitleLabel = nullptr;
    QLabel* pInspectorSubtitleLabel = nullptr;
    QFrame* pCredentialsCard = nullptr;
    QLabel* pCredentialsTitle = nullptr;
    QLabel* pKeychainBadge = nullptr;
    QFrame* pStartupCard = nullptr;
    QToolButton* pStartupDisclosureBtn = nullptr;
    QWidget* pStartupBody = nullptr;
    QFrame* pAboutGameCard = nullptr;
    QLabel* pAboutGameTitle = nullptr;
    QLabel* pAboutGameText = nullptr;
    QFrame* pPersonalNotesCard = nullptr;
    QWidget* pNoteLinksBar = nullptr;
    uiDesign::FlowLayout* pNoteLinksLayout = nullptr;
    QStringList lastRenderedNoteLinks;
    QToolButton* pCheckServerButton = nullptr;
    QLabel* pServerStatusLabel = nullptr;
    QPointer<QTcpSocket> pServerProbeSocket;
    QPointer<QTimer> pServerProbeTimer;
    QElapsedTimer serverProbeElapsed;
    quint64 serverProbeGeneration = 0;
    std::function<void(bool)> cancelServerCheckFn;
    std::function<void()> startServerCheckFn;
    QFrame* pTagsCard = nullptr;
    QLabel* pTagsTitle = nullptr;
    uiDesign::ChipRow* pTagsChipRow = nullptr;
    QWidget* pMyTagsFilterBar = nullptr;
    uiDesign::FlowLayout* pMyTagsFilterLayout = nullptr;
    QList<QPair<QString, QToolButton*>> myTagFilterChips;
    QSet<QString> activeMyTags;
    QWidget* pDensitySwitcher = nullptr;
    QButtonGroup* pDensityGroup = nullptr;
    QToolButton* pDensityListBtn = nullptr;
    QToolButton* pDensityCompactBtn = nullptr;
    QToolButton* pDensityCardsBtn = nullptr;
    uiDesign::GripSplitter* pMainSplitter = nullptr;
    int currentDensity = 0;
    bool archivedSectionCollapsed = true;
    QFrame* pHiddenCatalogBar = nullptr;
    QLabel* pHiddenCatalogLabel = nullptr;
    QToolButton* pRestoreHiddenCatalogBtn = nullptr;
    QToolButton* pInspectorArchiveButton = nullptr;
    QToolButton* pInspectorMoreButton = nullptr;
    std::function<void()> showInspectorActionsMenuFn;
    QPushButton* pNoticeUndoButton = nullptr;
    std::function<void()> pendingUndoAction;
    std::function<void(const QString&, bool)> setProfileArchivedFn;
    std::function<void(const QString&, bool)> setCatalogGameHiddenFn;
    QPushButton* pImportButton = nullptr;
    QLabel* pDropHintBanner = nullptr;
    QFrame* pNewProfileBanner = nullptr;
    QLabel* pNewProfileTitle = nullptr;
    QLabel* pNewProfileSubtitle = nullptr;
    QComboBox* pNewProfileTemplateCombo = nullptr;
    QPushButton* pCreateProfileButton = nullptr;
    QPushButton* pCancelNewProfileButton = nullptr;
    bool creatingNewProfile = false;
    bool suppressInitialNewProfileErrors = false;
    QString previousSelectionBeforeNew;
    QString newProfileTemplateSource;
    std::function<void()> cancelNewProfileDraftFn;
    std::function<void(const QString&)> exportProfileZipFn;
    std::function<void(bool)> setDropHighlightFn;
    QLabel* pNameErrorLabel = nullptr;
    QLabel* pHostErrorLabel = nullptr;
    QLabel* pPortErrorLabel = nullptr;

    static void setInlineError(QLabel* pLabel, const QString& message)
    {
        if (!pLabel) {
            return;
        }
        if (message.isEmpty()) {
            pLabel->clear();
            pLabel->setToolTip(QString());
            pLabel->hide();
        } else {
            pLabel->setText(message);
            pLabel->setToolTip(utils::richText(message));
            pLabel->show();
        }
    }

    void clearInlineErrors() const
    {
        setInlineError(pNameErrorLabel, QString());
        setInlineError(pHostErrorLabel, QString());
        setInlineError(pPortErrorLabel, QString());
    }

    void applyDensityToView(QListWidget* pList, ProfileChipDelegate* pDelegate, const int mode)
    {
        currentDensity = qBound(0, mode, 2);
        if (pDelegate) {
            pDelegate->setProperty("density", currentDensity);
        }
        if (!pList) {
            return;
        }
        if (currentDensity == 2) {
            pList->setViewMode(QListView::IconMode);
            pList->setFlow(QListView::LeftToRight);
            pList->setWrapping(true);
            pList->setResizeMode(QListView::Adjust);
            pList->setMovement(QListView::Static);
            pList->setSpacing(6);
            updateCardsWidth(pList, pDelegate);
        } else {
            pList->setViewMode(QListView::ListMode);
            pList->setFlow(QListView::TopToBottom);
            pList->setWrapping(false);
            pList->setResizeMode(QListView::Adjust);
            pList->setSpacing(0);
            pList->setGridSize(QSize());
        }
        pList->doItemsLayout();
        pList->viewport()->update();
    }

    void updateCardsWidth(QListWidget* pList, ProfileChipDelegate* pDelegate) const
    {
        if (!pList || !pDelegate || currentDensity != 2) {
            return;
        }
        const int avail = qMax(200, pList->viewport()->width() - 12);
        const int cols = (avail >= 560) ? 3 : ((avail >= 340) ? 2 : 1);
        const int cardW = qMax(148, (avail - (cols - 1) * 6 - 4) / cols);
        if (pDelegate->property("cardWidth").toInt() != cardW) {
            pDelegate->setProperty("cardWidth", cardW);
            pList->doItemsLayout();
            pList->viewport()->update();
        }
    }
};

dlgConnectionProfiles::dlgConnectionProfiles(QWidget* parent)
: QDialog(parent)
, mpState(std::make_unique<RedesignState>())
{
    setupUi(this);

    // Replace the fixed horizontal layout and 328px inspector clamp with Mudlet's resizable GripSplitter.
    // Move the outer horizontal margins inside the splitter panes and footer (matching dlgPackageManager)
    // so both panes breathe beside the grip seam and RTL QSplitter geometry never clips the tab strip edge.
    verticalLayout_2->setContentsMargins(0, 12, 0, 12);
    horizontalLayout_3->setContentsMargins(12, 0, 12, 0);
    verticalLayout_3->setContentsMargins(12, 0, 4, 0);
    verticalLayout->setContentsMargins(4, 0, 12, 0);

    uiDesign::removeFromLayoutTree(horizontalLayout, widget_topLeft);
    uiDesign::removeFromLayoutTree(horizontalLayout, widget_topRight);
    widget_topLeft->setMinimumWidth(356);
    widget_topRight->setMinimumWidth(316);
    widget_topRight->setMaximumWidth(QWIDGETSIZE_MAX);
    widget_topRight->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);

    mpState->pMainSplitter = new uiDesign::GripSplitter(Qt::Horizontal, widget_top);
    mpState->pMainSplitter->setObjectName(qsl("connectionSplitter"));
    uiDesign::markAsShellSurface(mpState->pMainSplitter);
    mpState->pMainSplitter->setChildrenCollapsible(false);
    mpState->pMainSplitter->addWidget(widget_topLeft);
    mpState->pMainSplitter->addWidget(widget_topRight);
    mpState->pMainSplitter->setCollapsible(0, false);
    mpState->pMainSplitter->setCollapsible(1, false);
    mpState->pMainSplitter->setStretchFactor(0, 3);
    mpState->pMainSplitter->setStretchFactor(1, 2);
    mpState->pMainSplitter->setSizes({452, 352});
    horizontalLayout->setSpacing(0);
    horizontalLayout->addWidget(mpState->pMainSplitter);

    connect(mpState->pMainSplitter, &QSplitter::splitterMoved, this, [this]() {
        if (mpState->currentDensity == 2) {
            mpState->updateCardsWidth(listWidget_profiles, mpProfileChipDelegate);
        }
        if (auto* pCurrent = listWidget_profiles->currentItem()) {
            updateInspectorBanner(pCurrent->data(csmNameRole).toString(), pCurrent->data(csmIconPathRole).toString());
        }
        if (!widget_topLeft->isHidden() && welcome_message->isHidden()) {
            if (auto* pSettings = MudletApp::getQSettings()) {
                pSettings->setValue(QLatin1String(scmSettingsKey_splitterState), mpState->pMainSplitter->saveState());
            }
        }
    });

    mDateTimeFormat = utils::dateTimeFormatWithoutZone(mudlet::self()->getUserLocale().dateTimeFormat());
    // Undoes the sizing the .ui pins for 64px bitmaps; done here rather than in the file so
    // its object names and connections stay where the rest of this window expects them
    if (QLayout* pNoticeLayout = notificationArea->layout()) {
        pNoticeLayout->setContentsMargins(uiDesign::scmNoticePaddingHorizontal, uiDesign::scmNoticePaddingVertical, uiDesign::scmNoticePaddingHorizontal, uiDesign::scmNoticePaddingVertical);
        pNoticeLayout->setSpacing(uiDesign::scmNoticeSpacing);
    }
    notificationArea->setMinimumHeight(0);
    // A default-constructed QFont is inherited from the parent, undoing the .ui's 16pt and 8pt
    notificationArea->setFont(QFont());
    notificationAreaMessageBox->setFont(QFont());
    notificationAreaMessageBox->setMargin(0);
    // Auto-fill would paint a square of the palette's window colour over the sheet's rounded corner
    notificationArea->setAutoFillBackground(false);
    for (QLabel* pLabel : {notificationAreaIconLabelWarning, notificationAreaIconLabelError, notificationAreaIconLabelInformation, notificationAreaMessageBox}) {
        pLabel->setAutoFillBackground(false);
    }
    //: Quiet Undo button inside the connection dialog notice bar after archiving a profile or hiding a catalog game
    mpState->pNoticeUndoButton = new QPushButton(tr("Undo"), notificationArea);
    mpState->pNoticeUndoButton->setObjectName(qsl("connectionNoticeUndoButton"));
    mpState->pNoticeUndoButton->setAutoDefault(false);
    mpState->pNoticeUndoButton->hide();
    if (auto* pNoticeLayout = qobject_cast<QHBoxLayout*>(notificationArea->layout())) {
        pNoticeLayout->addWidget(mpState->pNoticeUndoButton, 0, Qt::AlignVCenter);
    }
    connect(mpState->pNoticeUndoButton, &QPushButton::clicked, this, [this]() {
        auto undoFn = std::move(mpState->pendingUndoAction);
        mpState->pendingUndoAction = nullptr;
        mpState->pNoticeUndoButton->hide();
        clearNotificationArea();
        if (undoFn) {
            undoFn();
        }
    });
    // Calm cross-reference callout when selecting a Discover game that already has saved profile(s)
    mpState->pSavedBannerFrame = new QFrame(widget_topRight);
    mpState->pSavedBannerFrame->setObjectName(qsl("connectionSavedBanner"));
    auto* pSavedBannerLayout = new QHBoxLayout(mpState->pSavedBannerFrame);
    pSavedBannerLayout->setContentsMargins(10, 6, 10, 6);
    pSavedBannerLayout->setSpacing(8);
    mpState->pSavedBannerLabel = new QLabel(mpState->pSavedBannerFrame);
    mpState->pSavedBannerLabel->setWordWrap(true);
    pSavedBannerLayout->addWidget(mpState->pSavedBannerLabel, 1);
    //: Button shown in Discover games when the user already has saved profiles for the selected server
    mpState->pJumpToSavedButton = new QPushButton(tr("Jump to my profiles \u2192"), mpState->pSavedBannerFrame);
    mpState->pJumpToSavedButton->setObjectName(qsl("connectionJumpToMyProfilesButton"));
    mpState->pJumpToSavedButton->setAutoDefault(false);
    pSavedBannerLayout->addWidget(mpState->pJumpToSavedButton);
    mpState->pSavedBannerFrame->hide();
    verticalLayout->insertWidget(0, mpState->pSavedBannerFrame);
    connect(mpState->pJumpToSavedButton, &QPushButton::clicked, this, [this]() {
        const QString target = mpState->jumpTargetProfiles.isEmpty() ? QString() : mpState->jumpTargetProfiles.first();
        if (mpTabBar && mpTabBar->isVisible()) {
            mpTabBar->setCurrentIndex(scmMyGamesTab);
        }
        clearAllFilters();
        if (!target.isEmpty()) {
            const auto items = findData(*listWidget_profiles, target, csmNameRole);
            if (!items.isEmpty()) {
                if (mpState->expandServerGroupForItem(items.first())) {
                    applyFilterVisibility();
                }
                listWidget_profiles->setCurrentItem(items.first());
                listWidget_profiles->scrollToItem(items.first());
            }
        }
        listWidget_profiles->setFocus();
    });

    // Under the details the notices mostly explain, where one coming or going only shortens the Information box.
    // Under the games list it moved the game under the pointer between the two clicks of a double-click.
    uiDesign::removeFromLayoutTree(verticalLayout_3, notificationArea);
    verticalLayout->addWidget(notificationArea);

    // selection mode is important. if this is not set the selection behaviour is
    // undefined. this is an undocumented qt bug, as it only shows on certain OS
    // and certain architectures.

    listWidget_profiles->setSelectionMode(QAbstractItemView::SingleSelection);
    mpProfileChipDelegate = new ProfileChipDelegate(listWidget_profiles);
    listWidget_profiles->setItemDelegate(mpProfileChipDelegate);
    // Hover events reach only a widget that asks for them, and this viewport has neither
    // WA_Hover nor mouse tracking: without this the delegate never sees State_MouseOver
    listWidget_profiles->viewport()->setAttribute(Qt::WA_Hover, true);
    listWidget_profiles->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(listWidget_profiles, &QWidget::customContextMenuRequested, this, &dlgConnectionProfiles::slot_profileContextMenu);

    mpTabBar = new QTabBar(this);
    // QTabWidget gives this dialog a second QTabBar, so this one needs a name
    mpTabBar->setObjectName(qsl("gamesTabBar"));
    //: Tab showing only the user's own saved profiles
    mpTabBar->insertTab(scmMyGamesTab, tr("My profiles"));
    //: Tab showing Mudlet's built-in featured games
    mpTabBar->insertTab(scmAllGamesTab, tr("Featured Games"));
    mpTabBar->setAccessibleName(tr("games shown"));
    mpTabBar->setAccessibleDescription(tr("Switch between showing only your own profiles and browsing featured games Mudlet ships with."));
    // Before prepareTabStrip(), so a script's sheet that takes the tabs finds them packed as they were before the design
    mpTabBar->setExpanding(false);
    uiDesign::prepareTabStrip(mpTabBar);
    verticalLayout_gamesList->insertWidget(0, mpTabBar);
    // Or the list's own frame lies against the hairline and the two read as one thick line
    verticalLayout_gamesList->insertSpacing(1, uiDesign::scmTabPaneInset);

    // Compact controls bar directly beneath the games tab strip (sort selector + quick filter pills)
    mpListControls = new QWidget(widget_topLeft);
    mpListControls->setObjectName(qsl("connectionListControls"));
    uiDesign::markAsShellSurface(mpListControls);
    auto* pControlsLayout = new QVBoxLayout(mpListControls);
    pControlsLayout->setContentsMargins(0, 0, 0, 0);
    pControlsLayout->setSpacing(6);

    mpListToolbarLayout = new QHBoxLayout();
    mpListToolbarLayout->setContentsMargins(0, 0, 0, 0);
    mpListToolbarLayout->setSpacing(6);

    mpState->pSearchInput = new QLineEdit(mpListControls);
    mpState->pSearchInput->setObjectName(qsl("connectionSearchInput"));
    //: Placeholder text in the always-visible live filter input above the profile list
    mpState->pSearchInput->setPlaceholderText(tr("Filter profiles..."));
    //: Accessible name for the live profile filter input
    mpState->pSearchInput->setAccessibleName(tr("Filter profiles"));
    //: Accessible description for the live profile filter input
    mpState->pSearchInput->setAccessibleDescription(
            tr("Filter profiles by name, server address, character name, or description. Press / or Ctrl+F to focus, Ctrl+1 or Ctrl+2 to switch tabs, Up or Down to step through matches, Enter to "
               "connect, or Escape to clear."));
    //: Tooltip for the live profile filter input showing keyboard shortcuts
    mpState->pSearchInput->setToolTip(utils::richText(tr("Filter profiles (/ or Ctrl+F) \u00b7 Switch tabs (Ctrl+1 / Ctrl+2) \u00b7 Connect (Enter)")));
    mpState->pSearchIconAction = mpState->pSearchInput->addAction(QIcon(), QLineEdit::LeadingPosition);
    mpState->pSearchClearAction = mpState->pSearchInput->addAction(QIcon(), QLineEdit::TrailingPosition);
    //: Tooltip for the inline clear button inside the profile filter bar
    mpState->pSearchClearAction->setToolTip(tr("Clear filter (Esc)"));
    mpState->pSearchClearAction->setVisible(false);
    connect(mpState->pSearchClearAction, &QAction::triggered, this, [this]() {
        mpState->pSearchInput->clear();
        mpState->pSearchInput->setFocus();
    });
    connect(mpState->pSearchInput, &QLineEdit::textChanged, this, [this](const QString& text) {
        mpState->pSearchClearAction->setVisible(!text.isEmpty());
        if (mpProfileChipDelegate) {
            mpProfileChipDelegate->setHighlightQuery(text);
        }
        applyFilterVisibility();
        listWidget_profiles->viewport()->update();
    });
    mpListToolbarLayout->addWidget(mpState->pSearchInput, 1);

    mpSortCombo = new QComboBox(mpListControls);
    mpSortCombo->setObjectName(qsl("connectionSortCombo"));
    //: Accessible name for the sort order dropdown above the games list
    mpSortCombo->setAccessibleName(tr("Sort profiles"));
    //: Tooltip for the sort order dropdown above the games list
    mpSortCombo->setToolTip(utils::richText(tr("Choose how the games list is ordered.")));
    mpSortCombo->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    mpSortCombo->setMinimumContentsLength(18);
    mpListToolbarLayout->addWidget(mpSortCombo);

    // 3-way view density switcher (List / Compact / Cards) persisted per tab
    mpState->pDensitySwitcher = new QWidget(mpListControls);
    mpState->pDensitySwitcher->setObjectName(qsl("connectionDensitySwitcher"));
    uiDesign::markAsShellSurface(mpState->pDensitySwitcher);
    auto* pDensityLayout = new QHBoxLayout(mpState->pDensitySwitcher);
    pDensityLayout->setContentsMargins(0, 0, 0, 0);
    pDensityLayout->setSpacing(0);
    mpState->pDensityGroup = new QButtonGroup(mpState->pDensitySwitcher);
    mpState->pDensityGroup->setExclusive(true);

    const auto makeDensityBtn = [this, pDensityLayout](const int id, const QString& objName, const QString& label, const QString& side, const QString& tip) {
        auto* pBtn = new QToolButton(mpState->pDensitySwitcher);
        pBtn->setObjectName(objName);
        pBtn->setCheckable(true);
        pBtn->setProperty(scmProp_densitySegment, side);
        pBtn->setText(label);
        pBtn->setToolTip(utils::richText(tip));
        mpState->pDensityGroup->addButton(pBtn, id);
        pDensityLayout->addWidget(pBtn);
        return pBtn;
    };
    //: Segmented view-density button for 2-line balanced profile rows
    mpState->pDensityListBtn = makeDensityBtn(0, qsl("connectionDensityList"), tr("List"), qsl("first"), tr("Balanced two-line rows with artwork, status badges, and recency."));
    //: Segmented view-density button for compact 1-line dense rows
    mpState->pDensityCompactBtn = makeDensityBtn(1, qsl("connectionDensityCompact"), tr("Compact"), qsl("middle"), tr("Dense single-line rows for scanning large profile lists quickly."));
    //: Segmented view-density button for visual 4:1 banner cards
    mpState->pDensityCardsBtn = makeDensityBtn(2, qsl("connectionDensityCards"), tr("Cards"), qsl("last"), tr("Visual cards displaying 4:1 game banners over titles and status badges."));
    mpState->pDensityListBtn->setChecked(true);
    mpListToolbarLayout->addWidget(mpState->pDensitySwitcher);

    connect(mpState->pDensityGroup, &QButtonGroup::idClicked, this, [this](const int mode) {
        const bool myTab = showingOnlyMyProfiles();
        if (auto* pSettings = MudletApp::getQSettings()) {
            pSettings->setValue(myTab ? QLatin1String(scmSettingsKey_viewModeMy) : QLatin1String(scmSettingsKey_viewModeAll), mode);
        }
        mpState->applyDensityToView(listWidget_profiles, mpProfileChipDelegate, mode);
        applyFilterVisibility();
    });

    pControlsLayout->addLayout(mpListToolbarLayout);

    mpQuickFiltersBar = new QWidget(mpListControls);
    mpQuickFiltersBar->setObjectName(qsl("connectionQuickFiltersBar"));
    uiDesign::markAsShellSurface(mpQuickFiltersBar);
    auto* pQuickFlow = new uiDesign::FlowLayout(mpQuickFiltersBar, 4, 4);
    pQuickFlow->setContentsMargins(0, 0, 0, 0);
    pQuickFlow->setWidthPolicy(uiDesign::FlowLayout::Width::WidestItem);
    pQuickFlow->setLineAlignment(uiDesign::FlowLayout::LineAlignment::Centre);
    QSizePolicy quickBarPolicy(QSizePolicy::Preferred, QSizePolicy::Minimum);
    quickBarPolicy.setHeightForWidth(true);
    mpQuickFiltersBar->setSizePolicy(quickBarPolicy);

    mpPinnedFilterChip = new QToolButton(mpQuickFiltersBar);
    mpPinnedFilterChip->setObjectName(qsl("connectionPinnedFilterChip"));
    mpPinnedFilterChip->setCheckable(true);
    mpPinnedFilterChip->setProperty(scmProp_filterChip, true);
    //: Quick filter chip above My profiles that shows only pinned favorite profiles
    mpPinnedFilterChip->setText(tr("\u2605 Pinned"));
    //: Accessible description for the Pinned filter chip
    mpPinnedFilterChip->setAccessibleDescription(tr("Show only pinned favorite profiles."));
    pQuickFlow->addWidget(mpPinnedFilterChip);

    mpState->pOpenFilterChip = new QToolButton(mpQuickFiltersBar);
    mpState->pOpenFilterChip->setObjectName(qsl("connectionOpenFilterChip"));
    mpState->pOpenFilterChip->setCheckable(true);
    mpState->pOpenFilterChip->setProperty(scmProp_filterChip, true);
    //: Quick filter chip above My profiles that shows only currently running sessions
    mpState->pOpenFilterChip->setText(tr("\u25cf Open"));
    //: Accessible description for the Open sessions filter chip
    mpState->pOpenFilterChip->setAccessibleDescription(tr("Show only profiles that are currently open in Mudlet."));
    pQuickFlow->addWidget(mpState->pOpenFilterChip);
    connect(mpState->pOpenFilterChip, &QToolButton::toggled, this, [this](const bool checked) {
        mpState->filterOpenOnly = checked;
        applyFilterVisibility();
    });

    mpState->pRecentWeekFilterChip = new QToolButton(mpQuickFiltersBar);
    mpState->pRecentWeekFilterChip->setObjectName(qsl("connectionFilterRecentWeekChip"));
    mpState->pRecentWeekFilterChip->setCheckable(true);
    mpState->pRecentWeekFilterChip->setProperty(scmProp_filterChip, true);
    //: Quick filter chip above My profiles showing profiles played in the last 7 days
    mpState->pRecentWeekFilterChip->setText(tr("This week"));
    //: Tooltip for the Played this week quick filter chip
    mpState->pRecentWeekFilterChip->setToolTip(utils::richText(tr("Show only profiles played in the last 7 days.")));
    pQuickFlow->addWidget(mpState->pRecentWeekFilterChip);
    connect(mpState->pRecentWeekFilterChip, &QToolButton::toggled, this, [this](const bool checked) {
        mpState->filterPlayedThisWeek = checked;
        applyFilterVisibility();
    });

    mpState->pGroupByServerChip = new QToolButton(mpQuickFiltersBar);
    mpState->pGroupByServerChip->setObjectName(qsl("connectionGroupByServerChip"));
    mpState->pGroupByServerChip->setCheckable(true);
    mpState->pGroupByServerChip->setProperty(scmProp_filterChip, true);
    //: Quick toggle chip above My profiles that clusters multiple characters on the same server into collapsible stacks
    mpState->pGroupByServerChip->setText(tr("Group by server"));
    //: Tooltip for the Group by server toggle chip
    mpState->pGroupByServerChip->setToolTip(utils::richText(tr("Cluster multiple characters targeting the same MUD server into collapsible stacks.")));
    if (auto* pSettings = MudletApp::getQSettings()) {
        mpState->groupByServer = pSettings->value(QLatin1String(scmSettingsKey_groupByServer), true).toBool();
        mpState->liveServerStatusEnabled = pSettings->value(QLatin1String(scmSettingsKey_liveServerStatus), false).toBool();
        const QStringList savedExpanded = pSettings->value(QLatin1String(scmSettingsKey_expandedServers)).toStringList();
        mpState->expandedServerGroups = QSet<QString>(savedExpanded.cbegin(), savedExpanded.cend());
    }
    mpState->pGroupByServerChip->setChecked(mpState->groupByServer);
    pQuickFlow->addWidget(mpState->pGroupByServerChip);
    connect(mpState->pGroupByServerChip, &QToolButton::toggled, this, [this](const bool checked) {
        mpState->groupByServer = checked;
        if (auto* pSettings = MudletApp::getQSettings()) {
            pSettings->setValue(QLatin1String(scmSettingsKey_groupByServer), checked);
        }
        const QString keepSelected = selectedProfileName();
        sortProfileListItems();
        applyFilterVisibility();
        if (!keepSelected.isEmpty()) {
            const auto items = findData(*listWidget_profiles, keepSelected, csmNameRole);
            if (!items.isEmpty() && !items.first()->isHidden()) {
                mProgrammaticProfileSelection = true;
                listWidget_profiles->setCurrentItem(items.first());
                mProgrammaticProfileSelection = false;
            }
        }
    });

    mpState->pLiveStatusChip = new QToolButton(mpQuickFiltersBar);
    mpState->pLiveStatusChip->setObjectName(qsl("connectionLiveStatusChip"));
    mpState->pLiveStatusChip->setCheckable(true);
    mpState->pLiveStatusChip->setProperty(scmProp_filterChip, true);
    //: Opt-in toggle chip above My profiles that probes saved MUD servers in the background for live online dots and latency
    mpState->pLiveStatusChip->setText(tr("Live status"));
    //: Tooltip for the opt-in Live status toggle chip
    mpState->pLiveStatusChip->setToolTip(utils::richText(tr("Check saved servers in the background (cached 5 min) to show online dots and latency on cards.")));
    mpState->pLiveStatusChip->setChecked(mpState->liveServerStatusEnabled);
    pQuickFlow->addWidget(mpState->pLiveStatusChip);
    connect(mpState->pLiveStatusChip, &QToolButton::toggled, this, [this](const bool checked) {
        setLiveServerStatusEnabled(checked);
    });

    mpState->pSearchCountLabel = new QLabel(mpQuickFiltersBar);
    mpState->pSearchCountLabel->setObjectName(qsl("connectionSearchCountLabel"));
    mpState->pSearchCountLabel->hide();
    pQuickFlow->addWidget(mpState->pSearchCountLabel);

    mpQuickFiltersBar->hide();
    pControlsLayout->addWidget(mpQuickFiltersBar);

    // Auto-surfaced personal #Tag filter chips above My profiles (hidden when no tags are in use)
    mpState->pMyTagsFilterBar = new QWidget(mpListControls);
    mpState->pMyTagsFilterBar->setObjectName(qsl("connectionMyTagsFilterBar"));
    uiDesign::markAsShellSurface(mpState->pMyTagsFilterBar);
    mpState->pMyTagsFilterLayout = new uiDesign::FlowLayout(mpState->pMyTagsFilterBar, 4, 4);
    mpState->pMyTagsFilterLayout->setContentsMargins(0, 0, 0, 0);
    mpState->pMyTagsFilterLayout->setWidthPolicy(uiDesign::FlowLayout::Width::WidestItem);
    mpState->pMyTagsFilterLayout->setLineAlignment(uiDesign::FlowLayout::LineAlignment::Centre);
    QSizePolicy myTagsPolicy(QSizePolicy::Preferred, QSizePolicy::Minimum);
    myTagsPolicy.setHeightForWidth(true);
    mpState->pMyTagsFilterBar->setSizePolicy(myTagsPolicy);
    mpState->pMyTagsFilterBar->hide();
    pControlsLayout->addWidget(mpState->pMyTagsFilterBar);

    // Structured catalog facet chips for Discover games (language, client UI, TLS, playstyle, genre, accessibility)
    mpState->pDiscoverFacetsBar = new QWidget(mpListControls);
    mpState->pDiscoverFacetsBar->setObjectName(qsl("connectionDiscoverFacetsBar"));
    uiDesign::markAsShellSurface(mpState->pDiscoverFacetsBar);
    auto* pFacetsFlow = new uiDesign::FlowLayout(mpState->pDiscoverFacetsBar, 4, 4);
    pFacetsFlow->setContentsMargins(0, 0, 0, 0);
    pFacetsFlow->setWidthPolicy(uiDesign::FlowLayout::Width::WidestItem);
    pFacetsFlow->setLineAlignment(uiDesign::FlowLayout::LineAlignment::Centre);
    QSizePolicy facetsPolicy(QSizePolicy::Preferred, QSizePolicy::Minimum);
    facetsPolicy.setHeightForWidth(true);
    mpState->pDiscoverFacetsBar->setSizePolicy(facetsPolicy);

    const auto makeFacetChip = [this, pFacetsFlow](const QString& objName, const QString& label, const QString& tip) {
        auto* pChip = new QToolButton(mpState->pDiscoverFacetsBar);
        pChip->setObjectName(objName);
        pChip->setCheckable(true);
        pChip->setProperty(scmProp_filterChip, true);
        pChip->setText(label);
        if (!tip.isEmpty()) {
            pChip->setToolTip(utils::richText(tip));
        }
        pFacetsFlow->addWidget(pChip);
        return pChip;
    };

    QList<QPair<QString, QString>> langChoices{
            //: Language facet chip on Discover games
            {qsl("en"), tr("English")},
            //: Language facet chip on Discover games
            {qsl("de"), tr("German")},
            //: Language facet chip on Discover games
            {qsl("es"), tr("Spanish")},
            //: Language facet chip on Discover games
            {qsl("it"), tr("Italian")},
            //: Language facet chip on Discover games
            {qsl("zh"), tr("Chinese")},
    };
    const QString userLangCode = mudlet::self()->getUserLocale().name().section(QLatin1Char('_'), 0, 0).toLower();
    for (int i = 1; i < langChoices.size(); ++i) {
        if (langChoices.at(i).first == userLangCode) {
            langChoices.move(i, 0);
            break;
        }
    }
    for (const auto& lang : langChoices) {
        //: Tooltip for a language filter chip on Discover games; %1 is the language name
        auto* pChip = makeFacetChip(qsl("connectionFacetLang_%1").arg(lang.first), lang.second, tr("Show games available in %1.").arg(lang.second));
        mpState->languageFacetChips.append({lang.first, pChip});
        connect(pChip, &QToolButton::toggled, this, [this, code = lang.first](const bool checked) {
            if (checked) {
                mpState->activeLanguages.insert(code);
            } else {
                mpState->activeLanguages.remove(code);
            }
            applyFilterVisibility();
        });
    }

    //: Facet chip on Discover games for games that ship a custom Mudlet UI
    mpState->pFacetOwnUiChip = makeFacetChip(qsl("connectionFacetOwnUi"), tr("Custom Mudlet UI"), tr("Show games that automatically install a custom Mudlet interface."));
    connect(mpState->pFacetOwnUiChip, &QToolButton::toggled, this, [this](const bool checked) {
        mpState->filterOwnUi = checked;
        applyFilterVisibility();
    });

    //: Facet chip on Discover games for TLS-encrypted servers
    mpState->pFacetTlsChip = makeFacetChip(qsl("connectionFacetTls"), tr("TLS"), tr("Show games that connect over TLS encryption."));
    connect(mpState->pFacetTlsChip, &QToolButton::toggled, this, [this](const bool checked) {
        mpState->filterTls = checked;
        applyFilterVisibility();
    });

    const QList<QPair<QString, QString>> playstyleChoices{
            //: Playstyle facet chip on Discover games
            {qsl("Roleplay"), tr("Roleplay")},
            //: Playstyle facet chip on Discover games
            {qsl("PvE"), tr("PvE")},
            //: Playstyle facet chip on Discover games
            {qsl("PvP"), tr("PvP")},
    };
    for (const auto& style : playstyleChoices) {
        //: Tooltip for a playstyle filter chip on Discover games; %1 is the playstyle name
        auto* pChip = makeFacetChip(qsl("connectionFacetPlay_%1").arg(style.first), style.second, tr("Show games featuring %1 gameplay.").arg(style.second));
        mpState->playstyleFacetChips.append({style.first, pChip});
        connect(pChip, &QToolButton::toggled, this, [this, tag = style.first](const bool checked) {
            if (checked) {
                mpState->activePlaystyles.insert(tag);
            } else {
                mpState->activePlaystyles.remove(tag);
            }
            applyFilterVisibility();
        });
    }

    //: Genre facet chip on Discover games for Sci-Fi games
    auto* pSciFiChip = makeFacetChip(qsl("connectionFacetGenre_SciFi"), tr("Sci-Fi"), tr("Show science-fiction and space-themed games."));
    mpState->genreFacetChips.append({qsl("Sci-Fi"), pSciFiChip});
    connect(pSciFiChip, &QToolButton::toggled, this, [this](const bool checked) {
        if (checked) {
            mpState->activeGenres.insert(qsl("Sci-Fi"));
        } else {
            mpState->activeGenres.remove(qsl("Sci-Fi"));
        }
        applyFilterVisibility();
    });

    //: Accessibility facet chip on Discover games for screen-reader-friendly games
    mpState->pFacetScreenReaderChip = makeFacetChip(qsl("connectionFacetScreenReader"), tr("Screen-reader"), tr("Show games with dedicated screen-reader or visually impaired support."));
    connect(mpState->pFacetScreenReaderChip, &QToolButton::toggled, this, [this](const bool checked) {
        mpState->filterScreenReader = checked;
        applyFilterVisibility();
    });

    mpState->pResetFacetsButton = new QToolButton(mpState->pDiscoverFacetsBar);
    mpState->pResetFacetsButton->setObjectName(qsl("connectionResetFacetsButton"));
    //: Quiet reset action beside active Discover games facet chips
    mpState->pResetFacetsButton->setText(tr("Reset filters"));
    mpState->pResetFacetsButton->hide();
    pFacetsFlow->addWidget(mpState->pResetFacetsButton);
    connect(mpState->pResetFacetsButton, &QToolButton::clicked, this, [this]() {
        mpState->clearDiscoverFacets();
        applyFilterVisibility();
    });

    mpState->pDiscoverFacetsBar->hide();
    pControlsLayout->addWidget(mpState->pDiscoverFacetsBar);

    verticalLayout_gamesList->insertWidget(2, mpListControls);

    // Helpful empty state when live search / filter chips match zero profiles
    mpState->pEmptyFilterFrame = new QFrame(widget_topLeft);
    mpState->pEmptyFilterFrame->setObjectName(qsl("connectionEmptyFilterState"));
    auto* pEmptyLayout = new QVBoxLayout(mpState->pEmptyFilterFrame);
    pEmptyLayout->setContentsMargins(16, 24, 16, 24);
    pEmptyLayout->setSpacing(10);
    pEmptyLayout->addStretch();
    mpState->pEmptyFilterLabel = new QLabel(mpState->pEmptyFilterFrame);
    mpState->pEmptyFilterLabel->setObjectName(qsl("connectionEmptyFilterLabel"));
    mpState->pEmptyFilterLabel->setAlignment(Qt::AlignCenter);
    mpState->pEmptyFilterLabel->setWordWrap(true);
    pEmptyLayout->addWidget(mpState->pEmptyFilterLabel);
    auto* pEmptyButtonsRow = new QHBoxLayout();
    pEmptyButtonsRow->setSpacing(8);
    pEmptyButtonsRow->addStretch();
    //: Button in the empty-filter state to reset the search box and active filter chips
    mpState->pClearFiltersButton = new QPushButton(tr("Clear filters"), mpState->pEmptyFilterFrame);
    mpState->pClearFiltersButton->setObjectName(qsl("connectionClearFiltersButton"));
    mpState->pClearFiltersButton->setAutoDefault(false);
    pEmptyButtonsRow->addWidget(mpState->pClearFiltersButton);
    //: Button in the empty-filter state to create a new profile prefilled with the search query
    mpState->pCreateFromSearchButton = new QPushButton(mpState->pEmptyFilterFrame);
    mpState->pCreateFromSearchButton->setObjectName(qsl("connectionCreateFromSearchButton"));
    mpState->pCreateFromSearchButton->setAutoDefault(false);
    mpState->pCreateFromSearchButton->hide();
    pEmptyButtonsRow->addWidget(mpState->pCreateFromSearchButton);
    pEmptyButtonsRow->addStretch();
    pEmptyLayout->addLayout(pEmptyButtonsRow);
    pEmptyLayout->addStretch();
    mpState->pEmptyFilterFrame->hide();
    verticalLayout_gamesList->addWidget(mpState->pEmptyFilterFrame);

    mpState->pDropHintBanner = new QLabel(widget_topLeft);
    mpState->pDropHintBanner->setObjectName(qsl("connectionDropHintBanner"));
    mpState->pDropHintBanner->setAlignment(Qt::AlignCenter);
    mpState->pDropHintBanner->setWordWrap(true);
    //: Dropzone hint shown above the profile list while dragging a Mudlet .zip export archive over the dialog
    mpState->pDropHintBanner->setText(tr("Drop a Mudlet .zip export archive here to import profiles"));
    mpState->pDropHintBanner->hide();
    if (const int listIdx = verticalLayout_gamesList->indexOf(listWidget_profiles); listIdx >= 0) {
        verticalLayout_gamesList->insertWidget(listIdx, mpState->pDropHintBanner);
    }
    mpState->setDropHighlightFn = [this](const bool active) {
        if (listWidget_profiles->property(scmProp_dropActive).toBool() != active) {
            listWidget_profiles->setProperty(scmProp_dropActive, active ? QVariant(true) : QVariant());
            uiDesign::repolish(listWidget_profiles);
        }
        if (mpState->pDropHintBanner) {
            mpState->pDropHintBanner->setVisible(active);
        }
    };

    // Quiet Discover games footer when one or more catalog games are hidden from the directory
    mpState->pHiddenCatalogBar = new QFrame(widget_topLeft);
    mpState->pHiddenCatalogBar->setObjectName(qsl("connectionHiddenGamesFooter"));
    auto* pHiddenLayout = new QHBoxLayout(mpState->pHiddenCatalogBar);
    pHiddenLayout->setContentsMargins(8, 4, 8, 4);
    pHiddenLayout->setSpacing(6);
    mpState->pHiddenCatalogLabel = new QLabel(mpState->pHiddenCatalogBar);
    mpState->pHiddenCatalogLabel->setObjectName(qsl("connectionHiddenGamesLabel"));
    pHiddenLayout->addWidget(mpState->pHiddenCatalogLabel);
    pHiddenLayout->addStretch();
    //: Quiet button in Discover games footer to restore all hidden catalog games
    mpState->pRestoreHiddenCatalogBtn = new QToolButton(mpState->pHiddenCatalogBar);
    mpState->pRestoreHiddenCatalogBtn->setObjectName(qsl("connectionRestoreHiddenGamesButton"));
    mpState->pRestoreHiddenCatalogBtn->setText(tr("Restore all"));
    pHiddenLayout->addWidget(mpState->pRestoreHiddenCatalogBtn);
    mpState->pHiddenCatalogBar->hide();
    verticalLayout_gamesList->addWidget(mpState->pHiddenCatalogBar);

    connect(mpState->pRestoreHiddenCatalogBtn, &QToolButton::clicked, this, [this]() {
        if (auto* pSettings = MudletApp::getQSettings()) {
            pSettings->remove(QLatin1String(scmSettingsKey_hiddenCatalogGames));
        }
        updateTabLabels();
        applyFilterVisibility();
        clearNotificationArea();
    });

    mpState->setProfileArchivedFn = [this](const QString& profileName, const bool archive) {
        if (profileName.isEmpty() || profileName == scmSelfTestProfile) {
            return;
        }
        auto* pSettings = MudletApp::getQSettings();
        if (!pSettings) {
            return;
        }
        QStringList archived = pSettings->value(QLatin1String(scmSettingsKey_archivedProfiles)).toStringList();
        const bool alreadyArchived = archived.contains(profileName, Qt::CaseInsensitive);
        if (archive == alreadyArchived) {
            return;
        }
        if (archive) {
            archived.append(profileName);
        } else {
            archived.removeIf([&profileName](const QString& item) {
                return item.compare(profileName, Qt::CaseInsensitive) == 0;
            });
        }
        pSettings->setValue(QLatin1String(scmSettingsKey_archivedProfiles), archived);

        const auto matching = findData(*listWidget_profiles, profileName, csmNameRole);
        if (!matching.isEmpty()) {
            matching.first()->setData(csmArchivedRole, archive);
            updateItemAccessibleText(matching.first());
        }
        sortProfileListItems();
        applyFilterVisibility();
        if (auto* pCurrent = listWidget_profiles->currentItem()) {
            slot_itemClicked(pCurrent);
        }

        if (archive) {
            //: Notice shown after archiving a profile non-destructively; %1 is the profile name
            showNotification(tr("Archived \"%1\". All saves, maps, and logs remain intact on disk.").arg(profileName), notificationAreaIconLabelInformation);
            mpState->pendingUndoAction = [this, profileName]() {
                if (mpState && mpState->setProfileArchivedFn) {
                    mpState->setProfileArchivedFn(profileName, false);
                }
            };
            mpState->pNoticeUndoButton->show();
        } else {
            //: Notice shown after unarchiving a profile back into the active list; %1 is the profile name
            showNotification(tr("Restored \"%1\" from archived profiles.").arg(profileName), notificationAreaIconLabelInformation);
        }
    };

    mpState->setCatalogGameHiddenFn = [this](const QString& gameName, const bool hide) {
        if (gameName.isEmpty() || gameName == scmSelfTestProfile) {
            return;
        }
        auto* pSettings = MudletApp::getQSettings();
        if (!pSettings) {
            return;
        }
        QStringList hidden = pSettings->value(QLatin1String(scmSettingsKey_hiddenCatalogGames)).toStringList();
        const bool alreadyHidden = hidden.contains(gameName, Qt::CaseInsensitive);
        if (hide == alreadyHidden) {
            return;
        }
        if (hide) {
            hidden.append(gameName);
        } else {
            hidden.removeIf([&gameName](const QString& item) {
                return item.compare(gameName, Qt::CaseInsensitive) == 0;
            });
        }
        pSettings->setValue(QLatin1String(scmSettingsKey_hiddenCatalogGames), hidden);

        updateTabLabels();
        applyFilterVisibility();

        if (hide) {
            //: Notice shown after hiding a catalog game from Featured Games; %1 is the game name
            showNotification(tr("Hid \"%1\" from Featured Games.").arg(gameName), notificationAreaIconLabelInformation);
            mpState->pendingUndoAction = [this, gameName]() {
                if (mpState && mpState->setCatalogGameHiddenFn) {
                    mpState->setCatalogGameHiddenFn(gameName, false);
                }
            };
            mpState->pNoticeUndoButton->show();
        }
    };

    // Inline Quick Connect footer strip at the bottom of the games column
    mpState->pQuickConnectBar = new QFrame(widget_topLeft);
    mpState->pQuickConnectBar->setObjectName(qsl("connectionQuickConnectBar"));
    auto* pQuickConnectLayout = new QVBoxLayout(mpState->pQuickConnectBar);
    pQuickConnectLayout->setContentsMargins(8, 6, 8, 6);
    pQuickConnectLayout->setSpacing(4);

    auto* pQuickInputRow = new QHBoxLayout();
    pQuickInputRow->setContentsMargins(0, 0, 0, 0);
    pQuickInputRow->setSpacing(6);
    mpState->pQuickConnectInput = new QLineEdit(mpState->pQuickConnectBar);
    mpState->pQuickConnectInput->setObjectName(qsl("connectionQuickConnectInput"));
    //: Placeholder text in the inline Quick Connect footer strip beneath the games list
    mpState->pQuickConnectInput->setPlaceholderText(tr("Quick connect: host:port or telnets://..."));
    //: Accessible name for the inline Quick Connect input
    mpState->pQuickConnectInput->setAccessibleName(tr("Quick connect address"));
    //: Accessible description for the inline Quick Connect input
    mpState->pQuickConnectInput->setAccessibleDescription(tr("Paste a server address such as host:port, host port, telnet://, or telnets:// and press Enter to connect immediately."));
    mpState->pQuickConnectIconAction = mpState->pQuickConnectInput->addAction(QIcon(), QLineEdit::LeadingPosition);
    pQuickInputRow->addWidget(mpState->pQuickConnectInput, 1);

    //: Compact button beside the Quick Connect input to launch the typed server immediately
    mpState->pQuickConnectButton = new QPushButton(tr("Go"), mpState->pQuickConnectBar);
    mpState->pQuickConnectButton->setObjectName(qsl("connectionQuickConnectButton"));
    //: Accessible name for the Quick Connect submit button
    mpState->pQuickConnectButton->setAccessibleName(tr("Quick connect to server"));
    mpState->pQuickConnectButton->setAutoDefault(false);
    mpState->pQuickConnectButton->setEnabled(false);
    pQuickInputRow->addWidget(mpState->pQuickConnectButton);
    pQuickConnectLayout->addLayout(pQuickInputRow);

    auto* pQuickOptionsRow = new QHBoxLayout();
    pQuickOptionsRow->setContentsMargins(0, 0, 0, 0);
    pQuickOptionsRow->setSpacing(6);
    //: Checkbox under the Quick Connect input choosing whether to keep the auto-created profile permanently
    mpState->pQuickConnectSave = new QCheckBox(tr("Save to My profiles"), mpState->pQuickConnectBar);
    mpState->pQuickConnectSave->setObjectName(qsl("connectionQuickConnectSave"));
    //: Tooltip for the Save to My profiles checkbox under Quick Connect
    mpState->pQuickConnectSave->setToolTip(utils::richText(tr("Keep this server in My profiles after closing. Leave unchecked for a clean one-off visit.")));
    mpState->pQuickConnectSave->setChecked(false);
    pQuickOptionsRow->addWidget(mpState->pQuickConnectSave);
    pQuickOptionsRow->addStretch();

    mpState->pQuickConnectDuplicateChip = new QToolButton(mpState->pQuickConnectBar);
    mpState->pQuickConnectDuplicateChip->setObjectName(qsl("connectionQuickConnectDuplicateChip"));
    mpState->pQuickConnectDuplicateChip->setProperty(scmProp_filterChip, true);
    mpState->pQuickConnectDuplicateChip->hide();
    pQuickOptionsRow->addWidget(mpState->pQuickConnectDuplicateChip);
    pQuickConnectLayout->addLayout(pQuickOptionsRow);

    if (!mudlet::self()->mOnlyShownPredefinedProfiles.isEmpty()) {
        mpState->pQuickConnectBar->hide();
    }
    verticalLayout_gamesList->addWidget(mpState->pQuickConnectBar);

    connect(mpState->pQuickConnectInput, &QLineEdit::textChanged, this, [this](const QString& text) {
        const auto parsed = parseQuickConnectEndpoint(text, true);
        mpState->pQuickConnectButton->setEnabled(parsed.has_value());
        mpState->quickConnectDuplicateProfile.clear();
        if (parsed) {
            const QString existing = findExistingProfileForEndpoint(parsed->host, parsed->port);
            if (!existing.isEmpty()) {
                mpState->quickConnectDuplicateProfile = existing;
                //: Quiet chip shown under Quick Connect when the pasted server already has a saved profile; %1 is that profile name
                mpState->pQuickConnectDuplicateChip->setText(tr("Open %1 \u2192").arg(existing));
                //: Tooltip for the Quick Connect duplicate-server chip; %1 is the existing profile name
                mpState->pQuickConnectDuplicateChip->setToolTip(utils::richText(tr("Launch your existing profile \"%1\" instead of creating a new one.").arg(existing)));
                mpState->pQuickConnectDuplicateChip->show();
                return;
            }
        }
        mpState->pQuickConnectDuplicateChip->hide();
    });

    connect(mpState->pQuickConnectDuplicateChip, &QToolButton::clicked, this, [this]() {
        const QString target = mpState->quickConnectDuplicateProfile;
        if (target.isEmpty()) {
            return;
        }
        if (switchToOpenProfile(target)) {
            return;
        }
        if (mpTabBar && mpTabBar->isVisible() && mpTabBar->currentIndex() != scmMyGamesTab) {
            mpTabBar->setCurrentIndex(scmMyGamesTab);
        }
        clearAllFilters();
        const auto items = findData(*listWidget_profiles, target, csmNameRole);
        if (!items.isEmpty()) {
            listWidget_profiles->setCurrentItem(items.first());
            listWidget_profiles->scrollToItem(items.first());
            slot_connectOrSwitch();
        }
    });

    connect(mpState->pQuickConnectButton, &QPushButton::clicked, this, [this]() {
        const auto parsed = parseQuickConnectEndpoint(mpState->pQuickConnectInput->text(), true);
        if (!parsed) {
            return;
        }
#if defined(QT_NO_SSL)
        if (parsed->useTls.value_or(false)) {
            //: Warning shown when Quick Connect requests TLS in a build compiled without SSL support
            showNotification(tr("TLS connections are not available in this Mudlet build."), notificationAreaIconLabelWarning);
            return;
        }
#endif
        const QStringList existingOnDisk = QDir(MudletApp::getMudletPath(enums::profilesPath)).entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
        const QString profileName = cleanProfileNameForHost(parsed->host, existingOnDisk);
        if (profileName.isEmpty()) {
            //: Error shown when Quick Connect cannot generate a unique profile folder name
            showNotification(tr("Could not create a profile name for this server address."), notificationAreaIconLabelError);
            return;
        }

        const auto urlWrite = MudletApp::writeProfileData(profileName, qsl("url"), parsed->host);
        const auto portWrite = MudletApp::writeProfileData(profileName, qsl("port"), QString::number(parsed->port));
        if (!urlWrite.first || !portWrite.first) {
            showNotification(tr("Could not save quick-connect details for %1.").arg(profileName), notificationAreaIconLabelError);
            return;
        }
        if (parsed->useTls.value_or(false)) {
            MudletApp::writeProfileData(profileName, qsl("ssl_tsl"), QString::number(Qt::Checked));
        }
        if (!parsed->username.isEmpty()) {
            MudletApp::writeProfileData(profileName, qsl("login"), parsed->username);
        }

        if (!mpState->pQuickConnectSave->isChecked()) {
            if (auto* pSettings = MudletApp::getQSettings()) {
                QStringList tempProfiles = pSettings->value(QLatin1String(scmSettingsKey_temporaryProfiles)).toStringList();
                if (!tempProfiles.contains(profileName, Qt::CaseInsensitive)) {
                    tempProfiles.append(profileName);
                    pSettings->setValue(QLatin1String(scmSettingsKey_temporaryProfiles), tempProfiles);
                }
            }
        }

        mpState->pQuickConnectInput->clear();
        if (mpTabBar && mpTabBar->isVisible() && mpTabBar->currentIndex() != scmMyGamesTab) {
            const QSignalBlocker blocker(mpTabBar);
            mpTabBar->setCurrentIndex(scmMyGamesTab);
        }
        clearAllFilters();
        mpState->pendingQuickConnectProfile = profileName;
        const auto clearPendingQuickConnect = qScopeGuard([this]() {
            if (mpState) {
                mpState->pendingQuickConnectProfile.clear();
            }
        });
        fillout_form();
        const auto items = findData(*listWidget_profiles, profileName, csmNameRole);
        if (!items.isEmpty()) {
            listWidget_profiles->setCurrentItem(items.first());
            slot_itemClicked(items.first());
            accept();
        }
    });

    connect(mpState->pClearFiltersButton, &QPushButton::clicked, this, [this]() {
        clearAllFilters();
        mpState->pSearchInput->setFocus();
    });
    connect(mpState->pCreateFromSearchButton, &QPushButton::clicked, this, [this]() {
        const QString desiredName = searchQuery();
        clearAllFilters();
        slot_addProfile();
        if (!desiredName.isEmpty()) {
            profile_name_entry->setText(desiredName);
            profile_name_entry->selectAll();
        }
    });

    setTabOrder(mpTabBar, mpState->pSearchInput);
    setTabOrder(mpState->pSearchInput, mpSortCombo);
    setTabOrder(mpSortCombo, listWidget_profiles);
    // setTabOrder() drops the games list from the head of the focus chain; without this the name
    // field opens focused, where typing a game's name renames a profile instead of picking that game
    listWidget_profiles->setFocus();

    //: Shown in the connection dialog for the Mudlet Tutorial in place of the server address, port and sign-in fields, as the tutorial's game runs inside Mudlet itself
    mpTutorialBuiltInLabel = new QLabel(tr("Built into Mudlet - no internet needed"), tab_connection_info);
    mpTutorialBuiltInLabel->setObjectName(qsl("tutorialBuiltInLabel"));
    mpTutorialBuiltInLabel->hide();
    gridLayout->addWidget(mpTutorialBuiltInLabel, 1, 1, 1, 2);

    if (!mudlet::self()->mOnlyShownPredefinedProfiles.isEmpty()) {
        // dedicated single-game builds only ever show their own game(s), so
        // there is nothing to switch between
        mpTabBar->hide();
    } else {
        auto& settings = *MudletApp::getQSettings();
        int initialTab = scmMyGamesTab;
        if (settings.contains(qsl("connectionDialogActiveTab"))) {
            initialTab = settings.value(qsl("connectionDialogActiveTab")).toInt() == scmAllGamesTab ? scmAllGamesTab : scmMyGamesTab;
        } else if (settings.value(qsl("showOnlyMyProfiles"), false).toBool()) {
            // migrate the retired "Show my profiles only" context menu filter,
            // which the "My games" tab replaces
            initialTab = scmMyGamesTab;
            settings.setValue(qsl("connectionDialogActiveTab"), initialTab);
        } else if (QDir(MudletApp::getMudletPath(enums::profilesPath)).entryList(QDir::Dirs | QDir::NoDotAndDotDot).isEmpty()) {
            // a newcomer has no profiles yet, so show them the catalog
            initialTab = scmAllGamesTab;
        }
        // the retired filter's setting is dropped even when it was false, so it
        // cannot resurface should connectionDialogActiveTab ever go missing
        settings.remove(qsl("showOnlyMyProfiles"));
        mpTabBar->setCurrentIndex(initialTab);
    }
    // connected only after the initial tab is set, so that setting it is not
    // mistaken for the user switching tabs
    connect(mpTabBar, &QTabBar::currentChanged, this, &dlgConnectionProfiles::slot_activeTabChanged);
    populateSortCombo();
    {
        const int savedDensity =
                MudletApp::getQSettings()
                        ? qBound(0, MudletApp::getQSettings()->value(showingOnlyMyProfiles() ? QLatin1String(scmSettingsKey_viewModeMy) : QLatin1String(scmSettingsKey_viewModeAll), 0).toInt(), 2)
                        : 0;
        if (auto* pBtn = mpState->pDensityGroup->button(savedDensity)) {
            const QSignalBlocker blocker(mpState->pDensityGroup);
            pBtn->setChecked(true);
        }
        mpState->applyDensityToView(listWidget_profiles, mpProfileChipDelegate, savedDensity);
    }
    connect(mpSortCombo, &QComboBox::currentIndexChanged, this, &dlgConnectionProfiles::slot_sortModeChanged);
    connect(mpPinnedFilterChip, &QToolButton::toggled, this, &dlgConnectionProfiles::slot_togglePinnedFilter);

    QAbstractButton* abort = dialog_buttonbox->button(QDialogButtonBox::Cancel);
    connect_button = dialog_buttonbox->addButton(tr("Connect"), QDialogButtonBox::AcceptRole);
    connect_button->setObjectName(qsl("connectButton"));
    connect_button->setAccessibleDescription(btn_connOrLoad_disabled_accessDesc);
    offline_button = dialog_buttonbox->addButton(tr("Offline"), QDialogButtonBox::AcceptRole);
    offline_button->setObjectName(qsl("offlineButton"));
    offline_button->setAccessibleDescription(btn_connOrLoad_disabled_accessDesc);

    //: Button shown on first launch to skip the tutorial and show the full games list
    mpSkipToGamesButton = new QPushButton(tr("Skip - show me the games list"), this);
    mpSkipToGamesButton->setObjectName(qsl("skipToGamesButton"));
    mpSkipToGamesButton->hide();
    horizontalLayout_3->insertWidget(0, mpSkipToGamesButton);

    connect(mpSkipToGamesButton, &QPushButton::clicked, this, &dlgConnectionProfiles::slot_skipToGamesList);

    //: Main button on the first-launch welcome screen, which connects to the built-in tutorial game
    mpStartTutorialButton = dialog_buttonbox->addButton(tr("Start Tutorial"), QDialogButtonBox::AcceptRole);
    mpStartTutorialButton->setObjectName(qsl("startTutorialButton"));
    //: Screen reader description of the Start Tutorial button on the first-launch welcome screen
    mpStartTutorialButton->setAccessibleDescription(tr("Play a short guided adventure that teaches you how to use Mudlet"));
    mpStartTutorialButton->setProperty(uiDesign::scmProp_primaryButton, true);
    mpStartTutorialButton->hide();
    connect(mpStartTutorialButton, &QPushButton::clicked, this, &dlgConnectionProfiles::slot_startTutorial);
    mProfilesWindowTitle = windowTitle();

    // Pressing Enter in the connection form must always mean "Connect". The
    // tutorial invitation hides the Connect button on first show, which stops
    // Qt's automatic default-button tracking from ever settling on it - Enter
    // would then activate the first autoDefault button in the dialog, which
    // happens to be Remove, silently deleting the profile being created:
    remove_profile_button->setAutoDefault(false);
    connect_button->setDefault(true);

    // Test and set if needed mudlet::mIsIconShownOnDialogButtonBoxes - if there
    // is already a Qt provided icon on a predefined button, this is probably
    // the first and best place to test this as the "Cancel" button is a built-
    // in dialog button which will have an icon if the current system style
    // settings suggest it:
    mudlet::self()->mShowIconsOnDialogs = !abort->icon().isNull();

    //: Welcome message shown on first launch, focused on starting the tutorial.
    auto Welcome_text_template = tr("<p><center><img src=\"tutorialIcon\"/></center></p>"
                                    "<p><center><big><b>Welcome to Mudlet!</b></big></center></p>"
                                    "<p><center>Play a short guided adventure to learn<br>"
                                    "how to navigate in games, use triggers, aliases, and scripting.</center></p>"
                                    "<p><center><a href=\"mudlet-tutorial\">Start Tutorial</a></center></p>"
                                    "<p align=\"right\"><span style=\" font-family:'Sans';\">The Mudlet Team </span>"
                                    "<img src=\":/icons/mudlet_main_16px.png\"/></p>");

    QPixmap tutorialIcon(qsl(":/icons/mudlet-tutorial.png"));
    tutorialIcon = tutorialIcon.scaled(160, 40, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    mpWelcomeDocument = new QTextDocument(this);
    mpWelcomeDocument->addResource(QTextDocument::ImageResource, QUrl(qsl("tutorialIcon")), tutorialIcon);
    mpInvitationDocument = new QTextDocument(this);
    mpInvitationDocument->addResource(QTextDocument::ImageResource, QUrl(qsl("tutorialIcon")), tutorialIcon);

    mpCopyProfile = new QAction(tr("Copy"), this);
    mpCopyProfile->setObjectName(qsl("copyProfile"));
    auto copyProfileSettings = new QAction(tr("Copy settings only"), this);
    copyProfileSettings->setObjectName(qsl("copyProfileSettingsOnly"));

    copy_profile_toolbutton->addAction(mpCopyProfile);
    copy_profile_toolbutton->addAction(copyProfileSettings);
    copy_profile_toolbutton->setDefaultAction(mpCopyProfile);
    // Owned, because the menu QToolButton builds from its actions on each press is out of the
    // style pass's reach. The actions stay on the button for the accessible names below.
    auto* pMenu_copyProfile = new QMenu(copy_profile_toolbutton);
    pMenu_copyProfile->setObjectName(qsl("connectionCopyMenu"));
    pMenu_copyProfile->addAction(mpCopyProfile);
    pMenu_copyProfile->addAction(copyProfileSettings);
    copy_profile_toolbutton->setMenu(pMenu_copyProfile);
    copy_profile_toolbutton->setProperty(uiDesign::scmProp_menuButton, true);

    //: Default action of the split button that adds a profile: makes a new, empty one
    auto newProfile = new QAction(tr("New"), this);
    newProfile->setObjectName(qsl("newProfile"));
    //: Tooltip of the split button that adds a profile; the arrow is the half of the button that opens its menu
    newProfile->setToolTip(utils::richText(tr("Add a new profile. Use the arrow beside it to import profiles from a .zip file instead.")));
    //: Second action of the split button that adds a profile: adds profiles from a .zip file
    mpImportProfiles = new QAction(tr("Import from file..."), this);
    mpImportProfiles->setObjectName(qsl("importProfiles"));
    //: Tooltip of the menu entry that adds profiles from a .zip file
    mpImportProfiles->setToolTip(utils::richText(tr("Add profiles from a .zip exported by Mudlet on another computer, Mudlet Web or Mudlet for Android. "
                                                    "You can also drop the file on this window.")));
    new_profile_button->addAction(newProfile);
    new_profile_button->addAction(mpImportProfiles);
    new_profile_button->setDefaultAction(newProfile);
    // Owned for the same reason as the Copy menu
    auto* pMenu_newProfile = new QMenu(new_profile_button);
    pMenu_newProfile->setObjectName(qsl("connectionNewMenu"));
    pMenu_newProfile->setToolTipsVisible(true);
    pMenu_newProfile->addAction(newProfile);
    pMenu_newProfile->addAction(mpImportProfiles);
    new_profile_button->setMenu(pMenu_newProfile);
    new_profile_button->setProperty(uiDesign::scmProp_menuButton, true);

    //: Visible button beside New in the connection dialog to import profiles from a .zip file
    mpState->pImportButton = new QPushButton(tr("Import .zip"), profileAdminArea);
    mpState->pImportButton->setObjectName(qsl("connectionImportButton"));
    mpState->pImportButton->setAutoDefault(false);
    //: Accessible name for the visible Import .zip button
    mpState->pImportButton->setAccessibleName(tr("Import profiles from .zip"));
    //: Tooltip for the visible Import .zip button beside New
    mpState->pImportButton->setToolTip(
            utils::richText(tr("Import profiles from a .zip archive exported by Mudlet, Mudlet Web or Mudlet for Android. You can also drop a .zip file onto this window.")));
    horizontalLayout_5->addWidget(mpState->pImportButton);
    connect(mpState->pImportButton, &QPushButton::clicked, this, &dlgConnectionProfiles::slot_importProfiles);

    // Single-scroll profile inspector replacing the cramped Connect to / Options tab split.
    // The original tabWidget_connectionInfo and informationArea stay hidden (never deleted) while
    // their live controls are reparented cleanly into structured uiDesign cards inside a QScrollArea.
    tabWidget_connectionInfo->hide();
    informationArea->hide();

    mpState->pInspectorScroll = new QScrollArea(widget_topRight);
    mpState->pInspectorScroll->setObjectName(qsl("connectionInspectorScroll"));
    mpState->pInspectorScroll->setWidgetResizable(true);
    mpState->pInspectorScroll->setFrameShape(QFrame::NoFrame);
    mpState->pInspectorScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    mpState->pInspectorScroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    mpState->pInspectorScroll->setAutoFillBackground(false);
    mpState->pInspectorScroll->viewport()->setAutoFillBackground(false);
    uiDesign::markAsShellSurface(mpState->pInspectorScroll);

    mpState->pInspectorContent = new QWidget(mpState->pInspectorScroll);
    mpState->pInspectorContent->setObjectName(qsl("connectionInspectorContent"));
    mpState->pInspectorContent->setAutoFillBackground(false);
    uiDesign::markAsShellSurface(mpState->pInspectorContent);
    auto* pInspectorLayout = new QVBoxLayout(mpState->pInspectorContent);
    pInspectorLayout->setContentsMargins(0, 0, 0, 0);
    pInspectorLayout->setSpacing(10);

    // 1. Header: crisp full-width game banner artwork + profile title, recency caption, and pin toggle
    mpState->pInspectorHeader = new QWidget(mpState->pInspectorContent);
    mpState->pInspectorHeader->setObjectName(qsl("connectionInspectorHeader"));
    uiDesign::markAsShellSurface(mpState->pInspectorHeader);
    auto* pHeaderLayout = new QVBoxLayout(mpState->pInspectorHeader);
    pHeaderLayout->setContentsMargins(0, 0, 0, 0);
    pHeaderLayout->setSpacing(6);

    mpInspectorBanner = new QLabel(mpState->pInspectorHeader);
    mpInspectorBanner->setObjectName(qsl("connectionInspectorBanner"));
    mpInspectorBanner->setAlignment(Qt::AlignCenter);
    mpInspectorBanner->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    mpInspectorBanner->hide();
    pHeaderLayout->addWidget(mpInspectorBanner);

    auto* pHeaderTitleRow = new QHBoxLayout();
    pHeaderTitleRow->setContentsMargins(0, 0, 0, 0);
    pHeaderTitleRow->setSpacing(8);
    auto* pTitleStack = new QVBoxLayout();
    pTitleStack->setContentsMargins(0, 0, 0, 0);
    pTitleStack->setSpacing(1);
    mpState->pInspectorTitleLabel = new QLabel(mpState->pInspectorHeader);
    mpState->pInspectorTitleLabel->setObjectName(qsl("connectionInspectorTitleLabel"));
    mpState->pInspectorTitleLabel->setWordWrap(false);
    pTitleStack->addWidget(mpState->pInspectorTitleLabel);
    mpState->pInspectorSubtitleLabel = new QLabel(mpState->pInspectorHeader);
    mpState->pInspectorSubtitleLabel->setObjectName(qsl("connectionInspectorSubtitleLabel"));
    mpState->pInspectorSubtitleLabel->setWordWrap(true);
    pTitleStack->addWidget(mpState->pInspectorSubtitleLabel);
    pHeaderTitleRow->addLayout(pTitleStack, 1);

    mpInspectorPinButton = new QToolButton(mpState->pInspectorHeader);
    mpInspectorPinButton->setObjectName(qsl("connectionPinButton"));
    mpInspectorPinButton->setCheckable(true);
    //: Inspector header toggle button to pin the selected profile
    mpInspectorPinButton->setText(tr("\u2606 Pin"));
    //: Accessible name for the button that pins or unpins the selected profile to the top of My profiles
    mpInspectorPinButton->setAccessibleName(tr("Pin profile"));
    //: Tooltip for the pin toggle button on the selected profile
    mpInspectorPinButton->setToolTip(utils::richText(tr("Pin this profile to the top of My profiles.")));
    mpInspectorPinButton->setEnabled(false);
    pHeaderTitleRow->addWidget(mpInspectorPinButton, 0, Qt::AlignTop);
    connect(mpInspectorPinButton, &QToolButton::clicked, this, &dlgConnectionProfiles::slot_togglePinCurrentProfile);

    mpState->pInspectorArchiveButton = new QToolButton(mpState->pInspectorHeader);
    mpState->pInspectorArchiveButton->setObjectName(qsl("connectionArchiveButton"));
    //: Header button in the profile inspector to non-destructively archive a saved profile or hide a catalog game
    mpState->pInspectorArchiveButton->setText(tr("Archive"));
    mpState->pInspectorArchiveButton->setEnabled(false);
    pHeaderTitleRow->addWidget(mpState->pInspectorArchiveButton, 0, Qt::AlignTop);
    connect(mpState->pInspectorArchiveButton, &QToolButton::clicked, this, [this]() {
        const QString name = selectedProfileName();
        if (name.isEmpty() || name == scmSelfTestProfile) {
            return;
        }
        const QString folder = profileFolderPath(MudletApp::getMudletPath(enums::profilesPath), name);
        const bool hasFolder = !folder.isEmpty() && QDir(folder).exists();
        if (hasFolder) {
            mpState->setProfileArchivedFn(name, !isProfileArchivedOnDisk(name));
        } else if (!showingOnlyMyProfiles() && TGameDetails::findGame(name) != TGameDetails::scmDefaultGames.end()) {
            mpState->setCatalogGameHiddenFn(name, true);
        }
    });

    mpState->pInspectorMoreButton = new QToolButton(mpState->pInspectorHeader);
    mpState->pInspectorMoreButton->setObjectName(qsl("connectionProfileActionsButton"));
    //: Inspector header overflow button to add a character/alt, customize profile banner/color, export a .zip backup, or open the profile folder
    mpState->pInspectorMoreButton->setText(tr("More \u25be"));
    //: Accessible name for the profile actions menu button in the inspector header
    mpState->pInspectorMoreButton->setAccessibleName(tr("Profile actions"));
    //: Tooltip for the profile actions menu button in the inspector header
    mpState->pInspectorMoreButton->setToolTip(utils::richText(tr("Add a character or alt, customize banner image or accent color, export a .zip backup, or open the profile folder.")));
    mpState->pInspectorMoreButton->setEnabled(false);
    mpState->pInspectorMoreButton->setVisible(false);
    pHeaderTitleRow->addWidget(mpState->pInspectorMoreButton, 0, Qt::AlignTop);

    mpState->showInspectorActionsMenuFn = [this]() {
        const QString name = selectedProfileName();
        if (name.isEmpty() || name == scmSelfTestProfile) {
            return;
        }
        const QString folder = profileFolderPath(MudletApp::getMudletPath(enums::profilesPath), name);
        const bool hasFolder = !folder.isEmpty() && QDir(folder).exists();

        const uiDesign::ThemeTokens tokens = uiDesign::themeTokens();
        QMenu menu(this);
        menu.setObjectName(qsl("connectionInspectorActionsMenu"));
        menu.setStyleSheet(uiDesign::menuStyleSheet(tokens));
        uiDesign::letPopupsTakeTheFieldsCorner(&menu);

        //: Inspector menu action to create a new character or alt profile sharing this game's server settings and scripts
        auto* pAddAltAct = menu.addAction(tr("Add character / alt\u2026"), this, [this, name]() {
            showAddCharacterAltDialog(name);
        });
        pAddAltAct->setObjectName(qsl("connectionInspectorAddAlt"));

        if (hasFolder) {
            menu.addSeparator();

            //: Inspector menu action to pick a custom banner image for the selected profile
            auto* pBannerAct = menu.addAction(tr("Choose banner image\u2026"), this, &dlgConnectionProfiles::slot_setCustomIcon);
            pBannerAct->setObjectName(qsl("connectionInspectorSetBanner"));

            //: Inspector menu action to pick a custom accent color for the selected profile's monogram and banner
            auto* pColorAct = menu.addAction(tr("Choose accent color\u2026"), this, &dlgConnectionProfiles::slot_setCustomColor);
            pColorAct->setObjectName(qsl("connectionInspectorSetColor"));

            const bool hasCustom = hasCustomIcon(name) || getCustomColor(name).has_value();
            //: Inspector menu action to reset custom banner image and accent color back to defaults
            auto* pResetAct = menu.addAction(tr("Reset appearance"), this, &dlgConnectionProfiles::slot_resetCustomIcon);
            pResetAct->setObjectName(qsl("connectionInspectorResetAppearance"));
            pResetAct->setEnabled(hasCustom);

            menu.addSeparator();

            //: Inspector menu action to save a timestamped .zip backup snapshot into Mudlet's profile-backups folder
            auto* pSnapshotAct = menu.addAction(tr("Save backup snapshot"), this, [this, name]() {
                QString backupPath;
                QString err;
                if (createProfileBackupSnapshot(name, &backupPath, &err)) {
                    //: Confirmation shown in Profile Manager after saving a timestamped profile backup snapshot; %1 is profile name, %2 is archive filename
                    showNotification(tr("Saved backup snapshot for \"%1\" (%2).").arg(name, QFileInfo(backupPath).fileName()), notificationAreaIconLabelInformation);
                } else {
                    //: Error shown in Profile Manager when creating a backup snapshot failed; %1 is profile name, %2 is error detail
                    showNotification(tr("Could not save snapshot for \"%1\": %2").arg(name, err), notificationAreaIconLabelWarning);
                }
            });
            pSnapshotAct->setObjectName(qsl("connectionInspectorBackupSnapshot"));

            const QStringList snapshots = listProfileBackupSnapshots(name);
            //: Inspector menu action to restore one of the profile's saved timestamped backup snapshots
            auto* pRestoreAct = menu.addAction(snapshots.isEmpty() ? tr("Restore snapshot\u2026") : tr("Restore snapshot (%1)\u2026").arg(snapshots.size()), this, [this, name]() {
                showRestoreBackupSnapshotDialog(name);
            });
            pRestoreAct->setObjectName(qsl("connectionInspectorRestoreSnapshot"));
            pRestoreAct->setEnabled(!snapshots.isEmpty());

            //: Inspector menu action to export a portable .zip backup of the selected profile
            auto* pExportAct = menu.addAction(tr("Export backup (.zip)\u2026"), this, [this, name]() {
                if (mpState && mpState->exportProfileZipFn) {
                    mpState->exportProfileZipFn(name);
                }
            });
            pExportAct->setObjectName(qsl("connectionInspectorExportZip"));

            //: Inspector menu action to open the selected profile's directory in the system file manager
            auto* pFolderAct = menu.addAction(tr("Open profile folder"), this, [folder]() {
                QDesktopServices::openUrl(QUrl::fromLocalFile(folder));
            });
            pFolderAct->setObjectName(qsl("connectionInspectorOpenFolder"));
        }

        const QPoint popupPos = (mpState->pInspectorMoreButton && mpState->pInspectorMoreButton->isVisible())
                                        ? mpState->pInspectorMoreButton->mapToGlobal(QPoint(0, mpState->pInspectorMoreButton->height()))
                                        : QCursor::pos();
        menu.exec(popupPos);
    };
    connect(mpState->pInspectorMoreButton, &QToolButton::clicked, this, [this]() {
        if (mpState && mpState->showInspectorActionsMenuFn) {
            mpState->showInspectorActionsMenuFn();
        }
    });
    mpInspectorBanner->installEventFilter(this);

    pHeaderLayout->addLayout(pHeaderTitleRow);
    pInspectorLayout->addWidget(mpState->pInspectorHeader);

    // 1b. Focused New Profile creation sheet (shown only while creating a new profile draft)
    mpState->pNewProfileBanner = new QFrame(mpState->pInspectorContent);
    mpState->pNewProfileBanner->setObjectName(qsl("connectionNewProfileBanner"));
    mpState->pNewProfileBanner->setProperty(scmProp_inspectorCard, true);
    auto* pNewBannerLayout = new QVBoxLayout(mpState->pNewProfileBanner);
    pNewBannerLayout->setContentsMargins(10, 8, 10, 10);
    pNewBannerLayout->setSpacing(6);

    //: Title on the focused New Profile creation banner in the inspector
    mpState->pNewProfileTitle = new QLabel(tr("Create a new profile"), mpState->pNewProfileBanner);
    mpState->pNewProfileTitle->setObjectName(qsl("connectionNewProfileTitle"));
    mpState->pNewProfileTitle->setProperty(scmProp_cardTitle, true);
    pNewBannerLayout->addWidget(mpState->pNewProfileTitle);

    //: Short guidance text inside the New Profile creation banner
    mpState->pNewProfileSubtitle =
            new QLabel(tr("Enter a profile name and server address below (you can paste host:port or telnet://host:port), or start from an existing profile's settings."), mpState->pNewProfileBanner);
    mpState->pNewProfileSubtitle->setObjectName(qsl("connectionNewProfileSubtitle"));
    mpState->pNewProfileSubtitle->setWordWrap(true);
    pNewBannerLayout->addWidget(mpState->pNewProfileSubtitle);

    auto* pTemplateRow = new QHBoxLayout();
    pTemplateRow->setContentsMargins(0, 0, 0, 0);
    pTemplateRow->setSpacing(8);
    //: Label beside the dropdown allowing a new profile to start from an existing profile's settings
    auto* pTemplateLabel = new QLabel(tr("Start from:"), mpState->pNewProfileBanner);
    pTemplateLabel->setObjectName(qsl("connectionNewProfileTemplateLabel"));
    mpState->pNewProfileTemplateCombo = new QComboBox(mpState->pNewProfileBanner);
    mpState->pNewProfileTemplateCombo->setObjectName(qsl("connectionNewProfileTemplateCombo"));
    //: Accessible name for the optional template selector when creating a new profile
    mpState->pNewProfileTemplateCombo->setAccessibleName(tr("Start from existing profile settings"));
    pTemplateLabel->setBuddy(mpState->pNewProfileTemplateCombo);
    pTemplateRow->addWidget(pTemplateLabel);
    pTemplateRow->addWidget(mpState->pNewProfileTemplateCombo, 1);
    pNewBannerLayout->addLayout(pTemplateRow);

    auto* pNewActionsRow = new QHBoxLayout();
    pNewActionsRow->setContentsMargins(0, 2, 0, 0);
    pNewActionsRow->setSpacing(8);
    //: Primary button inside the New Profile creation sheet to commit the new profile
    mpState->pCreateProfileButton = new QPushButton(tr("Create profile"), mpState->pNewProfileBanner);
    mpState->pCreateProfileButton->setObjectName(qsl("connectionCreateProfileButton"));
    mpState->pCreateProfileButton->setProperty(uiDesign::scmProp_primaryButton, true);
    mpState->pCreateProfileButton->setAutoDefault(false);
    //: Secondary button inside the New Profile creation sheet to cancel and discard the unsaved draft
    mpState->pCancelNewProfileButton = new QPushButton(tr("Cancel"), mpState->pNewProfileBanner);
    mpState->pCancelNewProfileButton->setObjectName(qsl("connectionCancelNewProfileButton"));
    mpState->pCancelNewProfileButton->setAutoDefault(false);
    pNewActionsRow->addWidget(mpState->pCreateProfileButton);
    pNewActionsRow->addWidget(mpState->pCancelNewProfileButton);
    pNewActionsRow->addStretch();
    pNewBannerLayout->addLayout(pNewActionsRow);
    mpState->pNewProfileBanner->hide();
    pInspectorLayout->addWidget(mpState->pNewProfileBanner);

    connect(mpState->pNewProfileTemplateCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](const int index) {
        if (!mpState->creatingNewProfile || index < 0) {
            return;
        }
        const QString source = mpState->pNewProfileTemplateCombo->itemData(index).toString();
        mpState->newProfileTemplateSource = source;
        const QSignalBlocker hostBlocker(host_name_entry);
        const QSignalBlocker portBlocker(port_entry);
        const QSignalBlocker tlsBlocker(port_ssl_tsl);
        const QSignalBlocker autoLoginBlocker(autologin_checkBox);
        const QSignalBlocker autoReconnectBlocker(auto_reconnect);
        if (source.isEmpty()) {
            host_name_entry->clear();
            port_entry->clear();
            port_ssl_tsl->setChecked(false);
            autologin_checkBox->setChecked(false);
            auto_reconnect->setChecked(false);
            mpState->lastUrlText.clear();
            return;
        }
        QString url = readProfileData(source, qsl("url"));
        QString port = readProfileData(source, qsl("port"));
        const QString ssl = readProfileData(source, qsl("ssl_tsl"));
        bool tls = (ssl.toInt() == Qt::Checked);
        if (auto it = TGameDetails::findGame(source); it != TGameDetails::scmDefaultGames.end()) {
            if (url.isEmpty()) {
                url = it->hostUrl;
            }
            if (port.isEmpty()) {
                port = QString::number(it->port);
            }
            if (ssl.isEmpty()) {
                tls = it->tlsEnabled;
            }
        }
        host_name_entry->setText(url);
        mpState->lastUrlText = url;
        port_entry->setText(port);
        port_ssl_tsl->setChecked(tls);
        autologin_checkBox->setChecked(readProfileData(source, qsl("autologin")).toInt() == Qt::Checked);
        auto_reconnect->setChecked(readProfileData(source, qsl("autoreconnect")).toInt() == Qt::Checked);
    });

    mpState->setDraftSaveLockedFn = [this](const bool locked) {
        profile_name_entry->setReadOnly(locked);
        host_name_entry->setReadOnly(locked);
        port_entry->setReadOnly(locked);
        port_ssl_tsl->setEnabled(!locked);
        if (mpState && mpState->pNewProfileTemplateCombo) {
            mpState->pNewProfileTemplateCombo->setEnabled(!locked);
        }
        if (mpState && mpState->pCreateProfileButton) {
            mpState->pCreateProfileButton->setEnabled(!locked);
        }
        if (locked) {
            if (connect_button) {
                connect_button->setEnabled(false);
            }
            if (offline_button) {
                offline_button->setEnabled(false);
            }
        }
    };

    mpState->cancelNewProfileDraftFn = [this]() {
        if (!mpState->creatingNewProfile) {
            return;
        }
        const QString restoreName = mpState->previousSelectionBeforeNew;
        mpState->creatingNewProfile = false;
        mpState->suppressInitialNewProfileErrors = false;
        mpState->pendingLaunchAfterDraftSave.reset();
        mpState->pendingDraftSaveInFlight = false;
        if (mpState->setDraftSaveLockedFn) {
            mpState->setDraftSaveLockedFn(false);
        }
        mpState->newProfileTemplateSource.clear();
        mpState->previousSelectionBeforeNew.clear();
        if (mpState->pNewProfileBanner) {
            mpState->pNewProfileBanner->hide();
        }
        clearNotificationArea();
        setFieldState(profile_name_entry, QString());
        setFieldState(host_name_entry, QString());
        setFieldState(port_entry, QString());

        for (int i = listWidget_profiles->count() - 1; i >= 0; --i) {
            if (auto* pCandidate = listWidget_profiles->item(i); pCandidate && pCandidate->data(scmDraftProfileRole).toBool()) {
                delete listWidget_profiles->takeItem(i);
            }
        }
        if (!restoreName.isEmpty()) {
            const auto found = findData(*listWidget_profiles, restoreName, csmNameRole);
            if (!found.isEmpty() && !found.first()->isHidden()) {
                listWidget_profiles->setCurrentItem(found.first());
                return;
            }
        }
        for (int i = 0; i < listWidget_profiles->count(); ++i) {
            if (auto* pCandidate = listWidget_profiles->item(i); pCandidate && !pCandidate->isHidden() && static_cast<RowKind>(pCandidate->data(csmRowKindRole).toInt()) == RowKind::Profile) {
                listWidget_profiles->setCurrentItem(pCandidate);
                return;
            }
        }
    };

    connect(mpState->pCancelNewProfileButton, &QPushButton::clicked, this, [this]() {
        if (mpState->cancelNewProfileDraftFn) {
            mpState->cancelNewProfileDraftFn();
        }
    });

    connect(mpState->pCreateProfileButton, &QPushButton::clicked, this, [this]() {
        if (!mpState->creatingNewProfile) {
            return;
        }
        mpState->suppressInitialNewProfileErrors = false;
        const QString typedName = profile_name_entry->text().trimmed();
        if (typedName.isEmpty() || typedName == tr("new profile name")) {
            //: Shown when clicking Create profile before replacing the placeholder profile name
            showNotification(tr("Please enter a name for the new profile."), notificationAreaIconLabelWarning);
            profile_name_entry->setFocus();
            profile_name_entry->selectAll();
            return;
        }
        slot_saveName();
    });

    mpState->exportProfileZipFn = [this](const QString& profileName) {
        if (profileName.isEmpty() || profileName == scmSelfTestProfile) {
            return;
        }
        QString targetPath = property("connectionExportArchiveTarget").toString();
        if (targetPath.isEmpty()) {
            QSettings& settings = *MudletApp::getQSettings();
            const QString lastDir = settings.value(qsl("lastFileDialogLocation"), QDir::homePath()).toString();
            const QString suggestedPath = QDir(lastDir).filePath(suggestedProfileExportFileName(profileName));
            //: File dialog title when exporting a saved profile to a .zip archive from the connection dialog
            targetPath = QFileDialog::getSaveFileName(this, tr("Export profile \"%1\"").arg(profileName), suggestedPath, tr("Mudlet profile archive (%1)").arg(qsl("*.zip")));
            if (targetPath.isEmpty()) {
                return;
            }
            if (!targetPath.endsWith(qsl(".zip"), Qt::CaseInsensitive)) {
                targetPath.append(qsl(".zip"));
            }
            settings.setValue(qsl("lastFileDialogLocation"), QFileInfo(targetPath).absolutePath());
        }
        QString errorMessage;
        if (exportProfileFolderToZip(profileName, targetPath, &errorMessage)) {
            //: Confirmation shown in the connection dialog after exporting a profile to a .zip archive; %1 is profile name, %2 is the archive file name
            showNotification(tr("Exported \"%1\" to %2 (passwords excluded).").arg(profileName, QFileInfo(targetPath).fileName()), notificationAreaIconLabelInformation);
        } else {
            //: Error shown in the connection dialog when exporting a profile to a .zip archive fails; %1 is profile name, %2 is the error reason
            showNotification(tr("Could not export \"%1\": %2").arg(profileName, errorMessage), notificationAreaIconLabelWarning);
        }
    };

    // 2. Unified Connection & Sign-in card (no more tab switch for Character Name & Password)
    mpState->pCredentialsCard = new QFrame(mpState->pInspectorContent);
    mpState->pCredentialsCard->setObjectName(qsl("connectionCardCredentials"));
    mpState->pCredentialsCard->setProperty(scmProp_inspectorCard, true);
    auto* pCredCardLayout = new QVBoxLayout(mpState->pCredentialsCard);
    pCredCardLayout->setContentsMargins(10, 8, 10, 10);
    pCredCardLayout->setSpacing(8);

    auto* pCredHeaderRow = new QHBoxLayout();
    pCredHeaderRow->setContentsMargins(0, 0, 0, 0);
    pCredHeaderRow->setSpacing(6);
    //: Card title in the connection dialog inspector covering server address, port, TLS, character name, and password
    mpState->pCredentialsTitle = new QLabel(tr("Connection & sign-in"), mpState->pCredentialsCard);
    mpState->pCredentialsTitle->setObjectName(qsl("connectionCredentialsTitle"));
    mpState->pCredentialsTitle->setProperty(scmProp_cardTitle, true);
    pCredHeaderRow->addWidget(mpState->pCredentialsTitle);
    pCredHeaderRow->addStretch();
    mpState->pKeychainBadge = new QLabel(mpState->pCredentialsCard);
    mpState->pKeychainBadge->setObjectName(qsl("connectionKeychainBadge"));
    pCredHeaderRow->addWidget(mpState->pKeychainBadge);
    pCredCardLayout->addLayout(pCredHeaderRow);

    auto* pCredGrid = new QGridLayout();
    pCredGrid->setContentsMargins(0, 0, 0, 0);
    pCredGrid->setHorizontalSpacing(8);
    pCredGrid->setVerticalSpacing(3);
    pCredGrid->setColumnStretch(1, 1);

    const auto makeInlineErrorLabel = [this](const QString& objectName) {
        auto* pErr = new QLabel(mpState->pCredentialsCard);
        pErr->setObjectName(objectName);
        pErr->setProperty(scmProp_inlineError, true);
        pErr->setWordWrap(false);
        QSizePolicy sp(QSizePolicy::Ignored, QSizePolicy::Fixed);
        sp.setRetainSizeWhenHidden(true);
        pErr->setSizePolicy(sp);
        pErr->hide();
        return pErr;
    };
    mpState->pNameErrorLabel = makeInlineErrorLabel(qsl("connectionNameErrorLabel"));
    mpState->pHostErrorLabel = makeInlineErrorLabel(qsl("connectionHostErrorLabel"));
    mpState->pPortErrorLabel = makeInlineErrorLabel(qsl("connectionPortErrorLabel"));

    const auto moveToCard = [](QWidget* pWidget, QWidget* pTargetParent) {
        if (!pWidget) {
            return;
        }
        if (QWidget* pOldParent = pWidget->parentWidget(); pOldParent && pOldParent->layout()) {
            uiDesign::removeFromLayoutTree(pOldParent->layout(), pWidget);
        }
        pWidget->setParent(pTargetParent);
    };

    for (QWidget* pW : {static_cast<QWidget*>(label_profileName),
                        static_cast<QWidget*>(profile_name_entry),
                        static_cast<QWidget*>(mpTutorialBuiltInLabel),
                        static_cast<QWidget*>(label_serverUrl),
                        static_cast<QWidget*>(host_name_entry),
                        static_cast<QWidget*>(label_port),
                        static_cast<QWidget*>(port_entry),
                        static_cast<QWidget*>(port_ssl_tsl),
                        static_cast<QWidget*>(label_characterName),
                        static_cast<QWidget*>(login_entry),
                        static_cast<QWidget*>(label_password),
                        static_cast<QWidget*>(character_password_entry)}) {
        moveToCard(pW, mpState->pCredentialsCard);
    }

    port_ssl_tsl->setLayoutDirection(Qt::LeftToRight);
    mpState->pCheckServerButton = new QToolButton(mpState->pCredentialsCard);
    mpState->pCheckServerButton->setObjectName(qsl("connectionCheckServerButton"));
    mpState->pCheckServerButton->setAutoRaise(false);
    //: Quiet chip button beside the port and TLS controls to test server reachability and latency on demand
    mpState->pCheckServerButton->setText(tr("Check server"));
    //: Accessible name for the on-demand server reachability check button
    mpState->pCheckServerButton->setAccessibleName(tr("Check server reachability"));
    //: Tooltip for the on-demand server reachability check button
    mpState->pCheckServerButton->setToolTip(utils::richText(tr("Test whether this server responds on the configured port (and TLS if checked) and measure connection latency.")));

    mpState->pServerStatusLabel = new QLabel(mpState->pCredentialsCard);
    mpState->pServerStatusLabel->setObjectName(qsl("connectionServerStatusLabel"));
    mpState->pServerStatusLabel->hide();

    mpState->cancelServerCheckFn = [this](const bool clearStatus) {
        if (!mpState) {
            return;
        }
        ++mpState->serverProbeGeneration;
        if (mpState->pServerProbeTimer) {
            mpState->pServerProbeTimer->stop();
            mpState->pServerProbeTimer->deleteLater();
            mpState->pServerProbeTimer = nullptr;
        }
        if (mpState->pServerProbeSocket) {
            mpState->pServerProbeSocket->disconnect(this);
            mpState->pServerProbeSocket->abort();
            mpState->pServerProbeSocket->deleteLater();
            mpState->pServerProbeSocket = nullptr;
        }
        if (mpState->pCheckServerButton) {
            mpState->pCheckServerButton->setEnabled(true);
            //: Quiet chip button beside the port and TLS controls to test server reachability and latency on demand
            mpState->pCheckServerButton->setText(tr("Check server"));
        }
        if (clearStatus && mpState->pServerStatusLabel) {
            mpState->pServerStatusLabel->clear();
            mpState->pServerStatusLabel->setToolTip(QString());
            mpState->pServerStatusLabel->setProperty("serverCheckState", QString());
            uiDesign::repolish(mpState->pServerStatusLabel);
            mpState->pServerStatusLabel->hide();
        }
    };

    mpState->startServerCheckFn = [this]() {
        if (!mpState || !mpState->pServerStatusLabel || !mpState->pCheckServerButton) {
            return;
        }
        const QString host = host_name_entry->text().trimmed();
        bool portOk = false;
        const int portInt = port_entry->text().trimmed().toInt(&portOk);
        const bool useTls = port_ssl_tsl->isChecked();

        mpState->cancelServerCheckFn(false);

        const auto showStatus = [this](const QString& text, const QString& state, const QString& tip = QString()) {
            if (!mpState || !mpState->pServerStatusLabel) {
                return;
            }
            mpState->pServerStatusLabel->setProperty("serverCheckState", state);
            uiDesign::repolish(mpState->pServerStatusLabel);
            mpState->pServerStatusLabel->setText(text);
            mpState->pServerStatusLabel->setToolTip(tip.isEmpty() ? QString() : utils::richText(tip));
            mpState->pServerStatusLabel->show();
        };

        if (host.isEmpty() || !portOk || portInt <= 0 || portInt > 65535) {
            //: Status caption shown when clicking Check server with a missing or invalid host or port
            showStatus(tr("\u25cb Invalid address"), qsl("error"));
            return;
        }

        const quint16 port = static_cast<quint16>(portInt);
        const quint64 gen = ++mpState->serverProbeGeneration;
        mpState->pCheckServerButton->setEnabled(false);
        //: Button label while a server reachability check is in flight
        mpState->pCheckServerButton->setText(tr("Checking\u2026"));
        //: Live status text shown while testing server reachability
        showStatus(tr("\u27f3 Checking\u2026"), qsl("checking"));
        mpState->serverProbeElapsed.restart();

        QPointer<dlgConnectionProfiles> safeThis(this);
        auto finishProbe = [safeThis, gen, showStatus](const QString& text, const QString& state, const QString& tip = QString()) {
            if (!safeThis || !safeThis->mpState || safeThis->mpState->serverProbeGeneration != gen) {
                return;
            }
            safeThis->mpState->cancelServerCheckFn(false);
            showStatus(text, state, tip);
        };

        auto* pTimer = new QTimer(this);
        pTimer->setSingleShot(true);
        pTimer->setInterval(4000);
        mpState->pServerProbeTimer = pTimer;
        connect(pTimer, &QTimer::timeout, this, [finishProbe, host, port]() {
            //: Status caption when an on-demand server reachability check timed out after 4 seconds
            finishProbe(tr("\u25cb Unreachable"), qsl("error"), tr("Connection to %1:%2 timed out after 4s.").arg(host).arg(port));
        });
        pTimer->start();

#if !defined(QT_NO_SSL)
        if (useTls) {
            auto* pSsl = new QSslSocket(this);
            mpState->pServerProbeSocket = pSsl;
            connect(pSsl, &QSslSocket::encrypted, this, [safeThis, finishProbe]() {
                const qint64 ms = (safeThis && safeThis->mpState) ? qMax<qint64>(1, safeThis->mpState->serverProbeElapsed.elapsed()) : 1;
                //: Status caption when a TLS server reachability check succeeded; %1 is latency in milliseconds
                finishProbe(tr("\u25cf Online \u00b7 TLS (%1ms)").arg(ms), qsl("online"));
            });
            connect(pSsl, qOverload<const QList<QSslError>&>(&QSslSocket::sslErrors), this, [safeThis, finishProbe](const QList<QSslError>& errors) {
                const qint64 ms = (safeThis && safeThis->mpState) ? qMax<qint64>(1, safeThis->mpState->serverProbeElapsed.elapsed()) : 1;
                const QString detail = errors.isEmpty() ? QString() : errors.first().errorString();
                //: Status caption when a TLS server answered but presented a certificate warning (e.g. self-signed); %1 is latency in milliseconds
                finishProbe(tr("\u25cf Online \u00b7 TLS cert (%1ms)").arg(ms), qsl("warning"), detail);
            });
            connect(pSsl, &QAbstractSocket::errorOccurred, this, [pSsl, finishProbe](QAbstractSocket::SocketError) {
                //: Status caption when an on-demand server reachability check could not connect
                finishProbe(tr("\u25cb Unreachable"), qsl("error"), pSsl->errorString());
            });
            pSsl->connectToHostEncrypted(host, port);
            return;
        }
#else
        Q_UNUSED(useTls)
#endif

        auto* pTcp = new QTcpSocket(this);
        mpState->pServerProbeSocket = pTcp;
        connect(pTcp, &QTcpSocket::connected, this, [safeThis, finishProbe]() {
            const qint64 ms = (safeThis && safeThis->mpState) ? qMax<qint64>(1, safeThis->mpState->serverProbeElapsed.elapsed()) : 1;
            //: Status caption when a plain TCP server reachability check succeeded; %1 is latency in milliseconds
            finishProbe(tr("\u25cf Online (%1ms)").arg(ms), qsl("online"));
        });
        connect(pTcp, &QAbstractSocket::errorOccurred, this, [pTcp, finishProbe](QAbstractSocket::SocketError) {
            //: Status caption when an on-demand server reachability check could not connect
            finishProbe(tr("\u25cb Unreachable"), qsl("error"), pTcp->errorString());
        });
        pTcp->connectToHost(host, port);
    };

    connect(mpState->pCheckServerButton, &QToolButton::clicked, this, [this]() {
        if (mpState && mpState->startServerCheckFn) {
            mpState->startServerCheckFn();
        }
    });

    auto* pPortRow = new QHBoxLayout();
    pPortRow->setContentsMargins(0, 0, 0, 0);
    pPortRow->setSpacing(10);
    pPortRow->addWidget(port_entry);
    pPortRow->addWidget(port_ssl_tsl);
    pPortRow->addWidget(mpState->pCheckServerButton);
    pPortRow->addWidget(mpState->pServerStatusLabel);
    pPortRow->addStretch();

    pCredGrid->addWidget(label_profileName, 0, 0);
    pCredGrid->addWidget(profile_name_entry, 0, 1);
    pCredGrid->addWidget(mpState->pNameErrorLabel, 1, 1);
    pCredGrid->addWidget(mpTutorialBuiltInLabel, 2, 0, 1, 2);
    pCredGrid->addWidget(label_serverUrl, 3, 0);
    pCredGrid->addWidget(host_name_entry, 3, 1);
    pCredGrid->addWidget(mpState->pHostErrorLabel, 4, 1);
    pCredGrid->addWidget(label_port, 5, 0);
    pCredGrid->addLayout(pPortRow, 5, 1);
    pCredGrid->addWidget(mpState->pPortErrorLabel, 6, 1);
    pCredGrid->addWidget(label_characterName, 7, 0);
    pCredGrid->addWidget(login_entry, 7, 1);
    pCredGrid->addWidget(label_password, 8, 0);
    pCredGrid->addWidget(character_password_entry, 8, 1);
    pCredCardLayout->addLayout(pCredGrid);

    for (QWidget* pW : {static_cast<QWidget*>(autologin_checkBox), static_cast<QWidget*>(auto_reconnect)}) {
        moveToCard(pW, mpState->pCredentialsCard);
    }
    auto* pAutoOptionsLayout = new QVBoxLayout();
    pAutoOptionsLayout->setContentsMargins(0, 4, 0, 0);
    pAutoOptionsLayout->setSpacing(4);
    pAutoOptionsLayout->addWidget(autologin_checkBox);
    pAutoOptionsLayout->addWidget(auto_reconnect);
    pCredCardLayout->addLayout(pAutoOptionsLayout);
    pInspectorLayout->addWidget(mpState->pCredentialsCard);

    // 2b. Personal profile tags card powered by Mudlet's ChipRow (portable per-profile `tags` file)
    mpState->pTagsCard = new QFrame(mpState->pInspectorContent);
    mpState->pTagsCard->setObjectName(qsl("connectionTagsCard"));
    mpState->pTagsCard->setProperty(scmProp_inspectorCard, true);
    auto* pTagsLayout = new QVBoxLayout(mpState->pTagsCard);
    pTagsLayout->setContentsMargins(10, 8, 10, 8);
    pTagsLayout->setSpacing(6);
    //: Card title in the profile inspector above the personal tags ChipRow
    mpState->pTagsTitle = new QLabel(tr("Tags"), mpState->pTagsCard);
    mpState->pTagsTitle->setObjectName(qsl("connectionTagsTitle"));
    mpState->pTagsTitle->setProperty(scmProp_cardTitle, true);
    pTagsLayout->addWidget(mpState->pTagsTitle);

    mpState->pTagsChipRow = new uiDesign::ChipRow(mpState->pTagsCard);
    mpState->pTagsChipRow->setObjectName(qsl("connectionTagsChipRow"));
    //: Button label, tooltip, and input placeholder for adding a personal profile tag
    mpState->pTagsChipRow->setAddWords(tr("Add tag"), tr("Add a personal tag to group and filter this profile."), tr("Tag name..."));
    //: Accessible name and remove-button tooltip for a personal profile tag chip; %1 is the tag name
    mpState->pTagsChipRow->setChipWords(tr("Tag %1"), tr("Remove tag %1"));
    //: Tooltip origin caption shown on a personal profile tag chip
    mpState->pTagsChipRow->setUnlistedOrigin(tr("Personal profile tag"));
    pTagsLayout->addWidget(mpState->pTagsChipRow);
    mpState->pTagsCard->hide();
    pInspectorLayout->addWidget(mpState->pTagsCard);

    connect(mpState->pTagsChipRow, &uiDesign::ChipRow::fieldOpening, this, [this]() {
        const QStringList onDisk = QDir(MudletApp::getMudletPath(enums::profilesPath)).entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
        QHash<QString, QPair<QString, int>> tagCounts;
        for (const QString& prof : onDisk) {
            for (const QString& tag : readProfileTags(prof)) {
                const QString key = tag.toLower();
                auto& entry = tagCounts[key];
                if (entry.first.isEmpty()) {
                    entry.first = tag;
                }
                ++entry.second;
            }
        }
        QList<QPair<QString, int>> sortedTags = tagCounts.values();
        std::sort(sortedTags.begin(), sortedTags.end(), [](const auto& a, const auto& b) {
            if (a.second != b.second) {
                return a.second > b.second;
            }
            return a.first.compare(b.first, Qt::CaseInsensitive) < 0;
        });
        QList<uiDesign::Suggestion> suggestions;
        suggestions.reserve(sortedTags.size());
        for (const auto& entry : sortedTags) {
            //: Autocomplete note showing how many profiles already use this personal tag
            suggestions.append({entry.first, tr("%n profile(s)", "", entry.second), tr("Used on %n profile(s)", "", entry.second), false});
        }
        mpState->pTagsChipRow->setSuggestions(suggestions);
    });

    connect(mpState->pTagsChipRow, &uiDesign::ChipRow::itemsChanged, this, [this]() {
        auto* pCurrent = listWidget_profiles->currentItem();
        if (!pCurrent) {
            return;
        }
        const QString profileName = pCurrent->data(csmNameRole).toString();
        if (profileName.isEmpty() || profileName == scmSelfTestProfile) {
            return;
        }
        const QStringList newTags = mpState->pTagsChipRow->items();
        if (!writeProfileData(profileName, qsl("tags"), serializeProfileTags(newTags)).first) {
            return;
        }
        pCurrent->setData(csmTagsRole, newTags);
        updateItemAccessibleText(pCurrent);
        updateQuickFiltersVisibility();
        applyFilterVisibility();
        listWidget_profiles->viewport()->update();
    });

    // 3. Collapsible Startup & Restore History disclosure (collapsed by default per progressive disclosure)
    mpState->pStartupCard = new QFrame(mpState->pInspectorContent);
    mpState->pStartupCard->setObjectName(qsl("connectionCardStartup"));
    mpState->pStartupCard->setProperty(scmProp_inspectorCard, true);
    auto* pStartupCardLayout = new QVBoxLayout(mpState->pStartupCard);
    pStartupCardLayout->setContentsMargins(8, 6, 8, 6);
    pStartupCardLayout->setSpacing(6);

    mpState->pStartupDisclosureBtn = new QToolButton(mpState->pStartupCard);
    mpState->pStartupDisclosureBtn->setObjectName(qsl("connectionStartupDisclosure"));
    mpState->pStartupDisclosureBtn->setCheckable(true);
    mpState->pStartupDisclosureBtn->setChecked(false);
    mpState->pStartupDisclosureBtn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    mpState->pStartupDisclosureBtn->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    //: Collapsible disclosure button in the profile inspector for XML restore snapshots
    mpState->pStartupDisclosureBtn->setText(tr("Restore saved history"));
    pStartupCardLayout->addWidget(mpState->pStartupDisclosureBtn);

    mpState->pStartupBody = new QWidget(mpState->pStartupCard);
    mpState->pStartupBody->setObjectName(qsl("connectionStartupBody"));
    uiDesign::markAsShellSurface(mpState->pStartupBody);
    auto* pStartupBodyLayout = new QVBoxLayout(mpState->pStartupBody);
    pStartupBodyLayout->setContentsMargins(2, 4, 2, 2);
    pStartupBodyLayout->setSpacing(6);

    for (QWidget* pW : {static_cast<QWidget*>(label_profileHistory), static_cast<QWidget*>(profile_history)}) {
        moveToCard(pW, mpState->pStartupBody);
    }
    auto* pHistoryRow = new QHBoxLayout();
    pHistoryRow->setContentsMargins(0, 0, 0, 0);
    pHistoryRow->setSpacing(8);
    pHistoryRow->addWidget(label_profileHistory);
    pHistoryRow->addWidget(profile_history, 1);
    pStartupBodyLayout->addLayout(pHistoryRow);

    mpState->pStartupBody->hide();
    pStartupCardLayout->addWidget(mpState->pStartupBody);
    pInspectorLayout->addWidget(mpState->pStartupCard);

    connect(mpState->pStartupDisclosureBtn, &QToolButton::toggled, this, [this](const bool expanded) {
        mpState->pStartupBody->setVisible(expanded);
        const uiDesign::ThemeTokens tokens = uiDesign::themeTokens();
        const QColor glyphInk = expanded ? tokens.accentText : tokens.mutedText;
        const QString iconPath = expanded ? qsl(":/icons/about-chevron-down.svg") : qsl(":/icons/about-chevron-right.svg");
        mpState->pStartupDisclosureBtn->setIcon(QIcon(uiDesign::themedGlyphPixmap(iconPath, glyphInk, 14, 12, devicePixelRatioF())));
    });

    // 4. Read-only "About this game" card (catalog lore & clickable Website/Discord links, separate from personal notes)
    mpState->pAboutGameCard = new QFrame(mpState->pInspectorContent);
    mpState->pAboutGameCard->setObjectName(qsl("connectionAboutGameCard"));
    mpState->pAboutGameCard->setProperty(scmProp_inspectorCard, true);
    auto* pAboutLayout = new QVBoxLayout(mpState->pAboutGameCard);
    pAboutLayout->setContentsMargins(10, 8, 10, 10);
    pAboutLayout->setSpacing(6);
    //: Read-only card title in the inspector showing the game's official catalog description and links
    mpState->pAboutGameTitle = new QLabel(tr("About this game"), mpState->pAboutGameCard);
    mpState->pAboutGameTitle->setObjectName(qsl("connectionAboutGameTitle"));
    mpState->pAboutGameTitle->setProperty(scmProp_cardTitle, true);
    pAboutLayout->addWidget(mpState->pAboutGameTitle);

    moveToCard(website_entry, mpState->pAboutGameCard);
    website_entry->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    website_entry->setWordWrap(true);
    pAboutLayout->addWidget(website_entry);

    mpState->pAboutGameText = new QLabel(mpState->pAboutGameCard);
    mpState->pAboutGameText->setObjectName(qsl("connectionAboutGameText"));
    mpState->pAboutGameText->setWordWrap(true);
    mpState->pAboutGameText->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::LinksAccessibleByMouse);
    pAboutLayout->addWidget(mpState->pAboutGameText);
    mpState->pAboutGameCard->hide();
    pInspectorLayout->addWidget(mpState->pAboutGameCard);

    // 5. Personal notes card (private user scratchpad, completely separated from official catalog copy)
    mpState->pPersonalNotesCard = new QFrame(mpState->pInspectorContent);
    mpState->pPersonalNotesCard->setObjectName(qsl("connectionPersonalNotesCard"));
    mpState->pPersonalNotesCard->setProperty(scmProp_inspectorCard, true);
    auto* pNotesLayout = new QVBoxLayout(mpState->pPersonalNotesCard);
    pNotesLayout->setContentsMargins(10, 8, 10, 10);
    pNotesLayout->setSpacing(6);

    moveToCard(label_information, mpState->pPersonalNotesCard);
    moveToCard(mud_description_textedit, mpState->pPersonalNotesCard);
    //: Section title above the editable personal notes box in the profile inspector
    label_information->setText(tr("Personal notes"));
    //: Placeholder text inside the editable personal notes box in the profile inspector
    mud_description_textedit->setPlaceholderText(tr("Add personal notes, character reminders, or links..."));
    mud_description_textedit->setMinimumHeight(84);
    pNotesLayout->addWidget(label_information);
    pNotesLayout->addWidget(mud_description_textedit);

    mpState->pNoteLinksBar = new QWidget(mpState->pPersonalNotesCard);
    mpState->pNoteLinksBar->setObjectName(qsl("connectionNoteLinksBar"));
    uiDesign::markAsShellSurface(mpState->pNoteLinksBar);
    mpState->pNoteLinksLayout = new uiDesign::FlowLayout(mpState->pNoteLinksBar, 6, 4);
    mpState->pNoteLinksLayout->setContentsMargins(0, 2, 0, 0);
    mpState->pNoteLinksBar->hide();
    pNotesLayout->addWidget(mpState->pNoteLinksBar);

    pInspectorLayout->addWidget(mpState->pPersonalNotesCard);

    pInspectorLayout->addStretch(1);
    mpState->pInspectorScroll->setWidget(mpState->pInspectorContent);

    // Place the single-scroll inspector directly below the saved cross-reference banner and above sticky notificationArea
    const int savedBannerIdx = verticalLayout->indexOf(mpState->pSavedBannerFrame);
    verticalLayout->insertWidget(savedBannerIdx + 1, mpState->pInspectorScroll, 1);

    // Keep clean keyboard tab order across the single-scroll inspector without taking opening focus from the games list
    setTabOrder(listWidget_profiles, profile_name_entry);
    setTabOrder(profile_name_entry, host_name_entry);
    setTabOrder(host_name_entry, port_entry);
    setTabOrder(port_entry, port_ssl_tsl);
    setTabOrder(port_ssl_tsl, login_entry);
    setTabOrder(login_entry, character_password_entry);
    setTabOrder(character_password_entry, mpState->pStartupDisclosureBtn);
    setTabOrder(mpState->pStartupDisclosureBtn, autologin_checkBox);
    setTabOrder(autologin_checkBox, auto_reconnect);
    setTabOrder(auto_reconnect, profile_history);
    setTabOrder(profile_history, mud_description_textedit);
    setTabOrder(mud_description_textedit, remove_profile_button);
    listWidget_profiles->setFocus();

    auto objectList = mpCopyProfile->associatedObjects();
    QList<QWidget*> widgetList;
    for (const auto pObjectItem : std::as_const(objectList)) {
        auto pWidgetItem = qobject_cast<QWidget*>(pObjectItem);
        if (pWidgetItem) {
            widgetList << pWidgetItem;
        }
    }

    Q_ASSERT_X(!widgetList.isEmpty(), "dlgConnectionProfiles::dlgConnectionProfiles(...)", "A QWidget for mpCopyProfile QAction not found.");
    widgetList.first()->setAccessibleName(tr("copy profile"));
    widgetList.first()->setAccessibleDescription(tr("copy the entire profile to a new one that will require a different new name."));

    objectList = copyProfileSettings->associatedObjects();
    widgetList.clear();
    for (const auto pObjectItem : std::as_const(objectList)) {
        auto pWidgetItem = qobject_cast<QWidget*>(pObjectItem);
        if (pWidgetItem) {
            widgetList << pWidgetItem;
        }
    }

    Q_ASSERT_X(!widgetList.isEmpty(), "dlgConnectionProfiles::dlgConnectionProfiles(...)", "A QWidget for copyProfileSettings QAction not found.");
    widgetList.first()->setAccessibleName(tr("copy profile settings"));
    widgetList.first()->setAccessibleDescription(tr("copy the settings and some other parts of the profile to a new one that will require a different new name."));

    if (mudlet::self()->mShowIconsOnDialogs) {
        // As we are repurposing the cancel to be a close button we do want to
        // change it anyhow:
        abort->setIcon(QIcon::fromTheme(qsl("dialog-close"), QIcon(qsl(":/icons/dialog-close.png"))));

        const QIcon icon_new(QIcon::fromTheme(qsl("document-new"), QIcon(qsl(":/icons/document-new.png"))));
        const QIcon icon_connect(QIcon::fromTheme(qsl("dialog-ok-apply"), QIcon(qsl(":/icons/preferences-web-browser-cache.png"))));

        connect_button->setIcon(icon_connect);
        newProfile->setIcon(icon_new);
        new_profile_button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        mpImportProfiles->setIcon(QIcon::fromTheme(qsl("document-import"), QIcon(qsl(":/icons/import.png"))));
        remove_profile_button->setIcon(QIcon::fromTheme(qsl("edit-delete"), QIcon(qsl(":/icons/edit-delete.png"))));

        copy_profile_toolbutton->setIcon(QIcon::fromTheme(qsl("edit-copy"), QIcon(qsl(":/icons/edit-copy.png"))));
        copy_profile_toolbutton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        mpCopyProfile->setIcon(QIcon::fromTheme(qsl("edit-copy"), QIcon(qsl(":/icons/edit-copy.png"))));
    }

    const QString welcomeHtml = qsl("<html><head/><body>%1</body></html>").arg(Welcome_text_template);
    mpWelcomeDocument->setHtml(welcomeHtml);
    // Matched on the markup, which translations keep, so their wording of the link does not matter
    static const QRegularExpression tutorialLinkParagraph(qsl(R"(<p><center><a href="mudlet-tutorial">.*?</a></center></p>)"));
    mpInvitationDocument->setHtml(QString(welcomeHtml).remove(tutorialLinkParagraph));
    welcome_message->setDocument(mpWelcomeDocument);
    welcome_message->setOpenLinks(false);
    welcome_message->setOpenExternalLinks(false);

    connect(welcome_message, &QTextBrowser::anchorClicked, this, [this](const QUrl& link) {
        if (link.toString() == qsl("mudlet-tutorial")) {
            slot_startTutorial();
        }
    });

    mpAction_revealPassword = new QAction(this);
    mpAction_revealPassword->setCheckable(true);
    mpAction_revealPassword->setObjectName(qsl("mpAction_revealPassword"));
    slot_togglePasswordVisibility(false);

    character_password_entry->addAction(mpAction_revealPassword, QLineEdit::TrailingPosition);
    if (MudletApp::storingPasswordsSecurely()) {
        character_password_entry->setToolTip(utils::richText(tr("The character's password, stored securely in the computer's credential manager")));
    } else {
        character_password_entry->setToolTip(utils::richText(tr("The character's password. Note that the password is not encrypted in storage")));
    }

    connect(mpAction_revealPassword, &QAction::triggered, this, &dlgConnectionProfiles::slot_togglePasswordVisibility);
    connect(offline_button, &QAbstractButton::clicked, this, &dlgConnectionProfiles::slot_load);
    connect(connect_button, &QAbstractButton::clicked, this, &dlgConnectionProfiles::slot_connectOrSwitch);
    connect(abort, &QAbstractButton::clicked, this, &dlgConnectionProfiles::slot_cancel);
    // The action rather than the button's clicked(), which fires as well and would add two
    connect(newProfile, &QAction::triggered, this, &dlgConnectionProfiles::slot_addProfile);
    connect(mpCopyProfile, &QAction::triggered, this, &dlgConnectionProfiles::slot_copyProfile);
    connect(copyProfileSettings, &QAction::triggered, this, &dlgConnectionProfiles::slot_copyOnlySettingsOfProfile);
    connect(mpImportProfiles, &QAction::triggered, this, &dlgConnectionProfiles::slot_importProfiles);
    setAcceptDrops(true);
    connect(remove_profile_button, &QAbstractButton::clicked, this, &dlgConnectionProfiles::slot_deleteProfile);
    connect(profile_name_entry, &QLineEdit::textChanged, this, &dlgConnectionProfiles::slot_updateName);
    connect(profile_name_entry, &QLineEdit::editingFinished, this, [this]() {
        if (mpState && mpState->creatingNewProfile) {
            return;
        }
        slot_saveName();
    });
    connect(host_name_entry, &QLineEdit::textChanged, this, &dlgConnectionProfiles::slot_updateUrl);
    connect(host_name_entry, &QLineEdit::editingFinished, this, [this]() {
        const QString text = host_name_entry->text();
        if (parseQuickConnectEndpoint(text, false).has_value()) {
            mpState->lastUrlText.clear();
            slot_updateUrl(text);
        }
    });
    connect(port_entry, &QLineEdit::textChanged, this, &dlgConnectionProfiles::slot_updatePort);
#if QT_VERSION >= QT_VERSION_CHECK(6, 7, 0)
    connect(port_ssl_tsl, &QCheckBox::checkStateChanged, this, &dlgConnectionProfiles::slot_updateSslTslPort);
    connect(autologin_checkBox, &QCheckBox::checkStateChanged, this, &dlgConnectionProfiles::slot_updateAutoConnect);
    connect(auto_reconnect, &QCheckBox::checkStateChanged, this, &dlgConnectionProfiles::slot_updateAutoReconnect);
#else
    connect(port_ssl_tsl, &QCheckBox::stateChanged, this, &dlgConnectionProfiles::slot_updateSslTslPort);
    connect(autologin_checkBox, &QCheckBox::stateChanged, this, &dlgConnectionProfiles::slot_updateAutoConnect);
    connect(auto_reconnect, &QCheckBox::stateChanged, this, &dlgConnectionProfiles::slot_updateAutoReconnect);
#endif
    connect(login_entry, &QLineEdit::textEdited, this, &dlgConnectionProfiles::slot_updateLogin);
    // Use textChanged with timer debouncing to avoid saving on every keystroke
    connect(character_password_entry, &QLineEdit::textChanged, this, &dlgConnectionProfiles::slot_passwordTextChanged);

    // Refresh the current profile's password field after a migration; this
    // is not the user picking a game so keep the welcome message up
    const auto refreshAfterPasswordMigration = [this]() {
        mProgrammaticProfileSelection = true;
        slot_itemClicked(listWidget_profiles->currentItem());
        mProgrammaticProfileSelection = false;
    };
    connect(mudlet::self(), &mudlet::signal_passwordsMigratedToSecure, this, refreshAfterPasswordMigration);
    connect(mudlet::self(), &mudlet::signal_passwordsMigratedToProfiles, this, refreshAfterPasswordMigration);
    connect(mudlet::self(), &mudlet::signal_characterPasswordsMigrated, this, refreshAfterPasswordMigration);

    connect(mud_description_textedit, &QPlainTextEdit::textChanged, this, &dlgConnectionProfiles::slot_updateDescription);
    connect(listWidget_profiles, &QListWidget::currentItemChanged, this, &dlgConnectionProfiles::slot_itemClicked);
    // clicking the item that is already current (a profile gets pre-selected
    // before the dialog is shown) does not change the current item, so it
    // still needs to reveal the connection details on a fresh install
    connect(listWidget_profiles, &QListWidget::itemClicked, this, [this](QListWidgetItem* pItem) {
        if (pItem && static_cast<RowKind>(pItem->data(csmRowKindRole).toInt()) == RowKind::ArchivedHeader) {
            const bool nowCollapsed = !pItem->data(csmGroupCollapsedRole).toBool();
            if (hasActiveFilters()) {
                mpState->archivedCollapsedDuringFilter = nowCollapsed;
            } else {
                mpState->archivedSectionCollapsed = nowCollapsed;
            }
            pItem->setData(csmGroupCollapsedRole, nowCollapsed);
            applyFilterVisibility();
            listWidget_profiles->viewport()->update();
            return;
        }
        if (pItem && static_cast<RowKind>(pItem->data(csmRowKindRole).toInt()) == RowKind::ServerGroupHeader) {
            toggleServerGroup(pItem->data(csmGroupKeyRole).toString());
            return;
        }
        revealConnectionDetails();
    });
    connect(listWidget_profiles, &QListWidget::itemDoubleClicked, this, &dlgConnectionProfiles::slot_itemDoubleClicked);

    // website_entry atm is only a label
    //connect(website_entry, SIGNAL(textEdited(const QString)), this, SLOT(slot_updateWebsite(const QString)));

    clearNotificationArea();

#if !defined(QT_NO_SSL)
    if (QSslSocket::supportsSsl()) {
        port_ssl_tsl->setEnabled(true);
    } else {
#endif
        port_ssl_tsl->setEnabled(false);
#if !defined(QT_NO_SSL)
    }
#endif

    listWidget_profiles->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    listWidget_profiles->setUniformItemSizes(false);
    listWidget_profiles->viewport()->installEventFilter(this);
    if (mpState->pInspectorScroll && mpState->pInspectorScroll->viewport()) {
        mpState->pInspectorScroll->viewport()->installEventFilter(this);
    }

    btn_load_enabled_accessDesc = tr("Click to load but not connect the selected profile.");
    btn_connect_enabled_accessDesc = tr("Click to load and connect the selected profile.");
    btn_connOrLoad_disabled_accessDesc = tr("Need to have a valid profile name, game server address and port before this button can be enabled.");
    item_profile_accessName = tr("Game name: %1");
    //: Some text to speech engines will spell out initials like MUD so stick to lower case if that is a better option
    item_profile_accessDesc = tr("Button to select a mud game to play, double-click it to connect and start playing it.");

    // Ctrl+F focuses the live filter bar from anywhere inside the connection dialog
    mpState->pFocusSearchShortcut = new QShortcut(QKeySequence::Find, this);
    mpState->pFocusSearchShortcut->setContext(Qt::WidgetWithChildrenShortcut);
    connect(mpState->pFocusSearchShortcut, &QShortcut::activated, this, [this]() {
        if (mpState->pSearchInput && mpState->pSearchInput->isVisible() && mpState->pSearchInput->isEnabled()) {
            mpState->pSearchInput->setFocus();
            mpState->pSearchInput->selectAll();
        }
    });

    // Ctrl+1 switches to "My profiles" and Ctrl+2 switches to "Featured Games"
    mpState->pMyTabShortcut = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_1), this);
    mpState->pMyTabShortcut->setContext(Qt::WidgetWithChildrenShortcut);
    connect(mpState->pMyTabShortcut, &QShortcut::activated, this, [this]() {
        if (mpTabBar && !mpTabBar->isHidden() && mpTabBar->isEnabled() && mpTabBar->count() > scmMyGamesTab) {
            mpTabBar->setCurrentIndex(scmMyGamesTab);
        }
    });

    mpState->pFeaturedTabShortcut = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_2), this);
    mpState->pFeaturedTabShortcut->setContext(Qt::WidgetWithChildrenShortcut);
    connect(mpState->pFeaturedTabShortcut, &QShortcut::activated, this, [this]() {
        if (mpTabBar && !mpTabBar->isHidden() && mpTabBar->isEnabled() && mpTabBar->count() > scmAllGamesTab) {
            mpTabBar->setCurrentIndex(scmAllGamesTab);
        }
    });

    // Direct quick-launch hotkeys Alt+1..Alt+9 for the first nine pinned profiles
    for (int i = 0; i < 9; ++i) {
        auto* pShortcut = new QShortcut(QKeySequence(Qt::ALT | (Qt::Key_1 + i)), this);
        pShortcut->setContext(Qt::WidgetWithChildrenShortcut);
        connect(pShortcut, &QShortcut::activated, this, [this, i]() {
            activatePinnedShortcut(i);
        });
        mpState->pinnedShortcuts.append(pShortcut);
    }

    QCoreApplication::instance()->installEventFilter(this);

    profile_history->view()->setTextElideMode(Qt::ElideNone);

    applyConnectionShellStyle();
    connect(mudlet::self(), &mudlet::signal_appearanceChanged, this, &dlgConnectionProfiles::slot_applyAppearance);
    uiDesign::restyleOnInputHeightChange({mpListControls, mpState->pQuickConnectBar, mpState->pInspectorScroll, profileAdminArea, widget_bottom}, this, [this]() {
        applyConnectionShellStyle();
    });

    if (auto* pSettings = MudletApp::getQSettings()) {
        const QByteArray savedGeom = pSettings->value(QLatin1String(scmSettingsKey_dialogGeometry)).toByteArray();
        if (!savedGeom.isEmpty()) {
            restoreGeometry(savedGeom);
        }
        const QByteArray savedSplit = pSettings->value(QLatin1String(scmSettingsKey_splitterState)).toByteArray();
        if (!savedSplit.isEmpty() && mpState->pMainSplitter) {
            mpState->pMainSplitter->restoreState(savedSplit);
            mpState->pMainSplitter->setHandleWidth(uiDesign::GripSplitter::scmHandleThickness);
        }
    }
}

void dlgConnectionProfiles::slot_applyAppearance()
{
    applyConnectionShellStyle();
}

// Sheets go on the pages, the button containers and the two tab strips, never the dialog, whose stylesheet
// a profile's Lua one is assigned to on every show
void dlgConnectionProfiles::applyConnectionShellStyle()
{
    const uiDesign::ThemeTokens tokens = uiDesign::themeTokens();
    const QColor errorColour = uiDesign::errorInk(tokens);
    const QColor cardErrorInk = uiDesign::readableOn(tokens.card, errorColour, tokens.text, uiDesign::scmTextMinimumRatio);

    // Three tones of depth across both themes: left profile column sits on `pane`,
    // right inspector column sits on `page`, inspector cards on `card`, inputs & list on `field`.
    {
        QPalette leftPanePalette = widget_topLeft->palette();
        leftPanePalette.setColor(QPalette::Window, tokens.pane);
        widget_topLeft->setPalette(leftPanePalette);
        widget_topLeft->setAutoFillBackground(true);
        widget_topLeft->setProperty(uiDesign::scmProp_paneTone, tokens.pane);
        widget_topRight->setProperty(uiDesign::scmProp_paneTone, tokens.page);
        if (mpState->pMainSplitter && mpState->pMainSplitter->handle(1)) {
            mpState->pMainSplitter->handle(1)->update();
        }
    }

    const bool designedTabs = uiDesign::prepareTabStrip(mpTabBar);
    // On the bar itself: a sheet on widget_topLeft would reach the games list, which draws its own selection
    mpTabBar->setStyleSheet(designedTabs ? uiDesign::tabBarStyleSheet(qsl("QWidget#widget_topLeft"), tokens, uiDesign::scmTabPaneInset, mpTabBar->layoutDirection()) : QString());

    const QColor pinInk = uiDesign::readableOn(tokens.card, uiDesign::stateColor(uiDesign::scmStateHue_warning, tokens.darkPage), tokens.text, uiDesign::scmTextMinimumRatio);
    const QColor cardMutedInk = uiDesign::readableOn(tokens.card, tokens.mutedText, tokens.text, uiDesign::scmTextMinimumRatio);
    const QColor cardBodyInk = uiDesign::readableOn(tokens.card, tokens.text, tokens.text, uiDesign::scmTextMinimumRatio);
    const QColor pageMutedInk = uiDesign::readableOn(tokens.page, tokens.mutedText, tokens.text, uiDesign::scmTextMinimumRatio);
    const bool secureStorage = MudletApp::storingPasswordsSecurely();
    const QColor okHue = uiDesign::stateColor(uiDesign::scmStateHue_ok, tokens.darkPage);
    const QColor onlineInk = uiDesign::readableOn(tokens.card, uiDesign::stateColor(uiDesign::scmStateHue_update, tokens.darkPage), tokens.text, uiDesign::scmTextMinimumRatio);
    const QColor checkingInk = uiDesign::readableOn(tokens.card, okHue, tokens.text, uiDesign::scmTextMinimumRatio);
    const QColor noteLinkInk = uiDesign::readableOn(tokens.card, tokens.accentText, tokens.text, uiDesign::scmTextMinimumRatio);
    const QColor badgeBg = secureStorage ? uiDesign::blend(tokens.card, okHue, tokens.darkPage ? 0.24 : 0.14) : uiDesign::blend(tokens.card, tokens.border, tokens.darkPage ? 0.35 : 0.45);
    const QColor badgeInk = secureStorage ? uiDesign::readableOn(badgeBg, okHue, tokens.text, uiDesign::scmTextMinimumRatio)
                                          : uiDesign::readableOn(badgeBg, tokens.mutedText, tokens.text, uiDesign::scmTextMinimumRatio);

    if (mpState->pInspectorScroll) {
        mpState->pInspectorScroll->setStyleSheet(
                uiDesign::inputStyleSheet(tokens, uiDesign::inputContentHeight(mpState->pInspectorScroll)) + uiDesign::buttonStyleSheet(tokens, uiDesign::inputContentHeight(mpState->pInspectorScroll))
                + uiDesign::choiceStyleSheet(tokens) + uiDesign::menuStyleSheet(tokens) + uiDesign::ChipRow::styleSheetFor(tokens)
                + uiDesign::disclosureButtonStyleSheet(qsl("QToolButton#connectionStartupDisclosure"), tokens) + qsl("QToolButton#connectionStartupDisclosure { color: %1; }").arg(cardBodyInk.name())
                + uiDesign::scrollBarStyleSheet(qsl("QScrollArea#connectionInspectorScroll"), tokens, tokens.page)
                + uiDesign::scrollBarGapStyleSheet(qsl("QScrollArea#connectionInspectorScroll"), layoutDirection())
                + uiDesign::scrollBarStyleSheet(qsl("QPlainTextEdit#mud_description_textedit"), tokens, tokens.field)
                + qsl("QScrollArea#connectionInspectorScroll { background: transparent; border: none; }"
                      "QWidget#connectionInspectorContent, QWidget#connectionInspectorHeader, QWidget#connectionStartupBody, QWidget#connectionNoteLinksBar { background: transparent; }"
                      "QFrame[%1=\"true\"] { background-color: %2; border: 1px solid %3; border-radius: %4px; }"
                      "QFrame[%1=\"true\"] QLabel, QFrame[%1=\"true\"] QCheckBox { color: %5; }"
                      "QFrame[%1=\"true\"] QLabel:disabled, QFrame[%1=\"true\"] QCheckBox:disabled { color: %6; }"
                      "QLabel#connectionInspectorTitleLabel { color: %7; font-weight: 600; }"
                      "QLabel#connectionInspectorSubtitleLabel { color: %8; font-size: %9pt; }"
                      "QLabel[%10=\"true\"] { color: %11; font-weight: 600; }"
                      "QLabel#connectionAboutGameText { color: %11; }"
                      "QFrame[%1=\"true\"] QLabel[%17=\"true\"] { color: %18; font-size: %9pt; }"
                      "QLabel#connectionKeychainBadge { background-color: %12; color: %13; border: 1px solid %3; border-radius: %14px; padding: 1px 7px; font-size: %9pt; font-weight: 600; }"
                      "QToolButton#connectionPinButton, QToolButton#connectionArchiveButton, QToolButton#connectionProfileActionsButton { background-color: %2; color: %11; border: 1px solid %3; "
                      "border-radius: %19px; padding: 3px 10px; }"
                      "QToolButton#connectionPinButton:hover, QToolButton#connectionArchiveButton:hover, QToolButton#connectionProfileActionsButton:hover { background-color: %20; }"
                      "QToolButton#connectionPinButton:disabled, QToolButton#connectionArchiveButton:disabled, QToolButton#connectionProfileActionsButton:disabled { color: %6; }"
                      "QToolButton#connectionPinButton:checked { color: %15; border-color: %15; background-color: %16; font-weight: 600; }")
                          .arg(QString::fromLatin1(scmProp_inspectorCard),
                               tokens.card.name(),
                               tokens.border.name(),
                               QString::number(uiDesign::scmRadiusPanel),
                               cardMutedInk.name(),
                               tokens.disabledText.name(),
                               tokens.text.name(),
                               pageMutedInk.name(),
                               QString::number(uiDesign::typeSize(uiDesign::TypeStep::Caption)),
                               QString::fromLatin1(scmProp_cardTitle),
                               cardBodyInk.name(),
                               badgeBg.name(),
                               badgeInk.name(),
                               QString::number(uiDesign::scmRadiusChip),
                               pinInk.name(),
                               uiDesign::blend(tokens.card, pinInk, uiDesign::scmSoftWashStrength).name(),
                               QString::fromLatin1(scmProp_inlineError),
                               cardErrorInk.name(),
                               QString::number(uiDesign::scmRadiusInput),
                               tokens.hoverSoft)
                + qsl("QToolButton#connectionCheckServerButton { background-color: %1; color: %2; border: 1px solid %3; border-radius: %4px; padding: 2px 8px; font-size: %5pt; }"
                      "QToolButton#connectionCheckServerButton:hover { background-color: %6; color: %7; }"
                      "QToolButton#connectionCheckServerButton:disabled { color: %8; }"
                      "QLabel#connectionServerStatusLabel { font-size: %5pt; font-weight: 600; }"
                      "QLabel#connectionServerStatusLabel[serverCheckState=\"online\"] { color: %9; }"
                      "QLabel#connectionServerStatusLabel[serverCheckState=\"checking\"] { color: %10; }"
                      "QLabel#connectionServerStatusLabel[serverCheckState=\"warning\"] { color: %11; }"
                      "QLabel#connectionServerStatusLabel[serverCheckState=\"error\"] { color: %12; }"
                      "QToolButton[%13=\"true\"] { background-color: %1; color: %14; border: 1px solid %3; border-radius: %4px; padding: 2px 8px; font-size: %5pt; }"
                      "QToolButton[%13=\"true\"]:hover { background-color: %6; border-color: %15; }")
                          .arg(tokens.card.name(),
                               cardMutedInk.name(),
                               tokens.border.name(),
                               QString::number(uiDesign::scmRadiusChip),
                               QString::number(uiDesign::typeSize(uiDesign::TypeStep::Caption)),
                               tokens.hoverSoft,
                               cardBodyInk.name(),
                               tokens.disabledText.name(),
                               onlineInk.name(),
                               checkingInk.name(),
                               pinInk.name(),
                               cardErrorInk.name(),
                               QString::fromLatin1(scmProp_noteLinkChip),
                               noteLinkInk.name(),
                               tokens.accent.name())
                + qsl("QLineEdit[%1=\"error\"] { border: %2px solid %3; background-color: %4; padding: %5px %6px; }")
                          .arg(QString::fromLatin1(scmProp_fieldState),
                               QString::number(uiDesign::scmInputBorderWidth),
                               errorColour.name(),
                               uiDesign::blend(tokens.field, errorColour, uiDesign::scmSoftWashStrength).name(),
                               QString::number(uiDesign::scmInputPaddingVertical),
                               QString::number(uiDesign::scmInputPaddingHorizontal))
                + qsl("QLineEdit:read-only { background-color: %1; border: %2px solid %3; padding: %4px %5px; }")
                          .arg(uiDesign::disabledFieldColour(tokens).name(),
                               QString::number(uiDesign::scmInputBorderWidth),
                               uiDesign::disabledBorderColour(tokens).name(),
                               QString::number(uiDesign::scmInputPaddingVertical),
                               QString::number(uiDesign::scmInputPaddingHorizontal)));

        if (mpState->pStartupDisclosureBtn) {
            const bool expanded = mpState->pStartupDisclosureBtn->isChecked();
            const QColor glyphInk = expanded ? tokens.accentText : tokens.mutedText;
            const QString iconPath = expanded ? qsl(":/icons/about-chevron-down.svg") : qsl(":/icons/about-chevron-right.svg");
            mpState->pStartupDisclosureBtn->setIcon(QIcon(uiDesign::themedGlyphPixmap(iconPath, glyphInk, 14, 12, devicePixelRatioF())));
        }
        if (mpState->pTagsChipRow) {
            mpState->pTagsChipRow->restyleGlyphs(tokens);
            mpState->pTagsChipRow->restyleSuggestions(tokens);
        }
        uiDesign::keepClickFocusOffControls(mpState->pInspectorScroll);
        uiDesign::letPopupsTakeTheFieldsCorner(mpState->pInspectorScroll);
        uiDesign::lineUpNumberBoxesWithFields(mpState->pInspectorScroll);

        QFont captionFont = font();
        captionFont.setPointSize(uiDesign::typeSize(uiDesign::TypeStep::Caption));
        const int errSlotH = qMax(14, QFontMetrics(captionFont).height() + 2);
        for (QLabel* pErr : {mpState->pNameErrorLabel, mpState->pHostErrorLabel, mpState->pPortErrorLabel}) {
            if (pErr) {
                pErr->setFixedHeight(errSlotH);
            }
        }
    }

    // The Copy and New menus are parented under this row, so the row's sheet reaches them
    profileAdminArea->setStyleSheet(uiDesign::buttonStyleSheet(tokens, uiDesign::inputContentHeight(profileAdminArea)) + uiDesign::menuStyleSheet(tokens));
    if (mpListControls) {
        const QColor chipSurface = tokens.card;
        const QColor chipCheckedBg = uiDesign::blend(chipSurface, tokens.accent, uiDesign::scmSoftWashStrength);
        const QColor chipCheckedInk = uiDesign::readableOn(chipCheckedBg, tokens.accentText, tokens.text, uiDesign::scmTextMinimumRatio);
        // Walk resting chip ink against both card and checked wash so both resting and checked tool buttons clear 4.5:1
        const QColor chipRestInk = uiDesign::readableOn(chipCheckedBg, cardMutedInk, tokens.text, uiDesign::scmTextMinimumRatio);
        const QColor paneMutedInk = uiDesign::readableOn(tokens.pane, tokens.mutedText, tokens.text, uiDesign::scmTextMinimumRatio);
        const QColor resetLinkInk = uiDesign::readableOn(tokens.pane, tokens.accentText, tokens.text, uiDesign::scmTextMinimumRatio);
        mpListControls->setStyleSheet(uiDesign::inputStyleSheet(tokens, uiDesign::inputContentHeight(mpListControls)) + uiDesign::menuStyleSheet(tokens)
                                      + qsl("QToolButton[%1=\"true\"] { background-color: %2; color: %3; border: 1px solid %4; border-radius: %5px; padding: 2px 8px; font-size: %6pt; }"
                                            "QToolButton[%1=\"true\"]:hover { background-color: %7; color: %8; }"
                                            "QToolButton[%1=\"true\"]:checked { background-color: %9; color: %10; border-color: %11; font-weight: 600; }"
                                            "QToolButton#connectionResetFacetsButton { background-color: transparent; color: %12; border: none; padding: 2px 6px; font-size: %6pt; }"
                                            "QToolButton#connectionResetFacetsButton:hover { text-decoration: underline; }"
                                            "QLabel#connectionSearchCountLabel { color: %13; font-size: %6pt; }")
                                                .arg(QString::fromLatin1(scmProp_filterChip),
                                                     chipSurface.name(),
                                                     chipRestInk.name(),
                                                     tokens.border.name(),
                                                     QString::number(uiDesign::scmRadiusChip),
                                                     QString::number(uiDesign::typeSize(uiDesign::TypeStep::Caption)),
                                                     tokens.hoverSoft,
                                                     tokens.text.name(),
                                                     chipCheckedBg.name(),
                                                     chipCheckedInk.name(),
                                                     tokens.accent.name(),
                                                     resetLinkInk.name(),
                                                     paneMutedInk.name())
                                      + qsl("QToolButton[%1] { background-color: %2; color: %3; border: 1px solid %4; padding: 2px 7px; font-size: %5pt; }"
                                            "QToolButton[%1=\"first\"] { border-top-left-radius: %6px; border-bottom-left-radius: %6px; border-right: none; }"
                                            "QToolButton[%1=\"middle\"] { border-radius: 0px; border-right: none; }"
                                            "QToolButton[%1=\"last\"] { border-top-right-radius: %6px; border-bottom-right-radius: %6px; }"
                                            "QToolButton[%1]:hover { background-color: %7; color: %8; }"
                                            "QToolButton[%1]:checked { background-color: %9; color: %10; border: 1px solid %11; font-weight: 600; }")
                                                .arg(QString::fromLatin1(scmProp_densitySegment),
                                                     chipSurface.name(),
                                                     chipRestInk.name(),
                                                     tokens.border.name(),
                                                     QString::number(uiDesign::typeSize(uiDesign::TypeStep::Caption)),
                                                     QString::number(uiDesign::scmRadiusChip),
                                                     tokens.hoverSoft,
                                                     tokens.text.name(),
                                                     chipCheckedBg.name(),
                                                     chipCheckedInk.name(),
                                                     tokens.accent.name()));
        if (mpState->pSearchIconAction) {
            mpState->pSearchIconAction->setIcon(QIcon(uiDesign::themedGlyphPixmap(qsl(":/icons/settings-search.svg"), tokens.mutedText, 16, 14, devicePixelRatioF())));
        }
        if (mpState->pSearchClearAction) {
            mpState->pSearchClearAction->setIcon(QIcon(uiDesign::themedGlyphPixmap(qsl(":/icons/editor-clear.svg"), tokens.mutedText, 16, 14, devicePixelRatioF())));
        }
        uiDesign::letPopupsTakeTheFieldsCorner(mpListControls);
        uiDesign::keepClickFocusOffControls(mpListControls);
    }
    if (mpState->pEmptyFilterFrame) {
        mpState->pEmptyFilterFrame->setStyleSheet(uiDesign::buttonStyleSheet(tokens, uiDesign::inputContentHeight(mpState->pEmptyFilterFrame))
                                                  + qsl("QFrame#connectionEmptyFilterState { background-color: %1; border: 1px solid %2; border-radius: %3px; }"
                                                        "QLabel#connectionEmptyFilterLabel { color: %4; }")
                                                            .arg(tokens.field.name(), tokens.border.name(), QString::number(uiDesign::scmRadiusPanel), tokens.mutedText.name()));
        uiDesign::keepClickFocusOffControls(mpState->pEmptyFilterFrame);
    }
    if (mpState->pHiddenCatalogBar) {
        const QColor hiddenInk = uiDesign::readableOn(tokens.card, tokens.mutedText, tokens.text, uiDesign::scmTextMinimumRatio);
        const QColor restoreInk = uiDesign::readableOn(tokens.card, tokens.accentText, tokens.text, uiDesign::scmTextMinimumRatio);
        mpState->pHiddenCatalogBar->setStyleSheet(
                qsl("QFrame#connectionHiddenGamesFooter { background-color: %1; border: 1px solid %2; border-radius: %3px; }"
                    "QLabel#connectionHiddenGamesLabel { color: %4; font-size: %5pt; }"
                    "QToolButton#connectionRestoreHiddenGamesButton { background-color: transparent; color: %6; border: none; font-size: %5pt; font-weight: 600; padding: 1px 4px; }"
                    "QToolButton#connectionRestoreHiddenGamesButton:hover { text-decoration: underline; }")
                        .arg(tokens.card.name(),
                             tokens.border.name(),
                             QString::number(uiDesign::scmRadiusInput),
                             hiddenInk.name(),
                             QString::number(uiDesign::typeSize(uiDesign::TypeStep::Caption)),
                             restoreInk.name()));
        uiDesign::keepClickFocusOffControls(mpState->pHiddenCatalogBar);
    }
    if (mpState->pQuickConnectBar) {
        const QColor chipSurface = tokens.field;
        const QColor chipAccentBg = uiDesign::blend(chipSurface, tokens.accent, uiDesign::scmSoftWashStrength);
        const QColor chipAccentInk = uiDesign::readableOn(chipAccentBg, tokens.accentText, tokens.text, uiDesign::scmTextMinimumRatio);
        const QColor checkInk = uiDesign::readableOn(tokens.card, tokens.mutedText, tokens.text, uiDesign::scmTextMinimumRatio);
        mpState->pQuickConnectBar->setStyleSheet(
                uiDesign::inputStyleSheet(tokens, uiDesign::inputContentHeight(mpState->pQuickConnectBar)) + uiDesign::buttonStyleSheet(tokens, uiDesign::inputContentHeight(mpState->pQuickConnectBar))
                + uiDesign::choiceStyleSheet(tokens)
                + qsl("QFrame#connectionQuickConnectBar { background-color: %1; border: 1px solid %2; border-radius: %3px; }"
                      "QCheckBox { color: %4; font-size: %5pt; }"
                      "QCheckBox:disabled { color: %6; }"
                      "QToolButton[%7=\"true\"] { background-color: %8; color: %9; border: 1px solid %10; border-radius: %11px; padding: 1px 8px; font-size: %5pt; font-weight: 600; }"
                      "QToolButton[%7=\"true\"]:hover { background-color: %12; color: %13; }")
                          .arg(tokens.card.name(),
                               tokens.border.name(),
                               QString::number(uiDesign::scmRadiusPanel),
                               checkInk.name(),
                               QString::number(uiDesign::typeSize(uiDesign::TypeStep::Caption)),
                               tokens.disabledText.name(),
                               QString::fromLatin1(scmProp_filterChip),
                               chipAccentBg.name(),
                               chipAccentInk.name(),
                               tokens.accent.name(),
                               QString::number(uiDesign::scmRadiusChip),
                               tokens.hoverSoft,
                               tokens.text.name()));
        if (mpState->pQuickConnectIconAction) {
            mpState->pQuickConnectIconAction->setIcon(QIcon(uiDesign::themedGlyphPixmap(qsl(":/icons/toolbar-connect.svg"), tokens.mutedText, 16, 14, devicePixelRatioF())));
        }
        uiDesign::keepClickFocusOffControls(mpState->pQuickConnectBar);
    }
    if (mpState->pSavedBannerFrame) {
        const QColor savedBg = uiDesign::blend(tokens.card, tokens.accent, uiDesign::scmSoftWashStrength);
        const QColor savedInk = uiDesign::readableOn(savedBg, tokens.text, tokens.text, uiDesign::scmTextMinimumRatio);
        mpState->pSavedBannerFrame->setStyleSheet(
                uiDesign::buttonStyleSheet(tokens, uiDesign::inputContentHeight(mpState->pSavedBannerFrame))
                + qsl("QFrame#connectionSavedBanner { background-color: %1; border: 1px solid %2; border-radius: %3px; }"
                      "QFrame#connectionSavedBanner QLabel { color: %4; font-size: %5pt; }")
                          .arg(savedBg.name(), tokens.border.name(), QString::number(uiDesign::scmRadiusInput), savedInk.name(), QString::number(uiDesign::typeSize(uiDesign::TypeStep::Caption))));
        uiDesign::keepClickFocusOffControls(mpState->pSavedBannerFrame);
    }
    // Marked by weight alone: an accent fill beside two plain buttons reads as a button held down
    widget_bottom->setStyleSheet(uiDesign::buttonStyleSheet(tokens, uiDesign::inputContentHeight(widget_bottom)) + qsl("QPushButton#connectButton { font-weight: 600; }"));
    uiDesign::letPopupsTakeTheFieldsCorner(profileAdminArea);
    uiDesign::keepClickFocusOffControls(profileAdminArea);
    uiDesign::keepClickFocusOffControls(widget_bottom);

    // Painted rather than a sheet, so a new appearance reaches the row wash, accent bar and badges only through here
    const QColor dropWash = uiDesign::blend(tokens.field, tokens.accent, uiDesign::scmSoftWashStrength);
    listWidget_profiles->setStyleSheet(uiDesign::itemRowStyleSheet(qsl("QListWidget#listWidget_profiles"), tokens, tokens.field, scmListRowGutter)
                                       + uiDesign::scrollBarStyleSheet(qsl("QListWidget#listWidget_profiles"), tokens, tokens.field)
                                       + qsl("QListWidget#listWidget_profiles { border: 1px solid %1; border-radius: %2px; }"
                                             "QListWidget#listWidget_profiles[%3=\"true\"] { border: 2px dashed %4; background-color: %5; }")
                                                 .arg(tokens.border.name(), QString::number(uiDesign::scmRadiusPanel), QString::fromLatin1(scmProp_dropActive), tokens.accent.name(), dropWash.name()));
    if (mpState->pDropHintBanner) {
        const QColor dropInk = uiDesign::readableOn(dropWash, tokens.accentText, tokens.text, uiDesign::scmTextMinimumRatio);
        mpState->pDropHintBanner->setStyleSheet(
                qsl("QLabel#connectionDropHintBanner { background-color: %1; color: %2; border: 1px dashed %3; border-radius: %4px; padding: 6px 10px; font-size: %5pt; font-weight: 600; }")
                        .arg(dropWash.name(), dropInk.name(), tokens.accent.name(), QString::number(uiDesign::scmRadiusInput), QString::number(uiDesign::typeSize(uiDesign::TypeStep::Caption))));
    }
    QPalette listPalette = listWidget_profiles->palette();
    listPalette.setColor(QPalette::Text, tokens.text);
    listPalette.setColor(QPalette::HighlightedText, tokens.accentText);
    listWidget_profiles->setPalette(listPalette);

    if (mpProfileChipDelegate) {
        mpProfileChipDelegate->restyle(tokens);
        refreshProfileIcons();
        listWidget_profiles->viewport()->update();
    }
    if (auto* pCurrent = listWidget_profiles->currentItem()) {
        updateInspectorBanner(pCurrent->data(csmNameRole).toString(), pCurrent->data(csmIconPathRole).toString());
    }

    notificationArea->setStyleSheet(uiDesign::noticeStyleSheet(qsl("QFrame#notificationArea"), tokens) + uiDesign::buttonStyleSheet(tokens, uiDesign::inputContentHeight(notificationArea)));
    // On the label, not left to the rule above: the hidden area is polished only when a notice
    // shows, which writes the application's ink into the label's palette; the label's own sheet survives
    notificationAreaMessageBox->setStyleSheet(qsl("color: %1;").arg(tokens.mutedText.name()));
    uiDesign::applyNoticeGlyph(notificationAreaIconLabelInformation, uiDesign::NoticeKind::Information, tokens);
    uiDesign::applyNoticeGlyph(notificationAreaIconLabelWarning, uiDesign::NoticeKind::Warning, tokens);
    uiDesign::applyNoticeGlyph(notificationAreaIconLabelError, uiDesign::NoticeKind::Error, tokens);

    resolveTabFonts();

    // Measured: the .ui's 40-50px suits only the 9pt font it pins; one digit of slack for the cursor.
    const QFontMetrics fm(port_entry->font());
    port_entry->setFixedWidth(fm.horizontalAdvance(qsl("65535")) + 2 * (uiDesign::scmInputPaddingHorizontal + uiDesign::scmInputBorderWidth) + fm.horizontalAdvance(QLatin1Char('0')));
}

// Under a sheet, a widget with a class font (a label or checkbox on macOS) resolves against that font
// at polish, not its parent's; one page is polished before its sheet is set and the other after.
void dlgConnectionProfiles::resolveTabFonts()
{
    if (mpState && mpState->pInspectorScroll) {
        mpState->pInspectorScroll->ensurePolished();
        uiDesign::resolveFontsUnderStyleSheets(mpState->pInspectorScroll);
    }
}

// A widget under a sheet takes the application's face from its own font change event, so the tabs
// are resolved again, queued, once that round is over
bool dlgConnectionProfiles::event(QEvent* event)
{
    if (event->type() == QEvent::ApplicationFontChange || event->type() == QEvent::FontChange) {
        QMetaObject::invokeMethod(
                this,
                [this]() {
                    applyConnectionShellStyle();
                    if (listWidget_profiles) {
                        listWidget_profiles->doItemsLayout();
                        listWidget_profiles->viewport()->update();
                    }
                },
                Qt::QueuedConnection);
        // The invitation's text is held to the height it measured at the old font
        if (widget_topLeft->isHidden() && !welcome_message->isHidden()) {
            QMetaObject::invokeMethod(this, &dlgConnectionProfiles::fitWelcomeMessageToContents, Qt::QueuedConnection);
        }
    }
    if (event->type() == QEvent::DragLeave) {
        if (mpState && mpState->setDropHighlightFn) {
            mpState->setDropHighlightFn(false);
        }
    }
    if (event->type() == QEvent::StyleChange) {
        // A script's sheet comes or goes with one, on the application or on this dialog
        if (uiDesign::tabStripOutOfDate(mpTabBar)) {
            applyConnectionShellStyle();
        }
        QMetaObject::invokeMethod(this, &dlgConnectionProfiles::fitGamesListToItsColumns, Qt::QueuedConnection);
    }
    return QDialog::event(event);
}

// validateProfile() runs on every keystroke, and a re-polish rebuilds the style even when nothing changed
void dlgConnectionProfiles::setFieldState(QLineEdit* pField, const QString& state)
{
    if (pField->property(scmProp_fieldState).toString() == state) {
        return;
    }
    pField->setProperty(scmProp_fieldState, state.isEmpty() ? QVariant() : QVariant(state));
    uiDesign::repolish(pField);
    // the polish under the page's sheet hands the field the application's face
    uiDesign::resolveFontsUnderStyleSheets(pField);
}

dlgConnectionProfiles::~dlgConnectionProfiles()
{
    if (widget_topLeft && !widget_topLeft->isHidden() && welcome_message && welcome_message->isHidden()) {
        if (auto* pSettings = MudletApp::getQSettings()) {
            if (width() >= minimumWidth() && height() >= 200) {
                pSettings->setValue(QLatin1String(scmSettingsKey_dialogGeometry), saveGeometry());
            }
            if (mpState && mpState->pMainSplitter) {
                const QList<int> sizes = mpState->pMainSplitter->sizes();
                if (sizes.size() >= 2 && sizes.at(0) > 0 && sizes.at(1) > 0) {
                    pSettings->setValue(QLatin1String(scmSettingsKey_splitterState), mpState->pMainSplitter->saveState());
                }
            }
        }
    }

    // ~QDialog hides the dialog once this destructor is done, and the profile
    // name field reacts to losing the focus by emitting editingFinished() into
    // slot_saveName() when this object is no longer a valid receiver (#9574)
    widgetutils::disconnectChildSignals(this);

    if (mpState && mpState->cancelServerCheckFn) {
        mpState->cancelServerCheckFn(false);
    }
    cancelLiveServerStatusProbes();

    if (mPasswordSaveTimer) {
        mPasswordSaveTimer->stop();
    }
    mPendingPasswordSaveProfile.clear();

    // Clear any pending operation flags
    mKeychainOperationProfile.clear();
    mPendingProfileLoad.clear();

    // Check if QCoreApplication is still valid during shutdown
    if (QCoreApplication::instance()) {
        QCoreApplication::instance()->removeEventFilter(this);
    }
}

// Restores the widgets that the first-launch tutorial invitation hides, so
// every path out of the invitation (Skip button, New profile) leaves the
// dialog in its regular state - bar the keyboard focus, which hiding those
// widgets scatters and each caller has to claim for itself:
void dlgConnectionProfiles::dismissTutorialInvitation()
{
    mTutorialDismissed = true;
    if (!widget_topLeft->isHidden()) {
        // the invitation is not up, so there is nothing to restore - and the
        // resize below would make the dialog jump in size for no reason
        return;
    }
    widget_topLeft->show();
    welcome_message->hide();
    if (mpState->pInspectorScroll) {
        mpState->pInspectorScroll->show();
    }
    mpSkipToGamesButton->hide();
    mpStartTutorialButton->hide();
    connect_button->show();
    offline_button->show();
    // Start Tutorial took the default from Connect while the invitation was up
    connect_button->setDefault(true);
    setWindowTitle(mProfilesWindowTitle);
    // The text can come back beside an empty "My games" list, where its link is the way to the tutorial
    welcome_message->setDocument(mpWelcomeDocument);
    welcome_message->setMaximumHeight(QWIDGETSIZE_MAX);
    // The invitation shrank the dialog to fit its short message; size the
    // restored full interface from its own layout instead:
    resize(sizeHint().expandedTo(minimumSize()));
}

void dlgConnectionProfiles::slot_skipToGamesList()
{
    dismissTutorialInvitation();
    const auto items = findData(*listWidget_profiles, qsl("Mudlet Tutorial"), csmNameRole);
    if (!items.isEmpty()) {
        listWidget_profiles->setCurrentItem(items.first());
    }
    // Hiding the invitation passed the focus down the chain to the name field
    listWidget_profiles->setFocus();
}

void dlgConnectionProfiles::slot_startTutorial()
{
    mTutorialDismissed = true;
    profile_name_entry->setText(qsl("Mudlet Tutorial"));
    host_name_entry->setText(qsl("localhost"));
    port_entry->setText(qsl("0"));
    validName = true;
    validUrl = true;
    validPort = true;
    loadProfile(true);
}

// the dialog can be accepted by pressing Enter on an qlineedit; this is a safeguard against it
// accepting invalid data
void dlgConnectionProfiles::accept()
{
    if (mProfileLoadStarted) {
        return;
    }
    if (validName && validUrl && validPort) {
        if (mpState && mpState->creatingNewProfile) {
            mpState->pendingLaunchAfterDraftSave = true;
            if (!mpState->pendingDraftSaveInFlight) {
                slot_saveName();
            }
            return;
        }
        // Hiding the dialog is left to ensurePasswordLoadedThenConnect(): a load that has to wait
        // for the keychain keeps it on screen instead
        ensurePasswordLoadedThenConnect(true);
    }
}

void dlgConnectionProfiles::slot_load()
{
    if (mProfileLoadStarted) {
        return;
    }
    if (mpState && mpState->creatingNewProfile) {
        if (!validName) {
            return;
        }
        mpState->pendingLaunchAfterDraftSave = false;
        if (!mpState->pendingDraftSaveInFlight) {
            slot_saveName();
        }
        return;
    }
    ensurePasswordLoadedThenConnect(false);
}

void dlgConnectionProfiles::ensurePasswordLoadedThenConnect(bool alsoConnect)
{
    if (mProfileLoadStarted) {
        return;
    }

    const QString profile_name = profile_name_entry->text().trimmed();

    if (profile_name.isEmpty()) {
        QDialog::accept();
        return;
    }

    // Check if we have any pending keychain operations for this profile
    if (hasPendingKeychainOperation(profile_name)) {
        // Queue the profile loading until keychain completes
        mPendingConnect = alsoConnect;
        mPendingProfileLoad = profile_name;
        // That read can be sitting behind a system prompt for as long as the user takes to
        // answer it: a hidden dialog would leave nothing on screen to explain the wait
        showKeychainWait();
        return; // Will be handled by keychain callback
    }

    // No pending keychain operations, proceed immediately
    hideAndLoadProfile(alsoConnect);
}

void dlgConnectionProfiles::hideAndLoadProfile(bool alsoConnect)
{
    mProfileLoadStarted = true;
    setVisible(false);
    // This is needed to make the above take effect as fast as possible - the profile load below
    // is synchronous, so without this the hidden dialog is still on screen throughout it:
    qApp->processEvents();

    loadProfile(alsoConnect);
    QDialog::accept();
}

void dlgConnectionProfiles::showKeychainWait()
{
    mKeychainWaitShown = true;
    connect_button->setEnabled(false);
    offline_button->setEnabled(false);
    // Picking another profile now would leave the queued load pointing at the profile that was left
    // behind.
    // A disabled list gets no key events either, so the type-to-search stops with it.
    listWidget_profiles->setEnabled(false);
    // so is switching the games tab, which picks a profile of its own when the new tab lacks this one
    mpTabBar->setEnabled(false);
    if (mpListControls) {
        mpListControls->setEnabled(false);
    }
    if (mpState->pHiddenCatalogBar) {
        mpState->pHiddenCatalogBar->setEnabled(false);
    }
    if (mpState->pQuickConnectBar) {
        mpState->pQuickConnectBar->setEnabled(false);
    }
    // An edit would run validateProfile(), which hands Connect and Offline back and clears the
    // notice below, and what the queued load reads from these fields is what they held at Connect
    tabWidget_connectionInfo->setEnabled(false);
    if (mpState->pInspectorScroll) {
        mpState->pInspectorScroll->setEnabled(false);
    }
    profileAdminArea->setEnabled(false);
    //: Shown in the connection dialog while the profile's password is being fetched from the system keychain
    showNotification(tr("Waiting for the keychain..."), notificationAreaIconLabelInformation);
}

void dlgConnectionProfiles::clearKeychainWait()
{
    if (!mKeychainWaitShown) {
        return;
    }

    mKeychainWaitShown = false;
    clearNotificationArea();
    // the wait only ever took away buttons that a profile passing validation had enabled
    const bool profileIsUsable = validName && validUrl && validPort;
    connect_button->setEnabled(profileIsUsable);
    offline_button->setEnabled(profileIsUsable);
    listWidget_profiles->setEnabled(true);
    mpTabBar->setEnabled(true);
    if (mpListControls) {
        mpListControls->setEnabled(true);
    }
    if (mpState->pHiddenCatalogBar) {
        mpState->pHiddenCatalogBar->setEnabled(true);
    }
    if (mpState->pQuickConnectBar) {
        mpState->pQuickConnectBar->setEnabled(true);
    }
    tabWidget_connectionInfo->setEnabled(true);
    if (mpState->pInspectorScroll) {
        mpState->pInspectorScroll->setEnabled(true);
    }
    profileAdminArea->setEnabled(true);
}

bool dlgConnectionProfiles::completePendingProfileLoad(const QString& profileName)
{
    if (mPendingProfileLoad.isEmpty() || mPendingProfileLoad != profileName) {
        return false;
    }

    qDebug() << "dlgConnectionProfiles: Password load completed, proceeding with pending connection for" << profileName;

    const bool shouldConnect = mPendingConnect;
    // cleared before the load, as the processEvents() below can deliver the answer of another
    // read, which must not find it still queued and run it a second time
    mPendingProfileLoad.clear();
    mPendingConnect = false;

    // the dialog stayed up while the keychain was busy, so this is where the wait ends and the
    // dialog goes away
    clearKeychainWait();
    hideAndLoadProfile(shouldConnect);
    return true;
}

// Nothing is queued for the profile whose read answered: drop whatever is, rather than let a
// later read connect out of nowhere, and, unless a copy is still queued, hand the dialog its
// buttons back so Connect can be pressed again
void dlgConnectionProfiles::abandonPendingProfileLoad()
{
    mPendingProfileLoad.clear();
    mPendingConnect = false;
    // a queued copy keeps the form locked until runPendingCopy() or dropPendingCopy() lets it go
    if (!mPendingCopy) {
        clearKeychainWait();
    }
}

bool dlgConnectionProfiles::queueCopyBehindPasswordRead(void (dlgConnectionProfiles::*copy)())
{
    const QString source = profile_name_entry->text().trimmed();
    if (!hasPendingKeychainOperation(source)) {
        return false;
    }

    mPendingCopy = copy;
    mPendingCopyProfile = source;
    showKeychainWait();
    return true;
}

void dlgConnectionProfiles::runPendingCopy(const QString& profileName)
{
    const auto copy = mPendingCopy;
    if (!dropPendingCopy(profileName)) {
        return;
    }

    clearKeychainWait();
    (this->*copy)();
}

bool dlgConnectionProfiles::dropPendingCopy(const QString& profileName)
{
    if (!mPendingCopy || mPendingCopyProfile != profileName) {
        return false;
    }
    mPendingCopy = nullptr;
    mPendingCopyProfile.clear();
    return true;
}

bool dlgConnectionProfiles::hasPendingKeychainOperation(const QString& profile_name) const
{
    // Only a load of this profile's own password is worth waiting for, whether it is reading now or
    // queued behind another profile's read
    return !profile_name.isEmpty() && (mKeychainOperationProfile == profile_name || mDeferredPasswordLoadProfile == profile_name);
}

void dlgConnectionProfiles::slot_updateDescription()
{
    const QString description = mud_description_textedit->toPlainText();
    refreshPersonalNoteLinks(description);

    QListWidgetItem* pItem = listWidget_profiles->currentItem();
    if (pItem) {
        writeProfileData(pItem->data(csmNameRole).toString(), qsl("description"), description);

        // don't display custom profile descriptions as a tooltip, as passwords could be stored in there
    }
}

void dlgConnectionProfiles::indicatePackagesInstallOnConnect(QStringList packages)
{
    if (packages.isEmpty()) {
        return;
    }

    QWidget widget;
    QGroupBox* packageGroupBox = new QGroupBox("Select and load a profile to install the following package(s) into:", this);
    QVBoxLayout* packageInfoLayout = new QVBoxLayout(packageGroupBox);

    packageInfoLayout->setContentsMargins(8, 8, 8, 8);
    packageGroupBox->setStyleSheet("QGroupBox:title { padding-left: 8px; }");

    for (const QString& package : packages) {
        QFileInfo fileInfo(package);
        QString packageName = fileInfo.baseName();
        QLabel* packageLabel = new QLabel(packageName);
        packageInfoLayout->addWidget(packageLabel);
    }

    layout()->addWidget(packageGroupBox);
}

// Not used:
//void dlgConnectionProfiles::slot_updateWebsite(const QString& url)
//{
//    QListWidgetItem* pItem = listWidget_profiles->currentItem();
//    if (pItem) {
//        writeProfileData(pItem->data(csmNameRole).toString(), qsl("website"), url);
//    }
//}

void dlgConnectionProfiles::slot_updatePassword(const QString& pass)
{
    QListWidgetItem* pItem = listWidget_profiles->currentItem();
    if (!pItem) {
        return;
    }

    const QString profileName = pItem->data(csmNameRole).toString();
    // An open profile read this when it loaded, and would otherwise sign in with the old password until reopened
    if (Host* pHost = HostManager::self()->getHost(profileName)) {
        pHost->setPassTypedByPlayer(pass);
    }

    if (MudletApp::storingPasswordsSecurely()) {
        if (pass.trimmed().isEmpty()) {
            // If password is empty, remove it from secure storage
            deleteSecurePassword(profileName);
        } else {
            // Store the password securely
            writeSecurePassword(profileName, pass);
        }
    } else {
        // Recorded process-wide, so an earlier failure is cleared before this save is asked about
        SecureStringUtils::takeUnprotectedSecretPath();
        if (saveProfileDetail(profileName, qsl("password"), pass).first && !SecureStringUtils::takeUnprotectedSecretPath().isEmpty()) {
            //: Shown in the connection dialog when a password was saved but its file could not be made unreadable to other users of the computer. %1 is a profile name.
            showNotification(tr("The password for '%1' was saved, but other accounts on this computer can still read it.").arg(profileName), notificationAreaIconLabelWarning);
        }
    }
}

void dlgConnectionProfiles::writeSecurePassword(const QString& profile, const QString& pass)
{
    // Validate that we have a password to store
    if (pass.trimmed().isEmpty()) {
        qDebug() << "dlgConnectionProfiles: Skipping storage of empty password for profile" << profile;
        return;
    }

    // Use async API for QtKeychain integration with file fallback
    auto* credManager = new CredentialManager(this);
    QPointer<dlgConnectionProfiles> safeThis = this;

    credManager->storePassword(profile, "character", pass, [credManager, profile, safeThis](bool success, const QString& errorMessage) {
        if (success) {
            qDebug() << "dlgConnectionProfiles: Successfully stored password for profile" << profile;
            // The store reports success even if other accounts can still read the file, so check separately,
            // asking the manager that did this store so the answer is about this password.
            const QString unprotectedPath = credManager->unprotectedSecretPath();

            if (!unprotectedPath.isEmpty() && safeThis) {
                //: Shown in the connection dialog when a password was saved but its file could not be made unreadable to other users of the computer. %1 is a profile name.
                safeThis->showNotification(tr("The password for '%1' was saved, but other accounts on this computer can still read it.").arg(profile), safeThis->notificationAreaIconLabelWarning);
            } else if (const QString refusal = credManager->keychainRefusal(); !refusal.isEmpty() && safeThis) {
                //: Shown in the connection dialog when the system keychain (macOS Keychain, Windows Credential Manager, Secret Service on Linux) would not store a password, so Mudlet saved it encrypted in the profile's own folder instead. %1 is a profile name, %2 is the error the keychain gave, which may not be translated.
                safeThis->showNotification(tr("The system keychain would not store the password for '%1' (%2), so it was saved encrypted in the profile's folder instead.").arg(profile, refusal),
                                           safeThis->notificationAreaIconLabelWarning);
            }
        } else {
            qWarning() << "dlgConnectionProfiles: Failed to store password for profile" << profile << ":" << errorMessage;
            if (safeThis) {
                //: Shown in the connection dialog when a password could not be saved, for example because there is nowhere to keep the key that encrypts it. %1 is a profile name.
                safeThis->showNotification(tr("The password for '%1' could not be saved, so any password saved for it before is still the one that will be used.").arg(profile),
                                           safeThis->notificationAreaIconLabelWarning);
            }
        }

        // Clean up the credential manager
        credManager->deleteLater();
    });
}

void dlgConnectionProfiles::deleteSecurePassword(const QString& profile)
{
    // Use async API for QtKeychain integration with file fallback
    auto* credManager = new CredentialManager(this);

    credManager->removePassword(profile, "character", [credManager, profile](bool success, const QString& errorMessage) {
        if (success) {
            qDebug() << "dlgConnectionProfiles: Successfully removed password for profile" << profile;
        } else {
            qWarning() << "dlgConnectionProfiles: Failed to remove password for profile" << profile << ":" << errorMessage;
        }

        // Clean up the credential manager
        credManager->deleteLater();
    });
}

void dlgConnectionProfiles::slot_updateLogin(const QString& login)
{
    QListWidgetItem* pItem = listWidget_profiles->currentItem();
    if (!pItem) {
        return;
    }
    const QString profile = pItem->data(csmNameRole).toString();
    saveProfileDetail(profile, qsl("login"), login);
    // An open profile read this when it loaded, and would otherwise sign in with the old name until reopened
    if (Host* pHost = HostManager::self()->getHost(profile)) {
        pHost->setLogin(login.trimmed());
    }
}

void dlgConnectionProfiles::slot_updateUrl(const QString& url)
{
    if (mpState) {
        mpState->suppressInitialNewProfileErrors = false;
        if (mpState->cancelServerCheckFn) {
            mpState->cancelServerCheckFn(true);
        }
    }
    const QString prevUrl = mpState ? mpState->lastUrlText : QString();
    if (mpState) {
        mpState->lastUrlText = url;
    }

    if (url.isEmpty()) {
        // Nothing to write out, but the buttons and the notification area still
        // have to be brought up to date - and Offline stays available, as
        // opening a profile does not need a server address
        validateProfile();
        return;
    }

    // Smart paste parsing: when the user pastes host:port, host port, [ipv6]:port,
    // telnet://, telnets://, tls://, or ssl:// into Server Address, split it cleanly
    // without disrupting normal character-by-character typing.
    const bool singleCharTyping = !prevUrl.isEmpty() && (qAbs(url.size() - prevUrl.size()) == 1) && (url.startsWith(prevUrl) || prevUrl.startsWith(url));
    if (!singleCharTyping) {
        if (const auto parsed = parseQuickConnectEndpoint(url, false)) {
            if (mpState) {
                mpState->lastUrlText = parsed->host;
            }
            {
                const QSignalBlocker hostBlocker(host_name_entry);
                host_name_entry->setText(parsed->host);
            }
            if (parsed->port > 0) {
                const QSignalBlocker portBlocker(port_entry);
                port_entry->setText(QString::number(parsed->port));
            }
#if !defined(QT_NO_SSL)
            if (parsed->useTls.has_value()) {
                const QSignalBlocker tlsBlocker(port_ssl_tsl);
                port_ssl_tsl->setChecked(*parsed->useTls);
            }
#endif
            if (!parsed->username.isEmpty() && login_entry->text().trimmed().isEmpty()) {
                const QSignalBlocker loginBlocker(login_entry);
                login_entry->setText(parsed->username);
            }

            if (validateProfile()) {
                if (QListWidgetItem* pItem = listWidget_profiles->currentItem()) {
                    const QString profile = pItem->data(csmNameRole).toString();
                    writeProfileData(profile, qsl("url"), parsed->host);
                    if (parsed->port > 0) {
                        writeProfileData(profile, qsl("port"), QString::number(parsed->port));
                    }
#if !defined(QT_NO_SSL)
                    if (parsed->useTls.has_value()) {
                        const int sslState = *parsed->useTls ? Qt::Checked : Qt::Unchecked;
                        if (writeProfileData(profile, qsl("ssl_tsl"), QString::number(sslState)).first) {
                            mSslTslSeen = QString::number(sslState);
                        }
                    }
#endif
                    if (!parsed->username.isEmpty() && readProfileData(profile, qsl("login")).trimmed().isEmpty()) {
                        saveProfileDetail(profile, qsl("login"), parsed->username);
                    }
                }
            }
            return;
        }
    }

    if (validateProfile()) {
        QListWidgetItem* pItem = listWidget_profiles->currentItem();
        if (!pItem) {
            return;
        }
        writeProfileData(pItem->data(csmNameRole).toString(), qsl("url"), host_name_entry->text());
    }
}

void dlgConnectionProfiles::slot_updateAutoConnect(int state)
{
    QListWidgetItem* pItem = listWidget_profiles->currentItem();
    if (!pItem) {
        return;
    }
    writeProfileData(pItem->data(csmNameRole).toString(), qsl("autologin"), QString::number(state));
}

void dlgConnectionProfiles::slot_updateAutoReconnect(int state)
{
    QListWidgetItem* pItem = listWidget_profiles->currentItem();
    if (!pItem) {
        return;
    }
    const QString profile = pItem->data(csmNameRole).toString();
    writeProfileData(profile, qsl("autoreconnect"), QString::number(state));
    // An open profile read this when it loaded, and the dialog is the only place to change it
    if (Host* pHost = HostManager::self()->getHost(profile)) {
        pHost->setAutoReconnect(state == Qt::Checked);
    }
}

void dlgConnectionProfiles::slot_updatePort(const QString& ignoreBlank)
{
    if (mpState) {
        mpState->suppressInitialNewProfileErrors = false;
        if (mpState->cancelServerCheckFn) {
            mpState->cancelServerCheckFn(true);
        }
    }
    const QString port = port_entry->text().trimmed();

    if (ignoreBlank.isEmpty()) {
        validateProfile();
        return;
    }

    if (validateProfile()) {
        QListWidgetItem* pItem = listWidget_profiles->currentItem();
        if (!pItem) {
            return;
        }
        writeProfileData(pItem->data(csmNameRole).toString(), qsl("port"), port);
    }
}

void dlgConnectionProfiles::slot_updateSslTslPort(int state)
{
    if (mpState && mpState->cancelServerCheckFn) {
        mpState->cancelServerCheckFn(true);
    }
    if (validateProfile()) {
        QListWidgetItem* pItem = listWidget_profiles->currentItem();
        if (!pItem) {
            return;
        }
        if (writeProfileData(pItem->data(csmNameRole).toString(), qsl("ssl_tsl"), QString::number(state)).first) {
            mSslTslSeen = QString::number(state);
        }
    }
}

void dlgConnectionProfiles::slot_updateName(const QString&)
{
    if (mpState) {
        mpState->suppressInitialNewProfileErrors = false;
    }
    presentTutorialAsBuiltIn();
    validateProfile();
    // A new profile's tile would read "new profile name" until the name is committed; read after
    // validating, as that strips characters a name cannot have
    const QString placeholderName = tr("new profile name");
    const QString placeholderFolder = profileFolderPath(MudletApp::getMudletPath(enums::profilesPath), placeholderName);
    const bool placeholderSaved = !placeholderFolder.isEmpty() && QDir(placeholderFolder).exists();
    if (QListWidgetItem* pItem = listWidget_profiles->currentItem(); pItem && !placeholderSaved && pItem->data(csmNameRole).toString() == placeholderName) {
        const QString shownName = profile_name_entry->text().trimmed();
        const bool taken = mProfileList.contains(shownName, Qt::CaseInsensitive);
        pItem->setIcon(customIcon(shownName.isEmpty() || taken ? placeholderName : shownName, std::nullopt));
    }
}

void dlgConnectionProfiles::slot_saveName()
{
    if (mpState) {
        mpState->suppressInitialNewProfileErrors = false;
    }
    QListWidgetItem* pItem = listWidget_profiles->currentItem();
    const QString newProfileName = profile_name_entry->text().trimmed();
    const QString newProfileHost = host_name_entry->text().trimmed();
    const QString newProfilePort = port_entry->text().trimmed();
    const int newProfileSslTsl = port_ssl_tsl->isChecked() * 2;

    validateProfile();
    if (!validName || newProfileName.isEmpty() || !pItem) {
        if (mpState) {
            mpState->pendingLaunchAfterDraftSave.reset();
            mpState->pendingDraftSaveInFlight = false;
        }
        return;
    }

    const QString currentProfileEditName = pItem->data(csmNameRole).toString();
    // don't do anything if this was just a normal click, and not an edit of any sort
    if (currentProfileEditName == newProfileName) {
        if (mpState) {
            mpState->pendingLaunchAfterDraftSave.reset();
            mpState->pendingDraftSaveInFlight = false;
        }
        return;
    }

    // Check for orphaned keychain entries when creating a new profile with a name
    // that doesn't exist as a directory but might have keychain entries from
    // a previously deleted profile (deleted outside Mudlet interface)
    if (MudletApp::storingPasswordsSecurely() && currentProfileEditName == tr("new profile name") && !QDir(MudletApp::getMudletPath(enums::profileHomePath, newProfileName)).exists()) {
        if (mpState) {
            mpState->pendingDraftSaveInFlight = true;
            if (mpState->setDraftSaveLockedFn) {
                mpState->setDraftSaveLockedFn(true);
            }
        }
        // Check if there are orphaned keychain entries for this profile name
        // Use QPointer to safely detect if dialog or credManager is destroyed during async operations
        // Create CredentialManager without a parent to avoid destruction when dialog closes
        QPointer<dlgConnectionProfiles> safeThis = this;
        QPointer<CredentialManager> safeCredManager = new CredentialManager(nullptr);

        safeCredManager->retrievePassword(
                newProfileName,
                "character",
                [safeThis, safeCredManager, currentProfileEditName, newProfileName, newProfileHost, newProfilePort, newProfileSslTsl](
                        bool foundCharacterEntry, const QString& characterPassword, const QString& errorMessage) {
                    Q_UNUSED(characterPassword)
                    Q_UNUSED(errorMessage)

                    // Check if credManager was destroyed
                    if (!safeCredManager) {
                        qWarning() << "dlgConnectionProfiles: CredentialManager destroyed during keychain operation, aborting";
                        return;
                    }

                    // Check if dialog was destroyed during async operation
                    if (!safeThis) {
                        qWarning() << "dlgConnectionProfiles: Dialog destroyed during keychain operation, aborting";
                        safeCredManager->deleteLater();
                        return;
                    }

                    safeCredManager->retrievePassword(
                            newProfileName,
                            "proxy",
                            [safeThis, safeCredManager, currentProfileEditName, newProfileName, newProfileHost, newProfilePort, newProfileSslTsl, foundCharacterEntry](
                                    bool foundProxyEntry, const QString& proxyPassword, const QString& errorMessage) {
                                Q_UNUSED(proxyPassword)
                                Q_UNUSED(errorMessage)

                                // Check if credManager was destroyed
                                if (!safeCredManager) {
                                    qWarning() << "dlgConnectionProfiles: CredentialManager destroyed during keychain operation, aborting";
                                    return;
                                }

                                // Check if dialog was destroyed during async operation
                                if (!safeThis) {
                                    qWarning() << "dlgConnectionProfiles: Dialog destroyed during keychain operation, aborting";
                                    safeCredManager->deleteLater();
                                    return;
                                }

                                // Define a helper lambda to continue after cleanup is done
                                // CredentialManager only supports one operation at a time, so we must chain removals
                                // Captures QPointers to safely detect if dialog or credManager has been destroyed
                                // -- each must be checked for null before use
                                auto continueAfterCleanup = [safeThis, safeCredManager, currentProfileEditName, newProfileName, newProfileHost, newProfilePort, newProfileSslTsl]() {
                                    // Clean up credManager if still valid
                                    if (safeCredManager) {
                                        safeCredManager->deleteLater();
                                    }

                                    // Final safety check before accessing dialog members
                                    if (!safeThis) {
                                        qWarning() << "dlgConnectionProfiles: Dialog destroyed before continueProfileSave, aborting";
                                        return;
                                    }

                                    if (safeThis->mpState) {
                                        safeThis->mpState->pendingDraftSaveInFlight = false;
                                        if (safeThis->mpState->setDraftSaveLockedFn) {
                                            safeThis->mpState->setDraftSaveLockedFn(false);
                                        }
                                    }

                                    // Find the current item by the old profile name instead of using a captured pointer
                                    auto items = safeThis->findData(*safeThis->listWidget_profiles, currentProfileEditName, csmNameRole);
                                    if (items.isEmpty()) {
                                        if (safeThis->mpState) {
                                            safeThis->mpState->pendingLaunchAfterDraftSave.reset();
                                        }
                                        safeThis->validateProfile();
                                        qWarning() << "dlgConnectionProfiles: Could not find profile item for" << currentProfileEditName << "after async operation";
                                        return;
                                    }

                                    safeThis->continueProfileSave(items.first(), newProfileName, newProfileHost, newProfilePort, newProfileSslTsl);
                                };

                                // If we found any orphaned entries, clean them up (chained to avoid lost callbacks)
                                if (foundCharacterEntry && foundProxyEntry) {
                                    // Both need cleanup - chain them
                                    safeCredManager->removePassword(newProfileName, "character", [safeCredManager, newProfileName, continueAfterCleanup](bool success, const QString& errorMessage) {
                                        if (!success) {
                                            qWarning() << "dlgConnectionProfiles: Failed to clean up orphaned character password for" << newProfileName << ":" << errorMessage;
                                        }
                                        // Check credManager before chaining next operation
                                        if (!safeCredManager) {
                                            qWarning() << "dlgConnectionProfiles: CredentialManager destroyed, cannot clean up proxy password";
                                            continueAfterCleanup();
                                            return;
                                        }
                                        // Now clean up proxy (chained)
                                        safeCredManager->removePassword(newProfileName, "proxy", [newProfileName, continueAfterCleanup](bool proxySuccess, const QString& proxyError) {
                                            if (!proxySuccess) {
                                                qWarning() << "dlgConnectionProfiles: Failed to clean up orphaned proxy password for" << newProfileName << ":" << proxyError;
                                            }
                                            continueAfterCleanup();
                                        });
                                    });
                                } else if (foundCharacterEntry) {
                                    safeCredManager->removePassword(newProfileName, "character", [newProfileName, continueAfterCleanup](bool success, const QString& errorMessage) {
                                        if (!success) {
                                            qWarning() << "dlgConnectionProfiles: Failed to clean up orphaned character password for" << newProfileName << ":" << errorMessage;
                                        }
                                        continueAfterCleanup();
                                    });
                                } else if (foundProxyEntry) {
                                    safeCredManager->removePassword(newProfileName, "proxy", [newProfileName, continueAfterCleanup](bool success, const QString& errorMessage) {
                                        if (!success) {
                                            qWarning() << "dlgConnectionProfiles: Failed to clean up orphaned proxy password for" << newProfileName << ":" << errorMessage;
                                        }
                                        continueAfterCleanup();
                                    });
                                } else {
                                    // No cleanup needed
                                    continueAfterCleanup();
                                }
                            });
                });

        return; // Exit here - continueProfileSave will be called from the callback
    }

    if (MudletApp::storingPasswordsSecurely()) {
        migrateSecuredPassword(currentProfileEditName, newProfileName);
    }

    continueProfileSave(pItem, newProfileName, newProfileHost, newProfilePort, newProfileSslTsl);
}

// An icon-mode list resizes a changed item where it stands, which would draw an entry that took no room over the next one
static void setListedIcon(QListWidgetItem* pItem, const QIcon& icon)
{
    const bool tookNoRoom = pItem->icon().isNull();
    pItem->setIcon(icon);
    if (tookNoRoom && pItem->listWidget()) {
        pItem->listWidget()->doItemsLayout();
    }
}

void dlgConnectionProfiles::continueProfileSave(QListWidgetItem* pItem, const QString& newProfileName, const QString& newProfileHost, const QString& newProfilePort, const int newProfileSslTsl)
{
    const QString currentProfileEditName = pItem->data(csmNameRole).toString();
    const bool wasCreatingNew = mpState && mpState->creatingNewProfile && pItem->data(scmDraftProfileRole).toBool();
    const QString templateSource = wasCreatingNew ? mpState->newProfileTemplateSource : QString();
    const std::optional<bool> pendingLaunch = (wasCreatingNew && mpState) ? mpState->pendingLaunchAfterDraftSave : std::nullopt;
    if (mpState) {
        mpState->pendingLaunchAfterDraftSave.reset();
        mpState->pendingDraftSaveInFlight = false;
        if (mpState->setDraftSaveLockedFn) {
            mpState->setDraftSaveLockedFn(false);
        }
    }
    setItemName(pItem, newProfileName);
    pItem->setData(scmDraftProfileRole, false);
    if (mDeferredPasswordLoadProfile == currentProfileEditName) {
        mDeferredPasswordLoadProfile = newProfileName;
    }
    // A load still queued under the old name would find that name no longer selected and drop itself
    for (auto* timer : findChildren<QTimer*>(Qt::FindDirectChildrenOnly)) {
        if (timer->property("profileName").toString() == currentProfileEditName) {
            timer->setProperty("profileName", newProfileName);
        }
    }

    const QDir currentPath(MudletApp::getMudletPath(enums::profileHomePath, currentProfileEditName));
    const QDir dir;
    bool folderReady = true;

    if (currentPath.exists()) {
        // CHECKME: previous code specified a path ending in a '/'
        QDir parentpath(MudletApp::getMudletPath(enums::profilesPath));
        if (!parentpath.rename(currentProfileEditName, newProfileName)) {
            folderReady = false;
            notificationArea->show();
            notificationAreaIconLabelWarning->show();
            notificationAreaIconLabelError->hide();
            notificationAreaIconLabelInformation->hide();
            notificationAreaMessageBox->show();
            notificationAreaMessageBox->setText(tr("Could not rename your profile data on the computer."));
        }
    } else if (!dir.mkpath(MudletApp::getMudletPath(enums::profileHomePath, newProfileName))) {
        folderReady = false;
        notificationArea->show();
        notificationAreaIconLabelWarning->show();
        notificationAreaIconLabelError->hide();
        notificationAreaIconLabelInformation->hide();
        notificationAreaMessageBox->show();
        notificationAreaMessageBox->setText(tr("Could not create the new profile folder on your computer."));
    }

    if (!newProfileHost.isEmpty()) {
        slot_updateUrl(newProfileHost);
    }

    if (!newProfilePort.isEmpty()) {
        slot_updatePort(newProfilePort);
    }

    if (newProfileSslTsl != Qt::Unchecked || !pendingLaunch.has_value()) {
        slot_updateSslTslPort(newProfileSslTsl);
    }
    writeCatalogDetailsTheFolderLacks(newProfileName, currentProfileEditName);

    if (wasCreatingNew) {
        if (!templateSource.isEmpty()) {
            copyProfileSettingsOnly(templateSource, newProfileName);
            const QStringList templateTags = readProfileTags(templateSource);
            if (!templateTags.isEmpty()) {
                writeProfileData(newProfileName, qsl("tags"), serializeProfileTags(templateTags));
            }
        }
        if (autologin_checkBox->isChecked()) {
            writeProfileData(newProfileName, qsl("autologin"), QString::number(Qt::Checked));
        }
        if (auto_reconnect->isChecked()) {
            writeProfileData(newProfileName, qsl("autoreconnect"), QString::number(Qt::Checked));
        }
        if (!mProfileList.contains(newProfileName, Qt::CaseInsensitive)) {
            mProfileList << newProfileName;
        }
        mpState->creatingNewProfile = false;
        mpState->suppressInitialNewProfileErrors = false;
        mpState->newProfileTemplateSource.clear();
        mpState->previousSelectionBeforeNew.clear();
        if (mpState->pNewProfileBanner) {
            mpState->pNewProfileBanner->hide();
        }
    }

    // Migrate pinned and archived status if this profile was renamed
    if (currentProfileEditName != newProfileName) {
        auto& pinSettings = *MudletApp::getQSettings();
        QStringList pinned = pinSettings.value(QLatin1String(scmSettingsKey_pinnedProfiles)).toStringList();
        const int idx = pinned.indexOf(currentProfileEditName);
        if (idx >= 0) {
            pinned.replace(idx, newProfileName);
            pinSettings.setValue(QLatin1String(scmSettingsKey_pinnedProfiles), pinned);
        }
        QStringList archived = pinSettings.value(QLatin1String(scmSettingsKey_archivedProfiles)).toStringList();
        const int archIdx = archived.indexOf(currentProfileEditName);
        if (archIdx >= 0) {
            archived.replace(archIdx, newProfileName);
            pinSettings.setValue(QLatin1String(scmSettingsKey_archivedProfiles), archived);
        }
    }

    // if this was a previously deleted profile, restore it
    auto& settings = *MudletApp::getQSettings();
    auto deletedDefaultMuds = settings.value(qsl("deletedDefaultMuds"), QStringList()).toStringList();
    if (deletedDefaultMuds.contains(newProfileName)) {
        deletedDefaultMuds.removeOne(newProfileName);
        settings.setValue(qsl("deletedDefaultMuds"), deletedDefaultMuds);
        // run fillout_form to re-create the default profile icon and description
        fillout_form();
        pItem = nullptr;
        // and re-select the profile since focus is lost
        auto pRestoredItems = findData(*listWidget_profiles, newProfileName, csmNameRole);
        Q_ASSERT_X(pRestoredItems.count() == 1, "dlgConnectionProfiles::continueProfileSave", "Couldn't find exactly 1 restored profile to select");

        // As we are using QAbstractItemView::SingleSelection this will
        // automatically unselect the previous item:
        listWidget_profiles->setCurrentItem(pRestoredItems.first());
        slot_itemClicked(pRestoredItems.first());
    } else {
        const auto catalogIt = TGameDetails::findGame(newProfileName);
        const bool isFeaturedCatalogGame = (catalogIt != TGameDetails::scmDefaultGames.end() && catalogGameHasCardArt(*catalogIt));
        if (!wasCreatingNew && !showingOnlyMyProfiles() && mpTabBar && !mpTabBar->isHidden() && !isFeaturedCatalogGame
            && QDir(MudletApp::getMudletPath(enums::profileHomePath, newProfileName)).exists()) {
            // Renamed user profiles belong on "My profiles", not "Featured Games"
            mpTabBar->setCurrentIndex(scmMyGamesTab);
            const auto pRenamedItems = findData(*listWidget_profiles, newProfileName, csmNameRole);
            if (!pRenamedItems.isEmpty() && listWidget_profiles->currentItem() != pRenamedItems.first()) {
                listWidget_profiles->setCurrentItem(pRenamedItems.first());
            }
        } else {
            setItemName(pItem, newProfileName);
            if (pItem->icon().isNull() && QApplication::mouseButtons() != Qt::NoButton) {
                // A click on another game commits the rename before the click is placed, so an entry that took no room
                // goes last, moving no game from under the pointer. Blocked, or its neighbour would fill the form
                const QSignalBlocker blocker(listWidget_profiles);
                listWidget_profiles->takeItem(listWidget_profiles->row(pItem));
                listWidget_profiles->addItem(pItem);
                listWidget_profiles->setCurrentItem(pItem);
            }
            setListedIcon(pItem, customIcon(newProfileName, std::nullopt));
            if (wasCreatingNew) {
                populateItemMetadata(pItem, newProfileName);
                updateItemAccessibleText(pItem);
                if (mpState && mpState->pTagsCard && mpState->pTagsChipRow) {
                    mpState->pTagsCard->setVisible(true);
                    mpState->pTagsChipRow->setItems(readProfileTags(newProfileName));
                }
                if (mpState && mpState->pInspectorSubtitleLabel) {
                    //: Inspector header caption when a profile has not been connected yet
                    mpState->pInspectorSubtitleLabel->setText(tr("Not connected yet"));
                }
                updateInspectorPinButton(newProfileName);
                updateTabLabels();
                updateQuickFiltersVisibility();
                validateProfile();
            }
        }
    }
    if (mpState && mpState->pInspectorTitleLabel) {
        mpState->pInspectorTitleLabel->setText(newProfileName);
    }
    if (folderReady && pendingLaunch.has_value()) {
        // Bind the deferred launch to the exact draft values that were saved rather than any later edit
        {
            const QSignalBlocker nameBlocker(profile_name_entry);
            const QSignalBlocker hostBlocker(host_name_entry);
            const QSignalBlocker portBlocker(port_entry);
            const QSignalBlocker tlsBlocker(port_ssl_tsl);
            profile_name_entry->setText(newProfileName);
            if (!newProfileHost.isEmpty()) {
                host_name_entry->setText(newProfileHost);
            }
            if (!newProfilePort.isEmpty()) {
                port_entry->setText(newProfilePort);
            }
            port_ssl_tsl->setChecked(newProfileSslTsl == Qt::Checked);
        }
        // Look up by saved name because deletedDefaultMuds or a tab switch may have rebuilt the list and deleted pItem
        const auto savedItems = findData(*listWidget_profiles, newProfileName, csmNameRole);
        if (!savedItems.isEmpty() && listWidget_profiles->currentItem() != savedItems.first()) {
            const QScopedValueRollback programmaticSelection(mProgrammaticProfileSelection, true);
            listWidget_profiles->setCurrentItem(savedItems.first());
        }
        ensurePasswordLoadedThenConnect(*pendingLaunch);
    }
}

bool dlgConnectionProfiles::showingOnlyMyProfiles() const
{
    // the tab bar is hidden for dedicated single-game builds, which list their
    // own game(s) unfiltered
    return !mpTabBar->isHidden() && mpTabBar->currentIndex() == scmMyGamesTab;
}

void dlgConnectionProfiles::slot_activeTabChanged(const int index)
{
    MudletApp::getQSettings()->setValue(qsl("connectionDialogActiveTab"), index);
    populateSortCombo();
    if (mpState && mpState->pDensityGroup) {
        const int savedDensity =
                MudletApp::getQSettings()
                        ? qBound(0, MudletApp::getQSettings()->value(showingOnlyMyProfiles() ? QLatin1String(scmSettingsKey_viewModeMy) : QLatin1String(scmSettingsKey_viewModeAll), 0).toInt(), 2)
                        : 0;
        if (auto* pBtn = mpState->pDensityGroup->button(savedDensity)) {
            const QSignalBlocker blocker(mpState->pDensityGroup);
            pBtn->setChecked(true);
        }
        mpState->applyDensityToView(listWidget_profiles, mpProfileChipDelegate, savedDensity);
    }
    if (!showingOnlyMyProfiles()) {
        cancelLiveServerStatusProbes();
        if (mFilterPinnedOnly && mpPinnedFilterChip) {
            const QSignalBlocker blocker(mpPinnedFilterChip);
            mpPinnedFilterChip->setChecked(false);
            mFilterPinnedOnly = false;
        }
        if (mpState->filterOpenOnly && mpState->pOpenFilterChip) {
            const QSignalBlocker blocker(mpState->pOpenFilterChip);
            mpState->pOpenFilterChip->setChecked(false);
            mpState->filterOpenOnly = false;
        }
        mpState->activeMyTags.clear();
        for (const auto& entry : mpState->myTagFilterChips) {
            if (entry.second) {
                const QSignalBlocker blocker(entry.second);
                entry.second->setChecked(false);
            }
        }
    } else if (mpState) {
        mpState->clearDiscoverFacets();
    }

    const auto* pCurrentItem = listWidget_profiles->currentItem();
    const QString previousSelection = pCurrentItem ? pCurrentItem->data(csmNameRole).toString() : QString();

    fillout_form();
    if (showingOnlyMyProfiles() && liveServerStatusEnabled()) {
        startLiveServerStatusProbes(false);
    }

    if (previousSelection.isEmpty()) {
        return;
    }
    // keep the same game selected if the newly shown tab also lists it,
    // otherwise the automatic selection made by fillout_form() stands
    const auto pPreviousItems = findData(*listWidget_profiles, previousSelection, csmNameRole);
    if (!pPreviousItems.isEmpty() && !pPreviousItems.first()->isHidden()) {
        listWidget_profiles->setCurrentItem(pPreviousItems.first());
    }
}

// On a fresh install with no saved profiles the dialog shows the welcome
// message in place of the connection details; swap them back in and undo the
// shrink that was applied to fit the welcome message.
void dlgConnectionProfiles::revealConnectionDetails()
{
    if (mProgrammaticProfileSelection || welcome_message->isHidden()) {
        return;
    }
    welcome_message->hide();
    if (mpState->pInspectorScroll) {
        mpState->pInspectorScroll->show();
    }
    if (auto* pCurrent = listWidget_profiles->currentItem()) {
        updateInspectorBanner(pCurrent->data(csmNameRole).toString(), pCurrent->data(csmIconPathRole).toString());
    }
    if (mDialogHeightBeforeShrink > height()) {
        resize(width(), mDialogHeightBeforeShrink);
    }
}

void dlgConnectionProfiles::slot_addProfile()
{
    const QString prevSelection = selectedProfileName();
    profile_name_entry->setReadOnly(false);
    // while normally handled by fillout_form, due to it's asynchronous nature it is better UX to reset it here
    // Block signals to prevent triggering password save for the previously selected profile
    {
        const QSignalBlocker blocker(character_password_entry);
        character_password_entry->setText(QString());
    }
    dismissTutorialInvitation();
    // New user profiles belong on "My profiles", not "Featured Games".
    if (mpTabBar && !mpTabBar->isHidden() && mpTabBar->currentIndex() != scmMyGamesTab) {
        mpTabBar->setCurrentIndex(scmMyGamesTab);
    } else {
        fillout_form();
    }
    revealConnectionDetails();
    // The name and address to fill in are on this tab, whichever one the last game was showing
    tabWidget_connectionInfo->setCurrentWidget(tab_connection_info);

    const QString newname = tr("new profile name");

    auto pItem = new (std::nothrow) QListWidgetItem();
    if (!pItem) {
        return;
    }
    setItemName(pItem, newname);
    pItem->setData(scmDraftProfileRole, true);
    // without an icon the item is invisible and takes no room in the list
    pItem->setIcon(customIcon(newname, std::nullopt));

    if (mpState) {
        if (mpState->cancelServerCheckFn) {
            mpState->cancelServerCheckFn(true);
        }
        refreshPersonalNoteLinks(QString());
        mpState->previousSelectionBeforeNew = prevSelection;
        mpState->creatingNewProfile = true;
        mpState->suppressInitialNewProfileErrors = true;
        mpState->newProfileTemplateSource.clear();
        if (mpState->pNewProfileTemplateCombo) {
            const QSignalBlocker templateBlocker(mpState->pNewProfileTemplateCombo);
            mpState->pNewProfileTemplateCombo->clear();
            //: Default option in the New Profile template dropdown to start with blank settings
            mpState->pNewProfileTemplateCombo->addItem(tr("Blank profile"), QString());
            QStringList existingProfiles = QDir(MudletApp::getMudletPath(enums::profilesPath)).entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
            QCollator collator;
            collator.setNumericMode(true);
            collator.setCaseSensitivity(Qt::CaseInsensitive);
            std::sort(existingProfiles.begin(), existingProfiles.end(), [&collator](const QString& a, const QString& b) {
                return collator.compare(a, b) < 0;
            });
            for (const QString& existing : existingProfiles) {
                if (existing != scmSelfTestProfile) {
                    mpState->pNewProfileTemplateCombo->addItem(existing, existing);
                }
            }
            mpState->pNewProfileTemplateCombo->setCurrentIndex(0);
        }
        if (mpState->pNewProfileBanner) {
            mpState->pNewProfileBanner->show();
        }
        if (mpState->pAboutGameCard) {
            mpState->pAboutGameCard->hide();
        }
        if (mpState->pTagsCard) {
            mpState->pTagsCard->hide();
        }
    }

    // insert the new entry at the top of the list - appending would bury it
    // at the bottom, below all the predefined games
    listWidget_profiles->insertItem(0, pItem);

    // As we are using QAbstractItemView::SingleSelection this will
    // automatically unselect the previous item, and auto-scroll brings the
    // new item into view:
    listWidget_profiles->setCurrentItem(pItem);

    {
        const QSignalBlocker nameBlocker(profile_name_entry);
        profile_name_entry->setText(newname);
    }
    presentTutorialAsBuiltIn();
    if (mpState && mpState->pInspectorTitleLabel) {
        //: Inspector heading shown while creating a new profile draft
        mpState->pInspectorTitleLabel->setText(tr("New profile"));
    }
    if (mpState && mpState->pInspectorSubtitleLabel) {
        //: Inspector subtitle shown while creating a new profile draft
        mpState->pInspectorSubtitleLabel->setText(tr("Unsaved draft \u2014 name your profile and enter a server address"));
    }
    profile_name_entry->setFocus();
    profile_name_entry->selectAll();
    profile_name_entry->setReadOnly(false);
    host_name_entry->setReadOnly(false);
    port_entry->setReadOnly(false);

    validName = false;
    validUrl = false;
    validPort = false;
    offline_button->setEnabled(false);
    offline_button->setAccessibleDescription(btn_connOrLoad_disabled_accessDesc);
    connect_button->setEnabled(false);
    connect_button->setAccessibleDescription(btn_connOrLoad_disabled_accessDesc);
}

void dlgConnectionProfiles::showRemovalProblem(const QString& message)
{
    showNotification(message, notificationAreaIconLabelWarning);
}

void dlgConnectionProfiles::showRemovalNotice(const QString& message)
{
    showNotification(message, notificationAreaIconLabelInformation);
}

void dlgConnectionProfiles::showNotification(const QString& message, QLabel* pIcon)
{
    mUnsavedChange = {};
    if (mpState) {
        mpState->pendingUndoAction = nullptr;
        if (mpState->pNoticeUndoButton) {
            mpState->pNoticeUndoButton->hide();
        }
    }
    notificationArea->show();
    for (auto* pCandidate : {notificationAreaIconLabelWarning, notificationAreaIconLabelError, notificationAreaIconLabelInformation}) {
        pCandidate->setVisible(pCandidate == pIcon);
    }
    notificationAreaMessageBox->show();
    notificationAreaMessageBox->setText(message);
}

// Kept out of slot_itemClicked() because a removal has to refresh the button
// without that whole selection path, which ignores a repeat of the same profile
void dlgConnectionProfiles::updateRemoveButtonState(const QString& profile)
{
    if (HostManager::self()->getHost(profile)) {
        remove_profile_button->setEnabled(false);
        remove_profile_button->setToolTip(utils::richText(tr("A profile that is in use cannot be removed")));
        return;
    }

    if (!profileRemovable(profile)) {
        remove_profile_button->setEnabled(false);
        //: %1 is a game name, e.g. Achaea, that has never been played and so has no profile to remove
        remove_profile_button->setToolTip(utils::richText(tr("Nothing has been saved for %1 yet, so there is nothing to remove").arg(profile)));
        return;
    }

    remove_profile_button->setEnabled(true);
    remove_profile_button->setToolTip(QString());
}

// "Remove" deletes a profile's own data, and the games catalog goes on offering
// a pre-installed game either way - so on one that has never been played there
// is nothing a removal could do. Everything else in the list can be taken out
// of it: a profile of the user's own, saved or not yet, and the self-test
// entry, which is listed without data of its own and removed to dismiss it.
bool dlgConnectionProfiles::profileRemovable(const QString& profile) const
{
    const QString profileFolder = profileFolderPath(MudletApp::getMudletPath(enums::profilesPath), profile);
    if (!profileFolder.isEmpty() && QDir(profileFolder).exists()) {
        return true;
    }
    return profile == scmSelfTestProfile || TGameDetails::findGame(profile) == TGameDetails::scmDefaultGames.end();
}

void dlgConnectionProfiles::reallyDeleteProfile(const QString& profile)
{
    const QString profilesPath = MudletApp::getMudletPath(enums::profilesPath);
    const QString profileFolder = profileFolderPath(profilesPath, profile);
    if (profileFolder.isEmpty()) {
        qWarning().nospace() << "dlgConnectionProfiles::reallyDeleteProfile(\"" << profile << "\") ERROR - refusing to delete: that name does not address a folder inside \"" << profilesPath << "\".";
        // rebuild the list first: it re-selects a profile, and that clears the
        // notification area on its way through validateProfile()
        fillout_form();
        //: %1 is a profile name that does not name a folder of its own, so there is nothing that could be removed for it
        showRemovalProblem(tr("'%1' has no profile folder of its own, so there is nothing to remove.").arg(profile));
        return;
    }

    QDir dir(profileFolder);
    // QDir::removeRecursively() calls a folder that was never there a success,
    // which for a catalog game nobody has played would leave the removal
    // claiming to have done something
    const bool anythingSaved = dir.exists();
    if (anythingSaved && !dir.removeRecursively()) {
        // the profile is still on disk, so its password and its list entry stay:
        // removing either would strand the data that is left
        qWarning().nospace() << "dlgConnectionProfiles::reallyDeleteProfile(\"" << profile << "\") ERROR - could not completely remove \"" << profileFolder << "\".";
        fillout_form();
        //: %1 is a profile name. Shown when some of the profile's files could not be deleted, e.g. because another program has them open
        showRemovalProblem(tr("Could not remove everything belonging to '%1'. Close it if it is open elsewhere, check that you may write to its folder, and try again.").arg(profile));
        return;
    }

    ++namesWithSignInBeingRemoved()[removalKey(profile)];
    QPointer<dlgConnectionProfiles> safeThis = this;

    // Clean up keychain entries for the deleted profile
    // Note: CredentialManager only supports one operation at a time, so we must
    // chain the operations - the second removal starts only after the first completes.
    // This prevents lost callbacks from aborting in-progress keychain operations.
    // Crash prevention comes from parentless CredentialManager + QPointer guards.
    // Create CredentialManager without a parent to avoid destruction when dialog closes
    if (MudletApp::storingPasswordsSecurely()) {
        QPointer<CredentialManager> safeCredManager = new CredentialManager(nullptr);

        // Clean up character password entry first, then chain proxy cleanup
        safeCredManager->removePassword(profile, "character", [safeCredManager, profile, safeThis](bool success, const QString& errorMessage) {
            if (!success) {
                qWarning() << "dlgConnectionProfiles: Failed to clean up character password for deleted profile" << profile << ":" << errorMessage;
            }

            // Check if credManager was destroyed before chaining next operation
            if (!safeCredManager) {
                qWarning() << "dlgConnectionProfiles: CredentialManager destroyed, cannot clean up proxy password";
                forgetSignInOfRemovedProfile(profile, safeThis, false);
                return;
            }

            // Now clean up proxy password entry (chained after character password removal completes)
            safeCredManager->removePassword(profile, "proxy", [safeCredManager, profile, safeThis, characterRemoved = success](bool proxySuccess, const QString& proxyErrorMessage) {
                if (!proxySuccess) {
                    qWarning() << "dlgConnectionProfiles: Failed to clean up proxy password for deleted profile" << profile << ":" << proxyErrorMessage;
                }

                // Clean up the credential manager after both operations complete (if still valid)
                if (safeCredManager) {
                    safeCredManager->deleteLater();
                }

                // Only now: keychain jobs run one at a time, and each times out while it waits its turn
                forgetSignInOfRemovedProfile(profile, safeThis, characterRemoved && proxySuccess);
            });
        });
    } else {
        // Passwords stored with the profile went with its folder; the sign-in never lives there
        forgetSignInOfRemovedProfile(profile, safeThis, true);
    }

    // Remove deleted profile from pinned favorites and archived list if present
    {
        auto& pinSettings = *MudletApp::getQSettings();
        QStringList pinned = pinSettings.value(QLatin1String(scmSettingsKey_pinnedProfiles)).toStringList();
        if (pinned.removeAll(profile) > 0) {
            pinSettings.setValue(QLatin1String(scmSettingsKey_pinnedProfiles), pinned);
        }
        QStringList archived = pinSettings.value(QLatin1String(scmSettingsKey_archivedProfiles)).toStringList();
        if (archived.removeAll(profile) > 0) {
            pinSettings.setValue(QLatin1String(scmSettingsKey_archivedProfiles), archived);
        }
    }

    // only the self-test entry needs its removal recorded: fillout_form() lists
    // it without profile data of its own, so nothing else would keep it away.
    // continueProfileSave() clears the entry on profile re-creation
    if (profile == scmSelfTestProfile) {
        auto& settings = *MudletApp::getQSettings();
        auto deletedDefaultMuds = settings.value(qsl("deletedDefaultMuds"), QStringList()).toStringList();
        if (!deletedDefaultMuds.contains(profile)) {
            deletedDefaultMuds.append(profile);
            settings.setValue(qsl("deletedDefaultMuds"), deletedDefaultMuds);
        }
    }

    fillout_form();
    listWidget_profiles->setFocus();
    if (auto* pCurrentItem = listWidget_profiles->currentItem()) {
        updateRemoveButtonState(pCurrentItem->data(csmNameRole).toString());
    }
    if (!findData(*listWidget_profiles, profile, csmNameRole).isEmpty()) {
        // the catalog still offers the game, so the list itself shows no sign
        // of what just happened
        if (anythingSaved) {
            //: %1 is a game name, e.g. Achaea
            showRemovalNotice(tr("Removed everything saved for '%1'. The game itself stays in the list, ready to play again.").arg(profile));
        } else {
            //: %1 is a game name, e.g. Achaea, that has never been played and so has nothing saved to remove
            showRemovalNotice(tr("Nothing has been saved for '%1' yet, so there was nothing to remove.").arg(profile));
        }
    }
}

/*static*/ QHash<QString, int>& dlgConnectionProfiles::namesWithSignInBeingRemoved()
{
    static QHash<QString, int> names;
    return names;
}

/*static*/ bool dlgConnectionProfiles::signInRemovalPending(const QString& name)
{
    return namesWithSignInBeingRemoved().contains(removalKey(name));
}

/*static*/ QString dlgConnectionProfiles::removalKey(const QString& name)
{
    // Folded only where profile folders, and the credential files beside them, ignore case: elsewhere a
    // name differing in case is another profile, with a sign-in of its own
#if defined(Q_OS_WINDOWS) || defined(Q_OS_MACOS)
    return name.trimmed().toCaseFolded();
#else
    return name.trimmed();
#endif
}

/*static*/ std::function<void(std::function<void()> startRemoval)>& dlgConnectionProfiles::signInRemovalStarterForTesting()
{
    static std::function<void(std::function<void()>)> starter;
    return starter;
}

/*static*/ void dlgConnectionProfiles::forgetSignInOfRemovedProfile(const QString& profile, QPointer<dlgConnectionProfiles> dialog, bool passwordsRemoved)
{
    auto startRemoval = [profile, dialog, passwordsRemoved]() {
        GMCPAuthenticator::forgetSavedSignInOfRemovedProfile(profile, [profile, dialog, passwordsRemoved](bool signInRemoved) {
            const QString key = removalKey(profile);
            auto& pending = namesWithSignInBeingRemoved();
            if (--pending[key] <= 0) {
                pending.remove(key);
                // Every connection dialog, not just the one that removed it: one opened since would otherwise
                // stay refused until a field is edited. Only where it is the form being refused, as
                // revalidating clears the notification area, which may be saying the removal went through.
                for (auto* window : QApplication::topLevelWidgets()) {
                    auto* openDialog = qobject_cast<dlgConnectionProfiles*>(window);
                    if (openDialog && removalKey(openDialog->profile_name_entry->text()) == key) {
                        openDialog->validateProfile();
                    }
                }
            }
            if (dialog && !(passwordsRemoved && signInRemoved)) {
                // Next turn of the event loop: without a keychain this answers before the removal has put up
                // its own notice, which would otherwise replace this one
                QTimer::singleShot(0, dialog.data(), [dialog, profile]() {
                    if (dialog) {
                        //: %1 is a profile name. Shown when the profile was removed but its saved password or sign-in could not be deleted from where it is kept, e.g. the computer's password manager was locked
                        dialog->showRemovalProblem(tr("'%1' was removed, but its saved password or sign-in could not be deleted, so it is still stored on this computer. "
                                                      "Don't make a new profile called '%1' until it has been removed.")
                                                           .arg(profile));
                    }
                });
            }
        });
    };
    if (auto& starter = signInRemovalStarterForTesting()) {
        starter(std::move(startRemoval));
    } else {
        startRemoval();
    }
}

// called when the 'delete' button is pressed, raises a dialog to confirm deletion
// if this profile has been used
void dlgConnectionProfiles::slot_deleteProfile()
{
    if (!listWidget_profiles->currentItem()) {
        return;
    }

    if (listWidget_profiles->currentItem()->data(scmDraftProfileRole).toBool() && mpState && mpState->cancelNewProfileDraftFn) {
        mpState->cancelNewProfileDraftFn();
        return;
    }

    const QString profile = listWidget_profiles->currentItem()->data(csmNameRole).toString();
    const QStringList& onlyShownPredefinedProfiles{mudlet::self()->mOnlyShownPredefinedProfiles};
    if (!onlyShownPredefinedProfiles.isEmpty() && onlyShownPredefinedProfiles.contains(profile)) {
        // Do NOT allow deletion of the prioritised predefined MUD:
        return;
    }

    const QDir profileDir(MudletApp::getMudletPath(enums::profileHomePath, profile));
    bool nothingToLose = !profileDir.exists() || profileDir.entryList(QDir::Dirs | QDir::Hidden | QDir::NoDotAndDotDot).isEmpty();
    if (nothingToLose) {
        for (const QString& fileName : profileDir.entryList(QDir::Files | QDir::Hidden)) {
            if (!scmConnectionDetailFiles.contains(fileName)) {
                nothingToLose = false;
                break;
            }
        }
    }
    if (nothingToLose) {
        reallyDeleteProfile(profile);
        return;
    }

    QUiLoader loader;

    QFile file(qsl(":/ui/delete_profile_confirmation.ui"));
    if (!file.open(QFile::ReadOnly)) {
        qWarning() << "dlgConnectionProfiles: failed to open UI file for reading:" << file.errorString();
        return;
    }

    auto* delete_profile_dialog = dynamic_cast<QDialog*>(loader.load(&file, this));
    file.close();

    if (!delete_profile_dialog) {
        qWarning() << "dlgConnectionProfiles::slot_deleteProfile() ERROR - the deletion confirmation did not load as a dialog.";
        //: %1 is a profile name. Shown when the dialog asking the user to confirm a removal could not be built
        showRemovalProblem(tr("Could not open the confirmation, so '%1' has not been removed.").arg(profile));
        return;
    }

    auto* nameEntry = delete_profile_dialog->findChild<QLineEdit*>(qsl("delete_profile_lineedit"));
    auto* deleteButton = delete_profile_dialog->findChild<QPushButton*>(qsl("delete_button"));
    auto* cancelButton = delete_profile_dialog->findChild<QPushButton*>(qsl("cancel_button"));

    if (!nameEntry || !deleteButton || !cancelButton) {
        qWarning() << "dlgConnectionProfiles::slot_deleteProfile() ERROR - the deletion confirmation is missing one of its widgets.";
        showRemovalProblem(tr("Could not open the confirmation, so '%1' has not been removed.").arg(profile));
        delete delete_profile_dialog;
        return;
    }

    // The confirmation is not modal, so by the time it is answered the selection
    // may have moved on, or a second confirmation may be open alongside it:
    connect(nameEntry, &QLineEdit::textChanged, delete_profile_dialog, [deleteButton, profile](const QString& text) {
        deleteButton->setEnabled(text == profile);
        if (deleteButton->isEnabled()) {
            deleteButton->setFocus();
        }
    });
    connect(delete_profile_dialog, &QDialog::accepted, this, [this, profile]() {
        reallyDeleteProfile(profile);
    });

    nameEntry->setPlaceholderText(profile);
    nameEntry->setFocus();
    deleteButton->setEnabled(false);
    delete_profile_dialog->setWindowTitle(tr("Deleting '%1'").arg(profile));
    delete_profile_dialog->setAttribute(Qt::WA_DeleteOnClose);

    delete_profile_dialog->show();
    delete_profile_dialog->raise();
}

QString dlgConnectionProfiles::readProfileData(const QString& profile, const QString& item) const
{
    return MudletApp::readProfileData(profile, item);
}

// A new item here may need adding to scmConnectionDetailFiles above. Unlike
// MudletApp::writeProfileData() this does not create the profile's folder, so a
// write before there is one is quietly dropped.
QPair<bool, QString> dlgConnectionProfiles::writeProfileData(const QString& profile, const QString& item, const QString& what)
{
    if (!QDir(MudletApp::getMudletPath(enums::profileHomePath, profile)).exists()) {
        return {false, qsl("there is no folder for the %1 profile").arg(profile)};
    }
    return saveProfileDetail(profile, item, what);
}

// Selecting a profile sets every field, and each one writes itself back: skipping a value that is
// already stored keeps a profile that cannot be written from raising a notice about a change nobody made
QPair<bool, QString> dlgConnectionProfiles::saveProfileDetail(const QString& profile, const QString& item, const QString& what)
{
    const auto result = readProfileData(profile, item) == what ? qMakePair(true, QString()) : MudletApp::writeProfileData(profile, item, what);
    if (!result.first) {
        //: Shown in the connection dialog when a change to a profile's details could not be saved; %1 is the profile name, %2 the reason, e.g. "No space left on device"
        showUnsavedChange(tr("Could not save this change to %1: %2").arg(profile, result.second), profile, item);
    } else if (mUnsavedChange == qMakePair(profile, item)) {
        clearNotificationArea();
    }
    return result;
}

void dlgConnectionProfiles::showUnsavedChange(const QString& message, const QString& profile, const QString& item)
{
    showNotification(message, notificationAreaIconLabelError);
    mUnsavedChange = {profile, item};
}

QString dlgConnectionProfiles::getDescription(const QString& profile_name) const
{
    QString profileDesc = readProfileData(profile_name, qsl("description"));

    if (profileDesc.isEmpty()) {
        auto itDetails = TGameDetails::findGame(profile_name);
        if (itDetails != TGameDetails::scmDefaultGames.constEnd()) {
            if (!(*itDetails).description.isEmpty()) {
                return (*itDetails).description;
            }
        }
    }

    return profileDesc;
}

void dlgConnectionProfiles::slot_itemClicked(QListWidgetItem* pItem)
{
    if (!pItem) {
        qDebug() << "dlgConnectionProfiles::slot_itemClicked() called with null item";
        return;
    }

    // on a fresh install picking a game has to swap the welcome message for
    // the connection details, just as creating a new profile does
    revealConnectionDetails();
    if (mpState && mpState->cancelServerCheckFn) {
        mpState->cancelServerCheckFn(true);
    }

    const QString profile_name = pItem->data(csmNameRole).toString();
    const bool isDraftItem = pItem->data(scmDraftProfileRole).toBool();

    // Selecting any real profile cleanly discards an abandoned unsaved draft so no ghost tile lingers
    if (!isDraftItem && mpState && mpState->creatingNewProfile) {
        mpState->creatingNewProfile = false;
        mpState->suppressInitialNewProfileErrors = false;
        mpState->pendingLaunchAfterDraftSave.reset();
        mpState->pendingDraftSaveInFlight = false;
        if (mpState->setDraftSaveLockedFn) {
            mpState->setDraftSaveLockedFn(false);
        }
        mpState->newProfileTemplateSource.clear();
        mpState->previousSelectionBeforeNew.clear();
        if (mpState->pNewProfileBanner) {
            mpState->pNewProfileBanner->hide();
        }
        for (int i = listWidget_profiles->count() - 1; i >= 0; --i) {
            if (auto* pCandidate = listWidget_profiles->item(i); pCandidate && pCandidate != pItem && pCandidate->data(scmDraftProfileRole).toBool()) {
                delete listWidget_profiles->takeItem(i);
            }
        }
    }

    // Prevent rapid duplicate clicks on the same profile
    static QString lastProfileClicked;
    static QTime lastClickTime;

    // Never debounce the dialog's own selection: fillout_form() blanks the details first, so skipping
    // a repeat would leave them empty with a profile highlighted
    if (!mProgrammaticProfileSelection && profile_name == lastProfileClicked && lastClickTime.isValid() && lastClickTime.msecsTo(QTime::currentTime()) < 100) {
        return;
    }

    lastProfileClicked = profile_name;
    lastClickTime = QTime::currentTime();

    slot_togglePasswordVisibility(false);

    // The dialog re-picking a game for itself (e.g. after the startup password migration) must leave the
    // first-launch tutorial invitation up: it hides the games list, so the player could not get back to it
    if (!mProgrammaticProfileSelection || !widget_topLeft->isHidden()) {
        welcome_message->hide();
        if (mpState->pInspectorScroll) {
            mpState->pInspectorScroll->show();
        }
        updateInspectorBanner(profile_name, pItem->data(csmIconPathRole).toString());
    } else if (mpInspectorBanner) {
        mpInspectorBanner->hide();
    }

    {
        const QSignalBlocker nameBlocker(profile_name_entry);
        profile_name_entry->setText(profile_name);
    }

    QString host_url = readProfileData(profile_name, qsl("url"));
    if (host_url.isEmpty()) {
        // Host to connect to, see below for port
        auto it = TGameDetails::findGame(profile_name);
        if (it != TGameDetails::scmDefaultGames.end()) {
            host_url = (*it).hostUrl;
        }
    }

    // Showing a profile is not editing it: these fields' slots would pin the catalog's details in it
    std::array blockers{QSignalBlocker(host_name_entry),
                        QSignalBlocker(port_entry),
                        QSignalBlocker(port_ssl_tsl),
                        QSignalBlocker(autologin_checkBox),
                        QSignalBlocker(auto_reconnect),
                        QSignalBlocker(mud_description_textedit)};

    host_name_entry->setText(host_url);

    QString host_port = readProfileData(profile_name, qsl("port"));
    QString val = readProfileData(profile_name, qsl("ssl_tsl"));
    mSslTslSeen = val;
    port_ssl_tsl->setChecked(val.toInt() == Qt::Checked);

    // Each detail the folder lacks comes from the catalog on its own: editing only the port saves only the port
    if (auto it = TGameDetails::findGame(profile_name); it != TGameDetails::scmDefaultGames.end()) {
        if (host_port.isEmpty()) {
            host_port = QString::number((*it).port);
        }
        // the game's default must not override a choice already saved, e.g. from Preferences
        if (val.isEmpty()) {
            port_ssl_tsl->setChecked((*it).tlsEnabled);
        }
    }

    port_entry->setText(host_port);

    // While a copy fills in the new profile its password is not in storage yet, so the field keeps
    // the one being copied
    if (!mCopyingProfile) {
        // Cancel any pending password save from the previous profile to prevent
        // cross-profile password corruption when rapidly switching profiles
        if (mPasswordSaveTimer) {
            mPasswordSaveTimer->stop();
        }
        mPendingPasswordSaveProfile.clear();

        // Block signals when clearing to prevent triggering a save for the wrong profile
        {
            const QSignalBlocker blocker(character_password_entry);
            character_password_entry->setText(QString());
        }
        schedulePasswordLoad(profile_name);
    }

    val = readProfileData(profile_name, qsl("login"));
    login_entry->setText(val);

    val = readProfileData(profile_name, qsl("autologin"));
    if (val.toInt() == Qt::Checked) {
        autologin_checkBox->setChecked(true);
    } else {
        autologin_checkBox->setChecked(false);
    }

    val = readProfileData(profile_name, qsl("autoreconnect"));
    if (!val.isEmpty() && val.toInt() == Qt::Checked) {
        auto_reconnect->setChecked(true);
    } else {
        auto_reconnect->setChecked(false);
    }

    mDiscordApplicationId = readProfileData(profile_name, qsl("discordApplicationId"));
    mDiscordInviteURL = readProfileData(profile_name, qsl("discordInviteURL"));

    const auto catalogIt = TGameDetails::findGame(profile_name);
    const bool isCatalogGame = (catalogIt != TGameDetails::scmDefaultGames.end());

    // Keep official catalog lore in the read-only "About this game" card and private user notes
    // in mud_description_textedit so catalog marketing prose never mixes into personal scratchpads.
    const QString personalNotes = readProfileData(profile_name, qsl("description"));
    mud_description_textedit->setPlainText(personalNotes);
    refreshPersonalNoteLinks(personalNotes);

    val = readProfileData(profile_name, qsl("website"));
    if (val.isEmpty() && isCatalogGame) {
        val = catalogIt->websiteInfo;
    }
    website_entry->setVisible(!val.isEmpty());
    website_entry->setText(val);

    const QString catalogDesc = isCatalogGame ? catalogIt->description : QString();
    if (mpState->pAboutGameText) {
        mpState->pAboutGameText->setText(catalogDesc);
        mpState->pAboutGameText->setVisible(!catalogDesc.isEmpty());
    }
    if (mpState->pAboutGameCard) {
        mpState->pAboutGameCard->setVisible(!catalogDesc.isEmpty() || !val.isEmpty());
    }

    if (mpState->pTagsCard && mpState->pTagsChipRow) {
        const QString folder = profileFolderPath(MudletApp::getMudletPath(enums::profilesPath), profile_name);
        const bool canTag = !profile_name.isEmpty() && profile_name != scmSelfTestProfile && !folder.isEmpty() && QDir(folder).exists();
        mpState->pTagsCard->setVisible(canTag);
        mpState->pTagsChipRow->setItems(canTag ? readProfileTags(profile_name) : QStringList());
    }

    if (mpState->pInspectorTitleLabel) {
        mpState->pInspectorTitleLabel->setText(profile_name);
    }
    if (mpState->pInspectorSubtitleLabel) {
        QStringList subBits;
        if (HostManager::self()->getHost(profile_name)) {
            //: Inspector header caption indicating the selected profile is already open in a Mudlet tab
            subBits << tr("Currently open");
        }
        const QDateTime lastPlayed = pItem->data(csmLastPlayedRole).toDateTime();
        const int playCount = pItem->data(csmPlayCountRole).toInt();
        if (lastPlayed.isValid()) {
            //: Inspector header caption showing when the profile was last played; %1 is a relative time
            subBits << tr("Last played %1").arg(formatRelativeTimestamp(lastPlayed));
        }
        if (playCount > 0) {
            //: Inspector header caption showing how many times the profile was opened
            subBits << tr("%n session(s)", "", playCount);
        }
        if (subBits.isEmpty()) {
            const QString catMeta = pItem->data(scmCatalogSubtitleMetaRole).toString();
            if (!catMeta.isEmpty()) {
                subBits << catMeta;
            } else {
                //: Inspector header caption when a profile has not been connected yet
                subBits << tr("Not connected yet");
            }
        }
        mpState->pInspectorSubtitleLabel->setText(subBits.join(qsl(" \u00b7 ")));
    }
    if (mpState->pKeychainBadge) {
        const bool secure = MudletApp::storingPasswordsSecurely();
        //: Security badge on the Connection & sign-in card when passwords are stored in the OS keychain
        mpState->pKeychainBadge->setText(secure ? tr("Keychain") : tr("Local file"));
        //: Tooltip on the Connection & sign-in security badge explaining password storage
        mpState->pKeychainBadge->setToolTip(
                utils::richText(secure ? tr("Character passwords are stored securely in your system keychain.")
                                       : tr("Character passwords are saved in your local profile folder. Enable secure storage in Preferences to use your system keychain.")));
    }

    // Unblocked first, as validateProfile() trims a bad saved port through port_entry's own slot, which saves the trimmed one
    for (auto& blocker : blockers) {
        blocker.unblock();
    }
    validateProfile();

    profile_history->clear();

    QDir dir(MudletApp::getMudletPath(enums::profileXmlFilesPath, profile_name));
    dir.setSorting(QDir::Time);
    // Only offer real profile saves (*.xml) as history entries; leftover QSaveFile
    // temporaries from an interrupted save (e.g. "....xml.AbCdEf") must not be loadable
    const QStringList entries = dir.entryList(QStringList{qsl("*.xml")}, QDir::Files | QDir::NoDotAndDotDot, QDir::Time);

    const QLocale& locale = mudlet::self()->getUserLocale();
    // A damaged save is often far smaller than the good ones around it, so the size helps pick one to restore
    auto historyLabel = [&dir, &locale](const QString& when, const QString& entry) {
        //: Entry in the connection dialog's list of a profile's saves: %1 is when it was saved (or its file name), %2 its size, e.g. "1.5 MB"
        return tr("%1 (%2)").arg(when, locale.formattedDataSize(QFileInfo(dir, entry).size(), 1, QLocale::DataSizeTraditionalFormat));
    };

    for (const auto& entry : entries) {
        const QRegularExpression rx(qsl("(\\d+)\\-(\\d+)\\-(\\d+)#(\\d+)\\-(\\d+)\\-(\\d+).xml"));
        const QRegularExpressionMatch match = rx.match(entry);

        if (match.capturedStart() != -1) {
            QString day;
            const QString month = match.captured(2);
            QString year;
            const QString hour = match.captured(4);
            const QString minute = match.captured(5);
            const QString second = match.captured(6);
            if (match.captured(1).toInt() > 31 && match.captured(3).toInt() >= 1 && match.captured(3).toInt() <= 31) {
                // I have been experimenting with code that puts the year first
                // which is actually quite useful - this accommodates such cases
                // as well... - SlySven
                year = match.captured(1);
                day = match.captured(3);
            } else {
                day = match.captured(1);
                year = match.captured(3);
            }

            QDateTime datetime;
            datetime.setTime(QTime(hour.toInt(), minute.toInt(), second.toInt()));
            datetime.setDate(QDate(year.toInt(), month.toInt(), day.toInt()));
            profile_history->addItem(historyLabel(locale.toString(datetime, mDateTimeFormat), entry), QVariant(entry));
        } else if (entry == QLatin1String("autosave.xml")) {
            const QFileInfo fileInfo(dir, entry);
            profile_history->addItem(
                    QIcon::fromTheme(qsl("document-save"), QIcon(qsl(":/icons/document-save.png"))), historyLabel(locale.toString(fileInfo.lastModified(), mDateTimeFormat), entry), QVariant(entry));
        } else if (entry.endsWith(QLatin1String(".xml"), Qt::CaseInsensitive)) {
            profile_history->addItem(historyLabel(entry, entry), QVariant(entry)); // a custom-named save is listed by its name
        }
    }

    profile_history->setEnabled(static_cast<bool>(profile_history->count()));
    if (mpState->pStartupDisclosureBtn) {
        const int saveCount = profile_history->count();
        if (saveCount > 0) {
            //: Collapsible disclosure label in the profile inspector showing how many XML restore snapshots exist
            mpState->pStartupDisclosureBtn->setText(tr("Restore saved history (%n save(s))", "", saveCount));
        } else {
            //: Collapsible disclosure label in the profile inspector when no XML restore snapshots exist yet
            mpState->pStartupDisclosureBtn->setText(tr("Restore saved history"));
        }
    }
    if (mpState->pInspectorScroll && mpState->pInspectorScroll->verticalScrollBar()) {
        mpState->pInspectorScroll->verticalScrollBar()->setValue(0);
    }

    const QString profileLoadedMessage = tr("This profile is currently loaded - close it before changing the connection parameters.");

    updateRemoveButtonState(profile_name);
    updateInspectorPinButton(profile_name);

    if (HostManager::self()->getHost(profile_name)) {
        offline_button->setEnabled(false);

        profile_name_entry->setReadOnly(true);
        host_name_entry->setReadOnly(true);
        port_entry->setReadOnly(true);

        profile_name_entry->setFocusPolicy(Qt::NoFocus);
        host_name_entry->setFocusPolicy(Qt::NoFocus);
        port_entry->setFocusPolicy(Qt::NoFocus);

        notificationArea->show();
        notificationAreaIconLabelWarning->hide();
        notificationAreaIconLabelError->hide();
        notificationAreaIconLabelInformation->show();
        notificationAreaMessageBox->show();
        notificationAreaMessageBox->setText(profileLoadedMessage);
    } else {
        profile_name_entry->setReadOnly(false);
        host_name_entry->setReadOnly(false);
        port_entry->setReadOnly(false);

        profile_name_entry->setFocusPolicy(Qt::StrongFocus);
        host_name_entry->setFocusPolicy(Qt::StrongFocus);
        port_entry->setFocusPolicy(Qt::StrongFocus);

        if (notificationAreaMessageBox->text() == profileLoadedMessage) {
            clearNotificationArea();
        }
    }
    updateConnectButtonAppearance(profile_name);
    updateJumpToSavedControl(profile_name);
    presentTutorialAsBuiltIn();
}

// The tutorial's game runs inside Mudlet: an edited address would quietly stop it being the tutorial, and it asks for no sign-in
void dlgConnectionProfiles::presentTutorialAsBuiltIn()
{
    // The catalog's tutorial entry; HostManager installs the tutorial only for this name and "localhost"
    bool portIsNumber = false;
    const int port = port_entry->text().trimmed().toInt(&portIsNumber);
    const bool builtIn =
            profile_name_entry->text().trimmed() == qsl("Mudlet Tutorial") && host_name_entry->text().trimmed().compare(qsl("localhost"), Qt::CaseInsensitive) == 0 && portIsNumber && port == 0;
    for (QWidget* pServerDetail :
         std::initializer_list<QWidget*>{label_serverUrl, host_name_entry, label_port, port_entry, port_ssl_tsl, label_characterName, login_entry, label_password, character_password_entry}) {
        pServerDetail->setHidden(builtIn);
    }
    if (mpState) {
        if (mpState->pCheckServerButton) {
            mpState->pCheckServerButton->setHidden(builtIn);
        }
        if (builtIn && mpState->cancelServerCheckFn) {
            mpState->cancelServerCheckFn(true);
        }
        if (builtIn) {
            RedesignState::setInlineError(mpState->pHostErrorLabel, QString());
            RedesignState::setInlineError(mpState->pPortErrorLabel, QString());
        }
    }
    mpTutorialBuiltInLabel->setVisible(builtIn);
}

// (re-)creates the dialogs profile list
void dlgConnectionProfiles::fillout_form()
{
    if (mpProfileChipDelegate) {
        mpProfileChipDelegate->clearPixmapCache();
    }
    listWidget_profiles->clear();
    profile_name_entry->clear();
    host_name_entry->clear();
    port_entry->clear();

    // Clean up closed one-off Quick Connect profiles that never saved user data so they don't clutter My profiles
    if (auto* pSettings = MudletApp::getQSettings()) {
        const QStringList tempProfiles = pSettings->value(QLatin1String(scmSettingsKey_temporaryProfiles)).toStringList();
        if (!tempProfiles.isEmpty()) {
            QStringList remainingTemp;
            for (const QString& tempName : tempProfiles) {
                if ((HostManager::self() && HostManager::self()->getHost(tempName))
                    || (mpState && !mpState->pendingQuickConnectProfile.isEmpty() && tempName.compare(mpState->pendingQuickConnectProfile, Qt::CaseInsensitive) == 0)
                    || (!mPendingProfileLoad.isEmpty() && tempName.compare(mPendingProfileLoad, Qt::CaseInsensitive) == 0)) {
                    remainingTemp.append(tempName);
                    continue;
                }
                const QString folder = profileFolderPath(MudletApp::getMudletPath(enums::profilesPath), tempName);
                if (folder.isEmpty() || !QDir(folder).exists()) {
                    continue;
                }
                // Graduate to permanent if the user explicitly created XML saves inside current/
                const QDir savesDir(qsl("%1/current").arg(folder));
                const QStringList xmlSaves = savesDir.exists() ? savesDir.entryList({qsl("*.xml")}, QDir::Files) : QStringList();
                if (!xmlSaves.isEmpty()) {
                    continue;
                }
                QDir(folder).removeRecursively();
            }
            if (remainingTemp.isEmpty()) {
                pSettings->remove(QLatin1String(scmSettingsKey_temporaryProfiles));
            } else {
                pSettings->setValue(QLatin1String(scmSettingsKey_temporaryProfiles), remainingTemp);
            }
        }
    }

    if (mpState) {
        mpState->creatingNewProfile = false;
        mpState->suppressInitialNewProfileErrors = false;
        mpState->pendingLaunchAfterDraftSave.reset();
        mpState->pendingDraftSaveInFlight = false;
        if (mpState->setDraftSaveLockedFn) {
            mpState->setDraftSaveLockedFn(false);
        }
        mpState->newProfileTemplateSource.clear();
        if (mpState->pNewProfileBanner) {
            mpState->pNewProfileBanner->hide();
        }
    }
    mProfileList = QDir(MudletApp::getMudletPath(enums::profilesPath)).entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    // mProfileList gains non-disk entries (e.g. the QT_DEBUG-only self-test
    // profile) further down, so capture whether the user has any saved
    // profiles while it still only holds the on-disk ones:
    const bool noSavedProfiles = mProfileList.isEmpty();

    if (noSavedProfiles) {
        // remember the height so revealConnectionDetails() can undo the
        // shrink below, but not when the welcome message is already up as the
        // dialog is then already shrunken
        if (!mDialogHeightBeforeShrink || welcome_message->isHidden()) {
            mDialogHeightBeforeShrink = height();
        }
        // hide before show: with both visible for a moment the layout grows
        // the dialog to fit them together and it never shrinks back
        if (mpState->pInspectorScroll) {
            mpState->pInspectorScroll->hide();
        }
        if (mpInspectorBanner) {
            mpInspectorBanner->hide();
        }
        if (mpState->pSavedBannerFrame) {
            mpState->pSavedBannerFrame->hide();
        }
        welcome_message->show();
    } else {
        welcome_message->hide();

        if (mpState->pInspectorScroll) {
            mpState->pInspectorScroll->show();
        }
    }

    listWidget_profiles->setIconSize(QSize(120, 30));
    QListWidgetItem* pItem;

    const QStringList& onlyShownPredefinedProfiles{mudlet::self()->mOnlyShownPredefinedProfiles};
    const bool showOnlyMyProfiles = showingOnlyMyProfiles();
    const auto deletedDefaultMuds = MudletApp::getQSettings()->value(qsl("deletedDefaultMuds"), QStringList()).toStringList();
    const bool showSelfTestPref = MudletApp::getQSettings()->value(QLatin1String(scmSettingsKey_showSelfTest), false).toBool();
    if (onlyShownPredefinedProfiles.isEmpty()) {
        // "My profiles" lists games with profile data on disk; "Featured Games"
        // offers only shipped showcase games that have card artwork (excluding
        // Mudlet self-test unless explicitly opted in via connectionDialogShowSelfTest).
        for (const auto& details : TGameDetails::scmDefaultGames) {
            const QString& game = details.name;
            if (game == scmSelfTestProfile) {
                if (deletedDefaultMuds.contains(game)) {
                    continue;
                }
                if (!showOnlyMyProfiles && !showSelfTestPref) {
                    continue;
                }
                if (showOnlyMyProfiles && !showSelfTestPref && !mProfileList.contains(game, scmProfileFsCase)) {
                    continue;
                }
            } else if (showOnlyMyProfiles) {
                if (!mProfileList.contains(game, scmProfileFsCase)) {
                    continue;
                }
            } else if (!catalogGameHasCardArt(details)) {
                continue;
            }
            pItem = new QListWidgetItem();
            setupMudProfile(pItem, game, details.description, details.icon);
        }

#if defined(QT_DEBUG)
        if (showOnlyMyProfiles && !deletedDefaultMuds.contains(scmSelfTestProfile) && !mProfileList.contains(scmSelfTestProfile)) {
            mProfileList.append(scmSelfTestProfile);
            if (findData(*listWidget_profiles, scmSelfTestProfile, csmNameRole).isEmpty()) {
                pItem = new QListWidgetItem();
                setupMudProfile(pItem, scmSelfTestProfile, getDescription(qsl("mudlet.org")), QString());
            }
        }
#endif
    } else {
        for (const QString& onlyShownPredefinedProfile : onlyShownPredefinedProfiles) {
            pItem = new QListWidgetItem();
            auto details = TGameDetails::findGame(onlyShownPredefinedProfile);
            setupMudProfile(pItem, onlyShownPredefinedProfile, (*details).description, (*details).icon);
        }
    }

    if (showOnlyMyProfiles || !onlyShownPredefinedProfiles.isEmpty()) {
        setProfileIcon();
    }

    // Attach cached timestamps, play counts, pin order, and connection metadata, then sort
    updateTabLabels();
    sortProfileListItems();
    updateQuickFiltersVisibility();
    applyFilterVisibility();

    QDateTime test_date;
    QString toselectProfileName;
    int toselectRow = -1;
    int test_profile_row = -1;
    int predefined_profile_row = -1;
    int firstOnDiskProfileRow = -1;
    bool firstMudletLaunch = true;

    for (int i = 0; i < listWidget_profiles->count(); i++) {
        const auto profile = listWidget_profiles->item(i);
        const auto kind = static_cast<RowKind>(profile->data(csmRowKindRole).toInt());
        if (kind != RowKind::Profile) {
            continue;
        }
        if (profile->isHidden()) {
            // Profiles folded inside a collapsed ServerGroupHeader are still active candidates for initial selection
            if (profile->data(csmArchivedRole).toBool() || !profile->data(csmIndentedChildRole).toBool()) {
                continue;
            }
        }
        const auto profileName = profile->data(csmNameRole).toString();
        if (profileName == scmSelfTestProfile) {
            test_profile_row = i;
        }
        // The self-test entry can be in mProfileList without a folder on disk
        if (firstOnDiskProfileRow == -1 && profileName != scmSelfTestProfile && mProfileList.contains(profileName, scmProfileFsCase)) {
            firstOnDiskProfileRow = i;
        }
        const QDateTime profile_lastRead = profile->data(csmLastPlayedRole).toDateTime();
        if (profile_lastRead.isValid()) {
            firstMudletLaunch = false;
            if ((!test_date.isValid()) || profile_lastRead > test_date) {
                test_date = profile_lastRead;
                toselectProfileName = profileName;
                toselectRow = i;
            }
        }
        if (!onlyShownPredefinedProfiles.isEmpty() && profileName == onlyShownPredefinedProfiles.first()) {
            predefined_profile_row = i;
        }
    }

    if (firstMudletLaunch) {
        if (onlyShownPredefinedProfiles.isEmpty()) {
            // Select the tutorial profile on first launch
            for (int i = 0; i < listWidget_profiles->count(); i++) {
                if (listWidget_profiles->item(i)->data(csmNameRole).toString() == qsl("Mudlet Tutorial")) {
                    toselectRow = i;
                    break;
                }
            }
            if (listWidget_profiles->count() == 1 && test_profile_row != 0) {
                // The "My games" tab can show a single profile that has not been
                // saved to its XML yet, so select it to fill in its details
                // instead of leaving the form blank with a game highlighted
                toselectRow = 0;
            }
        } else if (predefined_profile_row >= 0) {
            // If the user is starting one of a MUD's "dedicated" Mudlet versions then
            // select the first of THAT/THOSE predefined one(s) on first launch:
            toselectRow = predefined_profile_row;
        }
    }

    if (toselectRow == -1 && firstOnDiskProfileRow != -1) {
        // Profiles never connected have no dated save to pick from, and the fallbacks above cover only
        // the tutorial, a lone row or a dedicated build's game. With nothing picked, QAbstractItemView makes
        // its first row current but not selected on focus, and the details fill from it with Connect
        // enabled while nothing looks picked. So pick the first row with a profile folder (never self-test).
        toselectRow = firstOnDiskProfileRow;
    }

    if (toselectRow != -1) {
        // this automatic selection must not be taken for the user picking a
        // game, which would dismiss the welcome message shown above
        mProgrammaticProfileSelection = true;
        listWidget_profiles->setCurrentRow(toselectRow);
        mProgrammaticProfileSelection = false;
    }

    // Dedicated single-game builds go straight to their game's profile instead
    // of the Mudlet tutorial invitation, and someone with a history of using
    // Mudlet gets the games list rather than a beginner's invitation - the same
    // call the UI tour makes:
    if (firstMudletLaunch && noSavedProfiles && !mTutorialDismissed && onlyShownPredefinedProfiles.isEmpty() && !mudlet::self()->experiencedMudletPlayer()) {
        // Hide the profile list and show only the tutorial-focused welcome
        widget_topLeft->hide();
        welcome_message->show();
        welcome_message->setDocument(mpInvitationDocument);
        if (mpState->pInspectorScroll) {
            mpState->pInspectorScroll->hide();
        }
        if (mpInspectorBanner) {
            mpInspectorBanner->hide();
        }
        connect_button->hide();
        offline_button->hide();
        mpSkipToGamesButton->show();
        mpStartTutorialButton->show();
        mpStartTutorialButton->setDefault(true);
        mpStartTutorialButton->setFocus();
        //: Window title of the connection dialog while it shows only the first-launch welcome screen
        setWindowTitle(tr("Welcome to Mudlet"));
        if (isVisible()) {
            fitWelcomeMessageToContents();
        } else {
            mFitWelcomeMessagePending = true;
        }
    }
}

// A dialog that has not been up yet has no laid-out widgets to measure, so a
// first launch takes its invitation sizing from here instead. It has to happen
// before QDialog::showEvent(), which centres the dialog on its parent for the
// size it has at that moment.
void dlgConnectionProfiles::showEvent(QShowEvent* pEvent)
{
    fitGamesListToItsColumns();
    if (mFitWelcomeMessagePending) {
        mFitWelcomeMessagePending = false;
        fitWelcomeMessageToContents();
    }
    if (mpState && mpState->liveServerStatusEnabled && QGuiApplication::platformName() != qsl("offscreen")) {
        startLiveServerStatusProbes(false);
    }
    QDialog::showEvent(pEvent);
}

// QListView wraps an icon row while the next cell would reach the bounds' last pixel, and takes the style's
// scroll bar extent off those bounds whether or not the bar is up; a styled bar can be wider than that extent
void dlgConnectionProfiles::fitGamesListToItsColumns()
{
    QListWidget* pList = listWidget_profiles;
    pList->setMinimumWidth(340);
    if (mpState && mpState->currentDensity == 2) {
        mpState->updateCardsWidth(pList, mpProfileChipDelegate);
    }
}

// A QTextBrowser reports the same size hint whatever it holds, so shrinking the
// dialog around the invitation with adjustSize() alone cuts off its last line
// and leaves a scrollbar, or leaves a blank band under shorter text. Fix its
// height to the text's.
void dlgConnectionProfiles::fitWelcomeMessageToContents()
{
    if (layout()) {
        layout()->activate();
    }
    auto* pDocument = welcome_message->document();
    const int widthBefore = welcome_message->viewport()->width();
    pDocument->setTextWidth(widthBefore);
    welcome_message->setFixedHeight(qCeil(pDocument->size().height()) + 2 * welcome_message->frameWidth());
    adjustSize();
    const int widthAfter = welcome_message->viewport()->width();
    if (widthAfter != widthBefore && widthAfter > 0) {
        pDocument->setTextWidth(widthAfter);
        welcome_message->setFixedHeight(qCeil(pDocument->size().height()) + 2 * welcome_message->frameWidth());
        adjustSize();
    }
}

void dlgConnectionProfiles::setProfileIcon() const
{
    const QStringList defaultGames = TGameDetails::keys();

    for (const QString& profileName : mProfileList) {
        if (profileName.isEmpty()) {
            continue;
        }

        if (hasCustomIcon(profileName)) {
            loadCustomProfile(profileName);
        } else {
            // Skip creating icons for default MUDs already added above. On case-sensitive
            // filesystems (Linux), match case-sensitively so a user's differently-cased
            // local folder (e.g. "clambermud" alongside catalog game "ClamberMUD") is never hidden.
            if (defaultGames.contains(profileName, scmProfileFsCase)) {
                continue;
            }

            // This will instantiate a new QListWidgetItem for the profile:
            generateCustomProfile(profileName);
        }
    }
}

bool dlgConnectionProfiles::hasCustomIcon(const QString& profileName) const
{
    return QFileInfo::exists(MudletApp::getMudletPath(enums::profileDataItemPath, profileName, qsl("profileicon")));
}

void dlgConnectionProfiles::loadCustomProfile(const QString& profileName) const
{
    auto pItem = new QListWidgetItem();
    setItemName(pItem, profileName);
    pItem->setData(csmIsCatalogRole, TGameDetails::findGame(profileName) != TGameDetails::scmDefaultGames.end());
    pItem->setData(csmHasSavedFolderRole, true);

    const bool iconLoaded = setCustomIcon(profileName, pItem);
    setItemTooltip(pItem, getDescription(profileName), iconLoaded);
    listWidget_profiles->addItem(pItem);
}

// hasCustomIcon() only checks the file exists, so an empty or non-image one still reaches here
bool dlgConnectionProfiles::setCustomIcon(const QString& profileName, QListWidgetItem* profile) const
{
    const auto profileIconPath = MudletApp::getMudletPath(enums::profileDataItemPath, profileName, qsl("profileicon"));
    const QPixmap pixmap(profileIconPath);
    if (pixmap.isNull()) {
        qWarning() << profileName << "has an icon file that could not be read:" << profileIconPath;
        profile->setData(csmIconPathRole, QString());
        profile->setData(csmIconBrokenRole, true);
        const auto customColor = getCustomColor(profileName);
        profile->setData(csmCustomColorRole, customColor.has_value() ? QVariant(*customColor) : QVariant());
        profile->setIcon(customIcon(profileName, customColor));
        return false;
    }

    profile->setData(csmIconPathRole, profileIconPath);
    profile->setData(csmIconBrokenRole, false);
    profile->setIcon(chipIcon(pixmap, devicePixelRatioF()));
    return true;
}

// The list draws an entry as its icon alone, so one whose icon failed gets a name plate instead
// of an invisible row, and its tooltip says why
void dlgConnectionProfiles::setItemTooltip(QListWidgetItem* pItem, const QString& description, const bool iconLoaded) const
{
    QStringList lines;
    const QString name = pItem ? pItem->data(csmNameRole).toString() : QString();
    const QDateTime lastPlayed = pItem ? pItem->data(csmLastPlayedRole).toDateTime() : QDateTime();
    if (!name.isEmpty() && lastPlayed.isValid()) {
        const QLocale& locale = mudlet::self()->getUserLocale();
        //: Tooltip line showing the exact localized date and time when a profile was last played
        lines << tr("Last played: %1").arg(locale.toString(lastPlayed, mDateTimeFormat)).toHtmlEscaped();
    }
    if (!description.isEmpty()) {
        // Plain text going into a rich-text tooltip: unescaped markup would be acted on and could
        // swallow the warning line below
        lines << description.toHtmlEscaped();
    }
    if (!iconLoaded) {
        //: Tooltip line on an entry in the connection dialog's games list whose icon file is present but cannot be read, so a plate with the entry's name is drawn in its place
        lines << tr("This entry's artwork could not be read, so its name is shown instead.");
    }
    if (!lines.isEmpty()) {
        // The wrapper makes Qt::mightBeRichText() pick rich text whatever the description holds
        pItem->setToolTip(utils::richText(lines.join(qsl("<br>"))));
    }
}

// When a profile is renamed, migrate password storage to the new profile
void dlgConnectionProfiles::migrateSecuredPassword(const QString& oldProfile, const QString& newProfile)
{
    const auto& password = character_password_entry->text().trimmed();

    deleteSecurePassword(oldProfile);

    // Only store the password if it's not empty
    if (!password.isEmpty()) {
        writeSecurePassword(newProfile, password);
    }
}

std::optional<QColor> getCustomColor(const QString& profileName)
{
    auto profileColorPath = MudletApp::getMudletPath(enums::profileDataItemPath, profileName, qsl("profilecolor"));
    if (QFileInfo::exists(profileColorPath)) {
        QFile file(profileColorPath);
        if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
            return std::nullopt;
        }

        QTextStream in(&file);
        const QString colorString = in.readLine();
        QColor color(colorString);
        if (color.isValid()) {
            return {color};
        }
    }
    return std::nullopt;
}

void dlgConnectionProfiles::generateCustomProfile(const QString& profileName) const
{
    auto pItem = new QListWidgetItem();
    setItemName(pItem, profileName);
    const auto customColor = getCustomColor(profileName);
    pItem->setData(csmIconPathRole, QString());
    pItem->setData(csmIconBrokenRole, false);
    pItem->setData(csmCustomColorRole, customColor.has_value() ? QVariant(*customColor) : QVariant());
    pItem->setData(csmIsCatalogRole, TGameDetails::findGame(profileName) != TGameDetails::scmDefaultGames.end());
    pItem->setData(csmHasSavedFolderRole, true);
    pItem->setIcon(customIcon(profileName, customColor));
    listWidget_profiles->addItem(pItem);
}

// fillout_form() destroys and rebuilds every item, so callers that have let the
// event loop run cannot hold on to one.
void dlgConnectionProfiles::setIconOfListedProfile(const QString& profileName, const QIcon& icon) const
{
    if (mpProfileChipDelegate) {
        mpProfileChipDelegate->clearPixmapCache();
    }
    const auto pItems = findData(*listWidget_profiles, profileName, csmNameRole);
    if (pItems.isEmpty()) {
        return;
    }
    setListedIcon(pItems.first(), icon);
    listWidget_profiles->viewport()->update();
}

// Empty when nothing is selected. The context-menu actions re-check rather than
// trust slot_profileContextMenu(): menu.exec() runs a nested event loop, and the
// profile-copy completion handler calls fillout_form() from it, which can clear
// the selection - or leave a different profile current, in which case the action
// still mis-targets. Only the crash of acting on nothing is handled here.
QString dlgConnectionProfiles::selectedProfileName() const
{
    const auto* pItem = listWidget_profiles->currentItem();
    return pItem ? pItem->data(csmNameRole).toString() : QString();
}

void dlgConnectionProfiles::toggleServerGroup(const QString& groupKey)
{
    if (!mpState || !listWidget_profiles || groupKey.isEmpty()) {
        return;
    }
    QListWidgetItem* pGroupHeader = nullptr;
    for (int i = 0, total = listWidget_profiles->count(); i < total; ++i) {
        auto* pItem = listWidget_profiles->item(i);
        if (pItem && static_cast<RowKind>(pItem->data(csmRowKindRole).toInt()) == RowKind::ServerGroupHeader && pItem->data(csmGroupKeyRole).toString() == groupKey) {
            pGroupHeader = pItem;
            break;
        }
    }
    if (!pGroupHeader) {
        return;
    }
    const bool nowExpanded = pGroupHeader->data(csmGroupCollapsedRole).toBool();
    if (hasActiveFilters()) {
        if (nowExpanded) {
            mpState->collapsedDuringFilter.remove(groupKey);
        } else {
            mpState->collapsedDuringFilter.insert(groupKey);
        }
    } else {
        if (nowExpanded) {
            mpState->expandedServerGroups.insert(groupKey);
        } else {
            mpState->expandedServerGroups.remove(groupKey);
        }
        if (auto* pSettings = MudletApp::getQSettings()) {
            pSettings->setValue(QLatin1String(scmSettingsKey_expandedServers), QStringList(mpState->expandedServerGroups.cbegin(), mpState->expandedServerGroups.cend()));
        }
    }
    pGroupHeader->setData(csmGroupCollapsedRole, !nowExpanded);
    applyFilterVisibility();
    if (nowExpanded) {
        listWidget_profiles->scrollToItem(pGroupHeader);
    }
    listWidget_profiles->viewport()->update();
}

void dlgConnectionProfiles::setAllServerGroupsExpanded(const bool expanded)
{
    if (!mpState || !listWidget_profiles) {
        return;
    }
    if (hasActiveFilters()) {
        mpState->collapsedDuringFilter.clear();
        if (!expanded) {
            for (int i = 0, total = listWidget_profiles->count(); i < total; ++i) {
                const auto* pItem = listWidget_profiles->item(i);
                if (pItem && static_cast<RowKind>(pItem->data(csmRowKindRole).toInt()) == RowKind::ServerGroupHeader) {
                    const QString key = pItem->data(csmGroupKeyRole).toString();
                    if (!key.isEmpty()) {
                        mpState->collapsedDuringFilter.insert(key);
                    }
                }
            }
        }
    } else {
        mpState->expandedServerGroups.clear();
        if (expanded) {
            for (int i = 0, total = listWidget_profiles->count(); i < total; ++i) {
                const auto* pItem = listWidget_profiles->item(i);
                if (pItem && static_cast<RowKind>(pItem->data(csmRowKindRole).toInt()) == RowKind::ServerGroupHeader) {
                    const QString key = pItem->data(csmGroupKeyRole).toString();
                    if (!key.isEmpty()) {
                        mpState->expandedServerGroups.insert(key);
                    }
                }
            }
        }
        if (auto* pSettings = MudletApp::getQSettings()) {
            pSettings->setValue(QLatin1String(scmSettingsKey_expandedServers), QStringList(mpState->expandedServerGroups.cbegin(), mpState->expandedServerGroups.cend()));
        }
    }
    applyFilterVisibility();
    listWidget_profiles->viewport()->update();
}

void dlgConnectionProfiles::populateServerGroupContextMenu(QMenu& menu, QListWidgetItem* pGroupHeader)
{
    if (!pGroupHeader || !listWidget_profiles) {
        return;
    }
    const QString groupKey = pGroupHeader->data(csmGroupKeyRole).toString();
    const bool collapsed = pGroupHeader->data(csmGroupCollapsedRole).toBool();

    QString primaryProfile;
    bool anyCollapsedGroup = false;
    bool anyExpandedGroup = false;
    const int headerRow = listWidget_profiles->row(pGroupHeader);
    for (int i = 0, total = listWidget_profiles->count(); i < total; ++i) {
        const auto* pItem = listWidget_profiles->item(i);
        if (!pItem || pItem->isHidden()) {
            continue;
        }
        if (static_cast<RowKind>(pItem->data(csmRowKindRole).toInt()) == RowKind::ServerGroupHeader) {
            if (pItem->data(csmGroupCollapsedRole).toBool()) {
                anyCollapsedGroup = true;
            } else {
                anyExpandedGroup = true;
            }
        }
    }
    if (headerRow >= 0) {
        for (int j = headerRow + 1, total = listWidget_profiles->count(); j < total; ++j) {
            const auto* pChild = listWidget_profiles->item(j);
            if (!pChild || static_cast<RowKind>(pChild->data(csmRowKindRole).toInt()) != RowKind::Profile || pChild->data(csmGroupKeyRole).toString() != groupKey) {
                break;
            }
            const QString childName = pChild->data(csmNameRole).toString();
            if (!childName.isEmpty()) {
                if (primaryProfile.isEmpty() || !pChild->isHidden()) {
                    primaryProfile = childName;
                    if (!pChild->isHidden()) {
                        break;
                    }
                }
            }
        }
    }

    QString toggleLabel;
    if (collapsed) {
        //: Context menu action on a collapsed server group header to show its character profiles
        toggleLabel = tr("Expand group");
    } else {
        //: Context menu action on an expanded server group header to hide its character profiles
        toggleLabel = tr("Collapse group");
    }
    auto* pToggleAct = menu.addAction(toggleLabel, this, [this, groupKey]() {
        toggleServerGroup(groupKey);
    });
    pToggleAct->setObjectName(qsl("connectionGroupMenuToggle"));

    //: Context menu action on a server group header to expand every grouped server stack
    auto* pExpandAllAct = menu.addAction(tr("Expand all groups"), this, [this]() {
        setAllServerGroupsExpanded(true);
    });
    pExpandAllAct->setObjectName(qsl("connectionGroupMenuExpandAll"));
    pExpandAllAct->setEnabled(anyCollapsedGroup);

    //: Context menu action on a server group header to collapse every grouped server stack
    auto* pCollapseAllAct = menu.addAction(tr("Collapse all groups"), this, [this]() {
        setAllServerGroupsExpanded(false);
    });
    pCollapseAllAct->setObjectName(qsl("connectionGroupMenuCollapseAll"));
    pCollapseAllAct->setEnabled(anyExpandedGroup);

    if (!primaryProfile.isEmpty()) {
        menu.addSeparator();
        //: Context menu action on a server group header to create a new character or alt profile on that server
        auto* pAddAltAct = menu.addAction(tr("Add character / alt\u2026"), this, [this, primaryProfile]() {
            showAddCharacterAltDialog(primaryProfile);
        });
        pAddAltAct->setObjectName(qsl("connectionGroupMenuAddAlt"));
    }

    menu.addSeparator();
    if (liveServerStatusEnabled()) {
        //: Context menu action on a server group header to re-probe all saved servers for fresh online status and ping
        auto* pLiveAct = menu.addAction(tr("Refresh live status"), this, [this]() {
            startLiveServerStatusProbes(true);
        });
        pLiveAct->setObjectName(qsl("connectionGroupMenuLiveStatus"));
    } else {
        //: Context menu action on a server group header to enable live server status and ping badges
        auto* pLiveAct = menu.addAction(tr("Show live status"), this, [this]() {
            setLiveServerStatusEnabled(true);
        });
        pLiveAct->setObjectName(qsl("connectionGroupMenuLiveStatus"));
    }
}

void dlgConnectionProfiles::slot_profileContextMenu(QPoint pos)
{
    // If the player right-clicked a specific list row, handle server group headers directly,
    // select real profile rows, and ignore non-interactive section headers.
    // Right-clicking blank viewport space keeps acting on the currently selected profile (if any).
    if (QListWidgetItem* pClicked = listWidget_profiles->itemAt(pos)) {
        const auto kind = static_cast<RowKind>(pClicked->data(csmRowKindRole).toInt());
        if (kind == RowKind::ServerGroupHeader) {
            QMenu menu;
            menu.setObjectName(qsl("connectionGroupContextMenu"));
            populateServerGroupContextMenu(menu, pClicked);
            menu.setStyleSheet(uiDesign::menuStyleSheet(uiDesign::themeTokens()));
            uiDesign::letPopupsTakeTheFieldsCorner(&menu);
            menu.exec(listWidget_profiles->mapToGlobal(pos));
            return;
        }
        if (kind != RowKind::Profile) {
            return;
        }
        if (listWidget_profiles->currentItem() != pClicked) {
            listWidget_profiles->setCurrentItem(pClicked);
        }
    }

    // "My games" on a fresh install lists nothing, so nothing is current
    const auto profileName = selectedProfileName();
    if (profileName.isEmpty()) {
        return;
    }

    const QPoint globalPos = listWidget_profiles->mapToGlobal(pos);

    QMenu menu;
    menu.setObjectName(qsl("connectionProfileContextMenu"));
    const QString profileFolder = profileFolderPath(MudletApp::getMudletPath(enums::profilesPath), profileName);
    const bool savedOnDisk = !profileFolder.isEmpty() && QDir(profileFolder).exists();
    const bool isOpen = (HostManager::self()->getHost(profileName) != nullptr);
    const bool isSelfTest = (profileName == scmSelfTestProfile);

    // 1. Primary launch actions
    if (isOpen) {
        //: Context menu action to bring an already-open profile tab to the front
        auto* pSwitchAct = menu.addAction(tr("Switch to tab"), this, &dlgConnectionProfiles::slot_connectOrSwitch);
        pSwitchAct->setObjectName(qsl("connectionMenuConnect"));
        pSwitchAct->setShortcut(QKeySequence(Qt::Key_Return));
    } else {
        //: Context menu action to connect to the selected profile
        auto* pConnectAct = menu.addAction(tr("Connect"), this, &dlgConnectionProfiles::slot_connectOrSwitch);
        pConnectAct->setObjectName(qsl("connectionMenuConnect"));
        pConnectAct->setShortcut(QKeySequence(Qt::Key_Return));
        pConnectAct->setEnabled(connect_button && connect_button->isEnabled());
    }
    //: Context menu action to open the selected profile offline without connecting to the server
    auto* pOfflineAct = menu.addAction(tr("Open offline"), this, &dlgConnectionProfiles::slot_load);
    pOfflineAct->setObjectName(qsl("connectionMenuOffline"));
    pOfflineAct->setShortcut(QKeySequence(Qt::SHIFT | Qt::Key_Return));
    pOfflineAct->setEnabled(!isOpen && offline_button && offline_button->isEnabled());
    menu.addSeparator();

    // 2. Organization, duplication, export & disk access
    if (!isSelfTest) {
        if (savedOnDisk) {
            const bool pinned = isProfilePinned(profileName);
            //: Context menu action to pin or unpin a profile to the top of My profiles
            auto* pPinAct = menu.addAction(pinned ? tr("Unpin") : tr("Pin to top"), this, &dlgConnectionProfiles::slot_togglePinCurrentProfile);
            pPinAct->setObjectName(qsl("connectionMenuPin"));
            if (pinned) {
                const QStringList pinnedList = pinnedProfiles();
                const int pinIdx = pinnedList.indexOf(profileName);
                if (pinIdx > 0) {
                    //: Context menu action to move a pinned profile earlier in the pinned section
                    menu.addAction(tr("Move pinned up"), this, &dlgConnectionProfiles::slot_movePinnedUp);
                }
                if (pinIdx >= 0 && pinIdx + 1 < pinnedList.size()) {
                    //: Context menu action to move a pinned profile later in the pinned section
                    menu.addAction(tr("Move pinned down"), this, &dlgConnectionProfiles::slot_movePinnedDown);
                }
            }
            //: Context menu action to focus the profile name field for renaming
            auto* pRenameAct = menu.addAction(tr("Rename..."), this, [this]() {
                if (profile_name_entry && !profile_name_entry->isReadOnly()) {
                    profile_name_entry->setFocus();
                    profile_name_entry->selectAll();
                }
            });
            pRenameAct->setObjectName(qsl("connectionMenuRename"));
            pRenameAct->setEnabled(!isOpen && !profile_name_entry->isReadOnly());
        }

        //: Context menu action to create a new character or alt profile sharing this game's server settings and scripts
        auto* pAddAltAct = menu.addAction(tr("Add character / alt\u2026"), this, [this, profileName]() {
            showAddCharacterAltDialog(profileName);
        });
        pAddAltAct->setObjectName(qsl("connectionMenuAddAlt"));

        //: Context menu action to duplicate the selected profile including its saved data
        auto* pDuplicateAct = menu.addAction(tr("Duplicate"), this, &dlgConnectionProfiles::slot_copyProfile);
        pDuplicateAct->setObjectName(qsl("connectionMenuDuplicate"));
        pDuplicateAct->setEnabled(copy_profile_toolbutton->isEnabled());

        //: Context menu action to create a copy carrying only the profile's settings and scripts
        auto* pCopySettingsAct = menu.addAction(tr("Copy settings only"), this, &dlgConnectionProfiles::slot_copyOnlySettingsOfProfile);
        pCopySettingsAct->setObjectName(qsl("connectionMenuCopySettings"));
        pCopySettingsAct->setEnabled(copy_profile_toolbutton->isEnabled());

        if (savedOnDisk) {
            //: Context menu action to save a timestamped .zip backup snapshot into Mudlet's profile-backups folder
            auto* pSnapAct = menu.addAction(tr("Save backup snapshot"), this, [this, profileName]() {
                QString backupPath;
                QString err;
                if (createProfileBackupSnapshot(profileName, &backupPath, &err)) {
                    showNotification(tr("Saved backup snapshot for \"%1\" (%2).").arg(profileName, QFileInfo(backupPath).fileName()), notificationAreaIconLabelInformation);
                } else {
                    showNotification(tr("Could not save snapshot for \"%1\": %2").arg(profileName, err), notificationAreaIconLabelWarning);
                }
            });
            pSnapAct->setObjectName(qsl("connectionMenuBackupSnapshot"));

            const QStringList snaps = listProfileBackupSnapshots(profileName);
            //: Context menu action to restore a timestamped backup snapshot for this profile
            auto* pRestoreSnapAct = menu.addAction(snaps.isEmpty() ? tr("Restore snapshot\u2026") : tr("Restore snapshot (%1)\u2026").arg(snaps.size()), this, [this, profileName]() {
                showRestoreBackupSnapshotDialog(profileName);
            });
            pRestoreSnapAct->setObjectName(qsl("connectionMenuRestoreSnapshot"));
            pRestoreSnapAct->setEnabled(!snaps.isEmpty());

            //: Context menu action to export a saved profile as a portable .zip archive (passwords excluded)
            auto* pExportAct = menu.addAction(tr("Export profile (.zip)..."), this, [this, profileName]() {
                if (mpState && mpState->exportProfileZipFn) {
                    mpState->exportProfileZipFn(profileName);
                }
            });
            pExportAct->setObjectName(qsl("connectionMenuExportZip"));

            //: Context menu action to open the profile's folder on disk in the OS file manager
            auto* pOpenFolderAct = menu.addAction(tr("Open profile folder"), this, [profileFolder]() {
                QDesktopServices::openUrl(QUrl::fromLocalFile(profileFolder));
            });
            pOpenFolderAct->setObjectName(qsl("connectionMenuOpenFolder"));
        }
        menu.addSeparator();
    }

    // 3. Appearance customization (allow changing image or color directly without needing to reset first)
    const bool customIconSet = hasCustomIcon(profileName);
    menu.addAction(QIcon(":/icons/mudlet_main_16px.png"),
                   //: Set a custom picture to show for the profile in the connection dialog
                   tr("Set custom icon"),
                   this,
                   &dlgConnectionProfiles::slot_setCustomIcon);
    menu.addAction(QIcon(":/icons/mudlet_main_16px.png"),
                   //: Set a custom color to show for the profile in the connection dialog
                   tr("Set custom color"),
                   this,
                   &dlgConnectionProfiles::slot_setCustomColor);
    if (customIconSet || getCustomColor(profileName)) {
        //: Reset the custom picture or color for this profile in the connection dialog and show the default one instead
        menu.addAction(tr("Reset icon"), this, &dlgConnectionProfiles::slot_resetCustomIcon);
    }

    // 4. Non-destructive archive / hide & permanent deletion
    menu.addSeparator();
    if (savedOnDisk && !isSelfTest) {
        const bool archived = isProfileArchivedOnDisk(profileName);
        //: Context menu action to archive or unarchive a saved profile without deleting its files
        auto* pArchiveAct = menu.addAction(archived ? tr("Unarchive profile") : tr("Archive profile"), this, [this, profileName, archived]() {
            if (mpState && mpState->setProfileArchivedFn) {
                mpState->setProfileArchivedFn(profileName, !archived);
            }
        });
        pArchiveAct->setObjectName(qsl("connectionMenuArchive"));
    } else if (!showingOnlyMyProfiles() && !isSelfTest && TGameDetails::findGame(profileName) != TGameDetails::scmDefaultGames.end()) {
        //: Context menu action on Discover games to hide an unwanted catalog game from the directory
        auto* pHideAct = menu.addAction(tr("Hide from directory"), this, [this, profileName]() {
            if (mpState && mpState->setCatalogGameHiddenFn) {
                mpState->setCatalogGameHiddenFn(profileName, true);
            }
        });
        pHideAct->setObjectName(qsl("connectionMenuHide"));
    }

    //: Context menu action to permanently delete a saved profile from disk
    auto* pDeleteAct = menu.addAction(tr("Delete permanently..."), this, &dlgConnectionProfiles::slot_deleteProfile);
    pDeleteAct->setObjectName(qsl("connectionMenuDelete"));
    pDeleteAct->setEnabled(remove_profile_button->isEnabled());

    // Built per call, out of the style pass's reach
    menu.setStyleSheet(uiDesign::menuStyleSheet(uiDesign::themeTokens()));
    uiDesign::letPopupsTakeTheFieldsCorner(&menu);

    menu.exec(globalPos);
}

void dlgConnectionProfiles::slot_setCustomIcon()
{
    const auto profileName = selectedProfileName();
    if (profileName.isEmpty()) {
        return;
    }

    QSettings& settings = *MudletApp::getQSettings();
    QString lastDir = settings.value("lastFileDialogLocation", QDir::homePath()).toString();

    const QString imageLocation = QFileDialog::getOpenFileName(this, tr("Select custom image for profile (should be 120x30)"), lastDir, tr("Images (%1)").arg(qsl("*.png *.gif *.jpg")));
    if (imageLocation.isEmpty()) {
        return;
    }

    lastDir = QFileInfo(imageLocation).absolutePath();
    settings.setValue("lastFileDialogLocation", lastDir);

    const bool success = MudletApp::setProfileIcon(profileName, imageLocation).first;
    if (!success) {
        return;
    }

    // the file dialog ran a nested event loop, so the current item may have moved
    const QString savedPath = MudletApp::getMudletPath(enums::profileDataItemPath, profileName, qsl("profileicon"));
    const auto pItems = findData(*listWidget_profiles, profileName, csmNameRole);
    if (!pItems.isEmpty()) {
        pItems.first()->setData(csmIconPathRole, savedPath);
        pItems.first()->setData(csmIconBrokenRole, false);
    }
    setIconOfListedProfile(profileName, chipIcon(QPixmap(imageLocation), devicePixelRatioF()));
    if (selectedProfileName() == profileName) {
        updateInspectorBanner(profileName, savedPath);
    }
}
void dlgConnectionProfiles::slot_setCustomColor()
{
    const auto profileName = selectedProfileName();
    if (profileName.isEmpty()) {
        return;
    }
    const QColor initial = getCustomColor(profileName).value_or(badgeBackgroundFor(profileName, std::nullopt, uiDesign::themeTokens()));
    QColor color = QColorDialog::getColor(initial);
    if (color.isValid()) {
        auto profileColorPath = MudletApp::getMudletPath(enums::profileDataItemPath, profileName, qsl("profilecolor"));
        QSaveFile file(profileColorPath);
        if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
            qWarning() << "dlgConnectionProfiles: failed to open profile color file for writing:" << file.errorString();
            return;
        }
        auto colorName = color.name();
        file.write(colorName.toUtf8(), colorName.length());
        if (!file.commit()) {
            qDebug() << "dlgConnectionProfiles::slot_setCustomColor: error saving custom icon color: " << file.errorString();
        }
        const auto pItems = findData(*listWidget_profiles, profileName, csmNameRole);
        if (!pItems.isEmpty()) {
            pItems.first()->setData(csmCustomColorRole, color);
        }
        setIconOfListedProfile(profileName, customIcon(profileName, {color}));
        if (selectedProfileName() == profileName) {
            const QString iconPath = hasCustomIcon(profileName) ? MudletApp::getMudletPath(enums::profileDataItemPath, profileName, qsl("profileicon")) : QString();
            updateInspectorBanner(profileName, iconPath);
        }
    }
}
void dlgConnectionProfiles::slot_resetCustomIcon()
{
    const auto profileName = selectedProfileName();
    if (profileName.isEmpty()) {
        return;
    }

    const bool success = MudletApp::resetProfileIcon(profileName).first;
    if (!success) {
        return;
    }
    const QString profileColorPath = MudletApp::getMudletPath(enums::profileDataItemPath, profileName, qsl("profilecolor"));
    if (QFileInfo::exists(profileColorPath) && !QFile::remove(profileColorPath)) {
        // no return: the picture is already gone, so the list still has to be redrawn
        qWarning() << "dlgConnectionProfiles::slot_resetCustomIcon: couldn't remove custom color file" << profileColorPath;
    }

    auto currentRow = listWidget_profiles->currentRow();
    fillout_form();
    listWidget_profiles->setCurrentRow(currentRow);
}

void dlgConnectionProfiles::slot_cancel()
{
    // QDialog::Rejected is the enum value (= 0) return value for a "cancelled"
    // outcome...
    QDialog::done(QDialog::Rejected);
}

// QFile::copy() keeps the source's mode, so the copy of a password file left open to other
// accounts would be open too
static void narrowCopiedSecrets(const QString& profile)
{
    const QDir profileDir(MudletApp::getMudletPath(enums::profileHomePath, profile));
    for (const QString& item : profileDir.entryList(QDir::Files | QDir::Hidden)) {
        if (MudletApp::profileDataItemHoldsSecret(item)) {
            SecureStringUtils::restrictFileToOwner(profileDir.filePath(item));
        }
    }
}

void dlgConnectionProfiles::slot_copyProfile()
{
    if (queueCopyBehindPasswordRead(&dlgConnectionProfiles::slot_copyProfile)) {
        return;
    }

    mCopyingProfile = true;

    QString profile_name;
    QString oldname;
    QListWidgetItem* pItem;
    const auto oldPassword = character_password_entry->text();
    const CopiedProfileData data = captureProfileData();

    if (!copyProfileWidget(profile_name, oldname, pItem)) {
        mCopyingProfile = false;
        return;
    }

    // A default profile (one of the predefined games) only exists in memory, so
    // there is no folder to copy on-disk. Persist the displayed connection data
    // into the new profile the same way saving a profile does, so the copy is
    const QDir dir(MudletApp::getMudletPath(enums::profileHomePath, oldname));
    if (!dir.exists()) {
        saveDefaultProfileCopy(profile_name, data, oldPassword);
        return;
    }

    QApplication::setOverrideCursor(Qt::BusyCursor);
    mpCopyProfile->setText(tr("Copying..."));
    mpCopyProfile->setEnabled(false);
    auto future = QtConcurrent::run(dlgConnectionProfiles::copyFolder, MudletApp::getMudletPath(enums::profileHomePath, oldname), MudletApp::getMudletPath(enums::profileHomePath, profile_name));
    auto watcher = new QFutureWatcher<bool>(this);
    connect(watcher, &QFutureWatcher<bool>::finished, this, [this, profile_name, oldname, oldPassword, watcher]() {
        narrowCopiedSecrets(profile_name);
        const bool copiedAll = watcher->result();
        if (!mProfileList.contains(profile_name)) {
            mProfileList << profile_name;
        }

        writeCatalogDetailsTheFolderLacks(profile_name, oldname);

        // The copy takes every file in the profile directory, and the saved sign-in's record is one
        // of them now that it lives there. Its token is not: that is filed under the profile it was
        // saved for, so the copy would carry an account and a provider with nothing behind them and
        // ask the game to sign that account in again. A copy starts with no saved sign-in, which is
        // what it had before the record moved out of the credential store.
        QFile::remove(GMCPAuthenticator::savedSignInRecordPath(profile_name));

        // The dialog stays usable while the copy runs, and switching the games
        // tab calls fillout_form(), which destroys every item - including the
        // one made for this copy. Also, user-created copies live on "My profiles"
        // rather than "Featured Games", so switch to My profiles when needed.
        if (mpTabBar && !mpTabBar->isHidden() && mpTabBar->currentIndex() != scmMyGamesTab) {
            mpTabBar->setCurrentIndex(scmMyGamesTab);
        }
        auto pCopiedItems = findData(*listWidget_profiles, profile_name, csmNameRole);
        if (pCopiedItems.isEmpty()) {
            // that rebuild scanned the profiles directory before the copy
            // landed in it
            fillout_form();
            pCopiedItems = findData(*listWidget_profiles, profile_name, csmNameRole);
        }
        if (!pCopiedItems.isEmpty()) {
            auto* pCopiedItem = pCopiedItems.first();
            if (mpState && mpState->expandServerGroupForItem(pCopiedItem)) {
                applyFilterVisibility();
            }
            // A quick copy refills within slot_itemClicked()'s double-click guard of its first pick
            const QScopedValueRollback programmaticSelection(mProgrammaticProfileSelection, true);
            if (listWidget_profiles->currentItem() == pCopiedItem) {
                slot_itemClicked(pCopiedItem);
            } else {
                // reaches slot_itemClicked() through currentItemChanged
                listWidget_profiles->setCurrentItem(pCopiedItem);
            }
            // slot_itemClicked() cleared copyProfileWidget()'s selection, which lets typing rename the copy
            profile_name_entry->selectAll();
        }

        // restore the password, which won't be copied by the disk copy if stored in the credential manager
        // Temporarily block textChanged signal to avoid triggering save on programmatic setText
        {
            const QSignalBlocker blocker(character_password_entry);
            character_password_entry->setText(oldPassword);
        }

        if (MudletApp::storingPasswordsSecurely() && !oldPassword.trimmed().isEmpty()) {
            writeSecurePassword(profile_name, oldPassword);
        }
        mCopyingProfile = false;
        mpCopyProfile->setText(tr("Copy"));
        mpCopyProfile->setEnabled(true);
        QApplication::restoreOverrideCursor();
        validateProfile();
        // after validateProfile(), which clears the notification area
        if (!copiedAll) {
            //: Shown in the connection dialog when copying a profile could not copy all of its files, e.g. as the disk is full or the profiles folder is read-only
            showNotification(tr("Could not copy all of the profile's files, so the copy is incomplete."), notificationAreaIconLabelError);
        }
        watcher->deleteLater();
    });
    watcher->setFuture(future);
}

// A catalog game's folder holds only the details the player changed, and a copied or renamed
// profile's own name will not find the rest in the catalog
void dlgConnectionProfiles::writeCatalogDetailsTheFolderLacks(const QString& profileName, const QString& catalogName)
{
    const auto details = TGameDetails::profileData(catalogName);
    for (const auto& [item, value] : details) {
        if (!value.isEmpty() && readProfileData(profileName, item).isEmpty()) {
            writeProfileData(profileName, item, value);
        }
    }
}

dlgConnectionProfiles::CopiedProfileData dlgConnectionProfiles::captureProfileData() const
{
    return {host_name_entry->text(), port_entry->text(), port_ssl_tsl->isChecked() ? Qt::Checked : Qt::Unchecked, login_entry->text(), website_entry->text(), mud_description_textedit->toPlainText()};
}

// Copying a default profile (one of the predefined games) has nothing to copy
// on-disk, because such profiles only exist in memory until saved. Create the
// new profile's folder and persist the captured connection data, so the copy is
// a faithful, functional profile that survives reopening the connection screen.
// url/port/SSL go through the same writers used when saving a profile; the
// remaining fields are written directly.
void dlgConnectionProfiles::saveDefaultProfileCopy(const QString& profileName, const CopiedProfileData& data, const QString& oldPassword)
{
    const QDir dir;
    if (!dir.mkpath(MudletApp::getMudletPath(enums::profileHomePath, profileName))) {
        notificationArea->show();
        notificationAreaIconLabelWarning->show();
        notificationAreaIconLabelError->hide();
        notificationAreaIconLabelInformation->hide();
        notificationAreaMessageBox->show();
        notificationAreaMessageBox->setText(tr("Could not create the new profile folder on your computer."));
        mCopyingProfile = false;
        return;
    }

    mProfileList << profileName;
    // keep the copying flag up to the end: it stops the re-selection below
    // from blanking the password field and stops validateProfile() from
    // flagging the half-filled intermediate states
    mCopyingProfile = true;

    // the copy now exists on disk, so rebuilding the list on "My profiles"
    // shows it like any other saved profile - on a fresh install this also
    // swaps the welcome message for the connection details, which would
    // otherwise leave the copy invisible - then select it and fill in its details
    if (mpTabBar && !mpTabBar->isHidden() && mpTabBar->currentIndex() != scmMyGamesTab) {
        mpTabBar->setCurrentIndex(scmMyGamesTab);
    } else {
        fillout_form();
    }
    const auto pCopiedItems = findData(*listWidget_profiles, profileName, csmNameRole);
    if (!pCopiedItems.isEmpty()) {
        if (mpState && mpState->expandServerGroupForItem(pCopiedItems.first())) {
            applyFilterVisibility();
        }
        listWidget_profiles->setCurrentItem(pCopiedItems.first());
    }

    {
        const QSignalBlocker nameBlocker(profile_name_entry);
        const QSignalBlocker urlBlocker(host_name_entry);
        const QSignalBlocker portBlocker(port_entry);
        const QSignalBlocker sslBlocker(port_ssl_tsl);
        const QSignalBlocker loginBlocker(login_entry);
        profile_name_entry->setText(profileName);
        host_name_entry->setText(data.host);
        port_entry->setText(data.port);
        port_ssl_tsl->setChecked(data.sslTsl == Qt::Checked);
        login_entry->setText(data.login);
        website_entry->setText(data.website);
        website_entry->setVisible(!data.website.isEmpty());
        mud_description_textedit->setPlainText(data.description);
    }
    slot_updateUrl(data.host);
    slot_updatePort(data.port);
    slot_updateSslTslPort(data.sslTsl);
    if (!data.login.isEmpty()) {
        writeProfileData(profileName, qsl("login"), data.login);
    }
    if (!data.website.isEmpty()) {
        writeProfileData(profileName, qsl("website"), data.website);
    }
    if (!data.description.isEmpty()) {
        writeProfileData(profileName, qsl("description"), data.description);
    }
    {
        const QSignalBlocker blocker(character_password_entry);
        character_password_entry->setText(oldPassword);
    }
    if (MudletApp::storingPasswordsSecurely() && !oldPassword.trimmed().isEmpty()) {
        writeSecurePassword(profileName, oldPassword);
    }
    mCopyingProfile = false;
    // validateProfile() clears the notification area, which would hide a detail of the copy that could not be saved
    const auto unsavedChange = mUnsavedChange;
    const QString unsavedMessage = notificationAreaMessageBox->text();
    if (validateProfile() && !unsavedChange.first.isEmpty()) {
        showUnsavedChange(unsavedMessage, unsavedChange.first, unsavedChange.second);
    }
}

void dlgConnectionProfiles::slot_importProfiles()
{
    //: Title of the file picker for importing profiles
    const QString fileName = QFileDialog::getOpenFileName(this,
                                                          tr("Import profiles"),
                                                          QDir::homePath(),
                                                          //: File type filter in the file picker for importing profiles
                                                          tr("Profile archives (*.zip);;All files (*)"));
    if (!fileName.isEmpty()) {
        importProfilesFrom(fileName);
    }
}

namespace {

// One removal at a time, as a CredentialManager runs only one operation
void removeStoredPasswords(QPointer<CredentialManager> manager, QList<std::pair<QString, QString>> pending, std::function<void()> then)
{
    if (!manager || pending.isEmpty()) {
        if (manager) {
            manager->deleteLater();
        }
        then();
        return;
    }
    const auto next = pending.takeFirst();
    manager->removePassword(next.first, next.second, [manager, pending, then, next](bool success, const QString& errorMessage) {
        if (!success) {
            qWarning() << "dlgConnectionProfiles: Failed to clear the" << next.second << "password left under the imported profile's name" << next.first << ":" << errorMessage;
        }
        removeStoredPasswords(manager, pending, then);
    });
}

} // namespace

void dlgConnectionProfiles::importProfilesFrom(const QString& archivePathFileName)
{
    if (mImportingProfiles) {
        return;
    }
    mImportingProfiles = true;
    mpImportProfiles->setEnabled(false);
    //: Shown in place of "Import from file..." in the New button's menu while profiles are being imported
    mpImportProfiles->setText(tr("Importing..."));
    if (mpState && mpState->pImportButton) {
        mpState->pImportButton->setEnabled(false);
        //: Shown on the Import .zip button while profiles are being imported
        mpState->pImportButton->setText(tr("Importing..."));
    }

    // No busy cursor, unlike copying: closing the dialog takes this watcher with
    // it, and nothing would be left to restore the cursor
    auto watcher = new QFutureWatcher<MudletWebImport::Result>(this);
    connect(watcher, &QFutureWatcher<MudletWebImport::Result>::finished, this, [this, watcher]() {
        const MudletWebImport::Result result = watcher->result();
        watcher->deleteLater();
        if (result.error.isEmpty() && MudletApp::storingPasswordsSecurely()) {
            // A profile folder deleted outside Mudlet leaves its passwords stored under its name, which an import may take
            QList<std::pair<QString, QString>> stale;
            for (const auto& name : result.profiles) {
                stale.append({name, qsl("character")});
                stale.append({name, qsl("proxy")});
            }
            removeStoredPasswords(new CredentialManager(nullptr), stale, [dialog = QPointer<dlgConnectionProfiles>(this), result]() {
                if (dialog) {
                    dialog->finishImport(result);
                }
            });
            return;
        }
        finishImport(result);
    });
    watcher->setFuture(QtConcurrent::run(&MudletWebImport::importArchive, archivePathFileName, MudletApp::getMudletPath(enums::profilesPath), qint64{-1}));
}

void dlgConnectionProfiles::finishImport(const MudletWebImport::Result& result)
{
    mImportingProfiles = false;
    mpImportProfiles->setEnabled(true);
    //: Second action of the split button that adds a profile: adds profiles from a .zip file
    mpImportProfiles->setText(tr("Import from file..."));
    if (mpState && mpState->pImportButton) {
        mpState->pImportButton->setEnabled(true);
        //: Visible button beside New in the connection dialog to import profiles from a .zip file
        mpState->pImportButton->setText(tr("Import .zip"));
    }

    if (!result.error.isEmpty()) {
        //: Title of the message shown when importing profiles fails
        QMessageBox::warning(this, tr("Import profiles"), result.error);
        return;
    }

    // They are the player's own now, and easier found there than in the whole catalog
    if (mpTabBar && mpTabBar->currentIndex() != scmMyGamesTab) {
        mpTabBar->setCurrentIndex(scmMyGamesTab);
    }
    fillout_form();
    const auto imported = findData(*listWidget_profiles, result.profiles.constFirst(), csmNameRole);
    if (!imported.isEmpty()) {
        if (mpState && mpState->expandServerGroupForItem(imported.constFirst())) {
            applyFilterVisibility();
        }
        if (listWidget_profiles->currentItem() == imported.constFirst()) {
            slot_itemClicked(imported.constFirst());
        } else {
            listWidget_profiles->setCurrentItem(imported.constFirst());
        }
    }

    QStringList names;
    for (const auto& name : result.profiles) {
        names.append(qsl("<li>%1</li>").arg(name.toHtmlEscaped()));
    }
    //: Shown after importing profiles; %1 lists the profiles that were added. Connect is the button that starts playing.
    QString message = tr("<p>Added to your profiles:</p><ul>%1</ul><p>Pick one and click <b>Connect</b> to play.</p>").arg(names.join(QString()));
    if (!result.warnings.isEmpty()) {
        QStringList warnings;
        for (const auto& warning : result.warnings) {
            warnings.append(qsl("<li>%1</li>").arg(warning.toHtmlEscaped()));
        }
        //: Shown after importing profiles, below the list of what was added; %1 lists what could not be brought over.
        message += tr("<p>Please note:</p><ul>%1</ul>").arg(warnings.join(QString()));
    }
    //: Title of the message shown after importing profiles
    const QString title = tr("Profiles imported");
    if (result.warnings.isEmpty()) {
        QMessageBox::information(this, title, message);
    } else {
        QMessageBox::warning(this, title, message);
    }
}

void dlgConnectionProfiles::dragEnterEvent(QDragEnterEvent* event)
{
    const QList<QUrl> urls = event->mimeData()->urls();
    // Anything local is taken, so that dropping the wrong thing is explained rather than ignored
    if (!mImportingProfiles && !urls.isEmpty() && std::all_of(urls.cbegin(), urls.cend(), [](const QUrl& url) {
            return url.isLocalFile();
        })) {
        event->acceptProposedAction();
        if (mpState && mpState->setDropHighlightFn) {
            mpState->setDropHighlightFn(true);
        }
        return;
    }
    QDialog::dragEnterEvent(event);
}

void dlgConnectionProfiles::dropEvent(QDropEvent* event)
{
    if (mpState && mpState->setDropHighlightFn) {
        mpState->setDropHighlightFn(false);
    }
    const QList<QUrl> urls = event->mimeData()->urls();
    if (urls.isEmpty() || !urls.constFirst().isLocalFile()) {
        QDialog::dropEvent(event);
        return;
    }
    event->acceptProposedAction();
    const QString fileName = urls.constFirst().toLocalFile();
    if (urls.size() == 1 && QFileInfo(fileName).isFile() && fileName.endsWith(qsl(".zip"), Qt::CaseInsensitive)) {
        importProfilesFrom(fileName);
        return;
    }
    //: Title of the message shown when importing profiles fails
    const QString title = tr("Import profiles");
    //: Shown when something other than one .zip file is dropped on the Connect window. Safari and Finder name what macOS users see.
    const QString message = tr("Drop one .zip file exported from Mudlet, Mudlet Web or Mudlet for Android. If your browser unpacked it into a folder (Safari does), "
                               "compress that folder into a .zip first - in Finder, right-click it and choose Compress - then drop the .zip.");
    // Not from within the drop: a nested event loop there keeps Explorer or Finder waiting until it closes
    QTimer::singleShot(0, this, [this, title, message]() {
        QMessageBox::information(this, title, message);
    });
}

void dlgConnectionProfiles::slot_copyOnlySettingsOfProfile()
{
    if (queueCopyBehindPasswordRead(&dlgConnectionProfiles::slot_copyOnlySettingsOfProfile)) {
        return;
    }

    QString profile_name;
    QString oldname;
    QListWidgetItem* pItem;
    const auto oldPassword = character_password_entry->text();
    const CopiedProfileData data = captureProfileData();
    // A full copy may still be running and owns the flag until it finishes
    const bool fullCopyRunning = mCopyingProfile;
    const bool securePasswords = MudletApp::storingPasswordsSecurely();
    // With secure storage the copy's password slot is still empty, so selecting the copy must not blank the field and read it;
    // without, the "password" file the copy takes is what should be read back
    if (securePasswords) {
        mCopyingProfile = true;
    }
    if (!copyProfileWidget(profile_name, oldname, pItem)) {
        mCopyingProfile = fullCopyRunning;
        return;
    }
    const QDir oldProfileDir(MudletApp::getMudletPath(enums::profileHomePath, oldname));
    if (!oldProfileDir.exists()) {
        saveDefaultProfileCopy(profile_name, data, oldPassword);
        mCopyingProfile = fullCopyRunning;
        return;
    }

    const QDir newProfileDir(MudletApp::getMudletPath(enums::profileHomePath, profile_name));
    newProfileDir.mkpath(newProfileDir.path());
    if (!newProfileDir.exists()) {
        qWarning().nospace().noquote() << "dlgConnectionProfiles::slot_copyOnlySettingsOfProfile() ERROR - could not create \"" << newProfileDir.path() << "\".";
        mCopyingProfile = fullCopyRunning;
        // selects another profile, which shows its own details in place of the source's still in the form
        delete pItem;
        //: Shown in the connection dialog when "Copy settings only" could not create the folder for the new profile
        showNotification(tr("Could not create the new profile folder on your computer."), notificationAreaIconLabelError);
        return;
    }

    // copy relevant profile files
    for (const QString& file : {qsl("url"), qsl("port"), qsl("ssl_tsl"), qsl("password"), qsl("login"), qsl("description")}) {
        auto filePath = qsl("%1/%2").arg(MudletApp::getMudletPath(enums::profileHomePath, oldname), file);
        auto newFilePath = qsl("%1/%2").arg(MudletApp::getMudletPath(enums::profileHomePath, profile_name), file);
        QFile::copy(filePath, newFilePath);
    }
    narrowCopiedSecrets(profile_name);

    writeCatalogDetailsTheFolderLacks(profile_name, oldname);
    copyProfileSettingsOnly(oldname, profile_name);

    mProfileList << profile_name;
    {
        // copyProfileWidget() picked this item a moment ago, so the double-click guard would drop this refill
        const QScopedValueRollback programmaticSelection(mProgrammaticProfileSelection, true);
        if (mpTabBar && !mpTabBar->isHidden() && mpTabBar->currentIndex() != scmMyGamesTab) {
            mpTabBar->setCurrentIndex(scmMyGamesTab);
            const auto pCopiedItems = findData(*listWidget_profiles, profile_name, csmNameRole);
            if (!pCopiedItems.isEmpty()) {
                listWidget_profiles->setCurrentItem(pCopiedItems.first());
                slot_itemClicked(pCopiedItems.first());
            }
        } else {
            slot_itemClicked(pItem);
        }
        profile_name_entry->selectAll();
    }

    mCopyingProfile = fullCopyRunning;
    // before the password is saved, as it clears the notification a failed save shows
    validateProfile();
    // the "password" file copied above only holds it when passwords are not stored securely
    if (securePasswords && !oldPassword.trimmed().isEmpty()) {
        writeSecurePassword(profile_name, oldPassword);
    }
}

/*static*/ QString dlgConnectionProfiles::nameForCopy(const QString& name, const QStringList& takenNames)
{
    qsizetype digitsStart = name.size();
    while (digitsStart > 0 && name.at(digitsStart - 1) >= u'0' && name.at(digitsStart - 1) <= u'9') {
        --digitsStart;
    }

    QString stem = name;
    qulonglong number = 0;
    qsizetype width = 0;
    const qsizetype digitCount = name.size() - digitsStart;
    // Counting on past every taken name cannot overflow from 18 digits; a longer number stays in the stem
    if (digitCount > 0 && digitCount <= 18) {
        stem = name.first(digitsStart);
        number = name.sliced(digitsStart).toULongLong();
        width = digitCount;
    }

    QString candidate;
    do {
        candidate = stem + QString::number(++number).rightJustified(width, u'0');
    } while (takenNames.contains(candidate, Qt::CaseInsensitive) || signInRemovalPending(candidate));
    return candidate;
}

bool dlgConnectionProfiles::copyProfileWidget(QString& profile_name, QString& oldname, QListWidgetItem*& pItem) const
{
    profile_name = profile_name_entry->text().trimmed();
    oldname = profile_name;
    if (profile_name.isEmpty()) {
        return false;
    }

    profile_name = nameForCopy(profile_name, mProfileList);

    pItem = new (std::nothrow) QListWidgetItem();
    if (!pItem) {
        return false;
    }
    setItemName(pItem, profile_name);

    // add the new widget in
    listWidget_profiles->addItem(pItem);
    pItem->setIcon(customIcon(profile_name, std::nullopt));
    listWidget_profiles->setCurrentItem(pItem);

    {
        const QSignalBlocker nameBlocker(profile_name_entry);
        profile_name_entry->setText(profile_name);
    }
    profile_name_entry->setFocus();
    profile_name_entry->selectAll();
    profile_name_entry->setReadOnly(false);
    host_name_entry->setReadOnly(false);
    port_entry->setReadOnly(false);

    return true;
}

void dlgConnectionProfiles::copyProfileSettingsOnly(const QString& oldname, const QString& newname)
{
    const QDir oldProfiledir(MudletApp::getMudletPath(enums::profileXmlFilesPath, oldname));
    const QDir newProfiledir(MudletApp::getMudletPath(enums::profileXmlFilesPath, newname));
    newProfiledir.mkpath(newProfiledir.absolutePath());
    // Only copy from a real profile save (*.xml): the newest file of any name could
    // be a leftover QSaveFile temporary from an interrupted save (e.g. "....xml.AbCdEf")
    QStringList entries = oldProfiledir.entryList(QStringList{qsl("*.xml")}, QDir::Files | QDir::NoDotAndDotDot, QDir::Time);
    if (entries.empty()) {
        return;
    }

    auto copySettingsFromFile = oldProfiledir.absoluteFilePath(entries.first());

    pugi::xml_document newProfileXml;
    if (extractSettingsFromProfile(newProfileXml, copySettingsFromFile)) {
        saveProfileCopy(newProfiledir, newProfileXml);
    }
}

bool dlgConnectionProfiles::extractSettingsFromProfile(pugi::xml_document& newProfile, const QString& copySettingsFrom)
{
    pugi::xml_document oldProfile;
    pugi::xml_parse_result const result = oldProfile.load_file(copySettingsFrom.toUtf8().constData());
    if (!result) {
        qWarning() << "dlgConnectionProfiles::copyProfileSettingsOnly() ERROR: couldn't parse" << copySettingsFrom;
        qWarning() << "Parse error: " << result.description() << ", character pos= " << result.offset;
        return false;
    }

    // write header
    auto declaration = newProfile.prepend_child(pugi::node_declaration);
    declaration.append_attribute("version") = "1.0";
    declaration.append_attribute("encoding") = "UTF-8";
    newProfile.append_child(pugi::node_doctype).set_value("MudletPackage");

    // copy /MudletPackage attributes
    auto mudletPackage = newProfile.append_child("MudletPackage");
    const auto attributeNodes = oldProfile.select_nodes("/MudletPackage/attribute::*");
    for (pugi::xpath_node_set::const_iterator it = attributeNodes.begin(); it != attributeNodes.end(); ++it) {
        auto node = *it;
        mudletPackage.append_attribute(node.attribute().name()) = node.attribute().value();
    }

    // remove installed packages/modules
    const auto hostPackageResults = oldProfile.select_nodes("/MudletPackage/HostPackage");
    pugi::xml_node const hostPackage = hostPackageResults.first().node();
    auto host = hostPackage.child("Host");
    host.remove_child("mInstalledPackages");
    host.remove_child("mInstalledModules");

    // copy in the /Mudlet/HostPackage
    mudletPackage.append_copy(hostPackage);
    return true;
}

// The writer a profile save uses: pugixml's own save leaves a carriage return raw, which the reader takes for a line ending.
// It logs a failure with the file name and the reason itself.
void dlgConnectionProfiles::saveProfileCopy(const QDir& newProfiledir, const pugi::xml_document& newProfileXml) const
{
    XMLexport::saveXmlDocToFile(newProfiledir.absoluteFilePath(qsl("Copied profile (settings only).xml")), newProfileXml);
}

void dlgConnectionProfiles::loadProfile(bool alsoConnect)
{
    const QString profile_name = profile_name_entry->text().trimmed();

    if (profile_name.isEmpty()) {
        return;
    }

    recordProfileLaunch(profile_name);

    // Check if the host already exists before calling mudlet::loadProfile()
    Host* pHostBeforeLoad = HostManager::self()->getHost(profile_name);
    bool hostExistedBefore = (pHostBeforeLoad != nullptr);

    if (pHostBeforeLoad) {
        // An open profile read these as it loaded, and its automatic login takes them from it at each connection
        pHostBeforeLoad->setLogin(login_entry->text().trimmed());
        const QString password = character_password_entry->text();
        if (character_password_entry->isModified()) {
            pHostBeforeLoad->setPassTypedByPlayer(password);
        } else if (!password.isEmpty()) {
            // Filled in from the store, not typed; one the dialog left empty may only mean the store could not be read here
            pHostBeforeLoad->setPassFilledInByDialog(password);
        }
    }

    Host* pHost = mudlet::self()->loadProfile(profile_name, alsoConnect, profile_history->currentData().toString());

    // overwrite the generic profile with user supplied name, url and login information
    if (pHost) {
        Host* pActiveHost = mudlet::self()->getActiveHost();

        if (pActiveHost && pActiveHost->getName() == profile_name) {
            // Skip reconnect if mudlet::loadProfile already connected for existing hosts
            if (alsoConnect && hostExistedBefore) {
                QDialog::accept();
                return;
            }
            // Reconnect to the active profile
            pActiveHost->mTelnet.reconnect();
            QDialog::accept();
            return;
        }

        // Skip signal emission if mudlet::loadProfile already handled the connection
        if (alsoConnect && hostExistedBefore) {
            QDialog::accept();
            return;
        }

        pHost->setName(profile_name);

        if (!host_name_entry->text().trimmed().isEmpty()) {
            pHost->setUrl(host_name_entry->text().trimmed());
        } else {
            slot_updateUrl(pHost->getUrl());
        }

        if (!port_entry->text().trimmed().isEmpty()) {
            pHost->setPort(port_entry->text().trimmed().toInt());
        } else {
            slot_updatePort(QString::number(pHost->getPort()));
        }

        if (const QString saved = readProfileData(profile_name, qsl("ssl_tsl")); saved != mSslTslSeen) {
            port_ssl_tsl->setChecked(saved.toInt() == Qt::Checked);
            mSslTslSeen = saved;
        }
        pHost->mSslTsl = port_ssl_tsl->isChecked();

        if (!character_password_entry->text().trimmed().isEmpty()) {
            pHost->setPass(character_password_entry->text().trimmed());
        }
        // Note: If password field is empty, we don't call slot_updatePassword() because:
        // 1. The host's password was already loaded via Host::loadSecuredPassword()
        // 2. Calling slot_updatePassword with empty password would delete the stored password
        // 3. slot_updatePassword reads profile from list widget which could mismatch

        if (!login_entry->text().trimmed().isEmpty()) {
            pHost->setLogin(login_entry->text().trimmed());
        } else {
            slot_updateLogin(pHost->getLogin());
        }

        // This settings also need to be configured, note that the only time not to
        // save the setting is on profile loading. Only override the default UTF-8
        // encoding if a saved encoding exists:
        const QByteArray savedEncoding = readProfileData(profile_name, qsl("encoding")).toUtf8();
        if (!savedEncoding.isEmpty()) {
            pHost->mTelnet.setEncoding(savedEncoding, false);
        }
        // Needed to ensure setting is correct on start-up:
        pHost->setWideAmbiguousEAsianGlyphs(pHost->getWideAmbiguousEAsianGlyphsControlState());
        pHost->setAutoReconnect(auto_reconnect->isChecked());

        // This also writes the value out to the profile's base directory:
        Discord::self()->setApplicationID(pHost, mDiscordApplicationId);
    }

    emit signal_load_profile(profile_name, alsoConnect);
    QDialog::accept();
}

bool dlgConnectionProfiles::validateProfile()
{
    bool valid = true;

    // don't validate url duplication during copy, as information will already exist when we try to set it
    if (mCopyingProfile) {
        return true;
    }

    // The form is locked while the dialog waits for the keychain, so nothing in it has changed
    // since it was last validated - but a field losing the focus as it is locked still asks, and
    // an answer would hand Connect and Offline back and clear the notice in the middle of the wait
    if (mKeychainWaitShown) {
        return validName && validUrl && validPort;
    }

    // While a newly opened New Profile draft has not yet been edited by the user, keep the form calm
    // instead of immediately flashing red borders and bottom alerts before they type anything.
    if (mpState && mpState->suppressInitialNewProfileErrors) {
        clearNotificationArea();
        setFieldState(profile_name_entry, QString());
        setFieldState(port_entry, QString());
        setFieldState(host_name_entry, QString());
        validName = false;
        validUrl = false;
        validPort = false;
        if (offline_button) {
            offline_button->setEnabled(false);
            offline_button->setAccessibleDescription(btn_connOrLoad_disabled_accessDesc);
        }
        if (connect_button) {
            connect_button->setEnabled(false);
            connect_button->setAccessibleDescription(btn_connOrLoad_disabled_accessDesc);
        }
        return false;
    }

    validName = true, validPort = true, validUrl = true;
    // Written once at the end: setText() on a corrected field re-enters this function, and the
    // outer pass's reading has to be the one left showing
    QString nameState;
    QString portState;
    QString hostState;
    QString nameError;
    QString hostError;
    QString portError;

    clearNotificationArea();

    QListWidgetItem* pItem = listWidget_profiles->currentItem();

    if (pItem) {
        QString name = profile_name_entry->text().trimmed();

        // Only check the characters of a new or edited name: a profile folder
        // already on disk may have been created outside of Mudlet (e.g. by a
        // file manager copying a folder) with characters we would not permit
        // for a new name - such a profile must still be loadable. Comparing
        // against the trimmed item name covers folders with leading/trailing
        // whitespace too, as the entered name always arrives trimmed. Names
        // the rest of Mudlet cannot work with get no exemption: renaming them
        // is worse for the user than a profile whose password never saves.
        // "." and ".." name something that exists without being a profile, so
        // the exemption needs a folder that is genuinely the profile's own.
        const QString selectedName = pItem->data(csmNameRole).toString();
        const QString selectedFolder = profileFolderPath(MudletApp::getMudletPath(enums::profilesPath), selectedName);
        const bool nameIsFolderOnDisk = (name == selectedName.trimmed()) && !selectedFolder.isEmpty() && QDir(selectedFolder).exists();
        const bool nameUnchangedAndOnDisk = nameIsFolderOnDisk && MudletApp::profileNameUsableAsIs(name);
        // Nothing has been typed over the placeholder New puts in the name field yet
        const bool unnamedNewProfile = !nameIsFolderOnDisk && selectedName == tr("new profile name") && name == selectedName;
        const QChar invalidChar = nameUnchangedAndOnDisk ? QChar() : MudletApp::firstInvalidProfileNameChar(name);
        if (!invalidChar.isNull()) {
            notificationAreaIconLabelWarning->show();
            notificationAreaMessageBox->setText(
                    qsl("%1\n%2\n%3\n")
                            .arg(notificationAreaMessageBox->text(), tr("The %1 character is not permitted. Use one of the following:").arg(invalidChar), MudletApp::scmAllowedProfileNameChars));
            name.remove(invalidChar);
            profile_name_entry->setText(name);
            nameState = qsl("error");
            //: Inline caption shown directly under Profile name when a disallowed character was typed; %1 is the character
            nameError = tr("Character \"%1\" is not permitted in a profile name.").arg(invalidChar);
            validName = false;
            valid = false;
        } else if (!nameIsFolderOnDisk && !name.isEmpty() && !MudletApp::profileNameUsableAsIs(name)) {
            // Nothing to strip here, unlike the branch above: the characters
            // are all permitted, it is the whole name that cannot be a folder
            notificationAreaIconLabelWarning->show();
            notificationAreaMessageBox->setText(
                    qsl("%1\n%2\n")
                            .arg(notificationAreaMessageBox->text(),
                                 //: Shown when a profile name would not name a folder of its own. Keep the quoted dots as they are, they are literal characters the user typed
                                 tr("A profile name cannot be \".\" or contain \"..\", as those refer to other folders on your computer. Please pick a different name.")));
            nameState = qsl("error");
            //: Inline caption shown under Profile name when the user enters "." or ".."
            nameError = tr("Profile name cannot be \".\" or contain \"..\".");
            validName = false;
            valid = false;
        }

        // see if there is an edit that already uses a similar name
        if ((QString::compare(pItem->data(csmNameRole).toString(), name, Qt::CaseInsensitive) != 0) && mProfileList.contains(name, Qt::CaseInsensitive)) {
            notificationAreaIconLabelError->show();
            notificationAreaMessageBox->setText(qsl("%1\n%2").arg(notificationAreaMessageBox->text(), tr("This profile name is already in use.")));
            nameState = qsl("error");
            //: Inline caption shown under Profile name when another profile already uses that name
            nameError = tr("This profile name is already in use.");
            validName = false;
            valid = false;
        }

        if (signInRemovalPending(name)) {
            notificationAreaIconLabelError->show();
            notificationAreaMessageBox->setText(
                    qsl("%1\n%2").arg(notificationAreaMessageBox->text(),
                                      //: Shown after a profile is removed, while its saved sign-in is still being deleted from the password store; it clears by itself when that finishes
                                      tr("A profile with this name was just removed, and its saved sign-in is still being deleted. This will clear on its own in a moment.")));
            nameState = qsl("error");
            //: Inline caption shown under Profile name while a removed profile's keychain entry is still being deleted
            nameError = tr("Saved sign-in for this name is still being removed.");
            validName = false;
            valid = false;
        }

        const QString port = port_entry->text().trimmed();
        const bool portIsDigits = port.indexOf(QRegularExpression(qsl("^\\d+$")), 0) != -1;
        if (!port.isEmpty() && !portIsDigits) {
            QString val = port;
            val.chop(1);
            port_entry->setText(val);
            notificationAreaIconLabelError->show();
            notificationAreaMessageBox->setText(qsl("%1\n%2").arg(notificationAreaMessageBox->text(), tr("You have to enter a number. Other characters are not permitted.")));
            portState = qsl("error");
            //: Inline caption shown under Port when a non-numeric character was entered
            portError = tr("You have to enter a number. Other characters are not permitted.");
            validPort = false;
            valid = false;
        }

        bool ok;
        const int num = port.trimmed().toInt(&ok);
        // Digits that do not fit an int are too high as well; not 0, which the tutorial's profile is given
        if (portIsDigits && (!ok || (num > 0 && !MudletApp::gamePortUsable(num)))) {
            notificationAreaIconLabelError->show();
            notificationAreaMessageBox->setText(qsl("%1\n%2\n\n")
                                                        .arg(notificationAreaMessageBox->text(),
                                                             //: Shown in the connection dialog when the port typed is too high for one a game server can use
                                                             tr("Port number must be 65535 or less.")));
            portState = qsl("error");
            //: Inline caption shown directly under Port when the number exceeds 65535
            portError = tr("Port number must be 65535 or less.");
            validPort = false;
            valid = false;
        }

#if defined(QT_NO_SSL)
        port_ssl_tsl->setEnabled(false);
        port_ssl_tsl->setToolTip(utils::richText(tr("Mudlet is not configured for secure connections.")));
        if (port_ssl_tsl->isChecked()) {
            notificationAreaIconLabelError->show();
            notificationAreaMessageBox->setText(qsl("%1\n%2\n\n").arg(notificationAreaMessageBox->text(), tr("Mudlet is not configured for secure connections.")));
            port_ssl_tsl->setEnabled(true);
            //: Inline caption shown under Port when TLS is selected without SSL support
            portError = tr("Mudlet is not configured for secure connections.");
            validPort = false;
            valid = false;
        }
#else
        if (!QSslSocket::supportsSsl()) {
            if (port_ssl_tsl->isChecked()) {
                notificationAreaIconLabelError->show();
                notificationAreaMessageBox->setText(qsl("%1\n%2\n\n").arg(notificationAreaMessageBox->text(), tr("Mudlet can not load support for secure connections.")));
                //: Inline caption shown under Port when TLS is selected but OpenSSL/TLS backend failed to load
                portError = tr("Mudlet can not load support for secure connections.");
                validPort = false;
                valid = false;
            }
        } else {
            port_ssl_tsl->setEnabled(true);
            port_ssl_tsl->setToolTip(QString());
        }
#endif

        QUrl check;
        const QString url = host_name_entry->text().trimmed();
        check.setHost(url);

        if (unnamedNewProfile) {
            notificationAreaIconLabelWarning->show();
            notificationAreaMessageBox->setText(qsl("%1\n%2\n\n")
                                                        .arg(notificationAreaMessageBox->text(),
                                                             url.isEmpty()
                                                                     //: Shown in the connection dialog after New, while the profile still has neither a name of its own nor a game server address
                                                                     ? tr("Please enter a name for this profile and the address of the game server to connect to it.")
                                                                     //: Shown in the connection dialog after New, while the profile still has no name of its own
                                                                     : tr("Please enter a name for this profile.")));
            validName = false;
            valid = false;
        } else if (url.isEmpty()) {
            notificationAreaIconLabelWarning->show();
            notificationAreaMessageBox->setText(
                    qsl("%1\n%2\n\n")
                            .arg(notificationAreaMessageBox->text(),
                                 //: Shown in the connection dialog when a profile has no game server address. "Offline" is the dialog's own button and should be translated the same way it is
                                 tr("Please enter the address of the game server to connect to it. Without one this profile can still be opened with the Offline button.")));
        }
        if (url.isEmpty()) {
            hostState = qsl("error");
            //: Inline caption shown under Server address when the host is blank
            hostError = tr("Enter a server address to connect (Offline still works).");
            validUrl = false;
            valid = false;
        }

        if (!check.isValid()) {
            notificationAreaIconLabelError->show();
            notificationAreaMessageBox->setText(qsl("%1\n%2\n\n%3").arg(notificationAreaMessageBox->text(), tr("Please enter the URL or IP address of the Game server."), check.errorString()));
            hostState = qsl("error");
            //: Inline caption shown under Server address when the URL/host syntax is invalid
            hostError = tr("Please enter a valid server URL or IP address.");
            validUrl = false;
            valid = false;
        }

        // Need to reject raw IP addresses (of either version 4 or 6 type) as
        // it is very unlikely that the Security Certificates include them as
        // a Host Name.
        if (port_ssl_tsl->isChecked() && (cTelnet::isRawIPv4Address(url) || cTelnet::isRawIPv6Address(url))) {
            notificationAreaIconLabelError->show();
            // As the only tags are not on the first line the default
            // Qt::AutoFormat won't detect that rich-text is present in this text!
            notificationAreaMessageBox->setTextFormat(Qt::RichText);
            /*: Please use two line-feeds after the first line so the second
 line can be italicised and spaced out - if appropriate for
 the locale.*/
            notificationAreaMessageBox->setText(qsl("%1%2\n\n%3")
                                                        .arg(!notificationAreaMessageBox->text().isEmpty() ? notificationAreaMessageBox->text().append(QChar::LineFeed) : QString(),
                                                             tr("Please enter the URL of the Game server.\n\n"
                                                                "<i>SSL/TLS connections require a URL, as an IP address is not a suitable "
                                                                "identifier for the certification of the Game Server.</i>"),
                                                             check.errorString()));
            hostState = qsl("error");
            //: Inline caption shown under Server address when TLS is enabled with a raw IP address
            hostError = tr("TLS requires a domain name rather than a raw IP address.");
            validUrl = false;
            valid = false;
        }

        setFieldState(profile_name_entry, nameState);
        setFieldState(port_entry, portState);
        setFieldState(host_name_entry, hostState);
        if (mpState) {
            RedesignState::setInlineError(mpState->pNameErrorLabel, nameError);
            RedesignState::setInlineError(mpState->pHostErrorLabel, hostError);
            RedesignState::setInlineError(mpState->pPortErrorLabel, portError);
        }

        if (valid) {
            clearNotificationArea();
            validName = true;
            validPort = true;
            validUrl = true;

            if (offline_button) {
                offline_button->setEnabled(true);
                offline_button->setToolTip(utils::richText(tr("Load profile without connecting.")));
                offline_button->setAccessibleDescription(btn_load_enabled_accessDesc);
            }
            if (connect_button) {
                connect_button->setEnabled(true);
                connect_button->setToolTip(QString());
                connect_button->setAccessibleDescription(btn_connect_enabled_accessDesc);
                updateConnectButtonAppearance(selectedName);
            }
            return true;
        }
        // Each problem above is added between line breaks, which leaves blank lines over and under the words
        notificationAreaMessageBox->setText(notificationAreaMessageBox->text().trimmed());
        if (!notificationAreaMessageBox->text().isEmpty()) {
            notificationArea->show();
            notificationAreaMessageBox->show();
        }
        // Opening a profile needs nothing but a name that can be a folder of
        // its own: Mudlet already opens a profile with no server address
        // (--profile <name> --offline does), and a profile kept for package
        // development, log reading or one whose url file was lost never has
        // one. Refusing those left them listed under My games and unreachable,
        // with nothing said - a disabled button cannot explain itself, as Qt
        // does not deliver a tooltip to one. What is missing is in the
        // notification area above instead.
        if (offline_button) {
            const bool nameUsable = validName && !name.isEmpty();
            offline_button->setEnabled(nameUsable);
            offline_button->setToolTip(utils::richText(nameUsable ? tr("Load profile without connecting.") : tr("Please set a valid profile name before loading.")));
            offline_button->setAccessibleDescription(nameUsable ? btn_load_enabled_accessDesc : btn_connOrLoad_disabled_accessDesc);
        }
        if (connect_button) {
            connect_button->setEnabled(false);
            connect_button->setToolTip(utils::richText(tr("Please set a valid profile name, game server address and the game port before connecting.")));
            connect_button->setAccessibleDescription(btn_connOrLoad_disabled_accessDesc);
            updateConnectButtonAppearance(selectedName);
        }
        return false;
    }
    return false;
}

// QFile::copy() dates a copy by when it was made on some platforms, and loading a profile or its
// map picks the newest save by that date, which would then be whichever was copied last
static void keepModificationTime(const QString& source, const QString& copy)
{
    const QDateTime modified = QFileInfo(source).lastModified(QTimeZone::UTC);
    QFile file(copy);
    // Not WriteOnly, which would truncate the copy
    if (!file.open(QIODevice::ReadWrite) || !file.setFileTime(modified, QFileDevice::FileModificationTime)) {
        qWarning().noquote() << "dlgConnectionProfiles::copyFolder(...) WARNING - could not give" << copy << "the modification time of" << source << "-" << file.errorString();
    }
}

// credit: http://www.qtcentre.org/archive/index.php/t-23469.html
bool dlgConnectionProfiles::copyFolder(const QString& sourceFolder, const QString& destFolder)
{
    const QDir sourceDir(sourceFolder);
    if (!sourceDir.exists()) {
        return false;
    }

    const QDir destDir(destFolder);
    if (!destDir.exists() && !destDir.mkdir(destFolder)) {
        return false;
    }
    bool copiedAll = true;
    QStringList files = sourceDir.entryList(QDir::Files);
    for (const QString& file : std::as_const(files)) {
        const QString srcName = sourceFolder + QDir::separator() + file;
        const QString destName = destFolder + QDir::separator() + file;
        if (QFile::copy(srcName, destName)) {
            keepModificationTime(srcName, destName);
        } else {
            copiedAll = false;
        }
    }
    files.clear();
    files = sourceDir.entryList(QDir::AllDirs | QDir::NoDotAndDotDot);
    for (const QString& file : std::as_const(files)) {
        const QString srcName = sourceFolder + QDir::separator() + file;
        const QString destName = destFolder + QDir::separator() + file;
        copiedAll = copyFolder(srcName, destName) && copiedAll;
    }
    return copiedAll;
}

// As it is wired to the triggered() signal it is only called that way when
// the user clicks on the action, and not when setChecked() is used.
void dlgConnectionProfiles::slot_togglePasswordVisibility(const bool showPassword)
{
    if (mpAction_revealPassword->isChecked() != showPassword) {
        // This will only be reached and needed by a call NOT prompted by the
        // user clicking on the icon - i.e. either when a different profile is
        // selected or when called from the constructor:
        mpAction_revealPassword->setChecked(showPassword);
    }

    if (mpAction_revealPassword->isChecked()) {
        character_password_entry->setEchoMode(QLineEdit::Normal);
        // In practice I could not get the icon to change based upon supplying
        // different QPixmaps for the QIcon for different states - so let's do it
        // directly:
        mpAction_revealPassword->setIcon(QIcon::fromTheme(qsl("password-show-on"), QIcon(qsl(":/icons/password-show-on.png"))));
        mpAction_revealPassword->setToolTip(utils::richText(tr("Click to hide the password; it will also hide if another profile is selected.")));
    } else {
        character_password_entry->setEchoMode(QLineEdit::Password);
        mpAction_revealPassword->setIcon(QIcon::fromTheme(qsl("password-show-off"), QIcon(qsl(":/icons/password-show-off.png"))));
        mpAction_revealPassword->setToolTip(utils::richText(tr("Click to reveal the password for this profile.")));
    }
}

QList<QListWidgetItem*> dlgConnectionProfiles::findData(const QListWidget& listWidget, const QVariant& what, const int role) const
{
    QList<QListWidgetItem*> results;
    for (int index = 0, total = listWidget.count(); index < total; ++index) {
        if (listWidget.item(index)->data(role) == what) {
            results.append(listWidget.item(index));
        }
    }
    return results;
}

QList<int> dlgConnectionProfiles::findProfilesBeginningWith(const QString& what) const
{
    QList<int> results;
    for (int index = 0, total = listWidget_profiles->count(); index < total; ++index) {
        if (listWidget_profiles->item(index)->data(csmNameRole).toString().startsWith(what, Qt::CaseInsensitive)) {
            results.append(index);
        }
    }
    return results;
}

void dlgConnectionProfiles::setItemName(QListWidgetItem* pI, const QString& name) const
{
    if (!pI) {
        // Avoid any problems should the supplied argument be a nullptr:
        return;
    }

    pI->setData(csmNameRole, name);
    pI->setText(name);
    pI->setData(Qt::AccessibleTextRole, item_profile_accessName.arg(name));
    pI->setData(Qt::AccessibleDescriptionRole, item_profile_accessDesc);
}

void dlgConnectionProfiles::setupMudProfile(QListWidgetItem* pItem, const QString& mudServer, const QString& serverDescription, const QString& iconFileName)
{
    setItemName(pItem, mudServer);
    pItem->setData(csmIsCatalogRole, TGameDetails::findGame(mudServer) != TGameDetails::scmDefaultGames.end());
    pItem->setData(csmHasSavedFolderRole, mProfileList.contains(mudServer, scmProfileFsCase) && mudServer != scmSelfTestProfile);

    listWidget_profiles->addItem(pItem);
    // Only the "Mudlet self-test" entry has no catalog artwork, and it is deliberately kept out of
    // players' way (https://github.com/Mudlet/Mudlet/issues/6443), so leaving it invisible is fine. Named
    // artwork that won't load gets a name plate and a warning, as nothing else would show it is broken
    bool iconLoaded = true;
    if (hasCustomIcon(mudServer)) {
        iconLoaded = setCustomIcon(mudServer, pItem);
    } else if (const auto customColor = getCustomColor(mudServer)) {
        pItem->setData(csmIconPathRole, QString());
        pItem->setData(csmIconBrokenRole, false);
        pItem->setData(csmCustomColorRole, *customColor);
        pItem->setIcon(customIcon(mudServer, customColor));
    } else if (!iconFileName.isEmpty()) {
        if (const QPixmap pixmap(iconFileName); pixmap.isNull()) {
            qWarning() << mudServer << "doesn't have a valid icon";
            iconLoaded = false;
            pItem->setData(csmIconPathRole, QString());
            pItem->setData(csmIconBrokenRole, true);
            pItem->setIcon(customIcon(mudServer, getCustomColor(mudServer)));
        } else {
            pItem->setData(csmIconPathRole, iconFileName);
            pItem->setData(csmIconBrokenRole, false);
            pItem->setIcon(chipIcon(pixmap, devicePixelRatioF()));
        }
    } else {
        pItem->setData(csmIconPathRole, QString());
        pItem->setData(csmIconBrokenRole, false);
    }
    setItemTooltip(pItem, serverDescription, iconLoaded);
}

QIcon dlgConnectionProfiles::customIcon(const QString& text, const std::optional<QColor>& backgroundColor) const
{
    const uiDesign::ThemeTokens tokens = uiDesign::themeTokens();
    const qreal ratio = qMax(1.0, devicePixelRatioF());
    const QSize logicalSize(scmProfileChipWidth, scmProfileChipHeight);
    const QSize physicalSize(qRound(logicalSize.width() * ratio), qRound(logicalSize.height() * ratio));

    QPixmap plate(physicalSize);
    plate.setDevicePixelRatio(ratio);
    plate.fill(Qt::transparent);

    QPainter painter(&plate);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::TextAntialiasing, true);

    const QRectF bounds(0.0, 0.0, logicalSize.width(), logicalSize.height());
    QPainterPath corner;
    corner.addRoundedRect(bounds, uiDesign::scmRadiusChip, uiDesign::scmRadiusChip);
    painter.setClipPath(corner);
    painter.fillRect(bounds, tokens.card);

    // Compact muted monogram badge on the left, keeping all name text on the neutral card surface
    constexpr int badgeSize = 22;
    constexpr int pad = 4;
    const QPixmap badge = monogramBadgePixmap(text, backgroundColor, QSize(badgeSize, badgeSize), ratio, tokens);
    painter.drawPixmap(QRect(pad, (logicalSize.height() - badgeSize) / 2, badgeSize, badgeSize), badge);

    QFont labelFont = QApplication::font();
    labelFont.setPointSize(uiDesign::typeSize(uiDesign::TypeStep::Caption));
    labelFont.setWeight(QFont::Medium);
    const QFontMetrics fm(labelFont);
    const QRect textRect(pad + badgeSize + 6, 0, logicalSize.width() - (pad + badgeSize + 10), logicalSize.height());
    painter.setFont(labelFont);
    painter.setPen(tokens.text);
    painter.drawText(textRect, Qt::AlignLeft | Qt::AlignVCenter, fm.elidedText(text, Qt::ElideRight, textRect.width()));

    painter.setPen(QPen(tokens.border, 1.0));
    painter.setBrush(Qt::NoBrush);
    painter.drawRoundedRect(bounds.adjusted(0.5, 0.5, -0.5, -0.5), uiDesign::scmRadiusChip - 0.5, uiDesign::scmRadiusChip - 0.5);

    return QIcon(plate);
}

void dlgConnectionProfiles::refreshProfileIcons()
{
    const qreal ratio = devicePixelRatioF();
    for (int i = 0, total = listWidget_profiles->count(); i < total; ++i) {
        auto* pItem = listWidget_profiles->item(i);
        if (!pItem || pItem->icon().isNull()) {
            continue;
        }
        const QString name = pItem->data(csmNameRole).toString();
        const QString iconPath = pItem->data(csmIconPathRole).toString();
        if (!iconPath.isEmpty()) {
            if (const QPixmap source(iconPath); !source.isNull()) {
                pItem->setIcon(chipIcon(source, ratio));
                continue;
            }
        }
        const QVariant colorData = pItem->data(csmCustomColorRole);
        const std::optional<QColor> customColor = colorData.canConvert<QColor>() && colorData.value<QColor>().isValid() ? std::optional<QColor>(colorData.value<QColor>()) : std::nullopt;
        pItem->setIcon(customIcon(name, customColor));
    }
}

void dlgConnectionProfiles::updateInspectorBanner(const QString& profileName, const QString& iconPath)
{
    if (mpState) {
        mpState->lastBannerProfileName = profileName;
        mpState->lastBannerIconPath = iconPath;
    }
    if (!mpInspectorBanner) {
        return;
    }
    if (!welcome_message->isHidden() || profileName.isEmpty()) {
        mpInspectorBanner->hide();
        mpInspectorBanner->setPixmap(QPixmap());
        return;
    }

    const uiDesign::ThemeTokens tokens = uiDesign::themeTokens();
    const int availWidth = (mpState && mpState->pInspectorScroll && mpState->pInspectorScroll->viewport()->width() > 160) ? (mpState->pInspectorScroll->viewport()->width() - 4)
                                                                                                                          : qMax(240, widget_topRight->width() - 16);
    const int bannerWidth = qMax(220, availWidth);
    const QString folder = profileFolderPath(MudletApp::getMudletPath(enums::profilesPath), profileName);
    const bool editableSavedProfile = profileName != scmSelfTestProfile && !folder.isEmpty() && QDir(folder).exists();

    if (iconPath.isEmpty()) {
        const auto customColor = getCustomColor(profileName);
        if (!customColor.has_value()) {
            mpInspectorBanner->hide();
            mpInspectorBanner->setPixmap(QPixmap());
            return;
        }
        // Render a crisp themed monogram banner swatch when the user set a custom accent color without a banner image
        const int swatchH = 56;
        mpInspectorBanner->setFixedHeight(swatchH);
        mpInspectorBanner->setPixmap(monogramBadgePixmap(profileName, customColor, QSize(bannerWidth, swatchH), devicePixelRatioF(), tokens));
        mpInspectorBanner->setCursor(editableSavedProfile ? Qt::PointingHandCursor : Qt::ArrowCursor);
        //: Tooltip on the inspector banner when clicking lets the user customize banner image or accent color
        mpInspectorBanner->setToolTip(editableSavedProfile ? utils::richText(tr("Click to customize banner image or accent color")) : QString());
        mpInspectorBanner->show();
        return;
    }

    const QPixmap source(iconPath);
    if (source.isNull()) {
        mpInspectorBanner->hide();
        mpInspectorBanner->setPixmap(QPixmap());
        return;
    }

    // Keep artwork crisp and completely uncropped across both narrow (340px) and ultra-wide (850px+)
    // inspector panes by framing it at <= 2x native resolution over an edge-matched backdrop.
    const int preferredHeight = qRound((source.height() / qMax(1.0, source.devicePixelRatio())) * 2.0) + 12;
    const int bannerHeight = qBound(56, preferredHeight, 76);
    mpInspectorBanner->setFixedHeight(bannerHeight);
    mpInspectorBanner->setPixmap(containedBannerPixmap(source, QSize(bannerWidth, bannerHeight), devicePixelRatioF(), tokens.border, tokens.card, uiDesign::scmRadiusPanel, 2.0, 12, 6));
    mpInspectorBanner->setCursor(editableSavedProfile ? Qt::PointingHandCursor : Qt::ArrowCursor);
    mpInspectorBanner->setToolTip(editableSavedProfile ? utils::richText(tr("Click to customize banner image or accent color")) : QString());
    mpInspectorBanner->show();
}

QString dlgConnectionProfiles::formatRelativeTimestamp(const QDateTime& when, const QDateTime& now)
{
    if (!when.isValid()) {
        return {};
    }

    const qint64 secs = when.secsTo(now);
    if (secs < 60) {
        //: Relative timestamp for a profile played less than a minute ago
        return tr("Just now");
    }
    if (secs < 3600) {
        //: Relative timestamp for a profile played %1 minutes ago (short form)
        return tr("%1m ago").arg(secs / 60);
    }
    const qint64 days = when.date().daysTo(now.date());
    if (days <= 0) {
        //: Relative timestamp for a profile played %1 hours ago (short form)
        return tr("%1h ago").arg(qMax<qint64>(1, secs / 3600));
    }
    if (days == 1) {
        //: Relative timestamp for a profile played yesterday
        return tr("Yesterday");
    }
    if (days < 7) {
        //: Relative timestamp for a profile played %1 days ago (short form)
        return tr("%1d ago").arg(days);
    }
    if (days < 35) {
        //: Relative timestamp for a profile played %1 weeks ago (short form)
        return tr("%1w ago").arg(qMax<qint64>(1, days / 7));
    }

    const QLocale locale = mudlet::self() ? mudlet::self()->getUserLocale() : QLocale::system();
    if (when.date().year() == now.date().year()) {
        return locale.toString(when.date(), qsl("MMM d"));
    }
    return locale.toString(when.date(), qsl("MMM d, yyyy"));
}

QDateTime dlgConnectionProfiles::lastPlayedForProfile(const QString& profileName)
{
    if (profileName.isEmpty() || profileName == scmSelfTestProfile) {
        return {};
    }

    QDateTime best;
    const QString xmlDirPath = MudletApp::getMudletPath(enums::profileXmlFilesPath, profileName);
    const QFileInfo dirInfo(xmlDirPath);
    if (dirInfo.exists()) {
        best = dirInfo.lastModified();
        const QDir xmlDir(xmlDirPath);
        const QFileInfoList xmlFiles = xmlDir.entryInfoList(QStringList{qsl("*.xml")}, QDir::Files | QDir::NoDotAndDotDot, QDir::Time);
        if (!xmlFiles.isEmpty() && xmlFiles.first().lastModified().isValid() && (!best.isValid() || xmlFiles.first().lastModified() > best)) {
            best = xmlFiles.first().lastModified();
        }
    }

    if (auto* pSettings = MudletApp::getQSettings()) {
        pSettings->beginGroup(QLatin1String(scmSettingsGroup_lastPlayed));
        const QVariant recorded = pSettings->value(profileName);
        pSettings->endGroup();
        if (recorded.isValid()) {
            const qint64 epoch = recorded.toLongLong();
            if (epoch > 0) {
                const QDateTime dt = QDateTime::fromSecsSinceEpoch(epoch);
                if (dt.isValid() && (!best.isValid() || dt > best)) {
                    best = dt;
                }
            }
        }
    }

    return best;
}

int dlgConnectionProfiles::playCountForProfile(const QString& profileName)
{
    if (profileName.isEmpty() || profileName == scmSelfTestProfile) {
        return 0;
    }

    int recorded = 0;
    if (auto* pSettings = MudletApp::getQSettings()) {
        pSettings->beginGroup(QLatin1String(scmSettingsGroup_playCount));
        recorded = pSettings->value(profileName, 0).toInt();
        pSettings->endGroup();
    }

    const QDir xmlDir(MudletApp::getMudletPath(enums::profileXmlFilesPath, profileName));
    const int xmlCount = xmlDir.exists() ? static_cast<int>(xmlDir.entryList(QStringList{qsl("*.xml")}, QDir::Files | QDir::NoDotAndDotDot).size()) : 0;
    return qMax(recorded, xmlCount);
}

void dlgConnectionProfiles::recordProfileLaunch(const QString& profileName)
{
    if (profileName.isEmpty() || profileName == scmSelfTestProfile) {
        return;
    }
    auto* pSettings = MudletApp::getQSettings();
    if (!pSettings) {
        return;
    }

    pSettings->beginGroup(QLatin1String(scmSettingsGroup_lastPlayed));
    pSettings->setValue(profileName, QDateTime::currentSecsSinceEpoch());
    pSettings->endGroup();

    const int currentCount = playCountForProfile(profileName);
    pSettings->beginGroup(QLatin1String(scmSettingsGroup_playCount));
    pSettings->setValue(profileName, currentCount + 1);
    pSettings->endGroup();
}

QStringList dlgConnectionProfiles::pinnedProfiles() const
{
    auto* pSettings = MudletApp::getQSettings();
    if (!pSettings) {
        return {};
    }
    return pSettings->value(QLatin1String(scmSettingsKey_pinnedProfiles)).toStringList();
}

bool dlgConnectionProfiles::isProfilePinned(const QString& profileName) const
{
    return !profileName.isEmpty() && pinnedProfiles().contains(profileName);
}

void dlgConnectionProfiles::togglePinProfile(const QString& profileName)
{
    if (profileName.isEmpty() || profileName == scmSelfTestProfile) {
        return;
    }
    auto* pSettings = MudletApp::getQSettings();
    if (!pSettings) {
        return;
    }
    QStringList pinned = pSettings->value(QLatin1String(scmSettingsKey_pinnedProfiles)).toStringList();
    if (pinned.contains(profileName)) {
        pinned.removeAll(profileName);
    } else {
        pinned.append(profileName);
    }
    pSettings->setValue(QLatin1String(scmSettingsKey_pinnedProfiles), pinned);

    const QString keepSelected = selectedProfileName();
    sortProfileListItems();
    updateQuickFiltersVisibility();
    applyFilterVisibility();
    if (!keepSelected.isEmpty()) {
        const auto items = findData(*listWidget_profiles, keepSelected, csmNameRole);
        if (!items.isEmpty() && !items.first()->isHidden()) {
            mProgrammaticProfileSelection = true;
            listWidget_profiles->setCurrentItem(items.first());
            mProgrammaticProfileSelection = false;
        }
    }
    updateInspectorPinButton(selectedProfileName());
}

void dlgConnectionProfiles::movePinnedProfile(const QString& profileName, int delta)
{
    if (profileName.isEmpty() || delta == 0) {
        return;
    }
    auto* pSettings = MudletApp::getQSettings();
    if (!pSettings) {
        return;
    }
    QStringList pinned = pSettings->value(QLatin1String(scmSettingsKey_pinnedProfiles)).toStringList();
    const int idx = pinned.indexOf(profileName);
    if (idx < 0) {
        return;
    }
    const int targetIdx = qBound(0, idx + delta, static_cast<int>(pinned.size()) - 1);
    if (targetIdx == idx) {
        return;
    }
    pinned.move(idx, targetIdx);
    pSettings->setValue(QLatin1String(scmSettingsKey_pinnedProfiles), pinned);

    const QString keepSelected = selectedProfileName();
    sortProfileListItems();
    applyFilterVisibility();
    if (!keepSelected.isEmpty()) {
        const auto items = findData(*listWidget_profiles, keepSelected, csmNameRole);
        if (!items.isEmpty() && !items.first()->isHidden()) {
            mProgrammaticProfileSelection = true;
            listWidget_profiles->setCurrentItem(items.first());
            mProgrammaticProfileSelection = false;
        }
    }
}

void dlgConnectionProfiles::populateItemMetadata(QListWidgetItem* pItem, const QString& profileName, const int catalogOrder) const
{
    if (!pItem || profileName.isEmpty()) {
        return;
    }

    pItem->setData(csmRowKindRole, static_cast<int>(RowKind::Profile));

    const bool hasFolder = mProfileList.contains(profileName, scmProfileFsCase) && profileName != scmSelfTestProfile;
    pItem->setData(csmHasSavedFolderRole, hasFolder);

    const auto catalogIt = TGameDetails::findGame(profileName);
    const bool isCatalog = catalogIt != TGameDetails::scmDefaultGames.end();
    pItem->setData(csmIsCatalogRole, isCatalog);
    pItem->setData(csmCatalogOrderRole, catalogOrder);

    const QDateTime lastPlayed = hasFolder ? lastPlayedForProfile(profileName) : QDateTime();
    pItem->setData(csmLastPlayedRole, lastPlayed);
    pItem->setData(csmPlayCountRole, hasFolder ? playCountForProfile(profileName) : 0);

    const QStringList pinned = pinnedProfiles();
    const int pinIdx = hasFolder ? pinned.indexOf(profileName) : -1;
    pItem->setData(csmPinnedRole, pinIdx >= 0);
    pItem->setData(csmPinnedIndexRole, pinIdx);

    const bool isOpen = HostManager::self() && HostManager::self()->getHost(profileName) != nullptr;
    pItem->setData(csmIsOpenRole, isOpen);

    QString host = hasFolder ? readProfileData(profileName, qsl("url")) : QString();
    QString port = hasFolder ? readProfileData(profileName, qsl("port")) : QString();
    QString sslVal = hasFolder ? readProfileData(profileName, qsl("ssl_tsl")) : QString();
    bool tls = sslVal.toInt() == Qt::Checked;
    bool ownUi = false;
    if (isCatalog) {
        if (host.isEmpty()) {
            host = catalogIt->hostUrl;
        }
        if (port.isEmpty()) {
            port = QString::number(catalogIt->port);
        }
        if (sslVal.isEmpty()) {
            tls = catalogIt->tlsEnabled;
        }
        ownUi = (catalogIt->ownUi != GameDetail::OwnUi::None);
    }
    const QString autoLoginVal = hasFolder ? readProfileData(profileName, qsl("autologin")) : QString();
    const QString login = hasFolder ? readProfileData(profileName, qsl("login")).trimmed() : QString();

    pItem->setData(csmHostRole, host);
    pItem->setData(csmPortRole, port);
    pItem->setData(csmTlsRole, tls);
    pItem->setData(csmAutoLoginRole, autoLoginVal.toInt() == Qt::Checked);
    pItem->setData(csmOwnUiRole, ownUi);
    pItem->setData(csmLoginRole, login);
    pItem->setData(csmTagsRole, hasFolder ? readProfileTags(profileName) : QStringList());
    pItem->setData(csmArchivedRole, hasFolder && isProfileArchivedOnDisk(profileName));
    if (mpState && mpState->liveServerStatusEnabled && hasFolder && !host.isEmpty() && !port.isEmpty()) {
        const QString cacheKey = qsl("%1:%2:%3").arg(host.toLower(), port, tls ? qsl("1") : qsl("0"));
        if (const auto it = mpState->liveProbeCache.constFind(cacheKey); it != mpState->liveProbeCache.constEnd() && it->checkedUtc.secsTo(QDateTime::currentDateTimeUtc()) < 300) {
            pItem->setData(csmLiveReachStateRole, it->state);
            pItem->setData(csmLiveLatencyMsRole, it->latencyMs);
        } else {
            pItem->setData(csmLiveReachStateRole, 0);
            pItem->setData(csmLiveLatencyMsRole, 0);
        }
    } else {
        pItem->setData(csmLiveReachStateRole, 0);
        pItem->setData(csmLiveLatencyMsRole, 0);
    }

    const QStringList matchingSaved = (!showingOnlyMyProfiles() && isCatalog) ? mpState->catalogSavedProfiles.value(profileName.toLower()) : QStringList();
    pItem->setData(csmSavedCountRole, static_cast<int>(matchingSaved.size()));
    pItem->setData(csmSavedProfileNamesRole, matchingSaved);

    QString catalogMeta;
    if (!showingOnlyMyProfiles() && isCatalog && profileName != scmSelfTestProfile) {
        QStringList metaParts;
        if (!catalogIt->languages.isEmpty()) {
            metaParts << catalogIt->languages.join(qsl("/")).toUpper();
        }
        if (!catalogIt->genres.isEmpty()) {
            metaParts << catalogIt->genres.first();
        }
        catalogMeta = metaParts.join(qsl(" \u00b7 "));
    }
    pItem->setData(scmCatalogSubtitleMetaRole, catalogMeta);

    updateItemAccessibleText(pItem);

    if (lastPlayed.isValid()) {
        // Keep custom profile descriptions out of tooltips (users may store notes/passwords there),
        // while still showing the exact localized last-played timestamp and any catalog blurb.
        const QString tooltipDesc = isCatalog ? catalogIt->description : QString();
        setItemTooltip(pItem, tooltipDesc, !pItem->data(csmIconBrokenRole).toBool());
    }
}

int dlgConnectionProfiles::currentSortModeForTab(int tabIndex) const
{
    auto* pSettings = MudletApp::getQSettings();
    if (!pSettings) {
        return 0;
    }
    if (tabIndex == scmMyGamesTab) {
        return qBound(0, pSettings->value(QLatin1String(scmSettingsKey_sortMy), static_cast<int>(MySortMode::LastPlayed)).toInt(), static_cast<int>(MySortMode::OpenFirst));
    }
    return qBound(0, pSettings->value(QLatin1String(scmSettingsKey_sortAll), static_cast<int>(DiscoverSortMode::NameAsc)).toInt(), static_cast<int>(DiscoverSortMode::RecentlyAdded));
}

void dlgConnectionProfiles::populateSortCombo()
{
    if (!mpSortCombo) {
        return;
    }
    const QSignalBlocker blocker(mpSortCombo);
    mpSortCombo->clear();
    const bool myTab = showingOnlyMyProfiles();
    if (myTab) {
        //: Sort option for My profiles: most recently played first
        mpSortCombo->addItem(tr("Sort: Last played"), static_cast<int>(MySortMode::LastPlayed));
        //: Sort option for My profiles: alphabetical natural order
        mpSortCombo->addItem(tr("Sort: Name (A\u2013Z)"), static_cast<int>(MySortMode::NameAsc));
        //: Sort option for My profiles: most frequently played first
        mpSortCombo->addItem(tr("Sort: Most played"), static_cast<int>(MySortMode::MostPlayed));
        //: Sort option for My profiles: currently open sessions first
        mpSortCombo->addItem(tr("Sort: Open sessions first"), static_cast<int>(MySortMode::OpenFirst));
    } else {
        //: Sort option for Discover games: alphabetical natural order
        mpSortCombo->addItem(tr("Sort: Name (A\u2013Z)"), static_cast<int>(DiscoverSortMode::NameAsc));
        //: Sort option for Discover games: games with a built-in Mudlet UI first
        mpSortCombo->addItem(tr("Sort: Built-in Mudlet UI first"), static_cast<int>(DiscoverSortMode::OwnUiFirst));
        //: Sort option for Discover games: TLS-encrypted games first
        mpSortCombo->addItem(tr("Sort: TLS-enabled first"), static_cast<int>(DiscoverSortMode::TlsFirst));
        //: Sort option for Discover games: newest catalog additions first
        mpSortCombo->addItem(tr("Sort: Recently added to Mudlet"), static_cast<int>(DiscoverSortMode::RecentlyAdded));
    }

    const int savedMode = currentSortModeForTab(myTab ? scmMyGamesTab : scmAllGamesTab);
    const int comboIndex = mpSortCombo->findData(savedMode);
    mpSortCombo->setCurrentIndex(comboIndex >= 0 ? comboIndex : 0);
}

void dlgConnectionProfiles::sortProfileListItems()
{
    const bool myTab = showingOnlyMyProfiles();
    const int sortMode = currentSortModeForTab(myTab ? scmMyGamesTab : scmAllGamesTab);

    // Map built-in catalog names to their append index for "Recently added to Mudlet"
    QHash<QString, int> catalogOrderByName;
    catalogOrderByName.reserve(static_cast<int>(TGameDetails::scmDefaultGames.size()));
    int orderIdx = 0;
    for (const auto& game : TGameDetails::scmDefaultGames) {
        catalogOrderByName.insert(game.name.toLower(), orderIdx++);
    }

    QList<QListWidgetItem*> items;
    items.reserve(listWidget_profiles->count());
    {
        const QSignalBlocker blocker(listWidget_profiles);
        while (listWidget_profiles->count() > 0) {
            if (auto* pItem = listWidget_profiles->takeItem(0)) {
                const auto kind = static_cast<RowKind>(pItem->data(csmRowKindRole).toInt());
                if (kind != RowKind::Profile || pItem->data(csmNameRole).toString().isEmpty()) {
                    delete pItem;
                    continue;
                }
                const QString name = pItem->data(csmNameRole).toString();
                populateItemMetadata(pItem, name, catalogOrderByName.value(name.toLower(), -1));
                items.append(pItem);
            }
        }
    }

    QCollator collator = mudlet::self() ? QCollator(mudlet::self()->getUserLocale()) : QCollator();
    collator.setNumericMode(true);
    collator.setCaseSensitivity(Qt::CaseInsensitive);

    auto nameLess = [&collator](const QListWidgetItem* a, const QListWidgetItem* b) {
        const QString na = a->data(csmNameRole).toString();
        const QString nb = b->data(csmNameRole).toString();
        const int cmp = collator.compare(na, nb);
        return cmp != 0 ? cmp < 0 : na < nb;
    };

    std::stable_sort(items.begin(), items.end(), [&](const QListWidgetItem* a, const QListWidgetItem* b) {
        const QString na = a->data(csmNameRole).toString();
        const QString nb = b->data(csmNameRole).toString();

        // Keep the developer self-test entry at the very end when present
        const bool aSelfTest = (na == scmSelfTestProfile);
        const bool bSelfTest = (nb == scmSelfTestProfile);
        if (aSelfTest != bSelfTest) {
            return !aSelfTest;
        }

        if (myTab) {
            const bool aPinned = a->data(csmPinnedRole).toBool();
            const bool bPinned = b->data(csmPinnedRole).toBool();
            if (aPinned != bPinned) {
                return aPinned;
            }
            if (aPinned && bPinned) {
                const int pa = a->data(csmPinnedIndexRole).toInt();
                const int pb = b->data(csmPinnedIndexRole).toInt();
                if (pa != pb) {
                    return pa < pb;
                }
            }

            switch (static_cast<MySortMode>(sortMode)) {
            case MySortMode::LastPlayed: {
                const QDateTime da = a->data(csmLastPlayedRole).toDateTime();
                const QDateTime db = b->data(csmLastPlayedRole).toDateTime();
                if (da.isValid() != db.isValid()) {
                    return da.isValid();
                }
                if (da.isValid() && db.isValid() && da != db) {
                    return da > db;
                }
                return nameLess(a, b);
            }
            case MySortMode::NameAsc:
                return nameLess(a, b);
            case MySortMode::MostPlayed: {
                const int ca = a->data(csmPlayCountRole).toInt();
                const int cb = b->data(csmPlayCountRole).toInt();
                if (ca != cb) {
                    return ca > cb;
                }
                const QDateTime da = a->data(csmLastPlayedRole).toDateTime();
                const QDateTime db = b->data(csmLastPlayedRole).toDateTime();
                if (da.isValid() != db.isValid()) {
                    return da.isValid();
                }
                if (da.isValid() && db.isValid() && da != db) {
                    return da > db;
                }
                return nameLess(a, b);
            }
            case MySortMode::OpenFirst: {
                const bool oa = a->data(csmIsOpenRole).toBool();
                const bool ob = b->data(csmIsOpenRole).toBool();
                if (oa != ob) {
                    return oa;
                }
                const QDateTime da = a->data(csmLastPlayedRole).toDateTime();
                const QDateTime db = b->data(csmLastPlayedRole).toDateTime();
                if (da.isValid() != db.isValid()) {
                    return da.isValid();
                }
                if (da.isValid() && db.isValid() && da != db) {
                    return da > db;
                }
                return nameLess(a, b);
            }
            }
        } else {
            switch (static_cast<DiscoverSortMode>(sortMode)) {
            case DiscoverSortMode::NameAsc:
                return nameLess(a, b);
            case DiscoverSortMode::OwnUiFirst: {
                const bool ua = a->data(csmOwnUiRole).toBool();
                const bool ub = b->data(csmOwnUiRole).toBool();
                if (ua != ub) {
                    return ua;
                }
                return nameLess(a, b);
            }
            case DiscoverSortMode::TlsFirst: {
                const bool ta = a->data(csmTlsRole).toBool();
                const bool tb = b->data(csmTlsRole).toBool();
                if (ta != tb) {
                    return ta;
                }
                return nameLess(a, b);
            }
            case DiscoverSortMode::RecentlyAdded: {
                const int oa = a->data(csmCatalogOrderRole).toInt();
                const int ob = b->data(csmCatalogOrderRole).toInt();
                if (oa != ob) {
                    return oa > ob;
                }
                return nameLess(a, b);
            }
            }
        }
        return nameLess(a, b);
    });

    {
        const QSignalBlocker blocker(listWidget_profiles);
        auto makeSectionHeader = [](const QString& label, const QString& tag) {
            auto* pHeader = new QListWidgetItem(label);
            pHeader->setData(csmRowKindRole, static_cast<int>(RowKind::SectionHeader));
            pHeader->setData(csmNameRole, QString());
            pHeader->setData(csmGroupKeyRole, tag);
            pHeader->setFlags(Qt::NoItemFlags);
            return pHeader;
        };

        auto normalizedServerHost = [](const QString& rawHost) -> QString {
            QString h = rawHost.trimmed().toLower();
            while (h.endsWith(QLatin1Char('.'))) {
                h.chop(1);
            }
            if (h.startsWith(QLatin1Char('[')) && h.endsWith(QLatin1Char(']')) && h.size() > 2) {
                h = h.mid(1, h.size() - 2);
            }
            return h;
        };

        auto isLoopbackHost = [](const QString& normalizedHost) -> bool {
            return normalizedHost == qsl("localhost") || normalizedHost == qsl("127.0.0.1") || normalizedHost == qsl("::1");
        };

        auto alphanumericFold = [](const QString& text) -> QString {
            QString out;
            out.reserve(text.size());
            for (const QChar ch : text) {
                if (ch.isLetterOrNumber()) {
                    out.append(ch.toLower());
                }
            }
            return out;
        };

        auto stripTrailingDigits = [](const QString& text) -> QString {
            QString s = text.trimmed();
            while (!s.isEmpty() && s.back().isDigit()) {
                s.chop(1);
            }
            return s.trimmed();
        };

        auto extractHostStem = [&alphanumericFold](const QString& normalizedHost) -> QString {
            QStringList parts = normalizedHost.split(QLatin1Char('.'), Qt::SkipEmptyParts);
            if (parts.isEmpty() || normalizedHost.contains(QLatin1Char(':'))) {
                return {};
            }
            bool allNumeric = true;
            for (const QString& part : parts) {
                bool ok = false;
                part.toInt(&ok);
                if (!ok) {
                    allNumeric = false;
                    break;
                }
            }
            if (allNumeric) {
                return {};
            }
            static const QStringList genericPrefixes{
                    qsl("www"), qsl("mud"), qsl("play"), qsl("game"), qsl("games"), qsl("login"), qsl("login1"), qsl("server"), qsl("connect"), qsl("mush"), qsl("moo")};
            while (parts.size() >= 3 && genericPrefixes.contains(parts.first())) {
                parts.removeFirst();
            }
            if (parts.size() >= 2) {
                return alphanumericFold(parts.at(parts.size() - 2));
            }
            return alphanumericFold(parts.first());
        };

        auto inferMasterGroupTitle =
                [&alphanumericFold, &stripTrailingDigits, &extractHostStem](const QString& displayHost, const QString& normalizedHost, const QList<QListWidgetItem*>& members) -> QString {
            QStringList names;
            names.reserve(members.size());
            for (const auto* pMember : members) {
                const QString name = pMember->data(csmNameRole).toString().trimmed();
                if (!name.isEmpty()) {
                    names.append(name);
                }
            }
            if (names.isEmpty()) {
                return displayHost;
            }

            const QString stem = extractHostStem(normalizedHost);
            if (!stem.isEmpty()) {
                QString bestStemMatch;
                for (const QString& name : names) {
                    if (name.contains(QLatin1Char('.'))) {
                        continue;
                    }
                    if (alphanumericFold(name) == stem) {
                        return name;
                    }
                    const QString base = stripTrailingDigits(name);
                    if (bestStemMatch.isEmpty() && !base.isEmpty() && alphanumericFold(base) == stem) {
                        bestStemMatch = base;
                    }
                }
                if (!bestStemMatch.isEmpty()) {
                    return bestStemMatch;
                }
            }

            QStringList candidateNames;
            for (const QString& name : names) {
                if (!name.contains(QLatin1Char('.'))) {
                    candidateNames.append(name);
                }
            }
            if (candidateNames.size() == 1) {
                return candidateNames.first();
            }
            if (candidateNames.size() >= 2) {
                QHash<QString, int> baseCounts;
                QHash<QString, QString> baseSpelling;
                for (const QString& name : candidateNames) {
                    const QString base = stripTrailingDigits(name);
                    if (base.size() < 3) {
                        continue;
                    }
                    const QString key = base.toLower();
                    ++baseCounts[key];
                    if (!baseSpelling.contains(key) || name == base) {
                        baseSpelling.insert(key, base);
                    }
                }
                QString bestBase;
                int bestBaseCount = 1;
                for (auto it = baseCounts.cbegin(); it != baseCounts.cend(); ++it) {
                    if (it.value() < 2) {
                        continue;
                    }
                    const QString& candidate = baseSpelling.value(it.key());
                    if (it.value() > bestBaseCount || (it.value() == bestBaseCount && candidate.size() > bestBase.size())) {
                        bestBaseCount = it.value();
                        bestBase = candidate;
                    }
                }
                if (!bestBase.isEmpty()) {
                    return bestBase;
                }

                QHash<QString, int> prefixCounts;
                QHash<QString, QString> prefixSpelling;
                for (const QString& name : candidateNames) {
                    const QStringList words = name.trimmed().split(QLatin1Char(' '), Qt::SkipEmptyParts);
                    QString running;
                    for (int w = 0; w < words.size(); ++w) {
                        running = w == 0 ? words.at(w) : qsl("%1 %2").arg(running, words.at(w));
                        if (running.size() < 3) {
                            continue;
                        }
                        const QString key = running.toLower();
                        ++prefixCounts[key];
                        if (!prefixSpelling.contains(key)) {
                            prefixSpelling.insert(key, running);
                        }
                    }
                }
                QString bestPrefix;
                int bestScore = 0;
                const int minSupport = qMax(2, static_cast<int>((candidateNames.size() + 1) / 2));
                for (auto it = prefixCounts.cbegin(); it != prefixCounts.cend(); ++it) {
                    if (it.value() < minSupport) {
                        continue;
                    }
                    const QString& candidate = prefixSpelling.value(it.key());
                    const int score = it.value() * 100 + static_cast<int>(candidate.size());
                    if (score > bestScore) {
                        bestScore = score;
                        bestPrefix = candidate;
                    }
                }
                if (!bestPrefix.isEmpty()) {
                    return bestPrefix;
                }
            }

            return displayHost;
        };

        auto resolveServerGroup = [&normalizedServerHost, &isLoopbackHost](
                                          const QString& host, const QString& port, QString& canonicalTitle, QString& displayHost, QString& normalizedHost, QString& canonicalIcon) -> QString {
            normalizedHost = normalizedServerHost(host);
            const QString p = port.trimmed();
            if (normalizedHost.isEmpty()) {
                canonicalTitle.clear();
                displayHost.clear();
                canonicalIcon.clear();
                return {};
            }
            const bool loopback = isLoopbackHost(normalizedHost);
            for (const auto& game : TGameDetails::scmDefaultGames) {
                const QString gameHost = normalizedServerHost(game.hostUrl);
                if (gameHost.isEmpty()) {
                    continue;
                }
                const bool hostMatches = (normalizedHost == gameHost) || game.alternateHostUrls.contains(normalizedHost, Qt::CaseInsensitive);
                if (!hostMatches) {
                    continue;
                }
                if (loopback && p != QString::number(game.port)) {
                    continue;
                }
                canonicalTitle = game.name;
                displayHost = game.hostUrl;
                canonicalIcon = game.icon;
                return loopback ? qsl("%1:%2").arg(gameHost, p) : gameHost;
            }
            canonicalTitle.clear();
            displayHost = host.trimmed();
            canonicalIcon.clear();
            return loopback ? qsl("%1:%2").arg(normalizedHost, p) : normalizedHost;
        };

        for (auto* pItem : items) {
            pItem->setData(csmIndentedChildRole, false);
            pItem->setData(csmGroupKeyRole, QString());
        }

        QList<QListWidgetItem*> activeItems;
        QList<QListWidgetItem*> archivedItems;
        for (auto* pItem : items) {
            if (myTab && pItem->data(csmArchivedRole).toBool()) {
                archivedItems.append(pItem);
            } else {
                activeItems.append(pItem);
            }
        }

        int pinnedCount = 0;
        int unpinnedCount = 0;
        if (myTab && listWidget_profiles->viewMode() == QListView::ListMode) {
            for (const auto* pItem : activeItems) {
                if (pItem->data(csmPinnedRole).toBool()) {
                    ++pinnedCount;
                } else {
                    ++unpinnedCount;
                }
            }
        }

        if (pinnedCount > 0) {
            //: Section header above pinned favorite profiles in My profiles; %1 is the count
            listWidget_profiles->addItem(makeSectionHeader(tr("PINNED (%1)").arg(pinnedCount), qsl("pinned")));
        }

        QList<QListWidgetItem*> unpinnedItems;
        for (auto* pItem : activeItems) {
            if (pinnedCount > 0 && pItem->data(csmPinnedRole).toBool()) {
                listWidget_profiles->addItem(pItem);
            } else {
                unpinnedItems.append(pItem);
            }
        }

        if (pinnedCount > 0 && !unpinnedItems.isEmpty()) {
            const QString unpinnedTitle = (static_cast<MySortMode>(sortMode) == MySortMode::NameAsc)
                                                  //: Section header below pinned profiles when sorted alphabetically; %1 is the count
                                                  ? tr("ALL PROFILES (%1)").arg(unpinnedCount)
                                                  //: Section header below pinned profiles when sorted by recency or activity; %1 is the count
                                                  : tr("RECENT (%1)").arg(unpinnedCount);
            listWidget_profiles->addItem(makeSectionHeader(unpinnedTitle, qsl("unpinned")));
        }

        const bool useServerGroups = myTab && mpState->groupByServer && listWidget_profiles->viewMode() == QListView::ListMode;
        if (!useServerGroups) {
            for (auto* pItem : unpinnedItems) {
                listWidget_profiles->addItem(pItem);
            }
        } else {
            struct ServerGroup
            {
                QString key;
                QString title;
                QString displayHost;
                QString normalizedHost;
                QString endpoint;
                QString iconPath;
                QList<QListWidgetItem*> members;
            };
            QList<ServerGroup> groups;
            QHash<QString, int> groupIndexByKey;

            for (auto* pItem : unpinnedItems) {
                const QString itemName = pItem->data(csmNameRole).toString();
                if (itemName == scmSelfTestProfile || pItem->data(scmDraftProfileRole).toBool()) {
                    groups.append({QString(), itemName, QString(), QString(), QString(), QString(), {pItem}});
                    continue;
                }
                QString canonicalTitle;
                QString displayHost;
                QString normalizedHost;
                QString canonicalIcon;
                const QString key = resolveServerGroup(pItem->data(csmHostRole).toString(), pItem->data(csmPortRole).toString(), canonicalTitle, displayHost, normalizedHost, canonicalIcon);
                if (key.isEmpty()) {
                    // Profiles without a server address stay standalone rather than merging unrelated offline games
                    groups.append({QString(), itemName, QString(), QString(), QString(), QString(), {pItem}});
                    continue;
                }
                auto it = groupIndexByKey.constFind(key);
                if (it == groupIndexByKey.constEnd()) {
                    groupIndexByKey.insert(key, static_cast<int>(groups.size()));
                    groups.append({key, canonicalTitle, displayHost, normalizedHost, QString(), canonicalIcon, {pItem}});
                } else {
                    groups[*it].members.append(pItem);
                }
            }

            for (auto& grp : groups) {
                if (grp.members.size() < 2) {
                    continue;
                }
                if (grp.title.isEmpty()) {
                    grp.title = inferMasterGroupTitle(grp.displayHost, grp.normalizedHost, grp.members);
                }
                if (grp.iconPath.isEmpty()) {
                    for (const auto* pChild : grp.members) {
                        const QString childIcon = pChild->data(csmIconPathRole).toString();
                        if (!childIcon.isEmpty()) {
                            grp.iconPath = childIcon;
                            break;
                        }
                    }
                }
                QSet<QString> distinctPorts;
                for (const auto* pChild : grp.members) {
                    const QString p = pChild->data(csmPortRole).toString().trimmed();
                    if (!p.isEmpty() && p != qsl("0")) {
                        distinctPorts.insert(p);
                    }
                }
                grp.endpoint = (distinctPorts.size() == 1) ? qsl("%1:%2").arg(grp.displayHost, *distinctPorts.constBegin()) : grp.displayHost;
            }

            if (static_cast<MySortMode>(sortMode) == MySortMode::NameAsc) {
                std::stable_sort(groups.begin(), groups.end(), [&collator](const ServerGroup& a, const ServerGroup& b) {
                    const QString na = (a.members.size() >= 2) ? a.title : a.members.first()->data(csmNameRole).toString();
                    const QString nb = (b.members.size() >= 2) ? b.title : b.members.first()->data(csmNameRole).toString();
                    const bool aSelfTest = (a.members.size() == 1 && na == scmSelfTestProfile);
                    const bool bSelfTest = (b.members.size() == 1 && nb == scmSelfTestProfile);
                    if (aSelfTest != bSelfTest) {
                        return !aSelfTest;
                    }
                    const int cmp = collator.compare(na, nb);
                    return cmp != 0 ? cmp < 0 : na < nb;
                });
            }

            for (const auto& grp : groups) {
                if (grp.members.size() >= 2) {
                    bool anyOpen = false;
                    for (const auto* pChild : grp.members) {
                        if (pChild->data(csmIsOpenRole).toBool()) {
                            anyOpen = true;
                            break;
                        }
                    }
                    auto* pGroupHeader = new QListWidgetItem(grp.title);
                    pGroupHeader->setData(csmRowKindRole, static_cast<int>(RowKind::ServerGroupHeader));
                    pGroupHeader->setData(csmNameRole, QString());
                    pGroupHeader->setData(csmGroupKeyRole, grp.key);
                    pGroupHeader->setData(csmGroupCountRole, static_cast<int>(grp.members.size()));
                    pGroupHeader->setData(csmGroupHasOpenRole, anyOpen);
                    pGroupHeader->setData(csmGroupCollapsedRole, !mpState->expandedServerGroups.contains(grp.key));
                    pGroupHeader->setData(csmHostRole, grp.endpoint);
                    pGroupHeader->setData(csmIconPathRole, grp.iconPath);
                    pGroupHeader->setFlags(Qt::ItemIsEnabled);
                    listWidget_profiles->addItem(pGroupHeader);

                    for (auto* pChild : grp.members) {
                        pChild->setData(csmGroupKeyRole, grp.key);
                        pChild->setData(csmIndentedChildRole, true);
                        listWidget_profiles->addItem(pChild);
                    }
                } else {
                    listWidget_profiles->addItem(grp.members.first());
                }
            }
        }

        if (myTab && !archivedItems.isEmpty()) {
            //: Collapsible header at the bottom of My profiles for non-destructively archived profiles; %1 is the count
            auto* pArchHeader = new QListWidgetItem(tr("Archived profiles (%1)").arg(archivedItems.size()));
            pArchHeader->setData(csmRowKindRole, static_cast<int>(RowKind::ArchivedHeader));
            pArchHeader->setData(csmNameRole, QString());
            pArchHeader->setData(csmGroupKeyRole, qsl("__archived__"));
            pArchHeader->setData(csmGroupCountRole, static_cast<int>(archivedItems.size()));
            pArchHeader->setData(csmGroupCollapsedRole, mpState->archivedSectionCollapsed);
            pArchHeader->setFlags(Qt::ItemIsEnabled);
            listWidget_profiles->addItem(pArchHeader);
            for (auto* pArchItem : archivedItems) {
                pArchItem->setData(csmGroupKeyRole, qsl("__archived__"));
                listWidget_profiles->addItem(pArchItem);
            }
        }
    }

    updateGroupHeaderLiveStatus();
}

void dlgConnectionProfiles::updateQuickFiltersVisibility()
{
    if (!mpQuickFiltersBar || !mpPinnedFilterChip) {
        return;
    }

    int pinnedCount = 0;
    int openCount = 0;
    int savedProfilesCount = 0;
    int recentWeekCount = 0;
    const QDateTime nowDt = QDateTime::currentDateTime();
    if (showingOnlyMyProfiles()) {
        for (int i = 0, total = listWidget_profiles->count(); i < total; ++i) {
            const auto* pItem = listWidget_profiles->item(i);
            if (static_cast<RowKind>(pItem->data(csmRowKindRole).toInt()) != RowKind::Profile) {
                continue;
            }
            if (pItem->data(csmHasSavedFolderRole).toBool()) {
                ++savedProfilesCount;
            }
            if (pItem->data(csmPinnedRole).toBool()) {
                ++pinnedCount;
            }
            if (pItem->data(csmIsOpenRole).toBool()) {
                ++openCount;
            }
            if (const QDateTime played = pItem->data(csmLastPlayedRole).toDateTime(); played.isValid() && played.daysTo(nowDt) <= 7) {
                ++recentWeekCount;
            }
        }
    }

    const bool showPinnedChip = showingOnlyMyProfiles() && (pinnedCount > 0 || mFilterPinnedOnly);
    mpPinnedFilterChip->setVisible(showPinnedChip);
    if (pinnedCount > 0) {
        //: Quick filter chip above My profiles with count of pinned favorite profiles
        mpPinnedFilterChip->setText(tr("\u2605 Pinned (%1)").arg(pinnedCount));
    } else {
        //: Quick filter chip above My profiles showing pinned favorites
        mpPinnedFilterChip->setText(tr("\u2605 Pinned"));
    }
    if (!showPinnedChip && mFilterPinnedOnly) {
        const QSignalBlocker blocker(mpPinnedFilterChip);
        mpPinnedFilterChip->setChecked(false);
        mFilterPinnedOnly = false;
    }

    const bool showOpenChip = showingOnlyMyProfiles() && (openCount > 0 || mpState->filterOpenOnly);
    if (mpState->pOpenFilterChip) {
        mpState->pOpenFilterChip->setVisible(showOpenChip);
        if (openCount > 0) {
            //: Quick filter chip above My profiles with count of currently open sessions
            mpState->pOpenFilterChip->setText(tr("\u25cf Open (%1)").arg(openCount));
        } else {
            //: Quick filter chip above My profiles showing open sessions
            mpState->pOpenFilterChip->setText(tr("\u25cf Open"));
        }
        if (!showOpenChip && mpState->filterOpenOnly) {
            const QSignalBlocker blocker(mpState->pOpenFilterChip);
            mpState->pOpenFilterChip->setChecked(false);
            mpState->filterOpenOnly = false;
        }
    }

    const bool showRecentWeekChip = showingOnlyMyProfiles() && (recentWeekCount > 0 || mpState->filterPlayedThisWeek);
    if (mpState->pRecentWeekFilterChip) {
        mpState->pRecentWeekFilterChip->setVisible(showRecentWeekChip);
        if (!showRecentWeekChip && mpState->filterPlayedThisWeek) {
            const QSignalBlocker blocker(mpState->pRecentWeekFilterChip);
            mpState->pRecentWeekFilterChip->setChecked(false);
            mpState->filterPlayedThisWeek = false;
        }
    }

    const bool showGroupChip = showingOnlyMyProfiles() && (savedProfilesCount >= 2 || mpState->groupByServer);
    if (mpState->pGroupByServerChip) {
        mpState->pGroupByServerChip->setVisible(showGroupChip);
    }

    const bool showLiveChip = showingOnlyMyProfiles() && (savedProfilesCount > 0 || mpState->liveServerStatusEnabled);
    if (mpState->pLiveStatusChip) {
        mpState->pLiveStatusChip->setVisible(showLiveChip);
    }

    const bool showCount = mpState->pSearchCountLabel && hasActiveFilters();
    mpQuickFiltersBar->setVisible(showPinnedChip || showOpenChip || showRecentWeekChip || showGroupChip || showLiveChip || showCount);

    // Auto-surface clickable #Tag (N) filter chips above My profiles only when personal tags are in use
    if (mpState->pMyTagsFilterBar && mpState->pMyTagsFilterLayout) {
        QHash<QString, QPair<QString, int>> tagCounts;
        if (showingOnlyMyProfiles()) {
            for (int i = 0, total = listWidget_profiles->count(); i < total; ++i) {
                const auto* pItem = listWidget_profiles->item(i);
                if (static_cast<RowKind>(pItem->data(csmRowKindRole).toInt()) != RowKind::Profile) {
                    continue;
                }
                const QStringList itemTags = pItem->data(csmTagsRole).toStringList();
                for (const QString& tag : itemTags) {
                    const QString key = tag.toLower();
                    auto& entry = tagCounts[key];
                    if (entry.first.isEmpty()) {
                        entry.first = tag;
                    }
                    ++entry.second;
                }
            }
        }
        // Drop any active tag filter that no longer exists on any profile
        for (auto it = mpState->activeMyTags.begin(); it != mpState->activeMyTags.end();) {
            if (!tagCounts.contains(*it)) {
                it = mpState->activeMyTags.erase(it);
            } else {
                ++it;
            }
        }

        // Rebuild chip buttons cleanly only when the tag set or counts changed
        QList<QPair<QString, int>> sortedTags = tagCounts.values();
        std::sort(sortedTags.begin(), sortedTags.end(), [](const auto& a, const auto& b) {
            if (a.second != b.second) {
                return a.second > b.second;
            }
            return a.first.compare(b.first, Qt::CaseInsensitive) < 0;
        });

        bool needsRebuild = (sortedTags.size() != mpState->myTagFilterChips.size());
        if (!needsRebuild) {
            for (int idx = 0; idx < sortedTags.size(); ++idx) {
                const QString expectedText = qsl("#%1 (%2)").arg(sortedTags.at(idx).first).arg(sortedTags.at(idx).second);
                if (mpState->myTagFilterChips.at(idx).first != sortedTags.at(idx).first.toLower() || !mpState->myTagFilterChips.at(idx).second
                    || mpState->myTagFilterChips.at(idx).second->text() != expectedText) {
                    needsRebuild = true;
                    break;
                }
            }
        }

        if (needsRebuild) {
            while (QLayoutItem* pOld = mpState->pMyTagsFilterLayout->takeAt(0)) {
                delete pOld->widget();
                delete pOld;
            }
            mpState->myTagFilterChips.clear();
            for (const auto& entry : sortedTags) {
                const QString key = entry.first.toLower();
                auto* pChip = new QToolButton(mpState->pMyTagsFilterBar);
                pChip->setObjectName(qsl("connectionTagFilterChip_%1").arg(key));
                pChip->setCheckable(true);
                pChip->setProperty(scmProp_filterChip, true);
                pChip->setText(qsl("#%1 (%2)").arg(entry.first).arg(entry.second));
                //: Tooltip for a personal tag filter chip above My profiles; %1 is the tag name
                pChip->setToolTip(utils::richText(tr("Show only profiles tagged \"%1\".").arg(entry.first)));
                pChip->setChecked(mpState->activeMyTags.contains(key));
                mpState->pMyTagsFilterLayout->addWidget(pChip);
                mpState->myTagFilterChips.append({key, pChip});
                connect(pChip, &QToolButton::toggled, this, [this, key](const bool checked) {
                    if (checked) {
                        mpState->activeMyTags.insert(key);
                    } else {
                        mpState->activeMyTags.remove(key);
                    }
                    applyFilterVisibility();
                });
            }
            uiDesign::keepClickFocusOffControls(mpState->pMyTagsFilterBar);
        }
        mpState->pMyTagsFilterBar->setVisible(showingOnlyMyProfiles() && !sortedTags.isEmpty());
    }

    if (mpState->pDiscoverFacetsBar) {
        const bool showDiscoverFacets = !showingOnlyMyProfiles();
        mpState->pDiscoverFacetsBar->setVisible(showDiscoverFacets);
        if (mpState->pResetFacetsButton) {
            mpState->pResetFacetsButton->setVisible(showDiscoverFacets && mpState->hasDiscoverFacets());
        }
    }
}

void dlgConnectionProfiles::updateInspectorPinButton(const QString& profileName)
{
    if (!mpInspectorPinButton) {
        return;
    }
    const QString folder = profileFolderPath(MudletApp::getMudletPath(enums::profilesPath), profileName);
    const bool canPin = !profileName.isEmpty() && profileName != scmSelfTestProfile && !folder.isEmpty() && QDir(folder).exists();
    mpInspectorPinButton->setEnabled(canPin);

    const bool pinned = canPin && isProfilePinned(profileName);
    const QSignalBlocker blocker(mpInspectorPinButton);
    mpInspectorPinButton->setChecked(pinned);
    //: Inspector header toggle button showing pinned vs unpinned state
    mpInspectorPinButton->setText(pinned ? tr("\u2605 Pinned") : tr("\u2606 Pin"));
    //: Accessible name for the pin button when a profile is already pinned vs not pinned
    mpInspectorPinButton->setAccessibleName(pinned ? tr("Unpin profile") : tr("Pin profile"));
    //: Tooltip for the pin button depending on whether the profile is currently pinned
    mpInspectorPinButton->setToolTip(utils::richText(pinned ? tr("Remove this profile from your pinned favorites.") : tr("Pin this profile to the top of My profiles.")));

    if (mpState && mpState->pInspectorArchiveButton) {
        const bool isCatalog = !profileName.isEmpty() && profileName != scmSelfTestProfile && TGameDetails::findGame(profileName) != TGameDetails::scmDefaultGames.end();
        if (canPin) {
            const bool archived = isProfileArchivedOnDisk(profileName);
            mpState->pInspectorArchiveButton->setEnabled(true);
            mpState->pInspectorArchiveButton->setVisible(true);
            //: Inspector header button to archive or unarchive the selected saved profile
            mpState->pInspectorArchiveButton->setText(archived ? tr("Unarchive") : tr("Archive"));
            mpState->pInspectorArchiveButton->setToolTip(
                    utils::richText(archived ? tr("Move this profile back into your active profiles list.") : tr("Move this profile to the collapsible Archived section without deleting any files.")));
        } else if (!showingOnlyMyProfiles() && isCatalog) {
            mpState->pInspectorArchiveButton->setEnabled(true);
            mpState->pInspectorArchiveButton->setVisible(true);
            //: Inspector header button on Featured Games to hide an unwanted catalog game from the directory
            mpState->pInspectorArchiveButton->setText(tr("Hide"));
            mpState->pInspectorArchiveButton->setToolTip(utils::richText(tr("Hide this game from Featured Games. You can restore hidden games at any time.")));
        } else {
            mpState->pInspectorArchiveButton->setEnabled(false);
            mpState->pInspectorArchiveButton->setVisible(false);
        }
    }
    if (mpState && mpState->pInspectorMoreButton) {
        const bool canShowMore = !profileName.isEmpty() && profileName != scmSelfTestProfile;
        mpState->pInspectorMoreButton->setEnabled(canShowMore);
        mpState->pInspectorMoreButton->setVisible(canShowMore);
    }
}

QStringList dlgConnectionProfiles::extractNoteUrls(const QString& text)
{
    QStringList urls;
    if (text.isEmpty()) {
        return urls;
    }
    static const QRegularExpression urlRe(qsl("https?://[^\\s<>\"'`\\]\\}\\;]+"), QRegularExpression::CaseInsensitiveOption);
    QRegularExpressionMatchIterator it = urlRe.globalMatch(text);
    while (it.hasNext() && urls.size() < 12) {
        QString raw = it.next().captured(0);
        // Strip common trailing prose punctuation and unmatched closing parens.
        while (!raw.isEmpty()) {
            const QChar last = raw.back();
            if (last == QLatin1Char('.') || last == QLatin1Char(',') || last == QLatin1Char(':') || last == QLatin1Char('!') || last == QLatin1Char('?')) {
                raw.chop(1);
            } else if (last == QLatin1Char(')') && raw.count(QLatin1Char(')')) > raw.count(QLatin1Char('('))) {
                raw.chop(1);
            } else {
                break;
            }
        }
        const QUrl parsed(raw);
        if (!parsed.isValid() || parsed.host().isEmpty()) {
            continue;
        }
        const QString scheme = parsed.scheme().toLower();
        if (scheme != qsl("http") && scheme != qsl("https")) {
            continue;
        }
        if (!urls.contains(raw)) {
            urls.append(raw);
        }
    }
    return urls;
}

void dlgConnectionProfiles::refreshPersonalNoteLinks(const QString& notesText)
{
    if (!mpState || !mpState->pNoteLinksBar || !mpState->pNoteLinksLayout) {
        return;
    }
    const QStringList urls = extractNoteUrls(notesText);
    if (urls == mpState->lastRenderedNoteLinks) {
        mpState->pNoteLinksBar->setVisible(!urls.isEmpty());
        return;
    }
    mpState->lastRenderedNoteLinks = urls;

    while (mpState->pNoteLinksLayout->count() > 0) {
        QLayoutItem* pItem = mpState->pNoteLinksLayout->takeAt(0);
        if (pItem->widget()) {
            pItem->widget()->deleteLater();
        }
        delete pItem;
    }

    if (urls.isEmpty()) {
        mpState->pNoteLinksBar->hide();
        return;
    }

    for (int i = 0; i < urls.size(); ++i) {
        const QString& urlStr = urls.at(i);
        const QUrl parsed(urlStr);
        QString shortLabel = parsed.host();
        const QString path = parsed.path();
        if (!path.isEmpty() && path != qsl("/")) {
            shortLabel += path;
        }
        if (shortLabel.size() > 38) {
            shortLabel = shortLabel.left(37) + QStringLiteral("\u2026");
        }
        auto* pChip = new QToolButton(mpState->pNoteLinksBar);
        pChip->setObjectName(qsl("connectionNoteLink_%1").arg(i));
        pChip->setProperty(scmProp_noteLinkChip, true);
        pChip->setProperty("noteLinkUrl", urlStr);
        pChip->setCursor(Qt::PointingHandCursor);
        pChip->setText(qsl("\u2197 %1").arg(shortLabel));
        //: Accessible name for a clickable link chip extracted from Personal notes; %1 is the full URL
        pChip->setAccessibleName(tr("Open link %1").arg(urlStr));
        //: Tooltip for a clickable link chip extracted from Personal notes; %1 is the full URL
        pChip->setToolTip(utils::richText(tr("Open %1 in your browser").arg(urlStr)));
        connect(pChip, &QToolButton::clicked, this, [urlStr]() {
            QDesktopServices::openUrl(QUrl(urlStr));
        });
        mpState->pNoteLinksLayout->addWidget(pChip);
    }
    mpState->pNoteLinksBar->show();
}

void dlgConnectionProfiles::focusQuickConnect()
{
    dismissTutorialInvitation();
    revealConnectionDetails();
    if (mpState && mpState->pQuickConnectBar && mpState->pQuickConnectInput) {
        mpState->pQuickConnectBar->show();
        mpState->pQuickConnectInput->setFocus();
        mpState->pQuickConnectInput->selectAll();
    }
}

/*static*/ QString dlgConnectionProfiles::suggestAltProfileName(const QString& sourceGame, const QString& characterName, const QStringList& takenNames)
{
    const QString gameClean = sourceGame.trimmed();
    const QString charClean = characterName.trimmed();
    //: Default suffix for an alt character profile when no character name has been entered yet; %1 is the game name
    QString base = charClean.isEmpty() ? tr("%1 - Alt").arg(gameClean) : qsl("%1 - %2").arg(gameClean, charClean);
    for (QChar bad = MudletApp::firstInvalidProfileNameChar(base); !bad.isNull(); bad = MudletApp::firstInvalidProfileNameChar(base)) {
        base.remove(bad);
    }
    base = base.trimmed();
    if (base.isEmpty()) {
        base = qsl("Alt");
    }

    auto isTaken = [&takenNames](const QString& candidate) {
        return takenNames.contains(candidate, Qt::CaseInsensitive) || signInRemovalPending(candidate);
    };
    if (!isTaken(base)) {
        return base;
    }
    int suffix = 2;
    QString candidate;
    do {
        candidate = qsl("%1 %2").arg(base).arg(suffix++);
    } while (isTaken(candidate));
    return candidate;
}

bool dlgConnectionProfiles::createCharacterAltProfile(const QString& sourceProfile, const QString& profileName, const QString& characterName, const bool copySettings, QString* pError)
{
    const QString trimmedName = profileName.trimmed();
    const QString trimmedChar = characterName.trimmed();
    if (trimmedName.isEmpty()) {
        if (pError) {
            //: Validation error in Add character / alt dialog when profile name is blank
            *pError = tr("Please enter a profile name.");
        }
        return false;
    }
    if (const QChar bad = MudletApp::firstInvalidProfileNameChar(trimmedName); !bad.isNull()) {
        if (pError) {
            //: Validation error in Add character / alt dialog when profile name contains a disallowed character; %1 is the character
            *pError = tr("Character \"%1\" is not permitted in a profile name.").arg(bad);
        }
        return false;
    }
    if (!MudletApp::profileNameUsableAsIs(trimmedName)) {
        if (pError) {
            //: Validation error in Add character / alt dialog when profile name is not usable as a folder name (e.g. "." or ".."); %1 is profile name
            *pError = tr("\"%1\" cannot be used as a profile name.").arg(trimmedName);
        }
        return false;
    }
    if (trimmedName == scmSelfTestProfile) {
        if (pError) {
            //: Validation error in Add character / alt dialog when user picks the reserved self-test profile name
            *pError = tr("\"%1\" is reserved by Mudlet.").arg(scmSelfTestProfile);
        }
        return false;
    }

    const QString profilesRoot = MudletApp::getMudletPath(enums::profilesPath);
    const QStringList existingOnDisk = QDir(profilesRoot).entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    if (existingOnDisk.contains(trimmedName, Qt::CaseInsensitive) || mProfileList.contains(trimmedName, Qt::CaseInsensitive) || signInRemovalPending(trimmedName)) {
        if (pError) {
            //: Validation error in Add character / alt dialog when a profile with the chosen name already exists; %1 is profile name
            *pError = tr("A profile named \"%1\" already exists.").arg(trimmedName);
        }
        return false;
    }

    QString host = readProfileData(sourceProfile, qsl("url")).trimmed();
    QString port = readProfileData(sourceProfile, qsl("port")).trimmed();
    QString ssl = readProfileData(sourceProfile, qsl("ssl_tsl")).trimmed();
    QString website = readProfileData(sourceProfile, qsl("website")).trimmed();
    const QString discordApp = readProfileData(sourceProfile, qsl("discordApplicationId")).trimmed();
    const QString discordInvite = readProfileData(sourceProfile, qsl("discordInviteURL")).trimmed();

    if (const auto catIt = TGameDetails::findGame(sourceProfile); catIt != TGameDetails::scmDefaultGames.end()) {
        if (host.isEmpty()) {
            host = catIt->hostUrl;
        }
        if (port.isEmpty()) {
            port = QString::number(catIt->port);
        }
        if (ssl.isEmpty()) {
            ssl = QString::number(catIt->tlsEnabled ? Qt::Checked : Qt::Unchecked);
        }
        if (website.isEmpty()) {
            website = catIt->websiteInfo;
        }
    }

    const QString newProfilePath = MudletApp::getMudletPath(enums::profileHomePath, trimmedName);
    if (!QDir().mkpath(newProfilePath)) {
        if (pError) {
            //: Error in Add character / alt dialog when creating the new profile folder on disk failed
            *pError = tr("Could not create the new profile folder on your computer.");
        }
        return false;
    }

    if (!host.isEmpty()) {
        writeProfileData(trimmedName, qsl("url"), host);
    }
    if (!port.isEmpty()) {
        writeProfileData(trimmedName, qsl("port"), port);
    }
    writeProfileData(trimmedName, qsl("ssl_tsl"), ssl.isEmpty() ? QString::number(Qt::Unchecked) : ssl);
    if (!trimmedChar.isEmpty()) {
        writeProfileData(trimmedName, qsl("login"), trimmedChar);
    }
    if (!website.isEmpty()) {
        writeProfileData(trimmedName, qsl("website"), website);
    }
    if (!discordApp.isEmpty()) {
        writeProfileData(trimmedName, qsl("discordApplicationId"), discordApp);
    }
    if (!discordInvite.isEmpty()) {
        writeProfileData(trimmedName, qsl("discordInviteURL"), discordInvite);
    }

    const QString sourceFolder = profileFolderPath(profilesRoot, sourceProfile);
    const bool sourceOnDisk = !sourceFolder.isEmpty() && QDir(sourceFolder).exists();
    if (copySettings && sourceOnDisk) {
        bool copiedAll = true;
        QString copyFailureDetail;
        const auto recordCopyFailure = [&copiedAll, &copyFailureDetail](const QString& detail) {
            copiedAll = false;
            if (copyFailureDetail.isEmpty()) {
                copyFailureDetail = detail;
            }
        };

        const QDir oldXmlDir(MudletApp::getMudletPath(enums::profileXmlFilesPath, sourceProfile));
        const QStringList xmlEntries = oldXmlDir.entryList({qsl("*.xml")}, QDir::Files | QDir::NoDotAndDotDot, QDir::Time);
        if (!xmlEntries.isEmpty()) {
            const QString srcXmlPath = oldXmlDir.absoluteFilePath(xmlEntries.first());
            QFile srcXmlFile(srcXmlPath);
            if (!srcXmlFile.open(QIODevice::ReadOnly)) {
                recordCopyFailure(srcXmlFile.errorString());
            } else {
                const QByteArray rawXml = srcXmlFile.readAll();
                if (srcXmlFile.error() != QFile::NoError) {
                    recordCopyFailure(srcXmlFile.errorString());
                } else {
                    const QByteArray sanitizedXml = stripLegacyXmlSecrets(rawXml);
                    const QDir newXmlDir(MudletApp::getMudletPath(enums::profileXmlFilesPath, trimmedName));
                    if (!newXmlDir.mkpath(newXmlDir.absolutePath())) {
                        recordCopyFailure(tr("could not create %1").arg(newXmlDir.absolutePath()));
                    } else {
                        QSaveFile dstXmlFile(newXmlDir.absoluteFilePath(xmlEntries.first()));
                        if (!dstXmlFile.open(QIODevice::WriteOnly) || dstXmlFile.write(sanitizedXml) != sanitizedXml.size() || !dstXmlFile.commit()) {
                            recordCopyFailure(dstXmlFile.errorString());
                        }
                    }
                }
            }
        }

        const QDir srcRootDir(sourceFolder);
        const QString profilesCanonical = QFileInfo(profilesRoot).canonicalFilePath();
        QDirIterator subWalk(sourceFolder, QDir::Files | QDir::Hidden | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
        while (copiedAll && subWalk.hasNext()) {
            const QString srcPath = subWalk.next();
            const QString relative = srcRootDir.relativeFilePath(srcPath);
            const QString top = relative.section(QLatin1Char('/'), 0, 0);
            if (relative == top || top == qsl("current") || top == qsl("passwords") || top == qsl("log") || top == qsl("tmp")) {
                continue;
            }
            const QString canonical = subWalk.fileInfo().canonicalFilePath();
            if (canonical.isEmpty() || isExportExcludedRelativePath(relative)) {
                continue;
            }
            if (subWalk.fileInfo().isSymLink() && !profilesCanonical.isEmpty() && canonical.startsWith(profilesCanonical + QLatin1Char('/'))
                && isExportExcludedRelativePath(canonical.mid(profilesCanonical.size() + 1).section(QLatin1Char('/'), 1))) {
                continue;
            }
            const QString dstPath = QDir(newProfilePath).filePath(relative);
            if (!QDir().mkpath(QFileInfo(dstPath).absolutePath())) {
                recordCopyFailure(tr("could not create %1").arg(QFileInfo(dstPath).absolutePath()));
                break;
            }
            if (!QFileInfo::exists(dstPath)) {
                if (relative.endsWith(qsl(".xml"), Qt::CaseInsensitive)) {
                    QFile inFile(srcPath);
                    if (!inFile.open(QIODevice::ReadOnly)) {
                        recordCopyFailure(inFile.errorString());
                    } else {
                        const QByteArray rawBytes = inFile.readAll();
                        if (inFile.error() != QFile::NoError) {
                            recordCopyFailure(inFile.errorString());
                        } else {
                            const QByteArray sanitized = stripLegacyXmlSecrets(rawBytes);
                            QSaveFile outFile(dstPath);
                            if (!outFile.open(QIODevice::WriteOnly) || outFile.write(sanitized) != sanitized.size() || !outFile.commit()) {
                                recordCopyFailure(outFile.errorString());
                            }
                        }
                    }
                } else {
                    QFile srcFile(srcPath);
                    if (!srcFile.copy(dstPath)) {
                        recordCopyFailure(srcFile.errorString());
                    }
                }
            }
        }

        if (!copiedAll) {
            QDir(newProfilePath).removeRecursively();
            //: Error in Add character / alt dialog when copying triggers, scripts, or supporting files from the source profile failed; %1 is source profile name, %2 is error detail
            const QString errMsg = tr("Could not copy all triggers, scripts, and settings from \"%1\" (%2).").arg(sourceProfile, copyFailureDetail);
            if (pError) {
                *pError = errMsg;
            }
            showNotification(errMsg, notificationAreaIconLabelError);
            return false;
        }

        const QStringList sourceTags = readProfileTags(sourceProfile);
        if (!sourceTags.isEmpty()) {
            writeProfileData(trimmedName, qsl("tags"), serializeProfileTags(sourceTags));
        }
    }

    if (!mProfileList.contains(trimmedName, Qt::CaseInsensitive)) {
        mProfileList << trimmedName;
    }

    dismissTutorialInvitation();
    if (mpTabBar && !mpTabBar->isHidden() && mpTabBar->currentIndex() != scmMyGamesTab) {
        mpTabBar->setCurrentIndex(scmMyGamesTab);
    } else {
        fillout_form();
    }

    const auto items = findData(*listWidget_profiles, trimmedName, csmNameRole);
    if (!items.isEmpty()) {
        if (mpState && mpState->expandServerGroupForItem(items.first())) {
            applyFilterVisibility();
        }
        listWidget_profiles->setCurrentItem(items.first());
        slot_itemClicked(items.first());
    }

    //: Confirmation shown in Profile Manager after creating a new character / alt profile; %1 is new profile name, %2 is source game name
    showNotification(tr("Created \"%1\" for %2.").arg(trimmedName, sourceProfile), notificationAreaIconLabelInformation);
    return true;
}

void dlgConnectionProfiles::showAddCharacterAltDialog(const QString& sourceProfile)
{
    const QString source = sourceProfile.isEmpty() ? selectedProfileName() : sourceProfile;
    if (source.isEmpty() || source == scmSelfTestProfile) {
        return;
    }

    const QString profilesRoot = MudletApp::getMudletPath(enums::profilesPath);
    const QStringList takenNames = QDir(profilesRoot).entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name) + mProfileList;
    const QString sourceFolder = profileFolderPath(profilesRoot, source);
    const bool sourceOnDisk = !sourceFolder.isEmpty() && QDir(sourceFolder).exists();

    auto* pDlg = new QDialog(this);
    pDlg->setObjectName(qsl("connectionAddAltDialog"));
    pDlg->setAttribute(Qt::WA_DeleteOnClose, true);
    //: Window title of the Add character / alt dialog in Profile Manager; %1 is the game or source profile name
    pDlg->setWindowTitle(tr("Add character / alt \u2014 %1").arg(source));
    pDlg->setModal(true);
    pDlg->resize(460, 250);

    const uiDesign::ThemeTokens tokens = uiDesign::themeTokens();
    const QColor mutedInk = uiDesign::readableOn(tokens.page, tokens.mutedText, tokens.text, uiDesign::scmTextMinimumRatio);
    const QColor errInk = uiDesign::readableOn(tokens.page, uiDesign::errorInk(tokens), tokens.text, uiDesign::scmTextMinimumRatio);
    pDlg->setStyleSheet(uiDesign::inputStyleSheet(tokens, uiDesign::inputContentHeight(pDlg)) + uiDesign::buttonStyleSheet(tokens, uiDesign::inputContentHeight(pDlg))
                        + uiDesign::choiceStyleSheet(tokens)
                        + qsl("QDialog#connectionAddAltDialog { background-color: %1; color: %2; }"
                              "QLabel#connectionAddAltSubtitle { color: %3; font-size: %4pt; }"
                              "QLabel#connectionAddAltErrorLabel { color: %5; font-size: %4pt; }")
                                  .arg(tokens.page.name(), tokens.text.name(), mutedInk.name(), QString::number(uiDesign::typeSize(uiDesign::TypeStep::Caption)), errInk.name()));

    auto* pLayout = new QVBoxLayout(pDlg);
    pLayout->setContentsMargins(14, 12, 14, 14);
    pLayout->setSpacing(10);

    //: Subtitle explaining what Add character / alt creates; %1 is the source game name
    auto* pSub = new QLabel(tr("Creates a profile on My profiles using %1's server address, port, and TLS setting so characters group cleanly together.").arg(source), pDlg);
    pSub->setObjectName(qsl("connectionAddAltSubtitle"));
    pSub->setWordWrap(true);
    pLayout->addWidget(pSub);

    auto* pGrid = new QGridLayout();
    pGrid->setHorizontalSpacing(8);
    pGrid->setVerticalSpacing(6);
    pGrid->setColumnStretch(1, 1);

    //: Label for the character name input in the Add character / alt dialog
    auto* pCharLbl = new QLabel(tr("Character name:"), pDlg);
    auto* pCharEdit = new QLineEdit(pDlg);
    pCharEdit->setObjectName(qsl("connectionAddAltCharacterEdit"));
    //: Placeholder inside the character name input in Add character / alt dialog
    pCharEdit->setPlaceholderText(tr("Optional login name (e.g. Gandalf)"));
    pCharLbl->setBuddy(pCharEdit);

    //: Label for the new profile name input in the Add character / alt dialog
    auto* pProfLbl = new QLabel(tr("Profile name:"), pDlg);
    auto* pProfEdit = new QLineEdit(pDlg);
    pProfEdit->setObjectName(qsl("connectionAddAltProfileEdit"));
    pProfEdit->setText(suggestAltProfileName(source, QString(), takenNames));
    pProfLbl->setBuddy(pProfEdit);

    pGrid->addWidget(pCharLbl, 0, 0);
    pGrid->addWidget(pCharEdit, 0, 1);
    pGrid->addWidget(pProfLbl, 1, 0);
    pGrid->addWidget(pProfEdit, 1, 1);
    pLayout->addLayout(pGrid);

    QCheckBox* pCopySettingsCheck = nullptr;
    if (sourceOnDisk) {
        //: Checkbox in Add character / alt dialog to copy triggers, aliases, scripts, and settings from the source profile
        pCopySettingsCheck = new QCheckBox(tr("Copy triggers, scripts, and settings from %1").arg(source), pDlg);
        pCopySettingsCheck->setObjectName(qsl("connectionAddAltCopySettingsCheck"));
        pCopySettingsCheck->setChecked(true);
        pLayout->addWidget(pCopySettingsCheck);
    }

    auto* pErrLbl = new QLabel(pDlg);
    pErrLbl->setObjectName(qsl("connectionAddAltErrorLabel"));
    pErrLbl->setWordWrap(true);
    pErrLbl->hide();
    pLayout->addWidget(pErrLbl);

    auto* pBtnRow = new QHBoxLayout();
    pBtnRow->addStretch();
    //: Cancel button in the Add character / alt dialog
    auto* pCancelBtn = new QPushButton(tr("Cancel"), pDlg);
    pCancelBtn->setObjectName(qsl("connectionAddAltCancelBtn"));
    connect(pCancelBtn, &QPushButton::clicked, pDlg, &QDialog::reject);
    pBtnRow->addWidget(pCancelBtn);

    //: Primary submit button in the Add character / alt dialog
    auto* pCreateBtn = new QPushButton(tr("Create character"), pDlg);
    pCreateBtn->setObjectName(qsl("connectionAddAltCreateBtn"));
    pCreateBtn->setProperty(uiDesign::scmProp_primaryButton, true);
    pCreateBtn->setDefault(true);
    pBtnRow->addWidget(pCreateBtn);
    pLayout->addLayout(pBtnRow);

    auto pUserEditedProfile = std::make_shared<bool>(false);
    connect(pProfEdit, &QLineEdit::textEdited, pDlg, [pUserEditedProfile, pErrLbl]() {
        *pUserEditedProfile = true;
        pErrLbl->hide();
    });
    connect(pCharEdit, &QLineEdit::textChanged, pDlg, [source, takenNames, pProfEdit, pUserEditedProfile, pErrLbl](const QString& text) {
        pErrLbl->hide();
        if (!*pUserEditedProfile) {
            const QSignalBlocker blocker(pProfEdit);
            pProfEdit->setText(suggestAltProfileName(source, text, takenNames));
        }
    });
    connect(pCreateBtn, &QPushButton::clicked, pDlg, [this, pDlg, source, pCharEdit, pProfEdit, pCopySettingsCheck, pErrLbl]() {
        QString err;
        const bool copySettings = pCopySettingsCheck && pCopySettingsCheck->isChecked();
        if (createCharacterAltProfile(source, pProfEdit->text(), pCharEdit->text(), copySettings, &err)) {
            pDlg->accept();
        } else {
            pErrLbl->setText(err);
            pErrLbl->show();
            pProfEdit->setFocus();
            pProfEdit->selectAll();
        }
    });

    uiDesign::keepClickFocusOffControls(pDlg);
    pCharEdit->setFocus();
    pDlg->show();
}

void dlgConnectionProfiles::updateTabLabels()
{
    const QStringList onDiskProfiles = QDir(MudletApp::getMudletPath(enums::profilesPath)).entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    const auto deletedDefaultMuds = MudletApp::getQSettings()->value(qsl("deletedDefaultMuds"), QStringList()).toStringList();

    // Cross-reference saved profiles on disk against built-in catalog games by name or normalized host:port
    mpState->catalogSavedProfiles.clear();
    struct SavedEndpoint
    {
        QString name;
        QString hostLower;
        QString port;
    };
    QList<SavedEndpoint> savedEndpoints;
    savedEndpoints.reserve(onDiskProfiles.size());
    for (const QString& prof : onDiskProfiles) {
        if (prof == scmSelfTestProfile) {
            continue;
        }
        QString host = readProfileData(prof, qsl("url")).trimmed().toLower();
        QString port = readProfileData(prof, qsl("port")).trimmed();
        if (const auto it = TGameDetails::findGame(prof, Qt::CaseInsensitive); it != TGameDetails::scmDefaultGames.end()) {
            if (host.isEmpty()) {
                host = it->hostUrl.trimmed().toLower();
            }
            if (port.isEmpty()) {
                port = QString::number(it->port);
            }
        }
        savedEndpoints.append({prof, host, port});
    }

    int catalogCount = 0;
    const QStringList hiddenGames = hiddenCatalogGamesList();
    for (const auto& game : TGameDetails::scmDefaultGames) {
        if (game.name == scmSelfTestProfile && deletedDefaultMuds.contains(game.name)) {
            continue;
        }
        if (game.name != scmSelfTestProfile && catalogGameHasCardArt(game) && !hiddenGames.contains(game.name, Qt::CaseInsensitive)) {
            ++catalogCount;
        }

        QStringList hostCandidates{game.hostUrl.trimmed().toLower()};
        for (const QString& alt : game.alternateHostUrls) {
            const QString normalized = alt.trimmed().toLower();
            if (!normalized.isEmpty()) {
                hostCandidates.append(normalized);
            }
        }
        const QString gamePort = QString::number(game.port);
        QStringList matches;
        for (const auto& ep : savedEndpoints) {
            const bool nameMatch = (ep.name.compare(game.name, Qt::CaseInsensitive) == 0);
            const bool endpointMatch = !ep.hostLower.isEmpty() && hostCandidates.contains(ep.hostLower) && (ep.port.isEmpty() || ep.port == gamePort);
            if (nameMatch || endpointMatch) {
                matches.append(ep.name);
            }
        }
        if (!matches.isEmpty()) {
            mpState->catalogSavedProfiles.insert(game.name.toLower(), matches);
        }
    }

    if (mpTabBar) {
        //: Tab showing the user's own saved profiles with live count
        mpTabBar->setTabText(scmMyGamesTab, tr("My profiles (%1)").arg(savedEndpoints.size()));
        //: Tab showing Mudlet's built-in featured games with live count
        mpTabBar->setTabText(scmAllGamesTab, tr("Featured Games (%1)").arg(catalogCount));
    }

    if (mpState->pSearchInput) {
        if (showingOnlyMyProfiles()) {
            //: Placeholder text in the live filter input on My profiles
            mpState->pSearchInput->setPlaceholderText(tr("Filter profiles..."));
        } else {
            //: Placeholder text in the live filter input on Discover games; %1 is the number of catalog games
            mpState->pSearchInput->setPlaceholderText(tr("Search %1 games...").arg(catalogCount));
        }
    }
}

void dlgConnectionProfiles::updateItemAccessibleText(QListWidgetItem* pItem) const
{
    if (!pItem) {
        return;
    }
    const QString name = pItem->data(csmNameRole).toString();
    if (name.isEmpty()) {
        return;
    }

    QStringList parts;
    parts << name;

    if (pItem->data(csmPinnedRole).toBool()) {
        //: Screen-reader fragment for a pinned favorite profile
        parts << tr("pinned");
    }
    if (pItem->data(csmArchivedRole).toBool()) {
        //: Screen-reader fragment for a non-destructively archived profile
        parts << tr("archived");
    }
    if (pItem->data(csmIsOpenRole).toBool()) {
        //: Screen-reader fragment for a profile currently open in Mudlet
        parts << tr("currently open");
    }
    if (pItem->data(csmTlsRole).toBool()) {
        //: Screen-reader fragment for a TLS-encrypted connection
        parts << tr("TLS");
    }
    if (pItem->data(csmAutoLoginRole).toBool()) {
        //: Screen-reader fragment for a profile configured to open automatically on startup
        parts << tr("auto-open");
    }
    if (pItem->data(csmOwnUiRole).toBool()) {
        //: Screen-reader fragment for a game that provides its own Mudlet interface
        parts << tr("built-in interface");
    }
    const int savedCount = pItem->data(csmSavedCountRole).toInt();
    if (savedCount == 1) {
        //: Screen-reader fragment on a Discover game when the user already has 1 saved profile for it
        parts << tr("saved");
    } else if (savedCount > 1) {
        //: Screen-reader fragment on a Discover game when the user has multiple saved profiles for it
        parts << tr("%1 saved profiles").arg(savedCount);
    }
    const QDateTime lastPlayed = pItem->data(csmLastPlayedRole).toDateTime();
    if (lastPlayed.isValid()) {
        //: Screen-reader fragment for when a profile was last played; %1 is a relative time such as "14m ago"
        parts << tr("last played %1").arg(formatRelativeTimestamp(lastPlayed));
    }
    const QString host = pItem->data(csmHostRole).toString();
    const QString port = pItem->data(csmPortRole).toString();
    if (!host.isEmpty() && !port.isEmpty()) {
        //: Screen-reader fragment stating the server address and port
        parts << tr("%1 port %2").arg(host, port);
    } else if (!host.isEmpty()) {
        parts << host;
    }
    const QString login = pItem->data(csmLoginRole).toString();
    if (!login.isEmpty()) {
        //: Screen-reader fragment stating the character login name
        parts << tr("character %1").arg(login);
    }
    const QStringList tags = pItem->data(csmTagsRole).toStringList();
    if (!tags.isEmpty()) {
        //: Screen-reader fragment stating personal tags assigned to this profile
        parts << tr("tags %1").arg(tags.join(qsl(", ")));
    }

    pItem->setData(Qt::AccessibleTextRole, parts.join(qsl(", ")));
}

void dlgConnectionProfiles::updateConnectButtonAppearance(const QString& profileName)
{
    if (!connect_button || mKeychainWaitShown) {
        return;
    }
    if (!profileName.isEmpty() && HostManager::self() && HostManager::self()->getHost(profileName)) {
        connect_button->setEnabled(true);
        //: Primary action button label when the selected profile is already running in Mudlet
        connect_button->setText(tr("Switch to tab"));
        //: Tooltip on the primary action button when the selected profile is already open
        connect_button->setToolTip(utils::richText(tr("Switch straight to this profile's open tab in Mudlet.")));
        //: Screen-reader description of the primary action button when the profile is already open
        connect_button->setAccessibleDescription(tr("Switch to the already-open tab for this profile."));
        return;
    }

    const QString folder = profileFolderPath(MudletApp::getMudletPath(enums::profilesPath), profileName);
    const bool hasFolder = !folder.isEmpty() && QDir(folder).exists();
    const bool isCatalog = !profileName.isEmpty() && TGameDetails::findGame(profileName) != TGameDetails::scmDefaultGames.end();
    if (!showingOnlyMyProfiles() && isCatalog && !hasFolder && profileName != scmSelfTestProfile) {
        //: Primary action button label when connecting to a catalog game that has no saved profile yet
        connect_button->setText(tr("Add & Connect"));
    } else {
        connect_button->setText(tr("Connect"));
    }
}

void dlgConnectionProfiles::updateJumpToSavedControl(const QString& profileName)
{
    if (!mpState->pSavedBannerFrame || !mpState->pSavedBannerLabel) {
        return;
    }
    if (showingOnlyMyProfiles() || !welcome_message->isHidden() || profileName.isEmpty()) {
        mpState->pSavedBannerFrame->hide();
        mpState->jumpTargetProfiles.clear();
        return;
    }
    const QStringList saved = mpState->catalogSavedProfiles.value(profileName.toLower());
    if (saved.isEmpty()) {
        mpState->pSavedBannerFrame->hide();
        mpState->jumpTargetProfiles.clear();
        return;
    }

    mpState->jumpTargetProfiles = saved;
    if (saved.size() == 1) {
        //: Banner shown in Discover games when the user already has one saved profile for the selected game; %1 is the profile name
        mpState->pSavedBannerLabel->setText(tr("Already saved as \"%1\".").arg(saved.first()));
    } else {
        //: Banner shown in Discover games when the user already has multiple saved profiles for the selected game; %1 is the count
        mpState->pSavedBannerLabel->setText(tr("You have %1 saved profiles for this server.").arg(saved.size()));
    }
    mpState->pSavedBannerFrame->show();
}

bool dlgConnectionProfiles::createProfileBackupSnapshot(const QString& profileName, QString* pBackupPath, QString* pError)
{
    if (profileName.isEmpty() || profileName == scmSelfTestProfile) {
        if (pError) {
            //: Error when attempting to create a backup snapshot for an invalid or self-test profile
            *pError = tr("Select a saved profile first.");
        }
        return false;
    }
    const QString profileBackupDirPath = profileBackupDirectoryPath(profileName);
    const bool dirExistedBefore = QDir(profileBackupDirPath).exists();
    if (!QDir().mkpath(profileBackupDirPath)) {
        if (pError) {
            //: Error when the profile-backups directory could not be created
            *pError = tr("Could not create backup directory.");
        }
        return false;
    }
    const QDir profileBackupDir(profileBackupDirPath);
    const QString stamp = QDateTime::currentDateTime().toString(qsl("yyyyMMdd-HHmmss-zzz"));
    QString archivePath = profileBackupDir.filePath(qsl("snapshot-%1.zip").arg(stamp));
    int suffix = 2;
    while (QFileInfo::exists(archivePath)) {
        archivePath = profileBackupDir.filePath(qsl("snapshot-%1-%2.zip").arg(stamp).arg(suffix++));
    }
    if (!exportProfileFolderToZip(profileName, archivePath, pError)) {
        if (!dirExistedBefore) {
            QDir().rmdir(profileBackupDirPath);
        }
        return false;
    }
    if (pBackupPath) {
        *pBackupPath = archivePath;
    }
    return true;
}

QStringList dlgConnectionProfiles::listProfileBackupSnapshots(const QString& profileName) const
{
    if (profileName.isEmpty()) {
        return {};
    }
    const QDir dir(profileBackupDirectoryPath(profileName));
    if (!dir.exists()) {
        return {};
    }
    QFileInfoList infos = dir.entryInfoList({qsl("snapshot-*.zip")}, QDir::Files);
    std::sort(infos.begin(), infos.end(), [](const QFileInfo& a, const QFileInfo& b) {
        const QDateTime ma = a.lastModified();
        const QDateTime mb = b.lastModified();
        if (ma != mb) {
            return ma > mb;
        }
        return a.fileName() > b.fileName();
    });
    QStringList paths;
    paths.reserve(infos.size());
    for (const QFileInfo& info : std::as_const(infos)) {
        paths.append(info.absoluteFilePath());
    }
    return paths;
}

void dlgConnectionProfiles::showRestoreBackupSnapshotDialog(const QString& profileName)
{
    const QStringList snapshots = listProfileBackupSnapshots(profileName);
    if (snapshots.isEmpty()) {
        //: Informational message when a user opens Restore snapshot with no backups saved yet; %1 is profile name
        showNotification(tr("No backup snapshots found for \"%1\" yet.").arg(profileName), notificationAreaIconLabelInformation);
        return;
    }

    QDialog dlg(this);
    dlg.setObjectName(qsl("connectionRestoreSnapshotDialog"));
    //: Window title for the Profile Manager backup snapshot restore dialog; %1 is profile name
    dlg.setWindowTitle(tr("Restore Backup Snapshot \u2014 %1").arg(profileName));
    dlg.resize(480, 320);

    const uiDesign::ThemeTokens tokens = uiDesign::themeTokens();
    dlg.setStyleSheet(uiDesign::buttonStyleSheet(tokens, uiDesign::inputContentHeight(&dlg)) + uiDesign::itemRowStyleSheet(qsl("QListWidget#connectionSnapshotList"), tokens, tokens.pane, 0)
                      + qsl("QDialog#connectionRestoreSnapshotDialog { background-color: %1; color: %2; }").arg(tokens.page.name(), tokens.text.name()));

    auto* pRoot = new QVBoxLayout(&dlg);
    pRoot->setContentsMargins(14, 14, 14, 14);
    pRoot->setSpacing(10);

    //: Explanation label in the backup snapshot restore dialog
    auto* pIntro = new QLabel(tr("Choose a timestamped snapshot to import into Mudlet (passwords are never modified):"), &dlg);
    pIntro->setWordWrap(true);
    pRoot->addWidget(pIntro);

    auto* pList = new QListWidget(&dlg);
    pList->setObjectName(qsl("connectionSnapshotList"));
    for (const QString& path : snapshots) {
        const QFileInfo fi(path);
        const qint64 kb = qMax<qint64>(1, (fi.size() + 1023) / 1024);
        auto* pItem = new QListWidgetItem(qsl("%1  (%2 KB \u00b7 %3)").arg(fi.fileName()).arg(kb).arg(fi.lastModified().toString(qsl("yyyy-MM-dd HH:mm"))), pList);
        pItem->setData(Qt::UserRole, path);
    }
    pList->setCurrentRow(0);
    pRoot->addWidget(pList, 1);

    auto* pBtns = new QHBoxLayout();
    pBtns->addStretch();
    //: Cancel button in the restore backup snapshot dialog
    auto* pCancelBtn = new QPushButton(tr("Cancel"), &dlg);
    connect(pCancelBtn, &QPushButton::clicked, &dlg, &QDialog::reject);
    pBtns->addWidget(pCancelBtn);

    //: Primary action button in the restore backup snapshot dialog
    auto* pRestoreBtn = new QPushButton(tr("Restore snapshot"), &dlg);
    pRestoreBtn->setObjectName(qsl("connectionRestoreSnapshotConfirmBtn"));
    pRestoreBtn->setProperty(uiDesign::scmProp_primaryButton, true);
    connect(pRestoreBtn, &QPushButton::clicked, &dlg, &QDialog::accept);
    pBtns->addWidget(pRestoreBtn);
    pRoot->addLayout(pBtns);

    uiDesign::keepClickFocusOffControls(&dlg);
    if (dlg.exec() == QDialog::Accepted && pList->currentItem()) {
        const QString chosenPath = pList->currentItem()->data(Qt::UserRole).toString();
        if (!chosenPath.isEmpty()) {
            importProfilesFrom(chosenPath);
        }
    }
}

void dlgConnectionProfiles::cancelLiveServerStatusProbes()
{
    if (!mpState) {
        return;
    }
    ++mpState->liveProbeGeneration;
    mpState->liveProbeQueue.clear();
    auto active = std::move(mpState->activeLiveProbes);
    mpState->activeLiveProbes.clear();
    for (const auto& probe : active) {
        if (probe->timer) {
            probe->timer->stop();
            probe->timer->deleteLater();
            probe->timer = nullptr;
        }
        if (probe->socket) {
            probe->socket->disconnect(this);
            probe->socket->abort();
            probe->socket->deleteLater();
            probe->socket = nullptr;
        }
    }
}

void dlgConnectionProfiles::updateGroupHeaderLiveStatus()
{
    if (!listWidget_profiles) {
        return;
    }
    const bool enabled = mpState && mpState->liveServerStatusEnabled;
    for (int i = 0, total = listWidget_profiles->count(); i < total; ++i) {
        auto* pGroupHeader = listWidget_profiles->item(i);
        if (!pGroupHeader || static_cast<RowKind>(pGroupHeader->data(csmRowKindRole).toInt()) != RowKind::ServerGroupHeader) {
            continue;
        }
        if (!enabled) {
            pGroupHeader->setData(csmLiveReachStateRole, 0);
            pGroupHeader->setData(csmLiveLatencyMsRole, 0);
            continue;
        }
        const QString key = pGroupHeader->data(csmGroupKeyRole).toString();
        bool anyOnline = false;
        bool anyOffline = false;
        bool anyPendingProbe = false;
        bool anyOpen = false;
        int bestLatencyMs = 0;

        for (int j = i + 1; j < total; ++j) {
            const auto* pChild = listWidget_profiles->item(j);
            if (!pChild || static_cast<RowKind>(pChild->data(csmRowKindRole).toInt()) != RowKind::Profile || pChild->data(csmGroupKeyRole).toString() != key) {
                break;
            }
            if (pChild->data(csmIsOpenRole).toBool()) {
                anyOpen = true;
            }
            const int childState = pChild->data(csmLiveReachStateRole).toInt();
            const int childLatency = pChild->data(csmLiveLatencyMsRole).toInt();
            if (childState == 1) {
                anyOnline = true;
                if (childLatency > 0 && (bestLatencyMs == 0 || childLatency < bestLatencyMs)) {
                    bestLatencyMs = childLatency;
                }
            } else if (childState < 0) {
                anyOffline = true;
            } else if (pChild->data(csmHasSavedFolderRole).toBool() && !pChild->data(csmIsOpenRole).toBool()) {
                const QString host = pChild->data(csmHostRole).toString().trimmed();
                bool portOk = false;
                const int portInt = pChild->data(csmPortRole).toString().trimmed().toInt(&portOk);
                if (!host.isEmpty() && portOk && portInt > 0 && portInt <= 65535) {
                    anyPendingProbe = true;
                }
            }
        }

        if (anyOnline) {
            pGroupHeader->setData(csmLiveReachStateRole, 1);
            pGroupHeader->setData(csmLiveLatencyMsRole, bestLatencyMs);
        } else if (anyOffline && !anyPendingProbe && !anyOpen) {
            pGroupHeader->setData(csmLiveReachStateRole, -1);
            pGroupHeader->setData(csmLiveLatencyMsRole, 0);
        } else {
            pGroupHeader->setData(csmLiveReachStateRole, 0);
            pGroupHeader->setData(csmLiveLatencyMsRole, 0);
        }
    }
}

void dlgConnectionProfiles::setLiveServerStatusEnabled(const bool enabled)
{
    if (!mpState) {
        return;
    }
    mpState->liveServerStatusEnabled = enabled;
    if (mpState->pLiveStatusChip && mpState->pLiveStatusChip->isChecked() != enabled) {
        const QSignalBlocker blocker(mpState->pLiveStatusChip);
        mpState->pLiveStatusChip->setChecked(enabled);
    }
    if (auto* pSettings = MudletApp::getQSettings()) {
        pSettings->setValue(QLatin1String(scmSettingsKey_liveServerStatus), enabled);
    }
    if (!enabled) {
        cancelLiveServerStatusProbes();
        for (int i = 0, total = listWidget_profiles->count(); i < total; ++i) {
            if (auto* pItem = listWidget_profiles->item(i)) {
                pItem->setData(csmLiveReachStateRole, 0);
                pItem->setData(csmLiveLatencyMsRole, 0);
            }
        }
        listWidget_profiles->viewport()->update();
        return;
    }
    startLiveServerStatusProbes(false);
}

bool dlgConnectionProfiles::liveServerStatusEnabled() const
{
    return mpState && mpState->liveServerStatusEnabled;
}

void dlgConnectionProfiles::startLiveServerStatusProbes(const bool forceRefresh)
{
    if (!mpState || !mpState->liveServerStatusEnabled || !showingOnlyMyProfiles()) {
        return;
    }
    if (forceRefresh) {
        cancelLiveServerStatusProbes();
    }

    const QDateTime nowUtc = QDateTime::currentDateTimeUtc();
    QSet<QString> queuedKeys;
    for (const auto& active : mpState->activeLiveProbes) {
        queuedKeys.insert(active->cacheKey);
    }
    mpState->liveProbeQueue.clear();

    for (int i = 0, total = listWidget_profiles->count(); i < total; ++i) {
        auto* pItem = listWidget_profiles->item(i);
        if (!pItem || static_cast<RowKind>(pItem->data(csmRowKindRole).toInt()) != RowKind::Profile || !pItem->data(csmHasSavedFolderRole).toBool() || pItem->data(csmIsOpenRole).toBool()) {
            continue;
        }
        const QString host = pItem->data(csmHostRole).toString().trimmed();
        bool portOk = false;
        const int portInt = pItem->data(csmPortRole).toString().trimmed().toInt(&portOk);
        const bool tls = pItem->data(csmTlsRole).toBool();
        if (host.isEmpty() || !portOk || portInt <= 0 || portInt > 65535) {
            continue;
        }
        const QString cacheKey = qsl("%1:%2:%3").arg(host.toLower()).arg(portInt).arg(tls ? qsl("1") : qsl("0"));
        if (!forceRefresh) {
            if (const auto it = mpState->liveProbeCache.constFind(cacheKey); it != mpState->liveProbeCache.constEnd() && it->checkedUtc.secsTo(nowUtc) < 300) {
                pItem->setData(csmLiveReachStateRole, it->state);
                pItem->setData(csmLiveLatencyMsRole, it->latencyMs);
                continue;
            }
        }
        if (!queuedKeys.contains(cacheKey)) {
            queuedKeys.insert(cacheKey);
            mpState->liveProbeQueue.append({cacheKey, host, static_cast<quint16>(portInt), tls});
        }
    }
    updateGroupHeaderLiveStatus();
    listWidget_profiles->viewport()->update();

    if (mpState->liveProbeQueue.isEmpty()) {
        return;
    }

    constexpr int scmMaxConcurrentLiveProbes = 6;
    mpState->pumpLiveProbesFn = [this]() {
        while (mpState && mpState->liveServerStatusEnabled && !mpState->liveProbeQueue.isEmpty() && mpState->activeLiveProbes.size() < scmMaxConcurrentLiveProbes) {
            const auto target = mpState->liveProbeQueue.takeFirst();
            const quint64 generation = mpState->liveProbeGeneration;
            auto probe = std::make_shared<RedesignState::ActiveLiveProbe>();
            probe->cacheKey = target.cacheKey;
            probe->timer = new QTimer(this);
            probe->timer->setSingleShot(true);
            mpState->activeLiveProbes.append(probe);

            auto finished = std::make_shared<bool>(false);
            auto finishTarget = [this, probe, finished, generation](const int state, const int ms) {
                if (*finished) {
                    return;
                }
                *finished = true;
                if (probe->timer) {
                    probe->timer->stop();
                    probe->timer->deleteLater();
                    probe->timer = nullptr;
                }
                if (probe->socket) {
                    probe->socket->disconnect(this);
                    probe->socket->abort();
                    probe->socket->deleteLater();
                    probe->socket = nullptr;
                }
                if (!mpState || mpState->liveProbeGeneration != generation) {
                    return;
                }
                mpState->activeLiveProbes.removeOne(probe);
                mpState->liveProbeCache.insert(probe->cacheKey, {state, ms, QDateTime::currentDateTimeUtc()});
                for (int i = 0, total = listWidget_profiles->count(); i < total; ++i) {
                    auto* pItem = listWidget_profiles->item(i);
                    if (!pItem || static_cast<RowKind>(pItem->data(csmRowKindRole).toInt()) != RowKind::Profile) {
                        continue;
                    }
                    bool itemPortOk = false;
                    const int itemPortInt = pItem->data(csmPortRole).toString().trimmed().toInt(&itemPortOk);
                    if (!itemPortOk || itemPortInt <= 0 || itemPortInt > 65535) {
                        continue;
                    }
                    const QString itemKey = qsl("%1:%2:%3").arg(pItem->data(csmHostRole).toString().trimmed().toLower()).arg(itemPortInt).arg(pItem->data(csmTlsRole).toBool() ? qsl("1") : qsl("0"));
                    if (itemKey == probe->cacheKey) {
                        pItem->setData(csmLiveReachStateRole, state);
                        pItem->setData(csmLiveLatencyMsRole, ms);
                    }
                }
                updateGroupHeaderLiveStatus();
                listWidget_profiles->viewport()->update();
                QTimer::singleShot(10, this, [this, generation]() {
                    if (mpState && mpState->liveProbeGeneration == generation && mpState->pumpLiveProbesFn) {
                        mpState->pumpLiveProbesFn();
                    }
                });
            };

            probe->elapsed.restart();
            connect(probe->timer, &QTimer::timeout, this, [finishTarget]() {
                finishTarget(-1, 0);
            });
            probe->timer->start(2500);

            if (target.tls) {
#if !defined(QT_NO_SSL)
                if (QSslSocket::supportsSsl()) {
                    auto* pSsl = new QSslSocket(this);
                    probe->socket = pSsl;
                    connect(pSsl, &QSslSocket::encrypted, this, [probe, finishTarget]() {
                        const int ms = qMax(1, static_cast<int>(probe->elapsed.elapsed()));
                        finishTarget(1, ms);
                    });
                    connect(pSsl, &QSslSocket::sslErrors, this, [pSsl](const QList<QSslError>&) {
                        pSsl->ignoreSslErrors();
                    });
                    connect(pSsl, &QAbstractSocket::errorOccurred, this, [finishTarget](QAbstractSocket::SocketError) {
                        finishTarget(-1, 0);
                    });
                    pSsl->connectToHostEncrypted(target.host, target.port);
                } else {
                    finishTarget(-1, 0);
                }
#else
                finishTarget(-1, 0);
#endif
            } else {
                auto* pTcp = new QTcpSocket(this);
                probe->socket = pTcp;
                connect(pTcp, &QTcpSocket::connected, this, [probe, finishTarget]() {
                    const int ms = qMax(1, static_cast<int>(probe->elapsed.elapsed()));
                    finishTarget(1, ms);
                });
                connect(pTcp, &QAbstractSocket::errorOccurred, this, [finishTarget](QAbstractSocket::SocketError) {
                    finishTarget(-1, 0);
                });
                pTcp->connectToHost(target.host, target.port);
            }
        }
    };
    mpState->pumpLiveProbesFn();
}

bool dlgConnectionProfiles::hasActiveFilters() const
{
    return !searchQuery().isEmpty() || mFilterPinnedOnly || (mpState && (mpState->filterOpenOnly || mpState->filterPlayedThisWeek))
           || (showingOnlyMyProfiles() && mpState && !mpState->activeMyTags.isEmpty()) || (!showingOnlyMyProfiles() && mpState && mpState->hasDiscoverFacets());
}

void dlgConnectionProfiles::clearAllFilters()
{
    if (mpState && mpState->pSearchInput) {
        const QSignalBlocker blocker(mpState->pSearchInput);
        mpState->pSearchInput->clear();
        if (mpState->pSearchClearAction) {
            mpState->pSearchClearAction->setVisible(false);
        }
    }
    if (mpProfileChipDelegate) {
        mpProfileChipDelegate->setHighlightQuery(QString());
    }
    if (mpPinnedFilterChip) {
        const QSignalBlocker blocker(mpPinnedFilterChip);
        mpPinnedFilterChip->setChecked(false);
    }
    mFilterPinnedOnly = false;
    if (mpState) {
        for (QToolButton* pChip : {mpState->pOpenFilterChip, mpState->pRecentWeekFilterChip}) {
            if (pChip) {
                const QSignalBlocker blocker(pChip);
                pChip->setChecked(false);
            }
        }
        mpState->filterOpenOnly = false;
        mpState->filterPlayedThisWeek = false;
        mpState->activeMyTags.clear();
        for (const auto& entry : mpState->myTagFilterChips) {
            if (entry.second) {
                const QSignalBlocker blocker(entry.second);
                entry.second->setChecked(false);
            }
        }
        mpState->clearDiscoverFacets();
    }
    applyFilterVisibility();
    listWidget_profiles->viewport()->update();
}

QString dlgConnectionProfiles::searchQuery() const
{
    return (mpState && mpState->pSearchInput) ? mpState->pSearchInput->text().trimmed() : QString();
}

bool dlgConnectionProfiles::switchToOpenProfile(const QString& profileName)
{
    if (profileName.isEmpty() || !HostManager::self()) {
        return false;
    }
    Host* pHost = HostManager::self()->getHost(profileName);
    if (!pHost) {
        return false;
    }
    if (mudlet::self()) {
        mudlet::self()->activateProfile(pHost);
    }
    QDialog::done(QDialog::Accepted);
    return true;
}

bool dlgConnectionProfiles::activatePinnedShortcut(const int pinnedIndex)
{
    if (pinnedIndex < 0 || !widget_topLeft->isVisible() || mKeychainWaitShown) {
        return false;
    }
    const QStringList pinned = pinnedProfiles();
    QStringList existingPinned;
    for (const QString& name : pinned) {
        const QString folder = profileFolderPath(MudletApp::getMudletPath(enums::profilesPath), name);
        if (!folder.isEmpty() && QDir(folder).exists()) {
            existingPinned.append(name);
        }
    }
    if (pinnedIndex >= existingPinned.size()) {
        return false;
    }
    const QString target = existingPinned.at(pinnedIndex);
    if (switchToOpenProfile(target)) {
        return true;
    }
    if (mpTabBar && mpTabBar->isVisible() && mpTabBar->currentIndex() != scmMyGamesTab) {
        mpTabBar->setCurrentIndex(scmMyGamesTab);
    }
    clearAllFilters();
    const auto items = findData(*listWidget_profiles, target, csmNameRole);
    if (items.isEmpty()) {
        return false;
    }
    listWidget_profiles->setCurrentItem(items.first());
    slot_connectOrSwitch();
    return true;
}

void dlgConnectionProfiles::slot_connectOrSwitch()
{
    const QString profileName = selectedProfileName();
    if (!profileName.isEmpty() && switchToOpenProfile(profileName)) {
        return;
    }
    accept();
}

void dlgConnectionProfiles::slot_itemDoubleClicked(QListWidgetItem* pItem)
{
    if (!pItem) {
        return;
    }
    const QString profileName = pItem->data(csmNameRole).toString();
    if (profileName.isEmpty()) {
        return;
    }
    if (switchToOpenProfile(profileName)) {
        return;
    }
    accept();
}

bool dlgConnectionProfiles::itemMatchesSearch(const QListWidgetItem* pItem, const QString& foldedQuery) const
{
    if (!pItem || foldedQuery.isEmpty()) {
        return true;
    }

    const auto matchesField = [&foldedQuery](const QString& field) {
        if (field.isEmpty()) {
            return false;
        }
        return field.contains(foldedQuery, Qt::CaseInsensitive) || uiDesign::foldForSearch(field).contains(foldedQuery, Qt::CaseInsensitive);
    };

    const QString name = pItem->data(csmNameRole).toString();
    if (matchesField(name) || matchesField(pItem->data(csmHostRole).toString()) || matchesField(pItem->data(csmPortRole).toString()) || matchesField(pItem->data(csmLoginRole).toString())) {
        return true;
    }

    const QStringList tags = pItem->data(csmTagsRole).toStringList();
    for (const QString& tag : tags) {
        if (matchesField(tag)) {
            return true;
        }
    }

    if (pItem->data(csmIsCatalogRole).toBool()) {
        if (const auto it = TGameDetails::findGame(name); it != TGameDetails::scmDefaultGames.end()) {
            if (matchesField(it->description)) {
                return true;
            }
            for (const QString& alt : it->alternateHostUrls) {
                if (matchesField(alt)) {
                    return true;
                }
            }
            for (const QString& lang : it->languages) {
                if (matchesField(lang)) {
                    return true;
                }
            }
            for (const QString& genre : it->genres) {
                if (matchesField(genre)) {
                    return true;
                }
            }
            for (const QString& style : it->playstyleTags) {
                if (matchesField(style)) {
                    return true;
                }
            }
            if (it->screenReaderFriendly && (matchesField(qsl("screen-reader")) || matchesField(qsl("screen reader")) || matchesField(qsl("accessible")))) {
                return true;
            }
        }
    }

    return false;
}

void dlgConnectionProfiles::stepVisibleSelection(const int delta)
{
    const int total = listWidget_profiles->count();
    if (total == 0 || delta == 0) {
        return;
    }

    QList<int> visibleRows;
    visibleRows.reserve(total);
    for (int i = 0; i < total; ++i) {
        const auto* pItem = listWidget_profiles->item(i);
        if (!pItem->isHidden() && !pItem->data(csmNameRole).toString().isEmpty() && (pItem->flags() & Qt::ItemIsSelectable)) {
            visibleRows.append(i);
        }
    }
    if (visibleRows.isEmpty()) {
        return;
    }

    const int currentRow = listWidget_profiles->currentRow();
    const int pos = visibleRows.indexOf(currentRow);
    int nextPos = 0;
    if (pos < 0) {
        nextPos = (delta > 0) ? 0 : static_cast<int>(visibleRows.size()) - 1;
    } else {
        nextPos = qBound(0, pos + delta, static_cast<int>(visibleRows.size()) - 1);
    }

    const int targetRow = visibleRows.at(nextPos);
    listWidget_profiles->setCurrentRow(targetRow);
    listWidget_profiles->scrollToItem(listWidget_profiles->item(targetRow));
}

void dlgConnectionProfiles::applyFilterVisibility()
{
    const QString rawQuery = searchQuery();
    const QString foldedQuery = uiDesign::foldForSearch(rawQuery);
    const bool filtering = hasActiveFilters();

    int totalProfiles = 0;
    int visibleProfiles = 0;
    int firstVisibleRow = -1;

    for (int i = 0, total = listWidget_profiles->count(); i < total; ++i) {
        auto* pItem = listWidget_profiles->item(i);
        const auto kind = static_cast<RowKind>(pItem->data(csmRowKindRole).toInt());
        if (kind != RowKind::Profile) {
            continue;
        }
        const QString name = pItem->data(csmNameRole).toString();
        if (name.isEmpty()) {
            continue;
        }
        ++totalProfiles;

        bool visible = true;
        if (!showingOnlyMyProfiles() && isCatalogGameHidden(name)) {
            visible = false;
        }
        if (visible && mFilterPinnedOnly && !pItem->data(csmPinnedRole).toBool()) {
            visible = false;
        }
        if (visible && mpState->filterOpenOnly && !pItem->data(csmIsOpenRole).toBool()) {
            visible = false;
        }
        if (visible && mpState->filterPlayedThisWeek) {
            const QDateTime played = pItem->data(csmLastPlayedRole).toDateTime();
            if (!played.isValid() || played.daysTo(QDateTime::currentDateTime()) > 7) {
                visible = false;
            }
        }
        if (visible && showingOnlyMyProfiles() && !mpState->activeMyTags.isEmpty()) {
            const QStringList itemTags = pItem->data(csmTagsRole).toStringList();
            for (const QString& reqTag : mpState->activeMyTags) {
                if (!itemTags.contains(reqTag, Qt::CaseInsensitive)) {
                    visible = false;
                    break;
                }
            }
        }
        if (visible && !showingOnlyMyProfiles() && mpState->hasDiscoverFacets()) {
            const auto catalogIt = TGameDetails::findGame(name);
            if (catalogIt == TGameDetails::scmDefaultGames.end()) {
                visible = false;
            } else {
                if (!mpState->activeLanguages.isEmpty()) {
                    bool langMatched = false;
                    for (const QString& lang : catalogIt->languages) {
                        if (mpState->activeLanguages.contains(lang.toLower())) {
                            langMatched = true;
                            break;
                        }
                    }
                    if (!langMatched) {
                        visible = false;
                    }
                }
                if (visible && mpState->filterOwnUi && catalogIt->ownUi == GameDetail::OwnUi::None) {
                    visible = false;
                }
                if (visible && mpState->filterTls && !catalogIt->tlsEnabled) {
                    visible = false;
                }
                if (visible && mpState->filterScreenReader && !catalogIt->screenReaderFriendly) {
                    visible = false;
                }
                if (visible && !mpState->activePlaystyles.isEmpty()) {
                    for (const QString& requiredStyle : mpState->activePlaystyles) {
                        if (!catalogIt->playstyleTags.contains(requiredStyle, Qt::CaseInsensitive)) {
                            visible = false;
                            break;
                        }
                    }
                }
                if (visible && !mpState->activeGenres.isEmpty()) {
                    for (const QString& requiredGenre : mpState->activeGenres) {
                        if (!catalogIt->genres.contains(requiredGenre, Qt::CaseInsensitive)) {
                            visible = false;
                            break;
                        }
                    }
                }
            }
        }
        if (visible && !foldedQuery.isEmpty() && !itemMatchesSearch(pItem, foldedQuery)) {
            visible = false;
        }

        pItem->setHidden(!visible);
        if (visible) {
            ++visibleProfiles;
            if (firstVisibleRow == -1) {
                firstVisibleRow = i;
            }
        }
    }

    const bool cardsMode = mpState && mpState->currentDensity == 2;
    if (!filtering) {
        mpState->collapsedDuringFilter.clear();
        mpState->archivedCollapsedDuringFilter = false;
        mpState->lastFilterSearchQuery.clear();
    } else if (foldedQuery != mpState->lastFilterSearchQuery) {
        mpState->collapsedDuringFilter.clear();
        mpState->archivedCollapsedDuringFilter = false;
        mpState->lastFilterSearchQuery = foldedQuery;
    }

    // Handle collapsible server groups: hide empty groups, collapse by default unless persisted expanded,
    // and auto-expand collapsed groups whenever a child or the master group title matches search/filter
    // while still letting the user collapse/expand individual groups during an active filter.
    // In Visual Cards mode, flatten group headers so the card grid flows uniformly.
    for (int i = 0, total = listWidget_profiles->count(); i < total; ++i) {
        auto* pGroupHeader = listWidget_profiles->item(i);
        if (static_cast<RowKind>(pGroupHeader->data(csmRowKindRole).toInt()) != RowKind::ServerGroupHeader) {
            continue;
        }
        const QString key = pGroupHeader->data(csmGroupKeyRole).toString();
        const bool headerMatchesSearch =
                !foldedQuery.isEmpty() && (pGroupHeader->text().contains(foldedQuery, Qt::CaseInsensitive) || uiDesign::foldForSearch(pGroupHeader->text()).contains(foldedQuery, Qt::CaseInsensitive));
        int totalChildren = 0;
        int matchingChildren = 0;
        for (int j = i + 1; j < total; ++j) {
            auto* pChild = listWidget_profiles->item(j);
            if (static_cast<RowKind>(pChild->data(csmRowKindRole).toInt()) != RowKind::Profile || pChild->data(csmGroupKeyRole).toString() != key) {
                break;
            }
            ++totalChildren;
            if (pChild->isHidden() && headerMatchesSearch) {
                bool passesNonSearchFilters = (!mFilterPinnedOnly || pChild->data(csmPinnedRole).toBool()) && (!mpState->filterOpenOnly || pChild->data(csmIsOpenRole).toBool());
                if (passesNonSearchFilters && mpState->filterPlayedThisWeek) {
                    const QDateTime played = pChild->data(csmLastPlayedRole).toDateTime();
                    if (!played.isValid() || played.daysTo(QDateTime::currentDateTime()) > 7) {
                        passesNonSearchFilters = false;
                    }
                }
                if (passesNonSearchFilters && showingOnlyMyProfiles() && !mpState->activeMyTags.isEmpty()) {
                    const QStringList itemTags = pChild->data(csmTagsRole).toStringList();
                    for (const QString& reqTag : mpState->activeMyTags) {
                        if (!itemTags.contains(reqTag, Qt::CaseInsensitive)) {
                            passesNonSearchFilters = false;
                            break;
                        }
                    }
                }
                if (passesNonSearchFilters) {
                    pChild->setHidden(false);
                    ++visibleProfiles;
                }
            }
            if (!pChild->isHidden()) {
                ++matchingChildren;
            }
        }
        pGroupHeader->setData(csmGroupCountRole, filtering ? matchingChildren : totalChildren);
        pGroupHeader->setHidden(cardsMode || matchingChildren == 0);
        const bool effectiveCollapsed = !cardsMode && (filtering ? mpState->collapsedDuringFilter.contains(key) : !mpState->expandedServerGroups.contains(key));
        pGroupHeader->setData(csmGroupCollapsedRole, effectiveCollapsed);
        if (effectiveCollapsed) {
            for (int j = i + 1; j < total; ++j) {
                auto* pChild = listWidget_profiles->item(j);
                if (static_cast<RowKind>(pChild->data(csmRowKindRole).toInt()) != RowKind::Profile || pChild->data(csmGroupKeyRole).toString() != key) {
                    break;
                }
                pChild->setHidden(true);
            }
        }
    }

    // Handle collapsible Archived profiles section at the bottom of My profiles:
    // collapsed by default when unfiltered, auto-expands when searching/filtering finds an archived match.
    for (int i = 0, total = listWidget_profiles->count(); i < total; ++i) {
        auto* pArchHeader = listWidget_profiles->item(i);
        if (static_cast<RowKind>(pArchHeader->data(csmRowKindRole).toInt()) != RowKind::ArchivedHeader) {
            continue;
        }
        int matchingArchived = 0;
        for (int j = i + 1; j < total; ++j) {
            auto* pChild = listWidget_profiles->item(j);
            if (static_cast<RowKind>(pChild->data(csmRowKindRole).toInt()) != RowKind::Profile || !pChild->data(csmArchivedRole).toBool()) {
                break;
            }
            if (!pChild->isHidden()) {
                ++matchingArchived;
            }
        }
        pArchHeader->setHidden(cardsMode || matchingArchived == 0);
        const bool effectiveCollapsed = filtering ? mpState->archivedCollapsedDuringFilter : mpState->archivedSectionCollapsed;
        pArchHeader->setData(csmGroupCollapsedRole, effectiveCollapsed);
        if (effectiveCollapsed) {
            for (int j = i + 1; j < total; ++j) {
                auto* pChild = listWidget_profiles->item(j);
                if (static_cast<RowKind>(pChild->data(csmRowKindRole).toInt()) != RowKind::Profile || !pChild->data(csmArchivedRole).toBool()) {
                    break;
                }
                pChild->setHidden(true);
            }
        }
    }

    // Update quiet Discover footer whenever catalog games are hidden
    if (mpState->pHiddenCatalogBar && mpState->pHiddenCatalogLabel) {
        const int hiddenCount = static_cast<int>(hiddenCatalogGamesList().size());
        const bool showHiddenBar = !showingOnlyMyProfiles() && hiddenCount > 0;
        if (showHiddenBar) {
            //: Quiet Discover footer caption showing how many catalog games are hidden
            mpState->pHiddenCatalogLabel->setText(tr("%n catalog game(s) hidden", "", hiddenCount));
        }
        mpState->pHiddenCatalogBar->setVisible(showHiddenBar);
    }

    // Recompute firstVisibleRow in case collapsing hid the earliest match
    firstVisibleRow = -1;
    for (int i = 0, total = listWidget_profiles->count(); i < total; ++i) {
        const auto* pItem = listWidget_profiles->item(i);
        if (!pItem->isHidden() && static_cast<RowKind>(pItem->data(csmRowKindRole).toInt()) == RowKind::Profile && !pItem->data(csmNameRole).toString().isEmpty()) {
            firstVisibleRow = i;
            break;
        }
    }

    // Show section headers only when they have at least one visible profile or server group below them (hidden in Cards grid)
    for (int i = 0, total = listWidget_profiles->count(); i < total; ++i) {
        auto* pHeader = listWidget_profiles->item(i);
        if (static_cast<RowKind>(pHeader->data(csmRowKindRole).toInt()) != RowKind::SectionHeader) {
            continue;
        }
        if (cardsMode) {
            pHeader->setHidden(true);
            continue;
        }
        int sectionVisible = 0;
        for (int j = i + 1; j < total; ++j) {
            const auto* pChild = listWidget_profiles->item(j);
            const auto childKind = static_cast<RowKind>(pChild->data(csmRowKindRole).toInt());
            if (childKind == RowKind::SectionHeader || childKind == RowKind::ArchivedHeader) {
                break;
            }
            if (!pChild->isHidden()) {
                ++sectionVisible;
            }
        }
        pHeader->setHidden(sectionVisible == 0);
    }

    if (mpState->pSearchCountLabel) {
        if (filtering) {
            //: Live filtered count beside the quick filter pills; %1 is visible matches, %2 is total items
            const QString countText = tr("%1 of %2").arg(visibleProfiles).arg(totalProfiles);
            mpState->pSearchCountLabel->setText(countText);
            //: Screen-reader live announcement of filtered profile count
            mpState->pSearchCountLabel->setAccessibleName(tr("%1 of %2 profiles shown").arg(visibleProfiles).arg(totalProfiles));
            mpState->pSearchCountLabel->show();
            if (QAccessible::isActive()) {
                QAccessibleEvent event(mpState->pSearchCountLabel, QAccessible::NameChanged);
                QAccessible::updateAccessibility(&event);
            }
        } else {
            mpState->pSearchCountLabel->hide();
        }
    }

    updateQuickFiltersVisibility();

    const bool showEmptyState = filtering && totalProfiles > 0 && visibleProfiles == 0;
    if (mpState->pEmptyFilterFrame) {
        if (showEmptyState) {
            if (!rawQuery.isEmpty()) {
                //: Empty-filter message when a search query matches zero profiles; %1 is the query
                mpState->pEmptyFilterLabel->setText(tr("No profiles match \"%1\".").arg(rawQuery));
                const bool canCreate = MudletApp::firstInvalidProfileNameChar(rawQuery).isNull() && MudletApp::profileNameUsableAsIs(rawQuery) && !mProfileList.contains(rawQuery, Qt::CaseInsensitive)
                                       && !signInRemovalPending(rawQuery);
                if (canCreate) {
                    //: Button in the empty-filter state to create a new profile with the typed search query as its name
                    mpState->pCreateFromSearchButton->setText(tr("Create profile \"%1\"").arg(rawQuery));
                    mpState->pCreateFromSearchButton->show();
                } else {
                    mpState->pCreateFromSearchButton->hide();
                }
            } else {
                //: Empty-filter message when active filter chips match zero profiles
                mpState->pEmptyFilterLabel->setText(tr("No profiles match the active filters."));
                mpState->pCreateFromSearchButton->hide();
            }
            listWidget_profiles->hide();
            mpState->pEmptyFilterFrame->show();
        } else {
            mpState->pEmptyFilterFrame->hide();
            listWidget_profiles->show();
        }
    }

    auto* pCurrent = listWidget_profiles->currentItem();
    const bool foldedInsideGroup = pCurrent && pCurrent->data(csmIndentedChildRole).toBool() && !pCurrent->data(csmArchivedRole).toBool()
                                   && (!filtering || mpState->collapsedDuringFilter.contains(pCurrent->data(csmGroupKeyRole).toString()));
    if (firstVisibleRow >= 0 && ((pCurrent && pCurrent->isHidden() && !foldedInsideGroup) || (filtering && !pCurrent))) {
        listWidget_profiles->setCurrentRow(firstVisibleRow);
    }
}

void dlgConnectionProfiles::slot_sortModeChanged(const int index)
{
    if (!mpSortCombo || index < 0) {
        return;
    }
    const int mode = mpSortCombo->itemData(index).toInt();
    const bool myTab = showingOnlyMyProfiles();
    MudletApp::getQSettings()->setValue(myTab ? QLatin1String(scmSettingsKey_sortMy) : QLatin1String(scmSettingsKey_sortAll), mode);

    const QString keepSelected = selectedProfileName();
    sortProfileListItems();
    applyFilterVisibility();
    if (!keepSelected.isEmpty()) {
        const auto items = findData(*listWidget_profiles, keepSelected, csmNameRole);
        if (!items.isEmpty() && !items.first()->isHidden()) {
            mProgrammaticProfileSelection = true;
            listWidget_profiles->setCurrentItem(items.first());
            mProgrammaticProfileSelection = false;
        }
    }
}

void dlgConnectionProfiles::slot_togglePinnedFilter(const bool checked)
{
    mFilterPinnedOnly = checked;
    applyFilterVisibility();

    auto* pCurrent = listWidget_profiles->currentItem();
    if (!pCurrent || pCurrent->isHidden()) {
        for (int i = 0, total = listWidget_profiles->count(); i < total; ++i) {
            if (!listWidget_profiles->item(i)->isHidden()) {
                listWidget_profiles->setCurrentRow(i);
                break;
            }
        }
    }
}

void dlgConnectionProfiles::slot_togglePinCurrentProfile()
{
    const QString name = selectedProfileName();
    if (!name.isEmpty()) {
        togglePinProfile(name);
    }
}

void dlgConnectionProfiles::slot_movePinnedUp()
{
    const QString name = selectedProfileName();
    if (!name.isEmpty()) {
        movePinnedProfile(name, -1);
    }
}

void dlgConnectionProfiles::slot_movePinnedDown()
{
    const QString name = selectedProfileName();
    if (!name.isEmpty()) {
        movePinnedProfile(name, 1);
    }
}

void dlgConnectionProfiles::clearNotificationArea()
{
    mUnsavedChange = {};
    if (mpState) {
        mpState->pendingUndoAction = nullptr;
        if (mpState->pNoticeUndoButton) {
            mpState->pNoticeUndoButton->hide();
        }
        mpState->clearInlineErrors();
    }
    notificationArea->hide();
    notificationAreaIconLabelWarning->hide();
    notificationAreaIconLabelError->hide();
    notificationAreaIconLabelInformation->hide();
    notificationAreaMessageBox->clear();
}

bool dlgConnectionProfiles::eventFilter(QObject* obj, QEvent* event)
{
    if (obj == listWidget_profiles->viewport() && event->type() == QEvent::Resize) {
        if (mpState && mpState->currentDensity == 2) {
            mpState->updateCardsWidth(listWidget_profiles, mpProfileChipDelegate);
        }
    }

    if (mpInspectorBanner && obj == mpInspectorBanner && event->type() == QEvent::MouseButtonRelease) {
        auto* pMouse = static_cast<QMouseEvent*>(event);
        if (pMouse->button() == Qt::LeftButton && mpState && mpState->showInspectorActionsMenuFn) {
            mpState->showInspectorActionsMenuFn();
            return true;
        }
    }

    if (mpState && mpState->pInspectorScroll && obj == mpState->pInspectorScroll->viewport() && event->type() == QEvent::Resize) {
        if (mpInspectorBanner && !mpInspectorBanner->isHidden() && !mpState->lastBannerProfileName.isEmpty()) {
            updateInspectorBanner(mpState->lastBannerProfileName, mpState->lastBannerIconPath);
        }
    }

    if (obj == listWidget_profiles->viewport() && event->type() == QEvent::MouseButtonRelease) {
        auto* pMouse = static_cast<QMouseEvent*>(event);
        if (pMouse->button() == Qt::LeftButton && mpProfileChipDelegate) {
            const QPoint pos = pMouse->position().toPoint();
            if (QListWidgetItem* pItem = listWidget_profiles->itemAt(pos)) {
                const QString name = pItem->data(csmNameRole).toString();
                const bool saved = pItem->data(csmHasSavedFolderRole).toBool();
                const QRect itemRect = listWidget_profiles->visualItemRect(pItem);
                if (!name.isEmpty() && saved && name != scmSelfTestProfile && mpProfileChipDelegate->pinHitRect(itemRect).contains(pos)) {
                    togglePinProfile(name);
                    return true;
                }
            }
        }
    }

    if (event->type() == QEvent::KeyPress) {
        auto* keyEvent = static_cast<QKeyEvent*>(event);
        auto* pTargetWidget = qobject_cast<QWidget*>(obj);
        const bool insideThisDialog = pTargetWidget && (pTargetWidget == this || this->isAncestorOf(pTargetWidget));

        // Pressing "/" anywhere in the dialog outside a text editor focuses the live filter bar
        if (insideThisDialog && keyEvent->key() == Qt::Key_Escape && mpState->creatingNewProfile && mpState->cancelNewProfileDraftFn) {
            mpState->cancelNewProfileDraftFn();
            return true;
        }

        // Pressing Escape anywhere in the dialog clears active filters first before dismissing
        if (insideThisDialog && keyEvent->key() == Qt::Key_Escape && !mpState->creatingNewProfile && obj != mpState->pSearchInput && obj != listWidget_profiles && obj != mpState->pQuickConnectInput
            && hasActiveFilters()) {
            clearAllFilters();
            listWidget_profiles->setFocus();
            return true;
        }

        if (insideThisDialog && keyEvent->key() == Qt::Key_Slash && !(keyEvent->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)) && mpState->pSearchInput
            && mpState->pSearchInput->isVisible() && mpState->pSearchInput->isEnabled() && !qobject_cast<QLineEdit*>(pTargetWidget) && !qobject_cast<QPlainTextEdit*>(pTargetWidget)
            && !pTargetWidget->inherits("QTextEdit") && !pTargetWidget->inherits("QAbstractSpinBox")) {
            mpState->pSearchInput->setFocus();
            mpState->pSearchInput->selectAll();
            return true;
        }

        // Keyboard navigation directly inside the live filter bar
        if (mpState->pSearchInput && obj == mpState->pSearchInput) {
            switch (keyEvent->key()) {
            case Qt::Key_Escape:
                if (hasActiveFilters()) {
                    clearAllFilters();
                    listWidget_profiles->setFocus();
                    return true;
                }
                if (keyEvent->isAutoRepeat()) {
                    return true;
                }
                return QObject::eventFilter(obj, event);
            case Qt::Key_Down:
                stepVisibleSelection(1);
                return true;
            case Qt::Key_Up:
                stepVisibleSelection(-1);
                return true;
            case Qt::Key_Return:
            case Qt::Key_Enter:
                if (keyEvent->modifiers() & Qt::ShiftModifier) {
                    if (offline_button && offline_button->isEnabled()) {
                        slot_load();
                    }
                } else {
                    slot_connectOrSwitch();
                }
                return true;
            default:
                return QObject::eventFilter(obj, event);
            }
        }

        // Keyboard handling directly inside the Quick Connect input
        if (mpState->pQuickConnectInput && obj == mpState->pQuickConnectInput) {
            if (keyEvent->key() == Qt::Key_Return || keyEvent->key() == Qt::Key_Enter) {
                if (mpState->pQuickConnectButton && mpState->pQuickConnectButton->isEnabled()) {
                    mpState->pQuickConnectButton->click();
                }
                return true;
            }
            if (keyEvent->key() == Qt::Key_Escape && !mpState->pQuickConnectInput->text().isEmpty()) {
                mpState->pQuickConnectInput->clear();
                return true;
            }
        }

        // Keyboard flow when the profiles list holds focus
        if (obj == listWidget_profiles) {
            if (keyEvent->key() == Qt::Key_Escape) {
                if (hasActiveFilters()) {
                    clearAllFilters();
                    return true;
                }
                // A held Escape must not close the dialog once it has cleared a
                // filter, nor carry on into it from a window it has just closed
                if (keyEvent->isAutoRepeat()) {
                    return true;
                }
                return QObject::eventFilter(obj, event);
            }

            if (keyEvent->key() == Qt::Key_Return || keyEvent->key() == Qt::Key_Enter) {
                if (keyEvent->modifiers() & Qt::ShiftModifier) {
                    if (offline_button && offline_button->isEnabled()) {
                        slot_load();
                    }
                } else {
                    slot_connectOrSwitch();
                }
                return true;
            }

            // Typing any printable character while the games list has focus routes directly into the
            // always-visible live filter bar rather than silently running an invisible 1-second timer
            if (!(keyEvent->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)) && mpState->pSearchInput && mpState->pSearchInput->isVisible()
                && mpState->pSearchInput->isEnabled()) {
                QString typed = keyEvent->text();
                if (typed.isEmpty() && keyEvent->key() >= Qt::Key_0 && keyEvent->key() <= Qt::Key_Z) {
                    const QChar ch(keyEvent->key());
                    typed = (keyEvent->modifiers() & Qt::ShiftModifier) ? QString(ch.toUpper()) : QString(ch.toLower());
                }
                if (!typed.isEmpty() && typed.at(0).isPrint() && typed != qsl(" ")) {
                    mpState->pSearchInput->setFocus();
                    mpState->pSearchInput->insert(typed);
                    return true;
                }
            }
        }
    }

    // standard event processing
    return QObject::eventFilter(obj, event);
}

void dlgConnectionProfiles::schedulePasswordLoad(const QString& profile_name)
{
    // Asynchronously, to avoid event loop issues
    auto* timer = new QTimer(this);
    timer->setSingleShot(true);
    timer->setProperty("profileName", profile_name);
    connect(timer, &QTimer::timeout, this, &dlgConnectionProfiles::slot_loadPasswordAsync);
    timer->start(0ms);
}

void dlgConnectionProfiles::slot_loadPasswordAsync()
{
    if (!sender()) {
        return;
    }

    // Get the profile name from the timer's property
    QTimer* timer = qobject_cast<QTimer*>(sender());
    if (!timer) {
        return;
    }

    const QString profile_name = timer->property("profileName").toString();
    timer->deleteLater();

    if (profile_name.isEmpty()) {
        return;
    }

    if (!mKeychainOperationProfile.isEmpty()) {
        // A second read of the same profile would only duplicate the one in flight; another
        // profile's has to wait for it, as the dialog handles one read at a time
        if (mKeychainOperationProfile != profile_name) {
            qDebug() << "dlgConnectionProfiles: Deferring the password load for" << profile_name << "until the one for" << mKeychainOperationProfile << "has answered";
            mDeferredPasswordLoadProfile = profile_name;
        } else if (!mDeferredPasswordLoadProfile.isEmpty()) {
            qDebug() << "dlgConnectionProfiles: Dropping the deferred password load for" << mDeferredPasswordLoadProfile << "as" << profile_name << "was picked again";
            mDeferredPasswordLoadProfile.clear();
        }
        return;
    }

    if (mDeferredPasswordLoadProfile == profile_name) {
        mDeferredPasswordLoadProfile.clear();
    }

    // Check if this dialog is still valid and the profile is still selected
    const QString currentProfileName = listWidget_profiles->currentItem() ? listWidget_profiles->currentItem()->data(csmNameRole).toString() : QString();
    if (currentProfileName != profile_name) {
        qDebug() << "dlgConnectionProfiles: Dropping the password load for" << profile_name << "as the selection has changed";
        // A Connect or a copy waiting on this load would otherwise wait for good
        const bool copyWaiting = dropPendingCopy(profile_name);
        if (mPendingProfileLoad == profile_name || copyWaiting) {
            abandonPendingProfileLoad();
        }
        return;
    }

    // If secure storage is enabled, try keychain first, then fallback to QSettings
    if (MudletApp::storingPasswordsSecurely()) {
        mKeychainOperationProfile = profile_name;
        auto* credManager = new CredentialManager(this);
        credManager->retrievePassword(
                profile_name,
                "character",
                [this, credManager, profile_name](bool success, const QString& retrievedPassword, const QString& errorMessage, CredentialManager::ReadOutcome outcome) {
                    bool readFailed = outcome == CredentialManager::ReadOutcome::TimedOut || outcome == CredentialManager::ReadOutcome::Unreadable;
#if defined(Q_OS_ANDROID)
                    // as in Host::lookUpSecuredPassword(): on Android Unavailable is a KeyStore error, on a desktop
                    // only the missing keychain service it reports on every read
                    readFailed = readFailed || outcome == CredentialManager::ReadOutcome::Unavailable;
#endif
                    passwordRetrieved(profile_name, success, retrievedPassword, errorMessage, readFailed);

                    credManager->deleteLater();
                },
                this,
                [this, profile_name](bool success, const QString& retrievedPassword, const QString& errorMessage) {
                    passwordArrivedLate(profile_name, success, retrievedPassword, errorMessage);
                });
    } else {
        // Secure storage disabled, use QSettings directly
        loadPasswordFromSettings(profile_name);

        // Check if there's a pending connection waiting
        if (!completePendingProfileLoad(profile_name)) {
            abandonPendingProfileLoad();
        }
        runPendingCopy(profile_name);
    }
}

void dlgConnectionProfiles::passwordRetrieved(const QString& profileName, bool success, const QString& password, const QString& errorMessage, bool readFailed)
{
    const bool profileStillSelected = listWidget_profiles->currentItem() && listWidget_profiles->currentItem()->data(csmNameRole).toString() == profileName;
    bool passwordUnreadable = false;

    // Clear the operation flag first
    mKeychainOperationProfile.clear();

    // Left set until the load runs, so a Connect in between still waits for it; the selection is
    // checked again then
    const QString deferred = mDeferredPasswordLoadProfile;
    if (!deferred.isEmpty()) {
        schedulePasswordLoad(deferred);
    }

    // Check if profile selection has changed while we were waiting
    if (profileStillSelected) {
        if (success) {
            // A read can answer long after the profile was picked, behind a keychain prompt or queued
            // behind another profile's read: whatever the player typed or erased since is theirs
            if (character_password_entry->isModified()) {
                qDebug() << "dlgConnectionProfiles: Keeping the password field as edited while the saved password for" << profileName << "was being read";
            } else {
                // Temporarily block textChanged signal to avoid triggering save on programmatic setText
                {
                    const QSignalBlocker blocker(character_password_entry);
                    character_password_entry->setText(password);
                }

                if (password.isEmpty()) {
                    qDebug() << "dlgConnectionProfiles: Keychain returned empty password for" << profileName;
                } else {
                    // Any lookup stage (keychain formats or the encrypted file) may have answered, and each logs
                    // where it found the password, so this line names no source.
                    qDebug() << "dlgConnectionProfiles: Successfully loaded the saved password for" << profileName;
                }
            }
        } else {
            // Fallback to QSettings only if credential retrieval failed, and only into an empty
            // field: one the keychain answered late for an earlier read has the password already
            if (character_password_entry->text().isEmpty()) {
                loadPasswordFromSettings(profileName);
            }
            qDebug() << "dlgConnectionProfiles: Credential retrieval unsuccessful for" << profileName << "-" << errorMessage;
            passwordUnreadable = character_password_entry->text().isEmpty() && errorMessage == CredentialManager::unreadableFileError(profileName);
        }
    }

    // A Connect waiting on this read stops here, so the warning stays up and the password can be typed.
    // Offline sends no password, so its load goes ahead.
    const bool offlineLoadQueued = mPendingProfileLoad == profileName && !mPendingConnect;
    // A copy waits only to take the password, so one whose read gave none it should have is not made
    const bool noPasswordToCopy = passwordUnreadable || (readFailed && character_password_entry->text().isEmpty());
    if (noPasswordToCopy && dropPendingCopy(profileName)) {
        abandonPendingProfileLoad();
        //: Shown in the connection dialog when a profile was to be copied but its saved password could not be read from the keychain or its file
        showNotification(tr("The saved password for this profile could not be read, so the profile was not copied. Enter the password, then copy the profile again."),
                         notificationAreaIconLabelWarning);
        return;
    }
    if (passwordUnreadable && !offlineLoadQueued) {
        abandonPendingProfileLoad();
        //: Shown in the connection dialog when a password was saved for the profile but its file could not be opened or decrypted, for example because it is damaged
        showNotification(tr("The saved password for this profile could not be read. Please enter it again."), notificationAreaIconLabelWarning);
        return;
    }

    // Check if there's a pending connection waiting for this password load
    // (do this regardless of profile selection state to avoid hanging); one waiting for the deferred
    // load is completed by that load instead
    if (!completePendingProfileLoad(profileName) && (deferred.isEmpty() || mPendingProfileLoad != deferred)) {
        abandonPendingProfileLoad();
    }
    runPendingCopy(profileName);
}

void dlgConnectionProfiles::passwordArrivedLate(const QString& profileName, bool success, const QString& password, const QString& errorMessage)
{
    if (!success) {
        qDebug() << "dlgConnectionProfiles: Credential retrieval that had timed out was answered unsuccessfully for" << profileName << "-" << errorMessage;
        return;
    }

    // A password typed in the meantime is the user's; anything else came from a store, and may be the
    // encrypted file's copy answered at the deadline, which a keychain write leaves older
    const bool profileStillSelected = listWidget_profiles->currentItem() && listWidget_profiles->currentItem()->data(csmNameRole).toString() == profileName;
    const bool typedInMeantime = character_password_entry->isModified() && !character_password_entry->text().isEmpty();
    if (!password.isEmpty() && profileStillSelected && !typedInMeantime) {
        const QSignalBlocker blocker(character_password_entry);
        character_password_entry->setText(password);
        qDebug() << "dlgConnectionProfiles: Credential retrieval that had timed out was answered, filling the password field for" << profileName;
    }
}

void dlgConnectionProfiles::loadPasswordFromSettings(const QString& profile_name)
{
    // The profile's own "password" file first, because that is where this dialog
    // writes it when passwords are kept in the profile (slot_updatePassword), and
    // where Host reads it back. The settings below are the older location, from
    // before there were profile data files at all: reading only those left the
    // field blank for everyone whose password lives in the file, which is everyone
    // who has chosen profile storage since that choice existed.
    const QString fromProfile = readProfileData(profile_name, qsl("password"));
    if (!fromProfile.isEmpty()) {
        const QSignalBlocker blocker(character_password_entry);
        character_password_entry->setText(fromProfile);
        return;
    }

    auto& settings = *MudletApp::getQSettings();
    settings.beginGroup(qsl("profiles/%1").arg(profile_name));

    // Get password and handle migration
    const QString password = settings.value(qsl("password"), QString()).toString();
    const QString oldPassword = settings.value(qsl("login"), QString()).toString();

    // Temporarily block textChanged signal to avoid triggering save on programmatic setText
    {
        const QSignalBlocker blocker(character_password_entry);

        if (!password.isEmpty()) {
            character_password_entry->setText(password);
        } else if (!oldPassword.isEmpty()) {
            // Migrate old password
            character_password_entry->setText(oldPassword);
            settings.setValue(qsl("password"), oldPassword);
            settings.remove(qsl("login"));
        } else {
            character_password_entry->setText(QString());
        }
    }

    settings.endGroup();
}

void dlgConnectionProfiles::slot_passwordTextChanged()
{
    QListWidgetItem* pItem = listWidget_profiles->currentItem();
    if (!pItem) {
        return;
    }
    mPendingPasswordSaveProfile = pItem->data(csmNameRole).toString();

    // Cancel any pending password save
    if (mPasswordSaveTimer) {
        mPasswordSaveTimer->stop();
    } else {
        mPasswordSaveTimer = new QTimer(this);
        mPasswordSaveTimer->setSingleShot(true);
        mPasswordSaveTimer->setInterval(500ms); // 500ms debounce
        connect(mPasswordSaveTimer, &QTimer::timeout, this, [this]() {
            if (!mPendingPasswordSaveProfile.isEmpty()) {
                // Check if this profile is STILL selected - if not, don't save
                // (user switched away, so the password field content is for a different profile)
                QListWidgetItem* currentItem = listWidget_profiles->currentItem();
                if (currentItem && currentItem->data(csmNameRole).toString() == mPendingPasswordSaveProfile) {
                    slot_updatePassword(character_password_entry->text());
                }
            }
        });
    }
    mPasswordSaveTimer->start();
}

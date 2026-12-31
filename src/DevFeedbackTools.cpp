/***************************************************************************
 *   Copyright (C) 2026 by Mudlet Developers                               *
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

#include "DevFeedbackTools.h"

#include "FlowLayout.h"
#include "MudletApp.h"
#include "dlgConnectionProfiles.h"
#include "mudlet.h"
#include "uiDesign.h"
#include "utils.h"

#ifdef INCLUDE_MCPSERVER
#include "TMCPBridge.h"
#endif

#include <QAbstractButton>
#include <QAbstractItemView>
#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QBuffer>
#include <QButtonGroup>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialog>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QFontMetrics>
#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QRegularExpression>
#include <QSaveFile>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QSet>
#include <QSettings>
#include <QShortcut>
#include <QSpinBox>
#include <QSplitter>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QTabBar>
#include <QTextDocument>
#include <QTextEdit>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QUrl>
#include <QUuid>
#include <QVBoxLayout>
#include <QWindow>

#include <cmath>
#include <functional>
#include <memory>

namespace {

static constexpr char scmProp_devCard[] = "devFeedbackCard";
static constexpr char scmProp_devChip[] = "devFeedbackChip";
static constexpr char scmProp_devToolBtn[] = "devAnnotationToolBtn";
static constexpr char scmProp_devAssistant[] = "devFeedbackAssistant";
static constexpr char scmProp_devErrorCard[] = "devFeedbackErrorCard";
static constexpr char scmSettingsKey_chatGeom[] = "devFeedbackChatGeometry";
static constexpr char scmSettingsKey_pillRelPos[] = "devFeedbackPillRelPos";
static constexpr char scmSettingsKey_pillDocked[] = "devFeedbackPillDocked";
static constexpr char scmSettingsKey_pillShowOnStartup[] = "devFeedbackShowPillOnStartup";
static constexpr char scmSettingsKey_aiProvider[] = "devChatAiProvider";
static constexpr char scmSettingsKey_aiAllowEdits[] = "devChatAiAllowEdits";
static constexpr char scmSettingsKey_aiEffort[] = "devChatAiEffort";
static constexpr char scmSettingsKey_aiWorkspace[] = "devChatWorkspaceDir";
static constexpr char scmSettingsPrefix_aiAll[] = "devChatAiIncludeInAll/";

QString tomlBasicString(const QString& raw)
{
    QString escaped = raw;
    escaped.replace(QLatin1Char('\\'), qsl("\\\\"));
    escaped.replace(QLatin1Char('"'), qsl("\\\""));
    escaped.replace(QLatin1Char('\n'), qsl("\\n"));
    escaped.replace(QLatin1Char('\r'), qsl("\\r"));
    escaped.replace(QLatin1Char('\t'), qsl("\\t"));
    return qsl("\"%1\"").arg(escaped);
}

QString stripAnsiSequences(const QString& raw)
{
    static const QRegularExpression ansiRe(qsl("\x1B\\[[0-9;?]*[ -/]*[@-~]"));
    QString clean = raw;
    clean.remove(ansiRe);
    return clean;
}

bool isHeadlessTestPlatform()
{
    const QString platform = QGuiApplication::platformName();
    return platform == qsl("offscreen") || platform == qsl("minimal") || qEnvironmentVariableIsSet("MUDLET_DISABLE_DEV_AI_AUTO");
}

QString toolToString(const DevAnnotationTool tool)
{
    switch (tool) {
    case DevAnnotationTool::Pen:
        return qsl("pen");
    case DevAnnotationTool::Box:
        return qsl("box");
    case DevAnnotationTool::Arrow:
        return qsl("arrow");
    case DevAnnotationTool::Pin:
        return qsl("pin");
    case DevAnnotationTool::Inspect:
        return qsl("inspect");
    }
    return qsl("pen");
}

QColor annotationSlotColor(const int slot, const uiDesign::ThemeTokens& tokens)
{
    switch (slot) {
    case 1:
        return uiDesign::stateColor(uiDesign::scmStateHue_warning, tokens.darkPage);
    case 2:
        return uiDesign::stateColor(uiDesign::scmStateHue_ok, tokens.darkPage);
    case 3:
        return uiDesign::stateColor(uiDesign::scmStateHue_update, tokens.darkPage);
    case 0:
    default:
        return uiDesign::stateColor(uiDesign::scmStateHue_error, tokens.darkPage);
    }
}

QString encodeImageBase64Png(const QImage& image)
{
    if (image.isNull()) {
        return {};
    }
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    if (!image.save(&buffer, "PNG")) {
        return {};
    }
    return QString::fromLatin1(bytes.toBase64());
}

QString encodeFileBase64(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    return QString::fromLatin1(file.readAll().toBase64());
}

QString truncatedText(const QString& raw, const qsizetype maxLen = 160)
{
    QString clean = raw.simplified();
    if (clean.size() > maxLen) {
        clean = clean.left(maxLen - 1) + QStringLiteral("\u2026");
    }
    return clean;
}

bool isDescendantOf(const QObject* pCandidate, const QObject* pAncestor)
{
    if (!pCandidate || !pAncestor) {
        return false;
    }
    for (const QObject* pCur = pCandidate; pCur != nullptr; pCur = pCur->parent()) {
        if (pCur == pAncestor) {
            return true;
        }
    }
    return false;
}

bool isInternalDevOverlayClass(const QWidget* pWidget)
{
    if (!pWidget) {
        return false;
    }
    const QString cls = QString::fromLatin1(pWidget->metaObject()->className());
    return cls == qsl("DevFeedbackPill") || cls == qsl("DevAnnotationOverlay") || cls == qsl("DevWidgetSpotlight");
}

QPixmap grabWindowClean(QWidget* pTarget)
{
    if (!pTarget) {
        return {};
    }
    QList<QPointer<QWidget>> hiddenOverlays;
    for (QWidget* pChild : pTarget->findChildren<QWidget*>()) {
        if (pChild && pChild->isVisible() && isInternalDevOverlayClass(pChild)) {
            pChild->hide();
            hiddenOverlays.append(pChild);
        }
    }
    if (!hiddenOverlays.isEmpty()) {
        QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
    }
    const QPixmap pix = pTarget->grab();
    for (const QPointer<QWidget>& pOverlay : hiddenOverlays) {
        if (pOverlay) {
            pOverlay->show();
            if (pOverlay->parentWidget() == pTarget) {
                pOverlay->raise();
            }
        }
    }
    return pix;
}

bool isExcludedTargetWindow(QWidget* pWin, const QList<QWidget*>& excludeWidgets)
{
    if (!pWin || !pWin->isVisible() || pWin->isMinimized()) {
        return true;
    }
    // Only real application windows and dialogs can be annotated or host DevFeedbackPill;
    // reparenting the pill into a QTipLabel/Qt::Popup triggers a _q_stylesheet_parent cycle in QStyleSheetStyle.
    const Qt::WindowType winType = pWin->windowType();
    if (winType != Qt::Window && winType != Qt::Dialog) {
        return true;
    }
    if (pWin->windowFlags().testFlag(Qt::WindowDoesNotAcceptFocus) || pWin->testAttribute(Qt::WA_ShowWithoutActivating)) {
        return true;
    }
    const QString cls = QString::fromLatin1(pWin->metaObject()->className());
    if (cls == qsl("QTipLabel") || cls == qsl("QMenu") || cls == qsl("QComboBoxPrivateContainer") || cls == qsl("TFeatureCallout") || cls == qsl("DevChatPanel") || cls == qsl("DevFeedbackPill")
        || cls == qsl("DevAnnotationOverlay") || cls == qsl("DevWidgetSpotlight")) {
        return true;
    }
    for (QWidget* pEx : excludeWidgets) {
        if (pEx && (pWin == pEx || isDescendantOf(pWin, pEx))) {
            return true;
        }
    }
    return false;
}

QWidget* deepestVisibleChildAt(QWidget* pParent, const QPoint& posInParent, QWidget* pIgnoreSubtree)
{
    if (!pParent || !pParent->isVisible() || isDescendantOf(pParent, pIgnoreSubtree) || isInternalDevOverlayClass(pParent)) {
        return nullptr;
    }
    const QObjectList& children = pParent->children();
    for (qsizetype i = children.size() - 1; i >= 0; --i) {
        auto* pChild = qobject_cast<QWidget*>(children.at(i));
        if (!pChild || !pChild->isVisible() || pChild->isWindow() || isDescendantOf(pChild, pIgnoreSubtree) || isInternalDevOverlayClass(pChild)) {
            continue;
        }
        if (!pChild->geometry().contains(posInParent)) {
            continue;
        }
        const QPoint localPos = posInParent - pChild->pos();
        if (QWidget* pDeeper = deepestVisibleChildAt(pChild, localPos, pIgnoreSubtree)) {
            return pDeeper;
        }
        return pChild;
    }
    return pParent;
}

QPointer<DevFeedbackController> sInstance;

} // namespace

// ============================================================================
// DevFeedbackMessage, DevFeedbackThread & DevFeedbackStore
// ============================================================================

QJsonObject DevFeedbackThread::toJson() const
{
    QJsonObject obj;
    obj[qsl("id")] = id;
    obj[qsl("title")] = title;
    if (archived) {
        obj[qsl("archived")] = true;
    }
    if (createdUtc.isValid()) {
        obj[qsl("createdUtc")] = createdUtc.toUTC().toString(Qt::ISODate);
    }
    return obj;
}

DevFeedbackThread DevFeedbackThread::fromJson(const QJsonObject& obj)
{
    DevFeedbackThread th;
    th.id = obj.value(qsl("id")).toString();
    th.title = obj.value(qsl("title")).toString();
    th.archived = obj.value(qsl("archived")).toBool(false);
    th.createdUtc = QDateTime::fromString(obj.value(qsl("createdUtc")).toString(), Qt::ISODate);
    if (!th.createdUtc.isValid()) {
        th.createdUtc = QDateTime::currentDateTimeUtc();
    }
    return th;
}

QJsonObject DevFeedbackMessage::toJson() const
{
    QJsonObject obj;
    obj[qsl("id")] = id;
    if (!threadId.isEmpty() && threadId != QLatin1String(DevFeedbackStore::scmDefaultThreadId)) {
        obj[qsl("threadId")] = threadId;
    }
    obj[qsl("role")] = role;
    obj[qsl("status")] = status;
    if (!deliveryState.isEmpty()) {
        obj[qsl("deliveryState")] = deliveryState;
    }
    if (!inReplyTo.isEmpty()) {
        obj[qsl("inReplyTo")] = inReplyTo;
    }
    if (!providerId.isEmpty()) {
        obj[qsl("providerId")] = providerId;
    }
    if (!providerName.isEmpty()) {
        obj[qsl("providerName")] = providerName;
    }
    if (!dispatchedProviders.isEmpty()) {
        QJsonArray arr;
        for (const QString& name : dispatchedProviders) {
            arr.append(name);
        }
        obj[qsl("dispatchedProviders")] = arr;
    }
    if (errorReply) {
        obj[qsl("errorReply")] = true;
    }
    obj[qsl("timestamp")] = timestamp.toUTC().toString(Qt::ISODate);
    if (seenAt.isValid()) {
        obj[qsl("seenAt")] = seenAt.toUTC().toString(Qt::ISODate);
    }
    obj[qsl("text")] = text;
    if (!windowTitle.isEmpty()) {
        obj[qsl("windowTitle")] = windowTitle;
    }
    if (!windowClass.isEmpty()) {
        obj[qsl("windowClass")] = windowClass;
    }
    if (!windowObjectName.isEmpty()) {
        obj[qsl("windowObjectName")] = windowObjectName;
    }
    if (windowSize.isValid()) {
        obj[qsl("windowSize")] = QJsonObject{{qsl("width"), windowSize.width()}, {qsl("height"), windowSize.height()}};
    }
    if (!appearance.isEmpty()) {
        obj[qsl("appearance")] = appearance;
    }
    if (!cleanImagePath.isEmpty()) {
        obj[qsl("cleanImagePath")] = cleanImagePath;
    }
    if (!annotatedImagePath.isEmpty()) {
        obj[qsl("annotatedImagePath")] = annotatedImagePath;
    }
    if (!widgetsJsonPath.isEmpty()) {
        obj[qsl("widgetsJsonPath")] = widgetsJsonPath;
    }
    if (!annotations.isEmpty()) {
        obj[qsl("annotations")] = annotations;
    }
    if (!hitWidgetSummaries.isEmpty()) {
        QJsonArray arr;
        for (const QString& tag : hitWidgetSummaries) {
            arr.append(tag);
        }
        obj[qsl("hitWidgetSummaries")] = arr;
    }
    return obj;
}

DevFeedbackMessage DevFeedbackMessage::fromJson(const QJsonObject& obj)
{
    DevFeedbackMessage msg;
    msg.id = obj.value(qsl("id")).toString();
    msg.threadId = obj.value(qsl("threadId")).toString(QString::fromLatin1(DevFeedbackStore::scmDefaultThreadId));
    if (msg.threadId.isEmpty()) {
        msg.threadId = QString::fromLatin1(DevFeedbackStore::scmDefaultThreadId);
    }
    msg.role = obj.value(qsl("role")).toString(qsl("user"));
    msg.status = obj.value(qsl("status")).toString(qsl("open"));
    msg.deliveryState = obj.value(qsl("deliveryState")).toString();
    if (msg.deliveryState.isEmpty() && msg.role == qsl("user")) {
        msg.deliveryState = (msg.status == qsl("resolved")) ? qsl("replied") : qsl("saved");
    }
    msg.inReplyTo = obj.value(qsl("inReplyTo")).toString();
    msg.providerId = obj.value(qsl("providerId")).toString();
    msg.providerName = obj.value(qsl("providerName")).toString();
    for (const QJsonValue& val : obj.value(qsl("dispatchedProviders")).toArray()) {
        const QString name = val.toString();
        if (!name.isEmpty()) {
            msg.dispatchedProviders.append(name);
        }
    }
    msg.errorReply = obj.value(qsl("errorReply")).toBool(false);
    msg.timestamp = QDateTime::fromString(obj.value(qsl("timestamp")).toString(), Qt::ISODate);
    if (!msg.timestamp.isValid()) {
        msg.timestamp = QDateTime::currentDateTimeUtc();
    }
    if (const QString seenStr = obj.value(qsl("seenAt")).toString(); !seenStr.isEmpty()) {
        msg.seenAt = QDateTime::fromString(seenStr, Qt::ISODate);
    }
    msg.text = obj.value(qsl("text")).toString();
    msg.windowTitle = obj.value(qsl("windowTitle")).toString();
    msg.windowClass = obj.value(qsl("windowClass")).toString();
    msg.windowObjectName = obj.value(qsl("windowObjectName")).toString();
    if (const QJsonObject sz = obj.value(qsl("windowSize")).toObject(); !sz.isEmpty()) {
        msg.windowSize = QSize(sz.value(qsl("width")).toInt(), sz.value(qsl("height")).toInt());
    }
    msg.appearance = obj.value(qsl("appearance")).toString();
    msg.cleanImagePath = obj.value(qsl("cleanImagePath")).toString();
    msg.annotatedImagePath = obj.value(qsl("annotatedImagePath")).toString();
    msg.widgetsJsonPath = obj.value(qsl("widgetsJsonPath")).toString();
    msg.annotations = obj.value(qsl("annotations")).toArray();
    for (const QJsonValue& val : obj.value(qsl("hitWidgetSummaries")).toArray()) {
        const QString tag = val.toString();
        if (!tag.isEmpty()) {
            msg.hitWidgetSummaries.append(tag);
        }
    }
    return msg;
}

DevFeedbackStore::DevFeedbackStore(const QString& baseDir, QObject* parent)
: QObject(parent)
, mBaseDir(baseDir)
, mActiveThreadId(QString::fromLatin1(scmDefaultThreadId))
, mpWatcher(new QFileSystemWatcher(this))
{
    ensureDefaultThread();
    reloadFromDisk();
    ensureDefaultThread();
    ensureWatcher();
    connect(mpWatcher, &QFileSystemWatcher::fileChanged, this, [this](const QString&) {
        if (mWritingInternally) {
            return;
        }
        reloadFromDisk();
        ensureDefaultThread();
        ensureWatcher();
        emit threadsChanged();
        emit messagesChanged();
    });
}

void DevFeedbackStore::ensureDefaultThread()
{
    const QString defId = QString::fromLatin1(scmDefaultThreadId);
    bool hasDefault = false;
    for (const DevFeedbackThread& th : mThreads) {
        if (th.id == defId) {
            hasDefault = true;
            break;
        }
    }
    if (!hasDefault) {
        DevFeedbackThread def;
        def.id = defId;
        //: Default session thread title in Dev Chat
        def.title = tr("General");
        def.createdUtc = QDateTime::currentDateTimeUtc();
        mThreads.prepend(def);
    }
    bool activeFound = false;
    for (const DevFeedbackThread& th : mThreads) {
        if (th.id == mActiveThreadId) {
            activeFound = true;
            break;
        }
    }
    if (!activeFound) {
        mActiveThreadId = defId;
    }
}

QList<DevFeedbackThread> DevFeedbackStore::threads(const bool includeArchived) const
{
    if (includeArchived) {
        return mThreads;
    }
    QList<DevFeedbackThread> visible;
    for (const DevFeedbackThread& th : mThreads) {
        if (!th.archived || th.id == mActiveThreadId) {
            visible.append(th);
        }
    }
    return visible;
}

bool DevFeedbackStore::setActiveThreadId(const QString& threadId)
{
    if (threadId.isEmpty() || threadId == mActiveThreadId) {
        return false;
    }
    for (const DevFeedbackThread& th : mThreads) {
        if (th.id == threadId) {
            mActiveThreadId = threadId;
            saveToDisk();
            emit threadsChanged();
            emit messagesChanged();
            return true;
        }
    }
    return false;
}

DevFeedbackThread DevFeedbackStore::createThread(const QString& title)
{
    ensureDefaultThread();
    DevFeedbackThread th;
    th.id = qsl("th-%1").arg(QUuid::createUuid().toString(QUuid::WithoutBraces).left(8));
    const QString trimmed = title.trimmed();
    //: Default title for a newly created Dev Chat session thread; %1 is thread number
    th.title = trimmed.isEmpty() ? tr("Session %1").arg(mThreads.size() + 1) : trimmed;
    th.createdUtc = QDateTime::currentDateTimeUtc();
    mThreads.append(th);
    mActiveThreadId = th.id;
    saveToDisk();
    emit threadsChanged();
    emit messagesChanged();
    return th;
}

bool DevFeedbackStore::renameThread(const QString& threadId, const QString& newTitle)
{
    const QString trimmed = newTitle.trimmed();
    if (threadId.isEmpty() || trimmed.isEmpty()) {
        return false;
    }
    for (DevFeedbackThread& th : mThreads) {
        if (th.id == threadId) {
            th.title = trimmed;
            saveToDisk();
            emit threadsChanged();
            return true;
        }
    }
    return false;
}

bool DevFeedbackStore::setThreadArchived(const QString& threadId, const bool archived)
{
    if (threadId.isEmpty() || threadId == QLatin1String(scmDefaultThreadId)) {
        return false;
    }
    for (DevFeedbackThread& th : mThreads) {
        if (th.id == threadId) {
            th.archived = archived;
            if (archived && mActiveThreadId == threadId) {
                mActiveThreadId = QString::fromLatin1(scmDefaultThreadId);
            }
            saveToDisk();
            emit threadsChanged();
            emit messagesChanged();
            return true;
        }
    }
    return false;
}

QString DevFeedbackStore::chatFilePath() const
{
    return QDir(mBaseDir).filePath(qsl("chat.json"));
}

QString DevFeedbackStore::capturesDirPath() const
{
    return QDir(mBaseDir).filePath(qsl("captures"));
}

void DevFeedbackStore::ensureWatcher()
{
    if (!mpWatcher) {
        return;
    }
    const QString path = chatFilePath();
    if (QFileInfo::exists(path) && !mpWatcher->files().contains(path)) {
        mpWatcher->addPath(path);
    }
}

QList<DevFeedbackMessage> DevFeedbackStore::messages(const QString& statusFilter, const QString& threadFilter) const
{
    const QString targetThread = threadFilter.isEmpty() ? mActiveThreadId : threadFilter;
    const bool allThreads = (targetThread == qsl("*"));
    const bool allStatuses = (statusFilter.isEmpty() || statusFilter == qsl("all"));
    QList<DevFeedbackMessage> filtered;
    for (const DevFeedbackMessage& msg : mMessages) {
        const QString msgThread = msg.threadId.isEmpty() ? QString::fromLatin1(scmDefaultThreadId) : msg.threadId;
        if (!allThreads && msgThread != targetThread) {
            continue;
        }
        if (!allStatuses && msg.status.compare(statusFilter, Qt::CaseInsensitive) != 0) {
            continue;
        }
        filtered.append(msg);
    }
    return filtered;
}

DevFeedbackMessage DevFeedbackStore::messageById(const QString& id) const
{
    for (const DevFeedbackMessage& msg : mMessages) {
        if (msg.id == id) {
            return msg;
        }
    }
    return {};
}

QString DevFeedbackStore::nextMessageId() const
{
    const QString stamp = QDateTime::currentDateTimeUtc().toString(qsl("yyyyMMdd-HHmmss"));
    mIdSequence = qMax(mIdSequence, static_cast<int>(mMessages.size()));
    QString candidate;
    do {
        ++mIdSequence;
        candidate = qsl("fb-%1-%2").arg(stamp).arg(mIdSequence, 3, 10, QLatin1Char('0'));
    } while (!messageById(candidate).id.isEmpty());
    return candidate;
}

bool DevFeedbackStore::saveCaptureFiles(
        const QString& messageId, const QImage& cleanImage, const QImage& annotatedImage, const QJsonObject& widgetsDump, QString* pCleanPath, QString* pAnnotatedPath, QString* pWidgetsPath)
{
    QDir().mkpath(capturesDirPath());
    const QDir capDir(capturesDirPath());
    bool ok = true;
    if (!cleanImage.isNull()) {
        const QString path = capDir.filePath(qsl("%1-clean.png").arg(messageId));
        if (cleanImage.save(path, "PNG")) {
            if (pCleanPath) {
                *pCleanPath = path;
            }
        } else {
            ok = false;
        }
    }
    if (!annotatedImage.isNull()) {
        const QString path = capDir.filePath(qsl("%1-annotated.png").arg(messageId));
        if (annotatedImage.save(path, "PNG")) {
            if (pAnnotatedPath) {
                *pAnnotatedPath = path;
            }
        } else {
            ok = false;
        }
    }
    if (!widgetsDump.isEmpty()) {
        const QString path = capDir.filePath(qsl("%1-widgets.json").arg(messageId));
        QSaveFile out(path);
        if (out.open(QIODevice::WriteOnly)) {
            out.write(QJsonDocument(widgetsDump).toJson(QJsonDocument::Indented));
            if (out.commit()) {
                if (pWidgetsPath) {
                    *pWidgetsPath = path;
                }
            } else {
                ok = false;
            }
        } else {
            ok = false;
        }
    }
    return ok;
}

DevFeedbackMessage DevFeedbackStore::appendUserMessage(const QString& text,
                                                       const QString& windowTitle,
                                                       const QString& windowClass,
                                                       const QString& windowObjectName,
                                                       const QSize& windowSize,
                                                       const QString& appearance,
                                                       const QImage& cleanImage,
                                                       const QImage& annotatedImage,
                                                       const QJsonArray& annotations,
                                                       const QJsonObject& widgetsDump)
{
    DevFeedbackMessage msg;
    msg.id = nextMessageId();
    msg.threadId = mActiveThreadId.isEmpty() ? QString::fromLatin1(scmDefaultThreadId) : mActiveThreadId;
    msg.role = qsl("user");
    msg.status = qsl("open");
    msg.deliveryState = qsl("saved");
    msg.timestamp = QDateTime::currentDateTimeUtc();
    msg.text = text.trimmed();
    msg.windowTitle = windowTitle;
    msg.windowClass = windowClass;
    msg.windowObjectName = windowObjectName;
    msg.windowSize = windowSize;
    msg.appearance = appearance;
    msg.annotations = annotations;

    QSet<QString> seenTags;
    for (const QJsonValue& val : annotations) {
        const QString tag = DevUiInspector::widgetSummaryTag(val.toObject().value(qsl("widgetHit")).toObject());
        if (!tag.isEmpty() && !seenTags.contains(tag)) {
            seenTags.insert(tag);
            msg.hitWidgetSummaries.append(tag);
        }
    }

    saveCaptureFiles(msg.id, cleanImage, annotatedImage, widgetsDump, &msg.cleanImagePath, &msg.annotatedImagePath, &msg.widgetsJsonPath);
    mMessages.append(msg);
    saveToDisk();
    emit messagesChanged();
    return msg;
}

DevFeedbackMessage
DevFeedbackStore::appendAssistantReply(const QString& text, const QString& inReplyTo, const bool markResolved, const QString& providerId, const QString& providerName, const bool errorReply)
{
    const QDateTime nowUtc = QDateTime::currentDateTimeUtc();
    QString replyThreadId = mActiveThreadId.isEmpty() ? QString::fromLatin1(scmDefaultThreadId) : mActiveThreadId;
    if (!inReplyTo.isEmpty()) {
        for (DevFeedbackMessage& existing : mMessages) {
            if (existing.id == inReplyTo) {
                if (!existing.threadId.isEmpty()) {
                    replyThreadId = existing.threadId;
                }
                if (!errorReply) {
                    existing.deliveryState = qsl("replied");
                    if (!existing.seenAt.isValid()) {
                        existing.seenAt = nowUtc;
                    }
                    if (markResolved) {
                        existing.status = qsl("resolved");
                    }
                } else if (existing.deliveryState == qsl("dispatching")) {
                    existing.deliveryState = qsl("saved");
                }
                break;
            }
        }
    }

    DevFeedbackMessage reply;
    reply.id = nextMessageId();
    reply.threadId = replyThreadId;
    reply.role = qsl("assistant");
    reply.status = markResolved ? qsl("resolved") : qsl("open");
    reply.inReplyTo = inReplyTo;
    reply.providerId = providerId;
    reply.providerName = providerName;
    reply.errorReply = errorReply;
    reply.timestamp = nowUtc;
    reply.text = text.trimmed();
    mMessages.append(reply);
    saveToDisk();
    emit messagesChanged();
    return reply;
}

bool DevFeedbackStore::markMessageDispatched(const QString& id, const QStringList& providerNames)
{
    if (id.isEmpty() || providerNames.isEmpty()) {
        return false;
    }
    for (DevFeedbackMessage& msg : mMessages) {
        if (msg.id == id && msg.role == qsl("user")) {
            msg.deliveryState = qsl("dispatching");
            msg.dispatchedProviders = providerNames;
            saveToDisk();
            emit messagesChanged();
            return true;
        }
    }
    return false;
}

bool DevFeedbackStore::resetStaleDispatching(const QString& id)
{
    bool changed = false;
    for (DevFeedbackMessage& msg : mMessages) {
        if (msg.role == qsl("user") && msg.deliveryState == qsl("dispatching") && (id.isEmpty() || msg.id == id)) {
            msg.deliveryState = qsl("saved");
            changed = true;
        }
    }
    if (changed) {
        saveToDisk();
        emit messagesChanged();
    }
    return changed;
}

bool DevFeedbackStore::markMessagesSeen(const QStringList& ids)
{
    if (ids.isEmpty()) {
        return false;
    }
    const QSet<QString> targetIds(ids.begin(), ids.end());
    const QDateTime nowUtc = QDateTime::currentDateTimeUtc();
    bool changed = false;
    for (DevFeedbackMessage& msg : mMessages) {
        if (msg.role == qsl("user") && targetIds.contains(msg.id) && (msg.deliveryState.isEmpty() || msg.deliveryState == qsl("saved") || msg.deliveryState == qsl("dispatching"))) {
            msg.deliveryState = qsl("seen");
            msg.seenAt = nowUtc;
            changed = true;
        }
    }
    if (changed) {
        saveToDisk();
        emit messagesChanged();
    }
    return changed;
}

bool DevFeedbackStore::setMessageStatus(const QString& id, const QString& status)
{
    for (DevFeedbackMessage& msg : mMessages) {
        if (msg.id == id) {
            if (msg.status == status) {
                return true;
            }
            msg.status = status;
            saveToDisk();
            emit messagesChanged();
            return true;
        }
    }
    return false;
}

bool DevFeedbackStore::removeMessage(const QString& id, const bool removeReplies)
{
    if (id.isEmpty()) {
        return false;
    }
    const qsizetype before = mMessages.size();
    mMessages.removeIf([&id, removeReplies](const DevFeedbackMessage& msg) {
        if (msg.id == id) {
            return true;
        }
        if (removeReplies && msg.role == qsl("assistant") && msg.inReplyTo == id) {
            return true;
        }
        return false;
    });
    if (mMessages.size() != before) {
        saveToDisk();
        emit messagesChanged();
        return true;
    }
    return false;
}

int DevFeedbackStore::clearResolved()
{
    const QString targetThread = mActiveThreadId.isEmpty() ? QString::fromLatin1(scmDefaultThreadId) : mActiveThreadId;
    const qsizetype before = mMessages.size();
    QSet<QString> survivingUserIds;
    for (const DevFeedbackMessage& msg : mMessages) {
        const QString msgThread = msg.threadId.isEmpty() ? QString::fromLatin1(scmDefaultThreadId) : msg.threadId;
        if (msg.role == qsl("user") && (msgThread != targetThread || msg.status != qsl("resolved"))) {
            survivingUserIds.insert(msg.id);
        }
    }
    mMessages.removeIf([&survivingUserIds, &targetThread](const DevFeedbackMessage& msg) {
        const QString msgThread = msg.threadId.isEmpty() ? QString::fromLatin1(scmDefaultThreadId) : msg.threadId;
        if (msgThread != targetThread) {
            return false;
        }
        if (msg.status == qsl("resolved")) {
            return true;
        }
        // Drop assistant replies whose parent user message was cleared so Retry buttons never orphan.
        if (msg.role == qsl("assistant") && !msg.inReplyTo.isEmpty() && !survivingUserIds.contains(msg.inReplyTo)) {
            return true;
        }
        return false;
    });
    const int removed = static_cast<int>(before - mMessages.size());
    if (removed > 0) {
        saveToDisk();
        emit messagesChanged();
    }
    return removed;
}

void DevFeedbackStore::clearAll()
{
    const QString targetThread = mActiveThreadId.isEmpty() ? QString::fromLatin1(scmDefaultThreadId) : mActiveThreadId;
    mMessages.removeIf([&targetThread](const DevFeedbackMessage& msg) {
        const QString msgThread = msg.threadId.isEmpty() ? QString::fromLatin1(scmDefaultThreadId) : msg.threadId;
        return msgThread == targetThread;
    });
    saveToDisk();
    emit messagesChanged();
}

void DevFeedbackStore::reloadFromDisk()
{
    QFile file(chatFilePath());
    if (!file.open(QIODevice::ReadOnly)) {
        return;
    }
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
    if (!doc.isObject()) {
        return;
    }
    const QJsonObject root = doc.object();
    QList<DevFeedbackThread> loadedThreads;
    for (const QJsonValue& val : root.value(qsl("threads")).toArray()) {
        if (val.isObject()) {
            const DevFeedbackThread th = DevFeedbackThread::fromJson(val.toObject());
            if (!th.id.isEmpty()) {
                loadedThreads.append(th);
            }
        }
    }
    if (!loadedThreads.isEmpty()) {
        mThreads = loadedThreads;
    }
    if (const QString savedActive = root.value(qsl("activeThreadId")).toString(); !savedActive.isEmpty()) {
        mActiveThreadId = savedActive;
    }
    QList<DevFeedbackMessage> loaded;
    for (const QJsonValue& val : root.value(qsl("messages")).toArray()) {
        if (val.isObject()) {
            loaded.append(DevFeedbackMessage::fromJson(val.toObject()));
        }
    }
    mMessages = loaded;
    mIdSequence = qMax(mIdSequence, static_cast<int>(mMessages.size()));
    ensureDefaultThread();
}

bool DevFeedbackStore::saveToDisk()
{
    QDir().mkpath(mBaseDir);
    ensureDefaultThread();
    QJsonArray threadArr;
    for (const DevFeedbackThread& th : mThreads) {
        threadArr.append(th.toJson());
    }
    QJsonArray arr;
    for (const DevFeedbackMessage& msg : mMessages) {
        arr.append(msg.toJson());
    }
    QJsonObject root;
    root[qsl("schemaVersion")] = 2;
    root[qsl("activeThreadId")] = mActiveThreadId;
    root[qsl("threads")] = threadArr;
    root[qsl("messages")] = arr;

    mWritingInternally = true;
    QSaveFile out(chatFilePath());
    bool ok = false;
    if (out.open(QIODevice::WriteOnly)) {
        out.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
        ok = out.commit();
    }
    mWritingInternally = false;
    ensureWatcher();
    return ok;
}

// ============================================================================
// DevAiDispatcher (Local Subscription CLI Harness Orchestrator)
// ============================================================================

namespace {

bool directoryLooksLikeRepo(const QString& dirPath)
{
    if (dirPath.isEmpty()) {
        return false;
    }
    const QDir dir(dirPath);
    if (!dir.exists()) {
        return false;
    }
    if (dir.exists(qsl(".git"))) {
        return true;
    }
    return dir.exists(qsl("CMakeLists.txt")) && dir.exists(qsl("src"));
}

QStringList standardHarnessSearchDirs(const QString& homeDir)
{
    const QString home = homeDir.isEmpty() ? QDir::homePath() : homeDir;
    QStringList dirs;
    if (!home.isEmpty()) {
        dirs << QDir(home).filePath(qsl(".local/bin")) << QDir(home).filePath(qsl(".amp/bin")) << QDir(home).filePath(qsl(".claude/local")) << QDir(home).filePath(qsl(".npm-global/bin"))
             << QDir(home).filePath(qsl(".bun/bin")) << QDir(home).filePath(qsl(".cargo/bin"));
    }
    dirs << qsl("/usr/local/bin") << qsl("/opt/homebrew/bin") << qsl("/home/linuxbrew/.linuxbrew/bin");
    return dirs;
}

QJsonObject extractLastJsonObject(const QByteArray& raw)
{
    const QByteArray trimmed = raw.trimmed();
    if (trimmed.isEmpty()) {
        return {};
    }
    const QJsonDocument direct = QJsonDocument::fromJson(trimmed);
    if (direct.isObject()) {
        return direct.object();
    }
    // Scan from the last line upward in case glog or CLI warnings preceded the JSON line.
    const QList<QByteArray> lines = trimmed.split('\n');
    for (qsizetype i = lines.size() - 1; i >= 0; --i) {
        const QByteArray line = lines.at(i).trimmed();
        if (line.startsWith('{')) {
            const QJsonDocument doc = QJsonDocument::fromJson(line);
            if (doc.isObject()) {
                return doc.object();
            }
        }
    }
    const qsizetype bracePos = trimmed.lastIndexOf("\n{");
    if (bracePos >= 0) {
        const QJsonDocument doc = QJsonDocument::fromJson(trimmed.mid(bracePos + 1));
        if (doc.isObject()) {
            return doc.object();
        }
    }
    return {};
}

QString formatConciseCliError(const QByteArray& stderrBytes, const QByteArray& stdoutBytes, const int exitCode)
{
    QString raw = stripAnsiSequences(QString::fromUtf8(stderrBytes)).trimmed();
    if (raw.isEmpty()) {
        raw = stripAnsiSequences(QString::fromUtf8(stdoutBytes)).trimmed();
    }
    if (raw.isEmpty()) {
        return DevAiDispatcher::tr("CLI exited with code %1 and produced no output.").arg(exitCode);
    }
    QStringList keptLines;
    for (const QString& line : raw.split(QLatin1Char('\n'))) {
        const QString t = line.trimmed();
        if (t.isEmpty()) {
            continue;
        }
        // Skip noisy Go/Node stack trace frames so the user sees the actionable reason first.
        if (t.startsWith(qsl("at ")) || t.startsWith(qsl("| ")) || t.startsWith(qsl("WARNING: proceeding, even though"))) {
            continue;
        }
        keptLines.append(t);
        if (keptLines.size() >= 6) {
            break;
        }
    }
    QString concise = keptLines.isEmpty() ? raw : keptLines.join(QLatin1Char('\n'));
    if (concise.size() > 480) {
        concise = concise.left(479) + QStringLiteral("\u2026");
    }
    return concise;
}

bool writeUtf8FileAtomically(const QString& path, const QByteArray& bytes)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile out(path);
    if (!out.open(QIODevice::WriteOnly)) {
        return false;
    }
    if (out.write(bytes) != bytes.size()) {
        out.cancelWriting();
        return false;
    }
    return out.commit();
}

} // namespace

DevAiDispatcher::DevAiDispatcher(const QString& runsBaseDir, QObject* parent)
: QObject(parent)
, mRunsBaseDir(runsBaseDir)
{
    mProviders = {
            //: Display name for the Antigravity CLI AI provider in Dev Chat
            {qsl("antigravity"), tr("Antigravity"), qsl("agy"), QString(), false, true, true, false, false},
            //: Display name for the Claude Code CLI AI provider in Dev Chat
            {qsl("claude"), tr("Claude"), qsl("claude"), QString(), false, true, true, true, false},
            //: Display name for the ChatGPT / Codex CLI AI provider in Dev Chat
            {qsl("chatgpt"), tr("ChatGPT (Codex)"), qsl("codex"), QString(), false, true, true, true, true},
            //: Display name for the Gemini CLI AI provider in Dev Chat
            {qsl("gemini"), tr("Gemini CLI"), qsl("gemini"), QString(), false, true, true, false, false},
            //: Display name for the Amp CLI AI provider in Dev Chat
            {qsl("amp"), tr("Amp"), qsl("amp"), QString(), false, false, false, true, false},
    };
    loadSettings();
}

DevAiDispatcher::~DevAiDispatcher()
{
    const QList<int> runIds = mActiveRuns.keys();
    for (const int runId : runIds) {
        ActiveRun run = mActiveRuns.take(runId);
        run.cancelled = true;
        if (run.stallTimer) {
            run.stallTimer->stop();
        }
        if (run.maxWallTimer) {
            run.maxWallTimer->stop();
        }
        if (run.process) {
            run.process->disconnect(this);
            if (run.process->state() != QProcess::NotRunning) {
                run.process->kill();
                run.process->waitForFinished(500);
            }
        }
        cleanupRunTempDir(run.tempRunDir);
    }
}

void DevAiDispatcher::loadSettings()
{
    if (auto* pSettings = MudletApp::getQSettings()) {
        mSelectedProviderKey = pSettings->value(QLatin1String(scmSettingsKey_aiProvider)).toString();
        mAllowCodeEdits = pSettings->value(QLatin1String(scmSettingsKey_aiAllowEdits), false).toBool();
        const int savedEffort = pSettings->value(QLatin1String(scmSettingsKey_aiEffort), static_cast<int>(DevAiEffort::Balanced)).toInt();
        mEffort = static_cast<DevAiEffort>(qBound(0, savedEffort, 2));
        const QString savedWorkspace = pSettings->value(QLatin1String(scmSettingsKey_aiWorkspace)).toString().trimmed();
        if (!savedWorkspace.isEmpty() && QFileInfo(savedWorkspace).isDir()) {
            mWorkspaceDir = savedWorkspace;
        }
        for (DevAiProviderInfo& info : mProviders) {
            const QString key = QString::fromLatin1(scmSettingsPrefix_aiAll) + info.id;
            info.includedInAll = pSettings->contains(key) ? pSettings->value(key, info.defaultInAll).toBool() : info.defaultInAll;
        }
    }
    if (mWorkspaceDir.isEmpty()) {
#ifdef INCLUDE_MCPSERVER
        const QString binPath = TMCPBridge::mudletBinaryPath();
#else
        const QString binPath = QCoreApplication::applicationFilePath();
#endif
        mWorkspaceDir = detectWorkspaceDirectory(binPath, QDir::currentPath());
    }
}

void DevAiDispatcher::saveIncludedInAllSettings()
{
    if (auto* pSettings = MudletApp::getQSettings()) {
        for (const DevAiProviderInfo& info : mProviders) {
            pSettings->setValue(QString::fromLatin1(scmSettingsPrefix_aiAll) + info.id, info.includedInAll);
        }
    }
}

QProcessEnvironment DevAiDispatcher::sanitizedHostEnvironment(const QProcessEnvironment& baseEnv, const QString& homeDir)
{
    QProcessEnvironment env = baseEnv;
    const QString sep = QString(QDir::listSeparator());
    const QString appDir = env.value(qsl("APPDIR"));
    if (!appDir.isEmpty()) {
        const QString appDirPrefix = appDir.endsWith(QLatin1Char('/')) ? appDir : (appDir + QLatin1Char('/'));
        const QStringList pathVars{
                qsl("LD_LIBRARY_PATH"),
                qsl("QT_PLUGIN_PATH"),
                qsl("QT_QPA_PLATFORM_PLUGIN_PATH"),
                qsl("QML2_IMPORT_PATH"),
                qsl("XDG_DATA_DIRS"),
                qsl("GI_TYPELIB_PATH"),
                qsl("PYTHONPATH"),
        };
        for (const QString& var : pathVars) {
            if (!env.contains(var)) {
                continue;
            }
            const QStringList parts = env.value(var).split(sep, Qt::SkipEmptyParts);
            QStringList kept;
            for (const QString& part : parts) {
                if (part == appDir || part.startsWith(appDirPrefix)) {
                    continue;
                }
                kept.append(part);
            }
            if (kept.isEmpty()) {
                env.remove(var);
            } else {
                env.insert(var, kept.join(sep));
            }
        }
        if (!env.contains(qsl("LD_LIBRARY_PATH")) && env.contains(qsl("APPIMAGE_ORIG_LD_LIBRARY_PATH"))) {
            env.insert(qsl("LD_LIBRARY_PATH"), env.value(qsl("APPIMAGE_ORIG_LD_LIBRARY_PATH")));
        }
        for (const QString& dropVar : {qsl("APPDIR"), qsl("APPIMAGE"), qsl("ARGV0"), qsl("OWD"), qsl("PYTHONHOME"), qsl("GDK_PIXBUF_MODULE_FILE"), qsl("GIO_MODULE_DIR")}) {
            env.remove(dropVar);
        }
    }

    // Desktop-launched AppImages often inherit a minimal PATH that omits ~/.local/bin and
    // user-installed CLI tools; append any existing standard user binary dirs so harnesses
    // and their subprocess helpers (node, git, rg) resolve cleanly.
    const QString resolvedHome = !homeDir.isEmpty() ? homeDir : env.value(qsl("HOME"), QDir::homePath());
    QStringList pathParts = env.value(qsl("PATH")).split(sep, Qt::SkipEmptyParts);
    for (const QString& extraDir : standardHarnessSearchDirs(resolvedHome)) {
        if (!pathParts.contains(extraDir) && QFileInfo(extraDir).isDir()) {
            pathParts.append(extraDir);
        }
    }
    if (!pathParts.isEmpty()) {
        env.insert(qsl("PATH"), pathParts.join(sep));
    }
    return env;
}

QString DevAiDispatcher::findHarnessExecutable(const QString& binaryName, const QStringList& extraSearchDirs)
{
    if (binaryName.isEmpty()) {
        return {};
    }
    if (!extraSearchDirs.isEmpty()) {
        const QString found = QStandardPaths::findExecutable(binaryName, extraSearchDirs);
        if (!found.isEmpty() && QFileInfo(found).isExecutable() && !QFileInfo(found).isDir()) {
            return found;
        }
    }
    const QString onPath = QStandardPaths::findExecutable(binaryName);
    if (!onPath.isEmpty() && QFileInfo(onPath).isExecutable() && !QFileInfo(onPath).isDir()) {
        return onPath;
    }
    const QString inCommon = QStandardPaths::findExecutable(binaryName, standardHarnessSearchDirs(QDir::homePath()));
    if (!inCommon.isEmpty() && QFileInfo(inCommon).isExecutable() && !QFileInfo(inCommon).isDir()) {
        return inCommon;
    }
    return {};
}

QString DevAiDispatcher::detectWorkspaceDirectory(const QString& binaryPath, const QString& currentPath)
{
    auto walkUpForRepo = [](const QString& startDir, const int maxHops, const bool checkMudletChild) -> QString {
        if (startDir.isEmpty()) {
            return {};
        }
        QDir dir(startDir);
        for (int i = 0; i <= maxHops; ++i) {
            if (directoryLooksLikeRepo(dir.absolutePath())) {
                return dir.absolutePath();
            }
            if (checkMudletChild) {
                const QString child = dir.filePath(qsl("mudlet"));
                if (directoryLooksLikeRepo(child)) {
                    return QDir(child).absolutePath();
                }
            }
            if (!dir.cdUp()) {
                break;
            }
        }
        return {};
    };

    if (!currentPath.isEmpty()) {
        const QString fromCwd = walkUpForRepo(currentPath, 6, false);
        if (!fromCwd.isEmpty()) {
            return fromCwd;
        }
    }
    if (!binaryPath.isEmpty()) {
        const QString binDir = QFileInfo(binaryPath).absolutePath();
        const QString fromBin = walkUpForRepo(binDir, 4, true);
        if (!fromBin.isEmpty()) {
            return fromBin;
        }
    }
    return {};
}

void DevAiDispatcher::setProviderExecutableOverrideForTesting(const QString& providerId, const QString& executablePath)
{
    if (executablePath.isEmpty()) {
        mTestExecutableOverrides.remove(providerId);
    } else {
        mTestExecutableOverrides.insert(providerId, executablePath);
    }
}

void DevAiDispatcher::setCommandTimeoutMs(const int timeoutMs)
{
    mCommandTimeoutMs = qMax(1000, timeoutMs);
}

void DevAiDispatcher::discoverProviders(const QStringList& extraSearchDirs)
{
    bool anyDefaultInAllAvailable = false;
    for (DevAiProviderInfo& info : mProviders) {
        if (mTestExecutableOverrides.contains(info.id)) {
            const QString overridePath = mTestExecutableOverrides.value(info.id);
            info.executablePath = overridePath;
            info.available = !overridePath.isEmpty() && QFileInfo::exists(overridePath);
        } else {
            info.executablePath = findHarnessExecutable(info.binaryName, extraSearchDirs);
            info.available = !info.executablePath.isEmpty();
        }
        if (info.available && info.defaultInAll) {
            anyDefaultInAllAvailable = true;
        }
    }

    // If only optional providers (like Amp) are installed and the user has not explicitly configured
    // them yet, auto-include them in All so All still dispatches to something useful.
    if (!anyDefaultInAllAvailable) {
        auto* pSettings = MudletApp::getQSettings();
        for (DevAiProviderInfo& info : mProviders) {
            const QString key = QString::fromLatin1(scmSettingsPrefix_aiAll) + info.id;
            if (info.available && (!pSettings || !pSettings->contains(key))) {
                info.includedInAll = true;
            }
        }
    }

    // Ensure selected provider stays valid: default to the first available provider on fresh setups.
    const QList<DevAiProviderInfo> installed = installedProviders();
    if (mSelectedProviderKey.isEmpty()) {
        mSelectedProviderKey = installed.isEmpty() ? QString::fromLatin1(scmProviderKeyManual) : installed.first().id;
    } else if (mSelectedProviderKey != QLatin1String(scmProviderKeyAll) && mSelectedProviderKey != QLatin1String(scmProviderKeyManual)) {
        const DevAiProviderInfo chosen = providerById(mSelectedProviderKey);
        if (!chosen.available) {
            mSelectedProviderKey = installed.isEmpty() ? QString::fromLatin1(scmProviderKeyManual) : installed.first().id;
        }
    } else if (mSelectedProviderKey == QLatin1String(scmProviderKeyAll) && installed.isEmpty()) {
        mSelectedProviderKey = QString::fromLatin1(scmProviderKeyManual);
    }

    emit providersChanged();
    emit dispatchStateChanged();
}

QList<DevAiProviderInfo> DevAiDispatcher::installedProviders() const
{
    QList<DevAiProviderInfo> out;
    for (const DevAiProviderInfo& info : mProviders) {
        if (info.available) {
            out.append(info);
        }
    }
    return out;
}

QList<DevAiProviderInfo> DevAiDispatcher::activeAllProviders() const
{
    QList<DevAiProviderInfo> out;
    for (const DevAiProviderInfo& info : mProviders) {
        if (info.available && info.includedInAll) {
            out.append(info);
        }
    }
    return out;
}

DevAiProviderInfo DevAiDispatcher::providerById(const QString& providerId) const
{
    for (const DevAiProviderInfo& info : mProviders) {
        if (info.id == providerId) {
            return info;
        }
    }
    return {};
}

bool DevAiDispatcher::providerIncludedInAll(const QString& providerId) const
{
    return providerById(providerId).includedInAll;
}

void DevAiDispatcher::setProviderIncludedInAll(const QString& providerId, const bool included)
{
    for (DevAiProviderInfo& info : mProviders) {
        if (info.id == providerId) {
            if (info.includedInAll == included) {
                return;
            }
            info.includedInAll = included;
            saveIncludedInAllSettings();
            emit providersChanged();
            emit dispatchStateChanged();
            return;
        }
    }
}

void DevAiDispatcher::setSelectedProviderKey(const QString& key)
{
    const QString cleaned = key.trimmed();
    if (cleaned.isEmpty() || mSelectedProviderKey == cleaned) {
        return;
    }
    mSelectedProviderKey = cleaned;
    if (auto* pSettings = MudletApp::getQSettings()) {
        pSettings->setValue(QLatin1String(scmSettingsKey_aiProvider), mSelectedProviderKey);
    }
    emit dispatchStateChanged();
}

void DevAiDispatcher::setAllowCodeEdits(const bool allow)
{
    if (mAllowCodeEdits == allow) {
        return;
    }
    mAllowCodeEdits = allow;
    if (auto* pSettings = MudletApp::getQSettings()) {
        pSettings->setValue(QLatin1String(scmSettingsKey_aiAllowEdits), mAllowCodeEdits);
    }
    emit dispatchStateChanged();
}

void DevAiDispatcher::setReasoningEffort(const DevAiEffort effort)
{
    if (mEffort == effort) {
        return;
    }
    mEffort = effort;
    if (auto* pSettings = MudletApp::getQSettings()) {
        pSettings->setValue(QLatin1String(scmSettingsKey_aiEffort), static_cast<int>(mEffort));
    }
    emit dispatchStateChanged();
}

QString DevAiDispatcher::effortCliValue(const DevAiEffort effort)
{
    switch (effort) {
    case DevAiEffort::Fast:
        return qsl("low");
    case DevAiEffort::Balanced:
        return qsl("medium");
    case DevAiEffort::Deep:
        return qsl("high");
    }
    return qsl("medium");
}

QString DevAiDispatcher::effortLabel(const DevAiEffort effort)
{
    switch (effort) {
    case DevAiEffort::Fast:
        //: Short reasoning effort label for fast Dev Chat AI turns
        return tr("Fast");
    case DevAiEffort::Balanced:
        //: Short reasoning effort label for balanced default Dev Chat AI turns
        return tr("Balanced");
    case DevAiEffort::Deep:
        //: Short reasoning effort label for deep reasoning Dev Chat AI turns
        return tr("Deep");
    }
    return tr("Balanced");
}

DevWorkspaceDirtyStatus DevAiDispatcher::parseGitPorcelain(const QByteArray& output)
{
    DevWorkspaceDirtyStatus status;
    const QList<QByteArray> lines = output.split('\n');
    for (const QByteArray& rawLine : lines) {
        if (rawLine.size() < 4) {
            continue;
        }
        QString path = QString::fromUtf8(rawLine.mid(3)).trimmed();
        const qsizetype arrowIdx = path.indexOf(qsl(" -> "));
        if (arrowIdx >= 0) {
            path = path.mid(arrowIdx + 4).trimmed();
        }
        if (path.size() >= 2 && path.startsWith(QLatin1Char('"')) && path.endsWith(QLatin1Char('"'))) {
            path = path.mid(1, path.size() - 2);
        }
        if (path.isEmpty() || status.modifiedFiles.contains(path)) {
            continue;
        }
        status.modifiedFiles.append(path);
        if (rawLine.startsWith("??")) {
            status.untrackedFiles.append(path);
        }
        const QString lower = path.toLower();
        const bool compiled = lower.endsWith(qsl(".cpp")) || lower.endsWith(qsl(".h")) || lower.endsWith(qsl(".hpp")) || lower.endsWith(qsl(".c")) || lower.endsWith(qsl(".ui"))
                              || lower.endsWith(qsl(".qrc")) || lower.endsWith(qsl(".cmake")) || lower.endsWith(qsl("cmakelists.txt")) || lower.startsWith(qsl("src/packages/"));
        if (compiled) {
            status.hasCompiledSourceChanges = true;
        }
    }
    return status;
}

DevTargetedTestPlan DevAiDispatcher::targetedTestsForModifiedFiles(const QStringList& modifiedFiles)
{
    DevTargetedTestPlan plan;
    plan.buildTargets << qsl("DesignColourLiteralTest") << qsl("CMakeListsConsistencyTest");
    QStringList regexParts{qsl("CMakeListsConsistencyTest"), qsl("DesignColourLiteralTest")};

    bool matchedFunctionalGroup = false;
    auto addUnique = [](QStringList& list, const QString& item) {
        if (!item.isEmpty() && !list.contains(item)) {
            list.append(item);
        }
    };

    for (const QString& rawPath : modifiedFiles) {
        const QString lower = rawPath.toLower();
        if (lower.contains(qsl("dlgconnectionprofiles")) || lower.contains(qsl("devfeedbacktools")) || lower.contains(qsl("connectiondialog")) || lower.contains(qsl("tgamedetails"))
            || lower.contains(qsl("profile"))) {
            addUnique(plan.buildTargets, qsl("functional_profile_tests"));
            addUnique(regexParts, qsl("ConnectionDialogBadgesAndArtworkTest"));
            addUnique(regexParts, qsl("ConnectionDialogStyleTest"));
            addUnique(regexParts, qsl("DefaultGameDeleteTest"));
            addUnique(regexParts, qsl("SelfTestProfileIconTest"));
            matchedFunctionalGroup = true;
        }
        if (lower.contains(qsl("mudlet.cpp")) || lower.contains(qsl("mudlet.h")) || lower.contains(qsl("tmainconsole")) || lower.contains(qsl("ttabbar")) || lower.contains(qsl("tdetachedwindow"))
            || lower.contains(qsl("mainwindow"))) {
            addUnique(plan.buildTargets, qsl("functional_window_tests"));
            addUnique(regexParts, qsl("MainWindowTitleTest"));
            addUnique(regexParts, qsl("MainToolBarStyleTest"));
            matchedFunctionalGroup = true;
        }
        if (lower.contains(qsl("dlgtriggereditor")) || lower.contains(qsl("dlgprofilepreferences"))) {
            addUnique(plan.buildTargets, qsl("functional_profile_tests"));
            addUnique(regexParts, qsl("ConnectionDialogStyleTest"));
            matchedFunctionalGroup = true;
        }
    }

    if (!matchedFunctionalGroup) {
        addUnique(plan.buildTargets, qsl("functional_profile_tests"));
        addUnique(regexParts, qsl("ConnectionDialogBadgesAndArtworkTest"));
    }
    plan.ctestRegex = regexParts.join(QLatin1Char('|'));
    return plan;
}

QString DevAiDispatcher::formatCommitMessageWithTrailer(const QString& rawMessage)
{
    QString trimmed = rawMessage;
    while (!trimmed.isEmpty() && trimmed.back().isSpace()) {
        trimmed.chop(1);
    }
    if (trimmed.isEmpty()) {
        return {};
    }
    static const QRegularExpression assistedRe(qsl("^Assisted-by\\s*:"), QRegularExpression::CaseInsensitiveOption | QRegularExpression::MultilineOption);
    if (!assistedRe.match(trimmed).hasMatch()) {
        trimmed += qsl("\n\nAssisted-by: Antigravity:Gemini");
    }
    return trimmed;
}

void DevAiDispatcher::setWorkspaceDirectory(const QString& dir)
{
    const QString cleaned = dir.trimmed();
    if (mWorkspaceDir == cleaned) {
        return;
    }
    mWorkspaceDir = cleaned;
    if (auto* pSettings = MudletApp::getQSettings()) {
        pSettings->setValue(QLatin1String(scmSettingsKey_aiWorkspace), mWorkspaceDir);
    }
    emit dispatchStateChanged();
}

void DevAiDispatcher::resetSessions()
{
    mSessionIds.clear();
    emit dispatchStateChanged();
}

QString DevAiDispatcher::sessionIdForProvider(const QString& providerId) const
{
    return mSessionIds.value(providerId);
}

QStringList DevAiDispatcher::runningProviderNames() const
{
    QStringList names;
    for (auto it = mActiveRuns.cbegin(); it != mActiveRuns.cend(); ++it) {
        if (!it.value().cancelled && !names.contains(it.value().providerName)) {
            names.append(it.value().providerName);
        }
    }
    return names;
}

QString DevAiDispatcher::runningProgressDetail() const
{
    QStringList details;
    for (auto it = mActiveRuns.cbegin(); it != mActiveRuns.cend(); ++it) {
        const ActiveRun& run = it.value();
        if (run.cancelled || run.liveProgress.isEmpty()) {
            continue;
        }
        QString entry = qsl("%1: %2").arg(run.providerName, run.liveProgress);
        if (!run.editedFiles.isEmpty()) {
            //: Count suffix in Dev Chat live activity when an AI provider has edited workspace files; %1 is file count
            entry += qsl(" (%1)").arg(tr("%1 edited").arg(run.editedFiles.size()));
        }
        details.append(entry);
    }
    return details.join(qsl(" \u00b7 "));
}

QString DevAiDispatcher::runningProgressForMessage(const QString& messageId) const
{
    if (messageId.isEmpty()) {
        return {};
    }
    QStringList parts;
    for (auto it = mActiveRuns.cbegin(); it != mActiveRuns.cend(); ++it) {
        const ActiveRun& run = it.value();
        if (run.cancelled || run.inReplyTo != messageId) {
            continue;
        }
        const qint64 secs = run.startedUtc.isValid() ? qMax<qint64>(0, run.startedUtc.secsTo(QDateTime::currentDateTimeUtc())) : activeBatchElapsedSecs();
        QString activity = run.liveProgress;
        if (!run.editedFiles.isEmpty()) {
            const QString editNote = tr("%1 edited").arg(run.editedFiles.size());
            activity = activity.isEmpty() ? editNote : qsl("%1 \u00b7 %2").arg(activity, editNote);
        }
        if (!activity.isEmpty()) {
            parts.append(qsl("%1: %2 (%3s)").arg(run.providerName, activity).arg(secs));
        } else {
            //: Live per-card status when an AI CLI provider has started but not yet emitted a tool step; %1 is provider name, %2 is elapsed seconds
            parts.append(tr("%1: working (%2s)").arg(run.providerName).arg(secs));
        }
    }
    return parts.join(qsl(" \u00b7 "));
}

qint64 DevAiDispatcher::activeBatchElapsedSecs() const
{
    if (!mBatchStartedUtc.isValid() || mActiveRuns.isEmpty()) {
        return 0;
    }
    return qMax<qint64>(0, mBatchStartedUtc.secsTo(QDateTime::currentDateTimeUtc()));
}

QString DevAiDispatcher::buildPrompt(const DevFeedbackMessage& message, const bool hasMcpBridge, const bool allowEdits)
{
    QStringList lines;
    lines << qsl("You are answering a live developer message sent from inside Mudlet's integrated Dev Chat.");
    lines << qsl("Your final response text will be posted directly into Mudlet's Dev Chat thread under your provider name, so return a concise, actionable answer directly in your final message.");
    if (hasMcpBridge) {
        lines << qsl("Live Mudlet MCP tools are attached (`ui_screenshot`, `ui_inspect_widgets`, `dev_annotation_get`, `dev_annotations_trigger`). "
                     "Do NOT call `dev_chat_reply` because Dev Chat posts your final response automatically.");
    }
    if (!allowEdits) {
        lines << qsl("Mode: read-only analysis and recommendations (do not edit files on disk). Keep investigation focused and reply concisely.");
    } else {
        lines << qsl(
                "Mode: code edits are permitted if the user explicitly asks you to fix or change files. "
                "Keep investigation focused on the directly relevant files so you finish promptly; apply the requested source edits cleanly and summarize the exact files changed. "
                "Do not run full C++ builds or large test suites unless explicitly requested; if you modified compiled C++ files, briefly note that Mudlet must be rebuilt and restarted to see the "
                "change in the running app.");
    }
    lines << QString();
    lines << qsl("Feedback ID: %1").arg(message.id);
    if (!message.windowTitle.isEmpty() || !message.windowClass.isEmpty()) {
        QString winDesc = !message.windowTitle.isEmpty() ? message.windowTitle : message.windowClass;
        if (!message.windowClass.isEmpty() && message.windowClass != winDesc) {
            winDesc += qsl(" (%1").arg(message.windowClass);
            if (!message.windowObjectName.isEmpty()) {
                winDesc += qsl("#%1").arg(message.windowObjectName);
            }
            winDesc += QLatin1Char(')');
        }
        if (message.windowSize.isValid()) {
            winDesc += qsl(" [%1x%2]").arg(message.windowSize.width()).arg(message.windowSize.height());
        }
        if (!message.appearance.isEmpty()) {
            winDesc += qsl(" [%1 theme]").arg(message.appearance);
        }
        lines << qsl("Target window: %1").arg(winDesc);
    }
    if (!message.annotatedImagePath.isEmpty()) {
        lines << qsl("Annotated screenshot path (inspect this image directly if not already attached): %1").arg(message.annotatedImagePath);
    }
    if (!message.cleanImagePath.isEmpty() && message.cleanImagePath != message.annotatedImagePath) {
        lines << qsl("Clean screenshot path: %1").arg(message.cleanImagePath);
    }
    if (!message.widgetsJsonPath.isEmpty()) {
        lines << qsl("Widget tree dump JSON path: %1").arg(message.widgetsJsonPath);
    }
    if (!message.hitWidgetSummaries.isEmpty()) {
        lines << qsl("Annotated widgets: %1").arg(message.hitWidgetSummaries.join(qsl(", ")));
    }
    if (!message.annotations.isEmpty()) {
        lines << qsl("Drawn annotations:");
        for (const QJsonValue& val : message.annotations) {
            const QJsonObject obj = val.toObject();
            const int num = obj.value(qsl("badgeNumber")).toInt();
            const QString tool = obj.value(qsl("tool")).toString();
            const QString note = obj.value(qsl("note")).toString();
            const QString widgetTag = DevUiInspector::widgetSummaryTag(obj.value(qsl("widgetHit")).toObject());
            QString item = qsl("  - #%1 [%2]").arg(num).arg(tool);
            if (!note.isEmpty()) {
                item += qsl(": %1").arg(note);
            }
            if (!widgetTag.isEmpty()) {
                item += qsl(" -> %1").arg(widgetTag);
            }
            lines << item;
        }
    }
    lines << QString();
    lines << qsl("User message:");
    lines << message.text;
    return lines.join(QLatin1Char('\n'));
}

DevAiParsedOutput DevAiDispatcher::parseProviderResult(const QString& providerId, const QByteArray& stdoutBytes, const QString& fallbackFileText)
{
    DevAiParsedOutput out;
    const QByteArray trimmed = stdoutBytes.trimmed();

    if (providerId == qsl("antigravity")) {
        // Support both stream-json NDJSON ({"event":"init"|"step_update"|"result", ...})
        // and single-object --output-format json ({"conversation_id":..., "response":...}).
        QJsonObject resultObj;
        QString streamedDeltas;
        for (const QByteArray& rawLine : trimmed.split('\n')) {
            const QByteArray line = rawLine.trimmed();
            if (!line.startsWith('{')) {
                continue;
            }
            const QJsonDocument lineDoc = QJsonDocument::fromJson(line);
            if (!lineDoc.isObject()) {
                continue;
            }
            const QJsonObject ev = lineDoc.object();
            const QString evKind = ev.value(qsl("event")).toString();
            if (evKind == qsl("init")) {
                out.structured = true;
                if (out.sessionId.isEmpty()) {
                    out.sessionId = ev.value(qsl("conversation_id")).toString();
                }
            } else if (evKind == qsl("step_update")) {
                out.structured = true;
                const QJsonObject step = ev.value(qsl("step_update")).toObject();
                if (out.sessionId.isEmpty() && step.contains(qsl("conversation_id"))) {
                    out.sessionId = step.value(qsl("conversation_id")).toString();
                }
                if (step.value(qsl("step_type")).toString() == qsl("agent_response")) {
                    streamedDeltas += step.value(qsl("text_delta")).toString();
                }
            } else if (evKind == qsl("result") && ev.value(qsl("result")).isObject()) {
                out.structured = true;
                resultObj = ev.value(qsl("result")).toObject();
            }
        }

        if (resultObj.isEmpty()) {
            const QJsonObject directObj = extractLastJsonObject(trimmed);
            if (!directObj.isEmpty() && !directObj.contains(qsl("event"))) {
                resultObj = directObj;
                out.structured = true;
            }
        }

        if (!resultObj.isEmpty()) {
            if (const QString cid = resultObj.value(qsl("conversation_id")).toString(); !cid.isEmpty()) {
                out.sessionId = cid;
            } else if (const QString sid = resultObj.value(qsl("session_id")).toString(); !sid.isEmpty()) {
                out.sessionId = sid;
            }
            out.replyText = resultObj.value(qsl("response")).toString().trimmed();
            if (out.replyText.isEmpty()) {
                out.replyText = resultObj.value(qsl("result")).toString().trimmed();
            }
            if (out.replyText.isEmpty()) {
                out.replyText = resultObj.value(qsl("text")).toString().trimmed();
            }
            if (out.replyText.isEmpty() && !streamedDeltas.trimmed().isEmpty()) {
                out.replyText = streamedDeltas.trimmed();
            }

            QStringList deniedNames;
            for (const QJsonValue& val : resultObj.value(qsl("denied_actions")).toArray()) {
                const QJsonObject act = val.toObject();
                const QString name = !act.value(qsl("display_name")).toString().isEmpty() ? act.value(qsl("display_name")).toString() : act.value(qsl("action")).toString();
                if (!name.isEmpty() && !deniedNames.contains(name)) {
                    deniedNames.append(name);
                }
            }

            const QString status = resultObj.value(qsl("status")).toString();
            const QString explicitErr = resultObj.value(qsl("error")).toString().trimmed();
            if (!explicitErr.isEmpty() || (!status.isEmpty() && status.compare(qsl("SUCCESS"), Qt::CaseInsensitive) != 0)) {
                out.hasError = true;
                //: Error message in Dev Chat when Antigravity CLI reports a non-success status; %1 is status or error detail
                out.errorMessage = !explicitErr.isEmpty() ? explicitErr : tr("Antigravity ended with status %1.").arg(status);
            } else if (out.replyText.isEmpty() && !deniedNames.isEmpty()) {
                out.hasError = true;
                //: Error message in Dev Chat when Antigravity headless mode stopped because a tool permission was denied; %1 is tool list
                out.errorMessage = tr("Antigravity stopped because non-interactive mode denied permission for: %1. Click Retry or try another provider.").arg(deniedNames.join(qsl(", ")));
            } else if (out.replyText.isEmpty()) {
                out.hasError = true;
                //: Error message in Dev Chat when Antigravity returned an empty response inside a structured JSON envelope
                out.errorMessage = tr("Antigravity completed without returning a text response.");
            }
        } else if (out.structured) {
            out.replyText = streamedDeltas.trimmed();
            if (out.replyText.isEmpty()) {
                out.hasError = true;
                //: Error message in Dev Chat when Antigravity stream-json exited before producing a final response
                out.errorMessage = tr("Antigravity stream ended before returning a final response.");
            }
        }
    } else if (providerId == qsl("claude")) {
        QJsonDocument doc = QJsonDocument::fromJson(trimmed);
        if (doc.isNull()) {
            const qsizetype arrStart = trimmed.lastIndexOf("\n[");
            if (arrStart >= 0) {
                doc = QJsonDocument::fromJson(trimmed.mid(arrStart + 1));
            }
        }
        QStringList deniedTools;
        bool isErrFlag = false;
        if (doc.isArray()) {
            out.structured = true;
            const QJsonArray arr = doc.array();
            QStringList assistantBlocks;
            for (const QJsonValue& val : arr) {
                if (!val.isObject()) {
                    continue;
                }
                const QJsonObject ev = val.toObject();
                if (out.sessionId.isEmpty() && ev.contains(qsl("session_id"))) {
                    out.sessionId = ev.value(qsl("session_id")).toString();
                }
                const QString evType = ev.value(qsl("type")).toString();
                if (evType == qsl("assistant")) {
                    const QJsonArray blocks = ev.value(qsl("message")).toObject().value(qsl("content")).toArray();
                    for (const QJsonValue& blk : blocks) {
                        const QJsonObject blkObj = blk.toObject();
                        if (blkObj.value(qsl("type")).toString() == qsl("text")) {
                            const QString txt = blkObj.value(qsl("text")).toString().trimmed();
                            if (!txt.isEmpty()) {
                                assistantBlocks.append(txt);
                            }
                        }
                    }
                } else if (evType == qsl("result")) {
                    if (ev.contains(qsl("session_id"))) {
                        out.sessionId = ev.value(qsl("session_id")).toString();
                    }
                    isErrFlag = ev.value(qsl("is_error")).toBool(false);
                    const QString res = ev.value(qsl("result")).toString().trimmed();
                    if (!res.isEmpty()) {
                        out.replyText = res;
                    }
                    for (const QJsonValue& denial : ev.value(qsl("permission_denials")).toArray()) {
                        const QJsonObject dObj = denial.toObject();
                        const QString name = !dObj.value(qsl("tool_name")).toString().isEmpty() ? dObj.value(qsl("tool_name")).toString() : denial.toString();
                        if (!name.isEmpty() && !deniedTools.contains(name)) {
                            deniedTools.append(name);
                        }
                    }
                }
            }
            if (out.replyText.isEmpty() && !assistantBlocks.isEmpty()) {
                out.replyText = assistantBlocks.join(qsl("\n\n"));
            }
        } else {
            const QJsonObject obj = doc.isObject() ? doc.object() : extractLastJsonObject(trimmed);
            if (!obj.isEmpty()) {
                out.structured = true;
                out.sessionId = obj.value(qsl("session_id")).toString();
                isErrFlag = obj.value(qsl("is_error")).toBool(false);
                out.replyText = obj.value(qsl("result")).toString().trimmed();
                if (out.replyText.isEmpty()) {
                    out.replyText = obj.value(qsl("response")).toString().trimmed();
                }
                if (out.replyText.isEmpty()) {
                    out.replyText = obj.value(qsl("text")).toString().trimmed();
                }
                for (const QJsonValue& denial : obj.value(qsl("permission_denials")).toArray()) {
                    const QJsonObject dObj = denial.toObject();
                    const QString name = !dObj.value(qsl("tool_name")).toString().isEmpty() ? dObj.value(qsl("tool_name")).toString() : denial.toString();
                    if (!name.isEmpty() && !deniedTools.contains(name)) {
                        deniedTools.append(name);
                    }
                }
            }
        }
        if (out.structured) {
            if (isErrFlag) {
                out.hasError = true;
                //: Fallback error when Claude Code returns is_error=true without a message
                out.errorMessage = !out.replyText.isEmpty() ? out.replyText : tr("Claude reported an execution error.");
                out.replyText.clear();
            } else if (out.replyText.isEmpty() && !deniedTools.isEmpty()) {
                out.hasError = true;
                //: Error message in Dev Chat when Claude Code stopped due to denied tool permissions in headless mode; %1 is tool list
                out.errorMessage = tr("Claude stopped because non-interactive mode denied permission for: %1.").arg(deniedTools.join(qsl(", ")));
            } else if (out.replyText.isEmpty()) {
                out.hasError = true;
                //: Error message in Dev Chat when Claude Code returned no text inside its JSON envelope
                out.errorMessage = tr("Claude completed without returning a text response.");
            }
        }
    } else if (providerId == qsl("chatgpt")) {
        QString jsonlReply;
        QString fatalError;
        for (const QByteArray& rawLine : trimmed.split('\n')) {
            const QByteArray line = rawLine.trimmed();
            if (!line.startsWith('{')) {
                continue;
            }
            const QJsonDocument lineDoc = QJsonDocument::fromJson(line);
            if (!lineDoc.isObject()) {
                continue;
            }
            out.structured = true;
            const QJsonObject ev = lineDoc.object();
            const QString evType = ev.value(qsl("type")).toString();
            if (evType == qsl("thread.started") && ev.contains(qsl("thread_id"))) {
                out.sessionId = ev.value(qsl("thread_id")).toString();
            } else if (evType == qsl("item.completed")) {
                const QJsonObject item = ev.value(qsl("item")).toObject();
                const QString itemType = item.value(qsl("type")).toString();
                if (itemType == qsl("agent_message")) {
                    const QString txt = item.value(qsl("text")).toString().trimmed();
                    if (!txt.isEmpty()) {
                        jsonlReply = txt;
                    }
                } else if (itemType == qsl("error") && item.value(qsl("severity")).toString() != qsl("warning")) {
                    const QString msg = item.value(qsl("message")).toString().trimmed();
                    if (!msg.isEmpty()) {
                        fatalError = msg;
                    }
                }
            } else if (evType == qsl("error")) {
                const QString msg = ev.value(qsl("message")).toString().trimmed();
                if (!msg.isEmpty()) {
                    fatalError = msg;
                }
            }
        }
        if (!fallbackFileText.trimmed().isEmpty()) {
            out.replyText = fallbackFileText.trimmed();
        } else if (!jsonlReply.isEmpty()) {
            out.replyText = jsonlReply;
        } else if (out.structured) {
            out.hasError = true;
            //: Error message in Dev Chat when Codex JSONL finished without producing an assistant message
            out.errorMessage = !fatalError.isEmpty() ? fatalError : tr("ChatGPT (Codex) completed without returning a text response.");
        } else if (!trimmed.isEmpty()) {
            out.replyText = stripAnsiSequences(QString::fromUtf8(trimmed)).trimmed();
        }
        out.sessionId = out.sessionId.trimmed();
        return out;
    } else if (providerId == qsl("gemini")) {
        const QJsonObject obj = extractLastJsonObject(trimmed);
        if (!obj.isEmpty()) {
            out.structured = true;
            out.sessionId = obj.value(qsl("session_id")).toString();
            if (out.sessionId.isEmpty()) {
                out.sessionId = obj.value(qsl("sessionId")).toString();
            }
            out.replyText = obj.value(qsl("response")).toString().trimmed();
            if (out.replyText.isEmpty()) {
                out.replyText = obj.value(qsl("result")).toString().trimmed();
            }
            if (out.replyText.isEmpty()) {
                out.hasError = true;
                const QString errStr = obj.value(qsl("error")).toString().trimmed();
                //: Error message in Dev Chat when Gemini CLI returned an empty JSON response
                out.errorMessage = !errStr.isEmpty() ? errStr : tr("Gemini CLI completed without returning a text response.");
            }
        }
    } else if (providerId == qsl("amp")) {
        const QJsonObject obj = extractLastJsonObject(trimmed);
        if (!obj.isEmpty()) {
            out.structured = true;
            out.replyText = obj.value(qsl("result")).toString().trimmed();
            if (out.replyText.isEmpty()) {
                out.replyText = obj.value(qsl("response")).toString().trimmed();
            }
            if (out.replyText.isEmpty()) {
                out.replyText = obj.value(qsl("text")).toString().trimmed();
            }
            if (out.replyText.isEmpty()) {
                out.hasError = true;
                const QString errStr = obj.value(qsl("error")).toString().trimmed();
                //: Error message in Dev Chat when Amp CLI returned an empty JSON response
                out.errorMessage = !errStr.isEmpty() ? errStr : tr("Amp completed without returning a text response.");
            }
        }
    }

    // Only fall back to raw stdout when the CLI did NOT emit a structured JSON envelope.
    if (!out.structured && out.replyText.isEmpty() && !trimmed.isEmpty()) {
        out.replyText = stripAnsiSequences(QString::fromUtf8(trimmed)).trimmed();
    }
    out.replyText = out.replyText.trimmed();
    out.sessionId = out.sessionId.trimmed();
    return out;
}

QPair<QString, QString> DevAiDispatcher::parseProviderOutput(const QString& providerId, const QByteArray& stdoutBytes, const QString& fallbackFileText)
{
    const DevAiParsedOutput parsed = parseProviderResult(providerId, stdoutBytes, fallbackFileText);
    return {parsed.replyText, parsed.sessionId};
}

QString DevAiDispatcher::antigravityMcpConfigPath()
{
    return QDir(QDir::homePath()).filePath(qsl(".gemini/config/mcp_config.json"));
}

bool DevAiDispatcher::antigravityMcpRegistered()
{
    QFile file(antigravityMcpConfigPath());
    if (!file.open(QIODevice::ReadOnly)) {
        return false;
    }
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
    if (!doc.isObject()) {
        return false;
    }
    const QJsonObject servers = doc.object().value(qsl("mcpServers")).toObject();
    const QJsonObject entry = servers.value(qsl("mudlet")).toObject();
    return entry.value(qsl("args")).toArray().contains(QJsonValue(qsl("--mcp-bridge")));
}

bool DevAiDispatcher::connectAntigravityMcp(const QString& mudletBinary, QString* pError)
{
    if (mudletBinary.isEmpty() || !QFileInfo(mudletBinary).isExecutable()) {
        if (pError) {
            //: Error when trying to register Mudlet's MCP bridge with Antigravity without a valid executable path
            *pError = tr("Could not find a runnable Mudlet executable path.");
        }
        return false;
    }
    const QString path = antigravityMcpConfigPath();
    QJsonObject root;
    if (QFile file(path); file.exists()) {
        if (!file.open(QIODevice::ReadOnly)) {
            if (pError) {
                //: Error when ~/.gemini/config/mcp_config.json cannot be opened for reading; %1 is file path
                *pError = tr("Could not read %1.").arg(path);
            }
            return false;
        }
        const QByteArray raw = file.readAll();
        if (!raw.trimmed().isEmpty()) {
            QJsonParseError parseErr{};
            const QJsonDocument doc = QJsonDocument::fromJson(raw, &parseErr);
            if (parseErr.error != QJsonParseError::NoError || !doc.isObject()) {
                if (pError) {
                    //: Error when ~/.gemini/config/mcp_config.json has invalid JSON; %1 is path, %2 is parse error
                    *pError = tr("Could not parse %1: %2").arg(path, parseErr.errorString());
                }
                return false;
            }
            root = doc.object();
        }
    }

    QJsonObject servers = root.value(qsl("mcpServers")).toObject();
    QJsonObject entry;
    entry[qsl("command")] = mudletBinary;
    entry[qsl("args")] = QJsonArray{qsl("--mcp-bridge")};
    const QString xdgConfigHome = qEnvironmentVariable("XDG_CONFIG_HOME");
    if (!xdgConfigHome.isEmpty()) {
        entry[qsl("env")] = QJsonObject{{qsl("XDG_CONFIG_HOME"), xdgConfigHome}};
    }
    servers[qsl("mudlet")] = entry;
    root[qsl("mcpServers")] = servers;

    if (!writeUtf8FileAtomically(path, QJsonDocument(root).toJson(QJsonDocument::Indented))) {
        if (pError) {
            //: Error when saving ~/.gemini/config/mcp_config.json fails; %1 is file path
            *pError = tr("Could not write %1.").arg(path);
        }
        return false;
    }
    return true;
}

QStringList DevAiDispatcher::dispatchMessage(
        const DevFeedbackMessage& message, const QString& targetKey, const QString& mudletBridgeBinary, const bool mcpLive, const bool forceAllowEdits, const QString& promptOverride)
{
    const QString key = targetKey.isEmpty() ? mSelectedProviderKey : targetKey;
    if (key.isEmpty() || key == QLatin1String(scmProviderKeyManual)) {
        return {};
    }

    QList<DevAiProviderInfo> targets;
    if (key == QLatin1String(scmProviderKeyAll)) {
        targets = activeAllProviders();
    } else {
        const DevAiProviderInfo one = providerById(key);
        if (one.available) {
            targets.append(one);
        }
    }
    if (targets.isEmpty()) {
        return {};
    }

    // Parallel multi-provider dispatch always runs read-only so providers never race on edits.
    const bool effectiveAllowEdits = (mAllowCodeEdits || forceAllowEdits) && (targets.size() == 1);

    if (mActiveRuns.isEmpty()) {
        mBatchTotal = 0;
        mBatchCompleted = 0;
        mBatchStartedUtc = QDateTime::currentDateTimeUtc();
    }

    QStringList launchedNames;
    for (const DevAiProviderInfo& info : targets) {
        launchProviderRun(info, message, effectiveAllowEdits, mudletBridgeBinary, mcpLive, promptOverride);
        launchedNames.append(info.displayName);
    }
    emit dispatchStateChanged();
    return launchedNames;
}

void DevAiDispatcher::launchProviderRun(
        const DevAiProviderInfo& info, const DevFeedbackMessage& message, const bool allowEdits, const QString& mudletBridgeBinary, const bool mcpLive, const QString& promptOverride)
{
    // If this same provider is already mid-turn, cancel its superseded run first.
    for (auto it = mActiveRuns.begin(); it != mActiveRuns.end(); ++it) {
        if (it.value().providerId == info.id) {
            it.value().cancelled = true;
            if (it.value().stallTimer) {
                it.value().stallTimer->stop();
            }
            if (it.value().maxWallTimer) {
                it.value().maxWallTimer->stop();
            }
            if (it.value().process && it.value().process->state() != QProcess::NotRunning) {
                it.value().process->terminate();
            }
        }
    }

    const int runId = mNextRunId++;
    const QString runToken = QUuid::createUuid().toString(QUuid::WithoutBraces).left(12);
    const QString tempRunDir = QDir(mRunsBaseDir.isEmpty() ? QDir::tempPath() : mRunsBaseDir).filePath(qsl("run-%1-%2").arg(info.id, runToken));
    QDir().mkpath(tempRunDir);

    const bool canAttachBridge = info.supportsMcpBridge && mcpLive && !mudletBridgeBinary.isEmpty() && QFileInfo(mudletBridgeBinary).isExecutable()
                                 && !QFileInfo(mudletBridgeBinary).fileName().contains(qsl("Test"), Qt::CaseInsensitive);

    const QString xdgConfigHome = qEnvironmentVariable("XDG_CONFIG_HOME");
    QString mcpJsonPath;
    if (canAttachBridge && (info.id == qsl("claude") || info.id == qsl("amp"))) {
        QJsonObject serverEntry;
        serverEntry[qsl("command")] = mudletBridgeBinary;
        serverEntry[qsl("args")] = QJsonArray{qsl("--mcp-bridge")};
        if (!xdgConfigHome.isEmpty()) {
            serverEntry[qsl("env")] = QJsonObject{{qsl("XDG_CONFIG_HOME"), xdgConfigHome}};
        }
        QJsonObject root;
        root[qsl("mcpServers")] = QJsonObject{{qsl("mudlet"), serverEntry}};
        mcpJsonPath = QDir(tempRunDir).filePath(qsl("mudlet-mcp.json"));
        writeUtf8FileAtomically(mcpJsonPath, QJsonDocument(root).toJson(QJsonDocument::Compact));
    }

    const QString prompt = !promptOverride.trimmed().isEmpty() ? promptOverride : buildPrompt(message, canAttachBridge, allowEdits);
    const QString existingSessionId = mSessionIds.value(info.id);
    const QString primaryImage = !message.annotatedImagePath.isEmpty() ? message.annotatedImagePath : message.cleanImagePath;
    const QString capturesDir = !primaryImage.isEmpty() ? QFileInfo(primaryImage).absolutePath() : (!message.widgetsJsonPath.isEmpty() ? QFileInfo(message.widgetsJsonPath).absolutePath() : QString());
    const QString workDir = (!mWorkspaceDir.isEmpty() && QFileInfo(mWorkspaceDir).isDir()) ? mWorkspaceDir : tempRunDir;

    QStringList args;
    QByteArray stdinPayload;
    QString codexLastPath;
    bool usedResume = false;

    // Reset the stall timer on every chunk of live output so actively working agents are not
    // killed mid-edit; still enforce a generous overall cap (or honor short test timeouts).
    const bool shortTestTimeout = (mCommandTimeoutMs < 10000);
    const int stallTimeoutMs = shortTestTimeout ? mCommandTimeoutMs : qMax(mCommandTimeoutMs, 180000);
    const int maxWallTimeoutMs = shortTestTimeout ? mCommandTimeoutMs : (allowEdits ? qMax(stallTimeoutMs, 900000) : qMax(stallTimeoutMs, 300000));
    const QString effortArg = effortCliValue(mEffort);

    if (info.id == qsl("antigravity")) {
        // Use the chosen Dev Chat reasoning effort (default medium) so interactive turns respond
        // promptly even if the user's global Antigravity default is xhigh.
        args << qsl("--output-format") << qsl("stream-json") << qsl("--disable-slash-commands") << qsl("--effort") << effortArg << qsl("--print-timeout")
             << qsl("%1s").arg(qMax(15, maxWallTimeoutMs / 1000)) << qsl("--sandbox") << qsl("--mode") << qsl("auto");
        if (!capturesDir.isEmpty() && QFileInfo(capturesDir).isDir()) {
            args << qsl("--add-dir") << capturesDir;
        }
        if (!existingSessionId.isEmpty()) {
            args << qsl("--resume") << existingSessionId;
            usedResume = true;
        }
        args << qsl("--print") << prompt;
    } else if (info.id == qsl("claude")) {
        args << qsl("-p") << qsl("--output-format") << qsl("json") << qsl("--effort") << effortArg << qsl("--permission-mode") << (allowEdits ? qsl("acceptEdits") : qsl("plan"))
             << qsl("--permission-prompts") << qsl("none") << qsl("--disable-slash-commands") << qsl("--strict-mcp-config");
        if (!mcpJsonPath.isEmpty()) {
            args << qsl("--mcp-config=%1").arg(mcpJsonPath);
        }
        if (!capturesDir.isEmpty() && QFileInfo(capturesDir).isDir()) {
            args << qsl("--add-dir=%1").arg(capturesDir);
        }
        QStringList allowed{qsl("Read"), qsl("Glob"), qsl("Grep")};
        if (allowEdits) {
            allowed << qsl("Edit") << qsl("Write") << qsl("Bash");
        }
        if (!mcpJsonPath.isEmpty()) {
            allowed << qsl("mcp__mudlet__dev_chat_list") << qsl("mcp__mudlet__dev_annotation_get") << qsl("mcp__mudlet__ui_screenshot") << qsl("mcp__mudlet__ui_inspect_widgets")
                    << qsl("mcp__mudlet__dev_annotations_trigger");
        }
        args << qsl("--allowedTools=%1").arg(allowed.join(QLatin1Char(',')));
        if (!existingSessionId.isEmpty()) {
            args << qsl("--resume") << existingSessionId;
            usedResume = true;
        }
        stdinPayload = prompt.toUtf8();
    } else if (info.id == qsl("chatgpt")) {
        codexLastPath = QDir(tempRunDir).filePath(qsl("codex-last.txt"));
        args << qsl("exec");
        if (!existingSessionId.isEmpty()) {
            args << qsl("resume");
            usedResume = true;
        }
        args << qsl("--json") << qsl("--skip-git-repo-check") << qsl("--ignore-user-config") << qsl("-c") << qsl("approval_policy=\"never\"") << qsl("-c")
             << qsl("model_reasoning_effort=%1").arg(tomlBasicString(effortArg));
        if (!usedResume) {
            args << qsl("-s") << (allowEdits ? qsl("workspace-write") : qsl("read-only"));
            if (!workDir.isEmpty()) {
                args << qsl("-C") << workDir;
            }
        }
        if (canAttachBridge) {
            args << qsl("-c") << qsl("mcp_servers.mudlet.command=%1").arg(tomlBasicString(mudletBridgeBinary)) << qsl("-c") << qsl("mcp_servers.mudlet.args=[\"--mcp-bridge\"]");
            if (!xdgConfigHome.isEmpty()) {
                args << qsl("-c") << qsl("mcp_servers.mudlet.env.XDG_CONFIG_HOME=%1").arg(tomlBasicString(xdgConfigHome));
            }
        }
        if (!primaryImage.isEmpty() && QFileInfo::exists(primaryImage)) {
            args << qsl("-i") << primaryImage;
        }
        args << qsl("-o") << codexLastPath;
        if (usedResume) {
            args << existingSessionId;
        }
        args << qsl("-");
        stdinPayload = prompt.toUtf8();
    } else if (info.id == qsl("gemini")) {
        args << qsl("--output-format") << qsl("json");
        if (!existingSessionId.isEmpty()) {
            args << qsl("--resume") << existingSessionId;
            usedResume = true;
        }
        args << qsl("-p") << prompt;
    } else if (info.id == qsl("amp")) {
        args << qsl("--no-notifications") << qsl("--no-ide");
        if (!mcpJsonPath.isEmpty()) {
            args << qsl("--mcp-config") << mcpJsonPath;
        }
        args << qsl("--execute");
        stdinPayload = prompt.toUtf8();
    }

    auto* pProc = new QProcess(this);
    pProc->setWorkingDirectory(workDir);
    pProc->setProcessEnvironment(sanitizedHostEnvironment(QProcessEnvironment::systemEnvironment()));

    auto* pStallTimer = new QTimer(this);
    pStallTimer->setSingleShot(true);
    pStallTimer->setInterval(stallTimeoutMs);

    auto* pMaxWallTimer = new QTimer(this);
    pMaxWallTimer->setSingleShot(true);
    pMaxWallTimer->setInterval(maxWallTimeoutMs);

    ActiveRun run;
    run.providerId = info.id;
    run.providerName = info.displayName;
    run.inReplyTo = message.id;
    run.process = pProc;
    run.stallTimer = pStallTimer;
    run.maxWallTimer = pMaxWallTimer;
    run.tempRunDir = tempRunDir;
    run.codexLastMessagePath = codexLastPath;
    run.stallTimeoutMs = stallTimeoutMs;
    run.maxWallTimeoutMs = maxWallTimeoutMs;
    run.startedUtc = QDateTime::currentDateTimeUtc();
    run.usedResume = usedResume;
    mActiveRuns.insert(runId, run);
    ++mBatchTotal;

    connect(pProc, &QProcess::readyReadStandardOutput, this, [this, runId]() {
        if (auto it = mActiveRuns.find(runId); it != mActiveRuns.end() && it.value().process) {
            const QByteArray chunk = it.value().process->readAllStandardOutput();
            if (!chunk.isEmpty()) {
                it.value().stdoutData.append(chunk);
                if (it.value().stallTimer) {
                    it.value().stallTimer->start();
                }
                updateLiveProgressFromStdout(it.value());
            }
        }
    });
    connect(pProc, &QProcess::readyReadStandardError, this, [this, runId]() {
        if (auto it = mActiveRuns.find(runId); it != mActiveRuns.end() && it.value().process) {
            const QByteArray chunk = it.value().process->readAllStandardError();
            if (!chunk.isEmpty()) {
                it.value().stderrData.append(chunk);
                if (it.value().stallTimer) {
                    it.value().stallTimer->start();
                }
            }
        }
    });
    connect(pProc, &QProcess::finished, this, [this, runId](const int exitCode, const QProcess::ExitStatus exitStatus) {
        finalizeRun(runId, exitCode, exitStatus == QProcess::CrashExit);
    });
    connect(pProc, &QProcess::errorOccurred, this, [this, runId](const QProcess::ProcessError procErr) {
        if (procErr == QProcess::FailedToStart) {
            if (auto it = mActiveRuns.find(runId); it != mActiveRuns.end() && it.value().process) {
                it.value().stderrData.append(it.value().process->errorString().toUtf8());
            }
            finalizeRun(runId, -1, true);
        }
    });
    connect(pStallTimer, &QTimer::timeout, this, [this, runId]() {
        if (auto it = mActiveRuns.find(runId); it != mActiveRuns.end()) {
            it.value().timedOut = true;
            it.value().timedOutByStall = true;
            if (it.value().process && it.value().process->state() != QProcess::NotRunning) {
                it.value().process->kill();
            } else {
                finalizeRun(runId, -1, true);
            }
        }
    });
    connect(pMaxWallTimer, &QTimer::timeout, this, [this, runId]() {
        if (auto it = mActiveRuns.find(runId); it != mActiveRuns.end()) {
            it.value().timedOut = true;
            it.value().timedOutByStall = false;
            if (it.value().process && it.value().process->state() != QProcess::NotRunning) {
                it.value().process->kill();
            } else {
                finalizeRun(runId, -1, true);
            }
        }
    });

    pStallTimer->start();
    pMaxWallTimer->start();
    pProc->start(info.executablePath, args);
    if (!stdinPayload.isEmpty()) {
        pProc->write(stdinPayload);
    }
    pProc->closeWriteChannel();
}

QString DevAiDispatcher::describeStreamActivity(const QString& providerId, const QJsonObject& ev, QStringList* pEditedFiles)
{
    const auto cleanParamStr = [](const QJsonObject& params, const QStringList& keys) -> QString {
        for (const QString& key : keys) {
            QString val = params.value(key).toString().trimmed();
            if (val.size() >= 2 && val.startsWith(QLatin1Char('"')) && val.endsWith(QLatin1Char('"'))) {
                val = val.mid(1, val.size() - 2).trimmed();
            }
            if (!val.isEmpty()) {
                return val;
            }
        }
        return {};
    };
    const auto recordEdited = [pEditedFiles](const QString& filePath) {
        if (!pEditedFiles || filePath.isEmpty()) {
            return;
        }
        const QString base = QFileInfo(filePath).fileName();
        const QString label = base.isEmpty() ? filePath : base;
        if (!pEditedFiles->contains(label)) {
            pEditedFiles->append(label);
        }
    };

    if (providerId == qsl("antigravity")) {
        const QString evKind = ev.value(qsl("event")).toString();
        if (evKind == qsl("init")) {
            //: Live activity label when Antigravity starts a session
            return tr("starting");
        }
        if (evKind != qsl("step_update")) {
            return {};
        }
        const QJsonObject step = ev.value(qsl("step_update")).toObject();
        const QString stepType = step.value(qsl("step_type")).toString();
        const QString state = step.value(qsl("state")).toString();
        if (stepType == qsl("agent_response")) {
            if (!step.value(qsl("text_delta")).toString().isEmpty()) {
                //: Live activity label when Antigravity is writing its reply
                return tr("writing reply");
            }
            if (state == qsl("ACTIVE")) {
                //: Live activity label when Antigravity is planning its next step
                return tr("thinking");
            }
            return {};
        }
        if (stepType == qsl("tool")) {
            const QJsonObject toolInfo = step.value(qsl("tool_info")).toObject();
            QString toolName = step.value(qsl("tool_name")).toString();
            if (toolName.isEmpty()) {
                toolName = toolInfo.value(qsl("name")).toString();
            }
            const QJsonObject params = toolInfo.value(qsl("parameters")).toObject();
            const QString targetPath = cleanParamStr(params, {qsl("Path"), qsl("path"), qsl("TargetFile"), qsl("AbsolutePath"), qsl("File")});
            const QString baseName = targetPath.isEmpty() ? QString() : QFileInfo(targetPath).fileName();

            if (toolName == qsl("read_file") || toolName == qsl("view_file")) {
                //: Live activity label when Antigravity reads a specific file; %1 is filename
                return !baseName.isEmpty() ? tr("reading %1").arg(baseName)
                                           //: Live activity label when Antigravity reads a file
                                           : tr("reading file");
            }
            if (toolName == qsl("edit_file") || toolName == qsl("replace_file_content") || toolName == qsl("multi_replace_file_content") || toolName == qsl("sed_file")) {
                recordEdited(targetPath);
                //: Live activity label when Antigravity edits a specific file; %1 is filename
                return !baseName.isEmpty() ? tr("editing %1").arg(baseName)
                                           //: Live activity label when Antigravity edits a file
                                           : tr("editing file");
            }
            if (toolName == qsl("write_file") || toolName == qsl("write_to_file")) {
                recordEdited(targetPath);
                //: Live activity label when Antigravity writes a specific file; %1 is filename
                return !baseName.isEmpty() ? tr("writing %1").arg(baseName)
                                           //: Live activity label when Antigravity writes a file
                                           : tr("writing file");
            }
            if (toolName == qsl("run_command")) {
                const QString summary = cleanParamStr(params, {qsl("toolSummary"), qsl("CommandLine"), qsl("command")});
                //: Live activity label when Antigravity runs a workspace command; %1 is short command summary
                return !summary.isEmpty() ? tr("running: %1").arg(truncatedText(summary, 36))
                                          //: Live activity label when Antigravity runs a workspace command
                                          : tr("running command");
            }
            if (toolName == qsl("grep_search") || toolName == qsl("find_by_name") || toolName == qsl("list_dir")) {
                //: Live activity label when Antigravity searches files in the repository
                return tr("searching codebase");
            }
            if (toolName == qsl("call_mcp_tool")) {
                //: Live activity label when Antigravity calls a live Mudlet MCP tool
                return tr("using Mudlet MCP");
            }
            if (!toolName.isEmpty()) {
                //: Live activity label when Antigravity runs another named tool; %1 is tool name
                return tr("running %1").arg(toolName);
            }
        }
        const int idx = step.value(qsl("step_index")).toInt();
        if (idx > 0 && !stepType.isEmpty() && stepType != qsl("user_input")) {
            //: Live activity label fallback showing Antigravity's current step number and type
            return tr("step %1 (%2)").arg(idx).arg(stepType);
        }
        return {};
    }

    if (providerId == qsl("chatgpt")) {
        const QString evType = ev.value(qsl("type")).toString();
        if (evType == qsl("turn.started")) {
            //: Live activity label when ChatGPT/Codex starts a turn
            return tr("analyzing");
        }
        if (evType == qsl("item.started") || evType == qsl("item.completed")) {
            const QJsonObject item = ev.value(qsl("item")).toObject();
            const QString itemType = item.value(qsl("type")).toString();
            if (itemType == qsl("command_execution")) {
                const QString cmd = item.value(qsl("command")).toString().trimmed();
                //: Live activity label when ChatGPT/Codex runs a workspace command; %1 is short command text
                return !cmd.isEmpty() ? tr("running: %1").arg(truncatedText(cmd, 36))
                                      //: Live activity label when ChatGPT/Codex is running a workspace command
                                      : tr("running command");
            }
            if (itemType == qsl("file_change")) {
                QString lastFile;
                for (const QJsonValue& changeVal : item.value(qsl("changes")).toArray()) {
                    const QString path = changeVal.toObject().value(qsl("path")).toString().trimmed();
                    if (!path.isEmpty()) {
                        recordEdited(path);
                        lastFile = QFileInfo(path).fileName();
                    }
                }
                //: Live activity label when ChatGPT/Codex edits a specific file; %1 is filename
                return !lastFile.isEmpty() ? tr("editing %1").arg(lastFile)
                                           //: Live activity label when ChatGPT/Codex is editing a file
                                           : tr("editing files");
            }
            if (itemType == qsl("agent_message")) {
                //: Live activity label when ChatGPT/Codex is writing its final answer
                return tr("writing reply");
            }
            if (itemType == qsl("reasoning")) {
                //: Live activity label when ChatGPT/Codex is reasoning
                return tr("thinking");
            }
        }
    }
    return {};
}

void DevAiDispatcher::updateLiveProgressFromStdout(ActiveRun& run)
{
    if (run.providerId != qsl("antigravity") && run.providerId != qsl("chatgpt")) {
        return;
    }
    bool changed = false;
    while (true) {
        const qsizetype nl = run.stdoutData.indexOf('\n', run.parsedStdoutOffset);
        if (nl < 0) {
            break;
        }
        const QByteArray line = run.stdoutData.mid(run.parsedStdoutOffset, nl - run.parsedStdoutOffset).trimmed();
        run.parsedStdoutOffset = nl + 1;
        if (!line.startsWith('{')) {
            continue;
        }
        const QJsonDocument doc = QJsonDocument::fromJson(line);
        if (!doc.isObject()) {
            continue;
        }
        const qsizetype prevEditedCount = run.editedFiles.size();
        const QString nextStatus = describeStreamActivity(run.providerId, doc.object(), &run.editedFiles);
        if ((!nextStatus.isEmpty() && nextStatus != run.liveProgress) || run.editedFiles.size() != prevEditedCount) {
            if (!nextStatus.isEmpty()) {
                run.liveProgress = nextStatus;
            }
            changed = true;
        }
    }
    if (changed) {
        emit dispatchStateChanged();
    }
}

void DevAiDispatcher::finalizeRun(const int runId, const int exitCode, const bool crashed)
{
    if (!mActiveRuns.contains(runId)) {
        return;
    }
    ActiveRun run = mActiveRuns.take(runId);
    if (run.stallTimer) {
        run.stallTimer->stop();
        run.stallTimer->deleteLater();
    }
    if (run.maxWallTimer) {
        run.maxWallTimer->stop();
        run.maxWallTimer->deleteLater();
    }
    if (run.process) {
        run.stdoutData.append(run.process->readAllStandardOutput());
        run.stderrData.append(run.process->readAllStandardError());
        run.process->deleteLater();
    }

    QString codexLastText;
    if (!run.codexLastMessagePath.isEmpty()) {
        QFile lastFile(run.codexLastMessagePath);
        if (lastFile.open(QIODevice::ReadOnly)) {
            codexLastText = QString::fromUtf8(lastFile.readAll()).trimmed();
        }
    }
    cleanupRunTempDir(run.tempRunDir);

    if (run.cancelled) {
        if (mActiveRuns.isEmpty()) {
            mBatchTotal = 0;
            mBatchCompleted = 0;
            mBatchStartedUtc = QDateTime();
        }
        emit dispatchStateChanged();
        return;
    }

    ++mBatchCompleted;

    if (run.timedOut) {
        mSessionIds.remove(run.providerId);
        QString msg;
        if (run.timedOutByStall) {
            //: Error card text in Dev Chat when an AI CLI harness stopped producing output before the stall timeout; %1 is seconds
            msg = tr("Timed out after %1s with no output.").arg(run.stallTimeoutMs / 1000);
        } else {
            //: Error card text in Dev Chat when an AI CLI harness exceeded the overall runtime limit; %1 is seconds
            msg = tr("Timed out after %1s waiting for a response.").arg(run.maxWallTimeoutMs / 1000);
        }
        if (!run.editedFiles.isEmpty()) {
            //: Supplemental line on a Dev Chat timeout card listing files the AI edited before timing out; %1 is file list
            msg += qsl("\n") + tr("Files modified before timeout: %1").arg(run.editedFiles.join(qsl(", ")));
        }
        emit providerReplied(run.inReplyTo, run.providerId, run.providerName, msg, true);
    } else {
        const DevAiParsedOutput parsed = parseProviderResult(run.providerId, run.stdoutData, codexLastText);
        if (crashed || exitCode != 0 || parsed.hasError) {
            mSessionIds.remove(run.providerId);
            QString errBody;
            if (!parsed.errorMessage.isEmpty()) {
                errBody = parsed.errorMessage;
            } else if (!parsed.replyText.isEmpty() && run.stderrData.trimmed().isEmpty()) {
                errBody = parsed.replyText;
            } else {
                errBody = formatConciseCliError(run.stderrData, parsed.structured ? QByteArray() : run.stdoutData, exitCode);
            }
            emit providerReplied(run.inReplyTo, run.providerId, run.providerName, errBody, true);
        } else {
            if (!parsed.sessionId.isEmpty()) {
                mSessionIds.insert(run.providerId, parsed.sessionId);
            }
            const QString finalReply = !parsed.replyText.isEmpty()
                                               //: Fallback message when an AI CLI exits cleanly without returning text
                                               ? parsed.replyText
                                               : tr("(Completed with no text response.)");
            emit providerReplied(run.inReplyTo, run.providerId, run.providerName, finalReply, false);
        }
    }

    if (mActiveRuns.isEmpty()) {
        mBatchTotal = 0;
        mBatchCompleted = 0;
        mBatchStartedUtc = QDateTime();
    }
    emit dispatchStateChanged();
}

void DevAiDispatcher::cancelAll()
{
    if (mActiveRuns.isEmpty()) {
        return;
    }
    const QList<int> runIds = mActiveRuns.keys();
    for (const int runId : runIds) {
        if (auto it = mActiveRuns.find(runId); it != mActiveRuns.end()) {
            it.value().cancelled = true;
            if (it.value().stallTimer) {
                it.value().stallTimer->stop();
            }
            if (it.value().maxWallTimer) {
                it.value().maxWallTimer->stop();
            }
            QPointer<QProcess> proc = it.value().process;
            if (proc && proc->state() != QProcess::NotRunning) {
                proc->terminate();
                QTimer::singleShot(1200, proc, [proc]() {
                    if (proc && proc->state() != QProcess::NotRunning) {
                        proc->kill();
                    }
                });
            }
        }
    }
    emit dispatchStateChanged();
}

void DevAiDispatcher::cleanupRunTempDir(const QString& dirPath)
{
    if (!dirPath.isEmpty()) {
        QDir(dirPath).removeRecursively();
    }
}

// ============================================================================
// DevUiInspector
// ============================================================================

namespace DevUiInspector {

QString currentAppearanceName()
{
    return uiDesign::themeTokens().darkPage ? qsl("dark") : qsl("light");
}

QString widgetSummaryTag(const QJsonObject& hit)
{
    if (hit.isEmpty()) {
        return {};
    }
    const QString cls = hit.value(qsl("className")).toString();
    const QString name = hit.value(qsl("objectName")).toString();
    QString base = name.isEmpty() ? cls : qsl("%1#%2").arg(cls, name);
    if (const QJsonObject item = hit.value(qsl("itemIndex")).toObject(); !item.isEmpty()) {
        const QString itemLabel = item.value(qsl("profileName")).toString().isEmpty() ? item.value(qsl("display")).toString() : item.value(qsl("profileName")).toString();
        if (!itemLabel.isEmpty()) {
            base += qsl(" [%1]").arg(truncatedText(itemLabel, 28));
        }
    }
    return base;
}

QJsonObject inspectWidget(QWidget* pTargetWindow, QWidget* pWidget)
{
    QJsonObject info;
    if (!pWidget) {
        return info;
    }

    info[qsl("className")] = QString::fromLatin1(pWidget->metaObject()->className());
    info[qsl("objectName")] = pWidget->objectName();
    info[qsl("visible")] = pWidget->isVisible();
    info[qsl("enabled")] = pWidget->isEnabled();

    if (pTargetWindow) {
        const QPoint topLeft = pWidget->mapTo(pTargetWindow, QPoint(0, 0));
        info[qsl("rectInWindow")] = QJsonObject{
                {qsl("x"), topLeft.x()},
                {qsl("y"), topLeft.y()},
                {qsl("width"), pWidget->width()},
                {qsl("height"), pWidget->height()},
        };
    }

    QJsonArray chain;
    int depth = 0;
    for (QWidget* pCur = pWidget->parentWidget(); pCur && depth < 6; pCur = pCur->parentWidget(), ++depth) {
        const QString cls = QString::fromLatin1(pCur->metaObject()->className());
        const QString nm = pCur->objectName();
        chain.append(nm.isEmpty() ? cls : qsl("%1#%2").arg(cls, nm));
        if (pCur == pTargetWindow) {
            break;
        }
    }
    info[qsl("parentChain")] = chain;

    const QFont f = pWidget->font();
    info[qsl("font")] = QJsonObject{
            {qsl("family"), f.family()},
            {qsl("pointSizeF"), f.pointSizeF()},
            {qsl("weight"), static_cast<int>(f.weight())},
    };

    const QSize hint = pWidget->sizeHint();
    if (hint.isValid()) {
        info[qsl("sizeHint")] = QJsonObject{{qsl("width"), hint.width()}, {qsl("height"), hint.height()}};
    }
    if (pWidget->style()) {
        info[qsl("styleClass")] = QString::fromLatin1(pWidget->style()->metaObject()->className());
    }
    const QString qssSnippet = effectiveStyleSheetSnippet(pWidget, pTargetWindow);
    if (!qssSnippet.isEmpty()) {
        info[qsl("effectiveStyleSheet")] = qssSnippet;
    }

    if (!pWidget->accessibleName().isEmpty()) {
        info[qsl("accessibleName")] = truncatedText(pWidget->accessibleName());
    }
    if (!pWidget->toolTip().isEmpty()) {
        info[qsl("toolTip")] = truncatedText(pWidget->toolTip());
    }

    // Extract human-readable text while strictly redacting password inputs
    if (const auto* pLineEdit = qobject_cast<const QLineEdit*>(pWidget)) {
        if (pLineEdit->echoMode() != QLineEdit::Normal) {
            info[qsl("text")] = qsl("[redacted]");
            info[qsl("passwordRedacted")] = true;
        } else {
            info[qsl("text")] = truncatedText(pLineEdit->text());
        }
        if (!pLineEdit->placeholderText().isEmpty()) {
            info[qsl("placeholderText")] = truncatedText(pLineEdit->placeholderText());
        }
        info[qsl("readOnly")] = pLineEdit->isReadOnly();
    } else if (const auto* pLabel = qobject_cast<const QLabel*>(pWidget)) {
        if (!pLabel->text().isEmpty()) {
            info[qsl("text")] = truncatedText(pLabel->text());
        }
    } else if (const auto* pBtn = qobject_cast<const QAbstractButton*>(pWidget)) {
        if (!pBtn->text().isEmpty()) {
            info[qsl("text")] = truncatedText(pBtn->text());
        }
        if (pBtn->isCheckable()) {
            info[qsl("checked")] = pBtn->isChecked();
        }
    } else if (const auto* pCombo = qobject_cast<const QComboBox*>(pWidget)) {
        info[qsl("text")] = truncatedText(pCombo->currentText());
        info[qsl("itemCount")] = pCombo->count();
    } else if (const auto* pTab = qobject_cast<const QTabBar*>(pWidget)) {
        info[qsl("currentIndex")] = pTab->currentIndex();
        if (pTab->currentIndex() >= 0) {
            info[qsl("text")] = truncatedText(pTab->tabText(pTab->currentIndex()));
        }
    } else if (const auto* pPlain = qobject_cast<const QPlainTextEdit*>(pWidget)) {
        info[qsl("text")] = truncatedText(pPlain->toPlainText());
    } else if (const auto* pTextEdit = qobject_cast<const QTextEdit*>(pWidget)) {
        info[qsl("text")] = truncatedText(pTextEdit->toPlainText());
    }

    QJsonObject dynProps;
    for (const QByteArray& propName : pWidget->dynamicPropertyNames()) {
        const QString key = QString::fromLatin1(propName);
        if (key.startsWith(qsl("_q_"))) {
            continue;
        }
        const QVariant val = pWidget->property(propName.constData());
        if (val.typeId() == QMetaType::QString || val.typeId() == QMetaType::Bool || val.typeId() == QMetaType::Int) {
            dynProps[key] = QJsonValue::fromVariant(val);
        } else if (val.typeId() == QMetaType::QColor) {
            dynProps[key] = val.value<QColor>().name();
        }
    }
    if (!dynProps.isEmpty()) {
        info[qsl("dynamicProperties")] = dynProps;
    }

    return info;
}

QJsonObject inspectWidgetAt(QWidget* pTargetWindow, const QPoint& posInWindow, QWidget* pIgnoreSubtree)
{
    if (!pTargetWindow) {
        return {};
    }
    QWidget* pHit = deepestVisibleChildAt(pTargetWindow, posInWindow, pIgnoreSubtree);
    if (!pHit) {
        pHit = pTargetWindow;
    }
    QJsonObject info = inspectWidget(pTargetWindow, pHit);
    info[qsl("pointInWindow")] = QJsonObject{{qsl("x"), posInWindow.x()}, {qsl("y"), posInWindow.y()}};

    // If the hit landed inside a QAbstractItemView viewport (like listWidget_profiles),
    // report the exact model row/item underneath the cursor.
    auto* pView = qobject_cast<QAbstractItemView*>(pHit);
    if (!pView && pHit->parentWidget()) {
        pView = qobject_cast<QAbstractItemView*>(pHit->parentWidget());
    }
    if (pView && pView->viewport()) {
        const QPoint vpPos = pView->viewport()->mapFrom(pTargetWindow, posInWindow);
        const QModelIndex idx = pView->indexAt(vpPos);
        if (idx.isValid()) {
            QJsonObject itemObj;
            itemObj[qsl("row")] = idx.row();
            itemObj[qsl("column")] = idx.column();
            const QString display = idx.data(Qt::DisplayRole).toString();
            if (!display.isEmpty()) {
                itemObj[qsl("display")] = truncatedText(display);
            }
            const QString userName = idx.data(Qt::UserRole).toString();
            if (!userName.isEmpty()) {
                itemObj[qsl("profileName")] = truncatedText(userName);
            }
            const QString accessible = idx.data(Qt::AccessibleTextRole).toString();
            if (!accessible.isEmpty()) {
                itemObj[qsl("accessibleText")] = truncatedText(accessible, 220);
            }
            const QRect itemRect = pView->visualRect(idx);
            const QPoint itemInWin = pView->viewport()->mapTo(pTargetWindow, itemRect.topLeft());
            itemObj[qsl("rectInWindow")] = QJsonObject{
                    {qsl("x"), itemInWin.x()},
                    {qsl("y"), itemInWin.y()},
                    {qsl("width"), itemRect.width()},
                    {qsl("height"), itemRect.height()},
            };
            info[qsl("itemIndex")] = itemObj;
            // Also promote the view's own objectName when viewport itself is anonymous
            if (info.value(qsl("objectName")).toString().isEmpty() && !pView->objectName().isEmpty()) {
                info[qsl("className")] = QString::fromLatin1(pView->metaObject()->className());
                info[qsl("objectName")] = pView->objectName();
            }
        }
    }
    return info;
}

QJsonObject inspectWindowWidgets(QWidget* pTargetWindow, const QString& filter, const bool visibleOnly, const int maxDepth, QWidget* pIgnoreSubtree)
{
    QJsonObject result;
    if (!pTargetWindow) {
        return result;
    }

    result[qsl("windowClass")] = QString::fromLatin1(pTargetWindow->metaObject()->className());
    result[qsl("windowObjectName")] = pTargetWindow->objectName();
    result[qsl("windowTitle")] = pTargetWindow->windowTitle();
    result[qsl("windowSize")] = QJsonObject{{qsl("width"), pTargetWindow->width()}, {qsl("height"), pTargetWindow->height()}};
    result[qsl("appearance")] = currentAppearanceName();

    const QString foldedFilter = filter.trimmed().toLower();
    constexpr int maxNodes = 250;
    QJsonArray widgets;
    bool truncated = false;

    std::function<void(QWidget*, int)> walk = [&](QWidget* pCur, const int depth) {
        if (!pCur || depth > maxDepth || isDescendantOf(pCur, pIgnoreSubtree) || isInternalDevOverlayClass(pCur)) {
            return;
        }
        if (visibleOnly && !pCur->isVisible()) {
            return;
        }
        if (widgets.size() >= maxNodes) {
            truncated = true;
            return;
        }

        const QJsonObject item = inspectWidget(pTargetWindow, pCur);
        bool matches = foldedFilter.isEmpty();
        if (!matches) {
            matches = item.value(qsl("objectName")).toString().toLower().contains(foldedFilter) || item.value(qsl("className")).toString().toLower().contains(foldedFilter)
                      || item.value(qsl("text")).toString().toLower().contains(foldedFilter) || item.value(qsl("accessibleName")).toString().toLower().contains(foldedFilter);
        }
        if (matches) {
            QJsonObject entry = item;
            entry[qsl("depth")] = depth;
            widgets.append(entry);
        }

        for (QObject* pChildObj : pCur->children()) {
            if (auto* pChild = qobject_cast<QWidget*>(pChildObj); pChild && !pChild->isWindow()) {
                walk(pChild, depth + 1);
            }
        }
    };

    walk(pTargetWindow, 0);
    result[qsl("widgets")] = widgets;
    result[qsl("count")] = widgets.size();
    result[qsl("truncated")] = truncated;
    return result;
}

QString friendlyWindowLabel(QWidget* pWindow)
{
    if (!pWindow) {
        return {};
    }
    const QString cls = QString::fromLatin1(pWindow->metaObject()->className());
    if (cls == qsl("dlgConnectionProfiles")) {
        return qsl("Profile Manager");
    }
    if (cls == qsl("mudlet")) {
        return qsl("Main Window");
    }
    if (cls == qsl("dlgProfilePreferences")) {
        return qsl("Preferences");
    }
    if (cls == qsl("dlgTriggerEditor")) {
        return qsl("Script Editor");
    }
    if (cls == qsl("dlgPackageManager")) {
        return qsl("Package Manager");
    }
    const QString title = pWindow->windowTitle().trimmed();
    return title.isEmpty() ? cls : truncatedText(title, 36);
}

QList<QWidget*> listTargetWindows(const QList<QWidget*>& excludeWidgets)
{
    QList<QWidget*> ordered;
    const auto appendUnique = [&](QWidget* pWin) {
        if (pWin && !isExcludedTargetWindow(pWin, excludeWidgets) && !ordered.contains(pWin)) {
            ordered.append(pWin);
        }
    };

    appendUnique(QApplication::activeModalWidget());
    if (mudlet::self() && mudlet::self()->mpConnectionDialog) {
        appendUnique(mudlet::self()->mpConnectionDialog.data());
    }

    const QWidgetList topLevels = QApplication::topLevelWidgets();
    for (QWidget* pWin : topLevels) {
        if (pWin != mudlet::self()) {
            appendUnique(pWin);
        }
    }
    if (mudlet::self()) {
        appendUnique(mudlet::self());
    }
    return ordered;
}

QWidget* findTargetWindow(const QString& windowHint, const QList<QWidget*>& excludeWidgets, QWidget* pPreferredWindow)
{
    const QList<QWidget*> candidates = listTargetWindows(excludeWidgets);
    const QString hint = windowHint.trimmed().toLower();
    if (!hint.isEmpty()) {
        for (QWidget* pWin : candidates) {
            const QString cls = QString::fromLatin1(pWin->metaObject()->className()).toLower();
            const QString obj = pWin->objectName().toLower();
            const QString title = pWin->windowTitle().toLower();
            const QString label = friendlyWindowLabel(pWin).toLower();
            if (cls.contains(hint) || obj.contains(hint) || title.contains(hint) || label.contains(hint)) {
                return pWin;
            }
            if ((hint == qsl("connection") || hint == qsl("profiles")) && cls.contains(qsl("connectionprofiles"))) {
                return pWin;
            }
            if ((hint == qsl("settings") || hint == qsl("preferences")) && cls.contains(qsl("profilepreferences"))) {
                return pWin;
            }
            if (hint == qsl("main") && cls == qsl("mudlet")) {
                return pWin;
            }
        }
    }

    if (QWidget* pModal = QApplication::activeModalWidget(); !isExcludedTargetWindow(pModal, excludeWidgets)) {
        return pModal;
    }

    QWidget* pConnDlg = (mudlet::self() && mudlet::self()->mpConnectionDialog && !isExcludedTargetWindow(mudlet::self()->mpConnectionDialog.data(), excludeWidgets))
                                ? mudlet::self()->mpConnectionDialog.data()
                                : nullptr;
    const bool noOpenProfiles = mudlet::self() && mudlet::self()->getActiveHost() == nullptr;

    // When the Profile Manager dialog is open over an empty main window (no profile loaded yet),
    // prefer the Profile Manager over the blank main window behind it.
    if (pPreferredWindow && !isExcludedTargetWindow(pPreferredWindow, excludeWidgets)) {
        if (!(pConnDlg && noOpenProfiles && pPreferredWindow == mudlet::self())) {
            return pPreferredWindow;
        }
    }
    if (QWidget* pActive = QApplication::activeWindow(); !isExcludedTargetWindow(pActive, excludeWidgets)) {
        if (!(pConnDlg && noOpenProfiles && pActive == mudlet::self())) {
            return pActive;
        }
    }
    if (pConnDlg) {
        return pConnDlg;
    }
    if (!candidates.isEmpty()) {
        return candidates.first();
    }
    return nullptr;
}

QString effectiveStyleSheetSnippet(QWidget* pWidget, QWidget* pStopAt)
{
    if (!pWidget) {
        return {};
    }
    const QString objName = pWidget->objectName();
    const QString clsName = QString::fromLatin1(pWidget->metaObject()->className());
    for (QWidget* pCur = pWidget; pCur != nullptr; pCur = pCur->parentWidget()) {
        const QString sheet = pCur->styleSheet();
        if (!sheet.isEmpty()) {
            static const QRegularExpression ruleRe(qsl("([^{}]+\\{[^{}]*\\})"));
            QRegularExpressionMatchIterator it = ruleRe.globalMatch(sheet);
            QString classMatch;
            QString firstRule;
            while (it.hasNext()) {
                const QString rule = it.next().captured(1).simplified();
                if (firstRule.isEmpty()) {
                    firstRule = rule;
                }
                if (!objName.isEmpty() && rule.contains(QLatin1Char('#') + objName)) {
                    return truncatedText(rule, 140);
                }
                if (classMatch.isEmpty() && rule.contains(clsName)) {
                    classMatch = rule;
                }
            }
            if (!classMatch.isEmpty()) {
                return truncatedText(classMatch, 140);
            }
            if (!firstRule.isEmpty()) {
                return truncatedText(firstRule, 140);
            }
        }
        if (pCur == pStopAt) {
            break;
        }
    }
    return {};
}

QString findSourceHintForWidget(const QString& objectName, const QString& workspaceDir)
{
    if (objectName.isEmpty() || workspaceDir.isEmpty()) {
        return {};
    }
    static QHash<QString, QString> sCache;
    const QString cacheKey = workspaceDir + QLatin1Char('|') + objectName;
    if (const auto it = sCache.constFind(cacheKey); it != sCache.constEnd()) {
        return it.value();
    }

    const QString srcRoot = QDir(workspaceDir).filePath(qsl("src"));
    if (!QFileInfo(srcRoot).isDir()) {
        return {};
    }

    const QByteArray needleQuoted = qsl("\"%1\"").arg(objectName).toUtf8();
    const QByteArray needleUi = qsl("name=\"%1\"").arg(objectName).toUtf8();
    QString found;
    QDirIterator it(srcRoot, {qsl("*.cpp"), qsl("*.h"), qsl("*.ui")}, QDir::Files, QDirIterator::Subdirectories);
    int filesScanned = 0;
    while (it.hasNext() && filesScanned < 320) {
        const QString filePath = it.next();
        ++filesScanned;
        QFile file(filePath);
        if (!file.open(QIODevice::ReadOnly)) {
            continue;
        }
        const QByteArray data = file.readAll();
        qsizetype pos = data.indexOf(needleQuoted);
        if (pos < 0 && filePath.endsWith(qsl(".ui"))) {
            pos = data.indexOf(needleUi);
        }
        if (pos < 0) {
            continue;
        }
        const int lineNum = static_cast<int>(data.left(pos).count('\n')) + 1;
        found = qsl("%1:%2").arg(QDir(workspaceDir).relativeFilePath(filePath)).arg(lineNum);
        break;
    }
    if (sCache.size() > 256) {
        sCache.clear();
    }
    sCache.insert(cacheKey, found);
    return found;
}

QStringList auditWindowContrast(QWidget* pTargetWindow)
{
    QStringList warnings;
    if (!pTargetWindow) {
        return warnings;
    }
    const uiDesign::ThemeTokens tokens = uiDesign::themeTokens();
    const QString appearance = currentAppearanceName();
    int checked = 0;
    for (QWidget* pChild : pTargetWindow->findChildren<QWidget*>()) {
        if (!pChild || !pChild->isVisible() || !pChild->isEnabled() || isInternalDevOverlayClass(pChild)) {
            continue;
        }
        QString text;
        if (const auto* pLbl = qobject_cast<const QLabel*>(pChild)) {
            text = pLbl->text().simplified();
        } else if (const auto* pBtn = qobject_cast<const QAbstractButton*>(pChild)) {
            text = pBtn->text().simplified();
        } else {
            continue;
        }
        if (text.isEmpty() || ++checked > 80) {
            continue;
        }
        const QPalette pal = pChild->palette();
        const QColor fg = qobject_cast<const QAbstractButton*>(pChild) ? pal.color(QPalette::Active, QPalette::ButtonText) : pal.color(QPalette::Active, QPalette::WindowText);
        const QColor bg = pChild->autoFillBackground() ? pal.color(QPalette::Active, QPalette::Window) : tokens.page;
        if (!fg.isValid() || !bg.isValid() || fg.alpha() == 0) {
            continue;
        }
        const qreal ratio = uiDesign::contrastRatio(fg, bg);
        if (ratio < uiDesign::scmTextMinimumRatio) {
            const QString id = pChild->objectName().isEmpty() ? QString::fromLatin1(pChild->metaObject()->className()) : pChild->objectName();
            warnings.append(qsl("[%1] %2 (\"%3\"): %4:1").arg(appearance, id, truncatedText(text, 28), QString::number(ratio, 'f', 2)));
            if (warnings.size() >= 8) {
                break;
            }
        }
    }
    return warnings;
}

} // namespace DevUiInspector

// ============================================================================
// DevAnnotationOverlay
// ============================================================================

DevAnnotationOverlay::DevAnnotationOverlay(QWidget* pTargetWindow)
: QWidget(pTargetWindow)
, mpTargetWindow(pTargetWindow)
{
    setObjectName(qsl("devAnnotationOverlay"));
    // Child overlays composite transparently over sibling widgets without WA_TranslucentBackground
    // (which is reserved for top-level windows and can disrupt Wayland child compositing/input).
    setAutoFillBackground(false);
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setCursor(Qt::CrossCursor);

    if (mpTargetWindow) {
        setGeometry(mpTargetWindow->rect());
        mpTargetWindow->installEventFilter(this);
    }

    buildToolbar();
    restyle();
    raise();
    show();
    setFocus(Qt::OtherFocusReason);
}

DevAnnotationOverlay::~DevAnnotationOverlay()
{
    if (mpTargetWindow) {
        mpTargetWindow->removeEventFilter(this);
    }
}

void DevAnnotationOverlay::buildToolbar()
{
    mpToolbar = new QFrame(this);
    mpToolbar->setObjectName(qsl("devAnnotationToolbar"));
    mpToolbar->setCursor(Qt::ArrowCursor);
    auto* pOuter = new QVBoxLayout(mpToolbar);
    pOuter->setContentsMargins(8, 6, 8, 6);
    pOuter->setSpacing(6);

    // Row 1: Target window badge, switcher, and primary finish/cancel actions
    auto* pTopRow = new QHBoxLayout();
    pTopRow->setContentsMargins(0, 0, 0, 0);
    pTopRow->setSpacing(6);

    mpTargetLabel = new QLabel(mpToolbar);
    mpTargetLabel->setObjectName(qsl("devAnnotTargetLabel"));
    //: Compact label on the annotation toolbar showing which window is being annotated; %1 is the window label
    mpTargetLabel->setText(tr("Annotating: %1").arg(DevUiInspector::friendlyWindowLabel(mpTargetWindow)));
    pTopRow->addWidget(mpTargetLabel);

    //: Button on the annotation toolbar to move the overlay onto another open Mudlet window
    mpSwitchWindowBtn = new QToolButton(mpToolbar);
    mpSwitchWindowBtn->setObjectName(qsl("devAnnotSwitchWindow"));
    mpSwitchWindowBtn->setProperty(scmProp_devToolBtn, true);
    mpSwitchWindowBtn->setText(tr("Switch Window"));
    //: Tooltip explaining how to switch which Mudlet window is being annotated
    mpSwitchWindowBtn->setToolTip(utils::richText(tr("Switch annotation overlay to another open Mudlet window")));
    connect(mpSwitchWindowBtn, &QToolButton::clicked, this, &DevAnnotationOverlay::requestSwitchWindow);
    pTopRow->addWidget(mpSwitchWindowBtn);

    pTopRow->addStretch();

    //: Primary action button in annotation overlay to capture annotated screenshot and attach it to Dev Chat
    mpCaptureBtn = new QPushButton(tr("Attach to Chat"), mpToolbar);
    mpCaptureBtn->setObjectName(qsl("devAnnotCaptureBtn"));
    mpCaptureBtn->setProperty(uiDesign::scmProp_primaryButton, true);
    mpCaptureBtn->setAutoDefault(false);
    //: Tooltip for Attach to Chat button in annotation overlay
    mpCaptureBtn->setToolTip(utils::richText(tr("Capture annotated screenshot and widget details into Dev Chat (Enter)")));
    connect(mpCaptureBtn, &QPushButton::clicked, this, &DevAnnotationOverlay::finishAndCapture);
    pTopRow->addWidget(mpCaptureBtn);

    //: Cancel button in annotation overlay
    mpCancelBtn = new QPushButton(tr("Cancel"), mpToolbar);
    mpCancelBtn->setObjectName(qsl("devAnnotCancelBtn"));
    mpCancelBtn->setAutoDefault(false);
    connect(mpCancelBtn, &QPushButton::clicked, this, [this]() {
        emit cancelled();
        close();
    });
    pTopRow->addWidget(mpCancelBtn);
    pOuter->addLayout(pTopRow);

    // Row 2: Drawing & widget-selection tools, ink swatches, undo/clear
    auto* pToolsRow = new QHBoxLayout();
    pToolsRow->setContentsMargins(0, 0, 0, 0);
    pToolsRow->setSpacing(6);

    const auto makeToolBtn = [this, pToolsRow](const QString& objName, const QString& label, const QString& tip, const DevAnnotationTool tool) {
        auto* pBtn = new QToolButton(mpToolbar);
        pBtn->setObjectName(objName);
        pBtn->setCheckable(true);
        pBtn->setProperty(scmProp_devToolBtn, true);
        pBtn->setText(label);
        pBtn->setToolTip(utils::richText(tip));
        pToolsRow->addWidget(pBtn);
        connect(pBtn, &QToolButton::clicked, this, [this, tool]() {
            setActiveTool(tool);
        });
        return pBtn;
    };

    //: Annotation overlay tool button for freehand drawing
    mpPenBtn = makeToolBtn(qsl("devAnnotToolPen"), tr("Pen"), tr("Freehand pen (1)"), DevAnnotationTool::Pen);
    //: Annotation overlay tool button for drawing a highlight rectangle
    mpBoxBtn = makeToolBtn(qsl("devAnnotToolBox"), tr("Box"), tr("Highlight rectangle (2)"), DevAnnotationTool::Box);
    //: Annotation overlay tool button for drawing a directional arrow
    mpArrowBtn = makeToolBtn(qsl("devAnnotToolArrow"), tr("Arrow"), tr("Directional arrow (3)"), DevAnnotationTool::Arrow);
    //: Annotation overlay tool button for dropping numbered callout pins with inline text notes
    mpPinBtn = makeToolBtn(qsl("devAnnotToolPin"), tr("Pin"), tr("Drop a numbered callout pin with an inline note (4) — or click any badge / press T to label a shape"), DevAnnotationTool::Pin);
    //: Annotation overlay tool button for clicking any Qt widget to select and outline it
    mpInspectBtn = makeToolBtn(qsl("devAnnotToolInspect"), tr("Select"), tr("Click any widget to select and outline it (5)"), DevAnnotationTool::Inspect);

    mpInlineNoteEdit = new QLineEdit(this);
    mpInlineNoteEdit->setObjectName(qsl("devAnnotationInlineNote"));
    mpInlineNoteEdit->hide();
    mpInlineNoteEdit->installEventFilter(this);
    connect(mpInlineNoteEdit, &QLineEdit::returnPressed, this, &DevAnnotationOverlay::commitInlineNote);

    const QStringList colorTips{
            //: Color swatch tooltip in annotation overlay
            tr("Error red"),
            //: Color swatch tooltip in annotation overlay
            tr("Warning amber"),
            //: Color swatch tooltip in annotation overlay
            tr("Accent blue"),
            //: Color swatch tooltip in annotation overlay
            tr("Highlight green"),
    };
    for (int i = 0; i < 4; ++i) {
        auto* pColorBtn = new QToolButton(mpToolbar);
        pColorBtn->setObjectName(qsl("devAnnotColor_%1").arg(i));
        pColorBtn->setCheckable(true);
        pColorBtn->setFixedSize(20, 20);
        pColorBtn->setToolTip(utils::richText(colorTips.at(i)));
        connect(pColorBtn, &QToolButton::clicked, this, [this, i]() {
            setActiveColorSlot(i);
        });
        mColorButtons.append(pColorBtn);
        pToolsRow->addWidget(pColorBtn);
    }

    //: Button in annotation overlay to undo the last drawn annotation
    mpUndoBtn = new QToolButton(mpToolbar);
    mpUndoBtn->setObjectName(qsl("devAnnotUndo"));
    mpUndoBtn->setProperty(scmProp_devToolBtn, true);
    mpUndoBtn->setText(tr("Undo"));
    //: Tooltip for Undo in annotation overlay
    mpUndoBtn->setToolTip(utils::richText(tr("Undo last stroke or pin (Ctrl+Z)")));
    connect(mpUndoBtn, &QToolButton::clicked, this, &DevAnnotationOverlay::undoLastShape);
    pToolsRow->addWidget(mpUndoBtn);

    //: Button in annotation overlay to clear all annotations
    mpClearBtn = new QToolButton(mpToolbar);
    mpClearBtn->setObjectName(qsl("devAnnotClear"));
    mpClearBtn->setProperty(scmProp_devToolBtn, true);
    mpClearBtn->setText(tr("Clear"));
    connect(mpClearBtn, &QToolButton::clicked, this, &DevAnnotationOverlay::clearShapes);
    pToolsRow->addWidget(mpClearBtn);
    pOuter->addLayout(pToolsRow);

    updateToolSelectionUi();
    positionToolbar();
}

void DevAnnotationOverlay::setSwitchWindowAvailable(const bool available)
{
    if (mpSwitchWindowBtn) {
        mpSwitchWindowBtn->setVisible(available);
        positionToolbar();
    }
}

void DevAnnotationOverlay::positionToolbar()
{
    if (!mpToolbar) {
        return;
    }
    mpToolbar->adjustSize();
    const int x = qBound(8, (width() - mpToolbar->width()) / 2, qMax(8, width() - mpToolbar->width() - 8));
    mpToolbar->move(x, 10);
}

void DevAnnotationOverlay::restyle()
{
    const uiDesign::ThemeTokens tokens = uiDesign::themeTokens();
    const QColor chipCheckedBg = uiDesign::blend(tokens.card, tokens.accent, uiDesign::scmSoftWashStrength);
    const QColor chipCheckedInk = uiDesign::readableOn(chipCheckedBg, tokens.accentText, tokens.text, uiDesign::scmTextMinimumRatio);
    const QColor chipRestInk = uiDesign::readableOn(chipCheckedBg, tokens.mutedText, tokens.text, uiDesign::scmTextMinimumRatio);

    if (mpToolbar) {
        mpToolbar->setStyleSheet(uiDesign::buttonStyleSheet(tokens, uiDesign::inputContentHeight(mpToolbar))
                                 + qsl("QFrame#devAnnotationToolbar { background-color: %1; border: 1px solid %2; border-radius: %3px; }"
                                       "QLabel#devAnnotTargetLabel { color: %9; font-weight: 600; font-size: %7pt; background: transparent; }"
                                       "QToolButton[%4=\"true\"] { background-color: %1; color: %5; border: 1px solid %2; border-radius: %6px; padding: 3px 8px; font-size: %7pt; }"
                                       "QToolButton[%4=\"true\"]:hover { background-color: %8; color: %9; }"
                                       "QToolButton[%4=\"true\"]:checked { background-color: %10; color: %11; border-color: %12; font-weight: 600; }")
                                           .arg(tokens.card.name(),
                                                tokens.border.name(),
                                                QString::number(uiDesign::scmRadiusPanel),
                                                QString::fromLatin1(scmProp_devToolBtn),
                                                chipRestInk.name(),
                                                QString::number(uiDesign::scmRadiusChip),
                                                QString::number(uiDesign::typeSize(uiDesign::TypeStep::Caption)),
                                                tokens.hoverSoft,
                                                tokens.text.name(),
                                                chipCheckedBg.name(),
                                                chipCheckedInk.name(),
                                                tokens.accent.name()));
        for (int i = 0; i < mColorButtons.size(); ++i) {
            const QColor swatch = annotationSlotColor(i, tokens);
            const QColor ring = (i == mActiveColorSlot) ? tokens.focus : tokens.border;
            const int bw = (i == mActiveColorSlot) ? 2 : 1;
            mColorButtons.at(i)->setStyleSheet(qsl("QToolButton { background-color: %1; border: %2px solid %3; border-radius: 10px; }").arg(swatch.name()).arg(bw).arg(ring.name()));
        }
        positionToolbar();
    }
    if (mpInlineNoteEdit) {
        mpInlineNoteEdit->setStyleSheet(uiDesign::inputStyleSheet(tokens, uiDesign::inputContentHeight(mpInlineNoteEdit))
                                        + qsl("QLineEdit#devAnnotationInlineNote { border: 2px solid %1; background-color: %2; color: %3; padding: 3px 8px; }")
                                                  .arg(tokens.focus.name(), tokens.card.name(), tokens.text.name()));
    }
    update();
}

void DevAnnotationOverlay::setActiveTool(const DevAnnotationTool tool)
{
    mActiveTool = tool;
    if (tool == DevAnnotationTool::Inspect) {
        setCursor(Qt::PointingHandCursor);
    } else {
        setCursor(Qt::CrossCursor);
    }
    updateToolSelectionUi();
}

void DevAnnotationOverlay::setActiveColorSlot(const int slot)
{
    mActiveColorSlot = qBound(0, slot, 3);
    restyle();
    updateToolSelectionUi();
}

void DevAnnotationOverlay::updateToolSelectionUi()
{
    if (mpPenBtn) {
        mpPenBtn->setChecked(mActiveTool == DevAnnotationTool::Pen);
    }
    if (mpBoxBtn) {
        mpBoxBtn->setChecked(mActiveTool == DevAnnotationTool::Box);
    }
    if (mpArrowBtn) {
        mpArrowBtn->setChecked(mActiveTool == DevAnnotationTool::Arrow);
    }
    if (mpPinBtn) {
        mpPinBtn->setChecked(mActiveTool == DevAnnotationTool::Pin);
    }
    if (mpInspectBtn) {
        mpInspectBtn->setChecked(mActiveTool == DevAnnotationTool::Inspect);
    }
    for (int i = 0; i < mColorButtons.size(); ++i) {
        mColorButtons.at(i)->setChecked(i == mActiveColorSlot);
    }
    if (mpUndoBtn) {
        mpUndoBtn->setEnabled(!mShapes.isEmpty());
    }
    if (mpClearBtn) {
        mpClearBtn->setEnabled(!mShapes.isEmpty());
    }
}

void DevAnnotationOverlay::addAnnotationShape(const DevAnnotationShape& shape)
{
    DevAnnotationShape copy = shape;
    if (copy.badgeNumber <= 0) {
        copy.badgeNumber = nextBadgeNumber();
    }
    if (copy.widgetHit.isEmpty() && mpTargetWindow) {
        const QPointF focal = focalPointForShape(copy);
        copy.widgetHit = DevUiInspector::inspectWidgetAt(mpTargetWindow, focal.toPoint(), this);
    }
    mShapes.append(copy);
    updateToolSelectionUi();
    update();
}

void DevAnnotationOverlay::undoLastShape()
{
    cancelInlineNote();
    if (!mShapes.isEmpty()) {
        mShapes.removeLast();
        updateToolSelectionUi();
        update();
    }
}

void DevAnnotationOverlay::clearShapes()
{
    cancelInlineNote();
    mShapes.clear();
    updateToolSelectionUi();
    update();
}

QPointF DevAnnotationOverlay::badgeAnchorForShape(const DevAnnotationShape& shape) const
{
    if (shape.points.isEmpty()) {
        return {};
    }
    if (shape.tool == DevAnnotationTool::Box && shape.points.size() >= 2) {
        return QRectF(shape.points.first(), shape.points.last()).normalized().topLeft();
    }
    return shape.points.first();
}

int DevAnnotationOverlay::shapeIndexAtBadge(const QPoint& pos) const
{
    for (int i = mShapes.size() - 1; i >= 0; --i) {
        const DevAnnotationShape& shape = mShapes.at(i);
        const QPointF anchor = badgeAnchorForShape(shape);
        if (QLineF(anchor, QPointF(pos)).length() <= 15.0) {
            return i;
        }
        if (!shape.note.isEmpty()) {
            const QRectF pillRect(anchor.x() + 14.0, anchor.y() - 14.0, 220.0, 28.0);
            if (pillRect.contains(QPointF(pos))) {
                return i;
            }
        }
    }
    return -1;
}

int DevAnnotationOverlay::shapeIndexAtPoint(const QPoint& pos) const
{
    const int badgeHit = shapeIndexAtBadge(pos);
    if (badgeHit >= 0) {
        return badgeHit;
    }
    const QPointF pt(pos);
    for (int i = mShapes.size() - 1; i >= 0; --i) {
        const DevAnnotationShape& shape = mShapes.at(i);
        if (shape.tool == DevAnnotationTool::Box && shape.points.size() >= 2) {
            if (QRectF(shape.points.first(), shape.points.last()).normalized().adjusted(-6, -6, 6, 6).contains(pt)) {
                return i;
            }
        } else if (shape.points.size() >= 2) {
            for (const QPointF& p : shape.points) {
                if (QLineF(p, pt).length() <= 14.0) {
                    return i;
                }
            }
        }
    }
    return -1;
}

void DevAnnotationOverlay::beginEditingShapeNote(const int shapeIndex)
{
    if (!mpInlineNoteEdit || shapeIndex < 0 || shapeIndex >= mShapes.size()) {
        return;
    }
    if (mEditingShapeIndex >= 0 && mEditingShapeIndex != shapeIndex) {
        commitInlineNote();
    }
    if (shapeIndex >= mShapes.size()) {
        return;
    }

    mEditingShapeIndex = shapeIndex;
    const DevAnnotationShape& shape = mShapes.at(shapeIndex);
    mpInlineNoteEdit->setText(shape.note);
    //: Placeholder inside the floating inline text label editor on an annotation screenshot; %1 is badge number
    mpInlineNoteEdit->setPlaceholderText(tr("Label for #%1 (Enter to save, Esc to cancel)").arg(shape.badgeNumber));
    const int editW = qMin(260, qMax(140, width() - 24));
    const int editH = qMax(28, uiDesign::inputContentHeight(mpInlineNoteEdit) + 6);
    mpInlineNoteEdit->resize(editW, editH);

    const QPointF anchor = badgeAnchorForShape(shape);
    const int minTop = mpToolbar ? (mpToolbar->geometry().bottom() + 8) : 10;
    const int x = qBound(10, qRound(anchor.x() + 16.0), qMax(10, width() - editW - 10));
    const int y = qBound(minTop, qRound(anchor.y() - editH / 2.0), qMax(minTop, height() - editH - 10));
    mpInlineNoteEdit->move(x, y);
    mpInlineNoteEdit->show();
    mpInlineNoteEdit->raise();
    mpInlineNoteEdit->setFocus(Qt::OtherFocusReason);
    mpInlineNoteEdit->selectAll();
    update();
}

void DevAnnotationOverlay::commitInlineNote()
{
    if (mEditingShapeIndex < 0 || !mpInlineNoteEdit) {
        return;
    }
    const int idx = mEditingShapeIndex;
    mEditingShapeIndex = -1;
    const QString text = mpInlineNoteEdit->text().trimmed();
    mpInlineNoteEdit->hide();

    if (idx < mShapes.size()) {
        mShapes[idx].note = text;
    }
    updateToolSelectionUi();
    setFocus(Qt::OtherFocusReason);
    update();
}

void DevAnnotationOverlay::cancelInlineNote()
{
    if (mEditingShapeIndex < 0) {
        return;
    }
    mEditingShapeIndex = -1;
    if (mpInlineNoteEdit) {
        mpInlineNoteEdit->hide();
    }
    updateToolSelectionUi();
    setFocus(Qt::OtherFocusReason);
    update();
}

int DevAnnotationOverlay::nextBadgeNumber() const
{
    int highest = 0;
    for (const DevAnnotationShape& s : mShapes) {
        highest = qMax(highest, s.badgeNumber);
    }
    return highest + 1;
}

QColor DevAnnotationOverlay::colorForSlot(const int slot) const
{
    return annotationSlotColor(slot, uiDesign::themeTokens());
}

QPointF DevAnnotationOverlay::focalPointForShape(const DevAnnotationShape& shape) const
{
    if (shape.points.isEmpty()) {
        return {};
    }
    if (shape.tool == DevAnnotationTool::Arrow && shape.points.size() >= 2) {
        return shape.points.last();
    }
    if (shape.tool == DevAnnotationTool::Box && shape.points.size() >= 2) {
        return QRectF(shape.points.first(), shape.points.last()).center();
    }
    if (shape.tool == DevAnnotationTool::Pen) {
        return shape.points.at(shape.points.size() / 2);
    }
    return shape.points.first();
}

bool DevAnnotationOverlay::eventFilter(QObject* pWatched, QEvent* pEvent)
{
    if (pWatched == mpInlineNoteEdit && pEvent->type() == QEvent::KeyPress) {
        auto* pKey = static_cast<QKeyEvent*>(pEvent);
        if (pKey->key() == Qt::Key_Escape) {
            cancelInlineNote();
            return true;
        }
        if (pKey->key() == Qt::Key_Return || pKey->key() == Qt::Key_Enter) {
            commitInlineNote();
            return true;
        }
    }
    if (pWatched == mpTargetWindow) {
        if (pEvent->type() == QEvent::Resize || pEvent->type() == QEvent::Show) {
            setGeometry(mpTargetWindow->rect());
            positionToolbar();
            raise();
        } else if (pEvent->type() == QEvent::ChildAdded) {
            QTimer::singleShot(0, this, [this]() {
                if (isVisible()) {
                    raise();
                }
            });
        }
    }
    return QWidget::eventFilter(pWatched, pEvent);
}

void DevAnnotationOverlay::updateHoverWidget(const QPoint& pos)
{
    mHoverPos = pos;
    if (!mpTargetWindow || (mpToolbar && mpToolbar->geometry().contains(pos))) {
        mHoverWidgetRect = QRect();
        mHoverWidgetSummary.clear();
        mHoverHudLines.clear();
        update();
        return;
    }
    const QJsonObject hit = DevUiInspector::inspectWidgetAt(mpTargetWindow, pos, this);
    const QJsonObject rectObj = hit.value(qsl("itemIndex")).toObject().contains(qsl("rectInWindow")) ? hit.value(qsl("itemIndex")).toObject().value(qsl("rectInWindow")).toObject()
                                                                                                     : hit.value(qsl("rectInWindow")).toObject();
    mHoverWidgetRect = QRect(rectObj.value(qsl("x")).toInt(), rectObj.value(qsl("y")).toInt(), rectObj.value(qsl("width")).toInt(), rectObj.value(qsl("height")).toInt());
    const QString tag = DevUiInspector::widgetSummaryTag(hit);
    mHoverWidgetSummary = tag.isEmpty() ? QString() : qsl("%1  (%2\u00d7%3)").arg(tag).arg(mHoverWidgetRect.width()).arg(mHoverWidgetRect.height());

    mHoverHudLines.clear();
    const bool detailedHud = (mActiveTool == DevAnnotationTool::Inspect) || QApplication::keyboardModifiers().testFlag(Qt::ControlModifier);
    if (detailedHud && !tag.isEmpty()) {
        mHoverHudLines.append(tag);
        const QJsonObject hintObj = hit.value(qsl("sizeHint")).toObject();
        const QString hintStr = !hintObj.isEmpty() ? qsl("%1\u00d7%2").arg(hintObj.value(qsl("width")).toInt()).arg(hintObj.value(qsl("height")).toInt()) : qsl("n/a");
        const QString styleCls = hit.value(qsl("styleClass")).toString();
        mHoverHudLines.append(
                qsl("geom %1\u00d7%2 \u00b7 hint %3%4").arg(mHoverWidgetRect.width()).arg(mHoverWidgetRect.height()).arg(hintStr, styleCls.isEmpty() ? QString() : qsl(" \u00b7 %1").arg(styleCls)));
        if (const QString qss = hit.value(qsl("effectiveStyleSheet")).toString(); !qss.isEmpty()) {
            mHoverHudLines.append(qsl("QSS: %1").arg(truncatedText(qss, 96)));
        }
        const QString objName = hit.value(qsl("objectName")).toString();
        if (!objName.isEmpty()) {
            const QString wsDir = (DevFeedbackController::instance() && DevFeedbackController::instance()->aiDispatcher()) ? DevFeedbackController::instance()->aiDispatcher()->workspaceDirectory()
                                                                                                                           : DevAiDispatcher::detectWorkspaceDirectory();
            if (const QString srcHint = DevUiInspector::findSourceHintForWidget(objName, wsDir); !srcHint.isEmpty()) {
                mHoverHudLines.append(qsl("src: %1").arg(srcHint));
            }
        }
    }
    update();
}

void DevAnnotationOverlay::mousePressEvent(QMouseEvent* pEvent)
{
    if (pEvent->button() != Qt::LeftButton) {
        QWidget::mousePressEvent(pEvent);
        return;
    }
    const QPoint pos = pEvent->position().toPoint();
    if (mpToolbar && mpToolbar->geometry().contains(pos)) {
        return;
    }
    if (mpInlineNoteEdit && mpInlineNoteEdit->isVisible()) {
        if (mpInlineNoteEdit->geometry().contains(pos)) {
            return;
        }
        commitInlineNote();
    }
    pEvent->accept();

    // Clicking any existing shape's numbered badge opens inline label editing right on the screenshot
    if (const int badgeHit = shapeIndexAtBadge(pos); badgeHit >= 0) {
        beginEditingShapeNote(badgeHit);
        return;
    }

    if (mActiveTool == DevAnnotationTool::Inspect) {
        updateHoverWidget(pos);
        if (mpTargetWindow && mHoverWidgetRect.isValid() && !mHoverWidgetRect.isEmpty()) {
            DevAnnotationShape selected;
            selected.tool = DevAnnotationTool::Box;
            selected.colorSlot = mActiveColorSlot;
            selected.badgeNumber = nextBadgeNumber();
            selected.points = {QPointF(mHoverWidgetRect.topLeft()), QPointF(mHoverWidgetRect.bottomRight())};
            selected.widgetHit = DevUiInspector::inspectWidgetAt(mpTargetWindow, pos, this);
            selected.note = DevUiInspector::widgetSummaryTag(selected.widgetHit);
            mShapes.append(selected);
            updateToolSelectionUi();
            update();
        }
        return;
    }

    if (mActiveTool == DevAnnotationTool::Pin) {
        DevAnnotationShape marker;
        marker.tool = DevAnnotationTool::Pin;
        marker.colorSlot = mActiveColorSlot;
        marker.badgeNumber = nextBadgeNumber();
        marker.points = {QPointF(pos)};
        if (mpTargetWindow) {
            marker.widgetHit = DevUiInspector::inspectWidgetAt(mpTargetWindow, pos, this);
        }
        mShapes.append(marker);
        updateToolSelectionUi();
        beginEditingShapeNote(mShapes.size() - 1);
        return;
    }

    mDrawing = true;
    mActiveShape = DevAnnotationShape{};
    mActiveShape.tool = mActiveTool;
    mActiveShape.colorSlot = mActiveColorSlot;
    mActiveShape.badgeNumber = nextBadgeNumber();
    mActiveShape.points = {QPointF(pos)};
    if (mActiveTool == DevAnnotationTool::Box || mActiveTool == DevAnnotationTool::Arrow) {
        mActiveShape.points.append(QPointF(pos));
    }
    update();
}

void DevAnnotationOverlay::mouseMoveEvent(QMouseEvent* pEvent)
{
    pEvent->accept();
    const QPoint pos = pEvent->position().toPoint();
    if (mDrawing) {
        if (mActiveShape.tool == DevAnnotationTool::Pen) {
            if (mActiveShape.points.isEmpty() || QLineF(mActiveShape.points.last(), QPointF(pos)).length() >= 6.0) {
                mActiveShape.points.append(QPointF(pos));
            }
        } else if (mActiveShape.points.size() >= 2) {
            mActiveShape.points[1] = QPointF(pos);
        }
        update();
        return;
    }
    updateHoverWidget(pos);
}

void DevAnnotationOverlay::mouseReleaseEvent(QMouseEvent* pEvent)
{
    if (!mDrawing || pEvent->button() != Qt::LeftButton) {
        QWidget::mouseReleaseEvent(pEvent);
        return;
    }
    pEvent->accept();
    mDrawing = false;
    const QPoint pos = pEvent->position().toPoint();
    if (mActiveShape.tool == DevAnnotationTool::Pen) {
        mActiveShape.points.append(QPointF(pos));
    } else if (mActiveShape.points.size() >= 2) {
        mActiveShape.points[1] = QPointF(pos);
    }

    // Ignore accidental tiny 1-2px clicks on Box/Arrow
    const bool usable = (mActiveShape.tool == DevAnnotationTool::Pen && mActiveShape.points.size() >= 2)
                        || (mActiveShape.points.size() >= 2 && QLineF(mActiveShape.points.first(), mActiveShape.points.last()).length() >= 6.0);
    if (usable) {
        if (mpTargetWindow) {
            mActiveShape.widgetHit = DevUiInspector::inspectWidgetAt(mpTargetWindow, focalPointForShape(mActiveShape).toPoint(), this);
        }
        mShapes.append(mActiveShape);
        updateToolSelectionUi();
    }
    mActiveShape = DevAnnotationShape{};
    update();
}

void DevAnnotationOverlay::mouseDoubleClickEvent(QMouseEvent* pEvent)
{
    if (pEvent->button() == Qt::LeftButton) {
        const QPoint pos = pEvent->position().toPoint();
        if (!mpToolbar || !mpToolbar->geometry().contains(pos)) {
            if (const int idx = shapeIndexAtPoint(pos); idx >= 0) {
                pEvent->accept();
                beginEditingShapeNote(idx);
                return;
            }
        }
    }
    QWidget::mouseDoubleClickEvent(pEvent);
}

void DevAnnotationOverlay::keyPressEvent(QKeyEvent* pEvent)
{
    if (pEvent->key() == Qt::Key_Escape) {
        if (mEditingShapeIndex >= 0) {
            cancelInlineNote();
            return;
        }
        emit cancelled();
        close();
        return;
    }
    if (pEvent->key() == Qt::Key_Return || pEvent->key() == Qt::Key_Enter) {
        commitInlineNote();
        finishAndCapture();
        return;
    }
    if (pEvent->matches(QKeySequence::Undo)) {
        undoLastShape();
        return;
    }
    switch (pEvent->key()) {
    case Qt::Key_1:
        setActiveTool(DevAnnotationTool::Pen);
        return;
    case Qt::Key_2:
        setActiveTool(DevAnnotationTool::Box);
        return;
    case Qt::Key_3:
        setActiveTool(DevAnnotationTool::Arrow);
        return;
    case Qt::Key_4:
        setActiveTool(DevAnnotationTool::Pin);
        return;
    case Qt::Key_5:
        setActiveTool(DevAnnotationTool::Inspect);
        return;
    case Qt::Key_T:
        if (!mShapes.isEmpty()) {
            beginEditingShapeNote(mShapes.size() - 1);
        } else {
            setActiveTool(DevAnnotationTool::Pin);
        }
        return;
    default:
        break;
    }
    QWidget::keyPressEvent(pEvent);
}

void DevAnnotationOverlay::paintShapes(QPainter& painter, const QList<DevAnnotationShape>& shapes, const qreal scale) const
{
    const uiDesign::ThemeTokens tokens = uiDesign::themeTokens();
    painter.setRenderHint(QPainter::Antialiasing, true);

    const auto drawBadge = [&](const QPointF& pt, const int number, const QColor& bg, const QString& note) {
        if (number <= 0) {
            return;
        }
        const qreal r = 10.5 * scale;
        const QColor ink = uiDesign::readableOn(bg, tokens.text, tokens.page, uiDesign::scmTextMinimumRatio);
        painter.setPen(QPen(tokens.card, 1.5 * scale));
        painter.setBrush(bg);
        painter.drawEllipse(pt, r, r);

        QFont bf = font();
        bf.setPointSizeF(qMax(8.0, static_cast<qreal>(uiDesign::typeSize(uiDesign::TypeStep::Caption))));
        bf.setWeight(QFont::Bold);
        painter.setFont(bf);
        painter.setPen(ink);
        painter.drawText(QRectF(pt.x() - r, pt.y() - r, 2 * r, 2 * r), Qt::AlignCenter, QString::number(number));

        if (!note.isEmpty()) {
            const QFontMetrics fm(bf);
            const QString clipped = truncatedText(note, 48);
            const qreal padX = 7.0 * scale;
            const qreal w = fm.horizontalAdvance(clipped) + padX * 2;
            const qreal h = fm.height() + 6.0 * scale;
            const QRectF pill(pt.x() + r + 5.0 * scale, pt.y() - h / 2.0, w, h);
            painter.setPen(QPen(bg, 1.2 * scale));
            painter.setBrush(tokens.card);
            painter.drawRoundedRect(pill, uiDesign::scmRadiusChip * scale, uiDesign::scmRadiusChip * scale);
            painter.setPen(uiDesign::readableOn(tokens.card, tokens.text, tokens.text, uiDesign::scmTextMinimumRatio));
            painter.drawText(pill, Qt::AlignCenter, clipped);
        }
    };

    for (const DevAnnotationShape& shape : shapes) {
        if (shape.points.isEmpty()) {
            continue;
        }
        const QColor strokeColor = colorForSlot(shape.colorSlot);
        if (shape.tool == DevAnnotationTool::Pen && shape.points.size() >= 2) {
            QPainterPath path(shape.points.first() * scale);
            for (qsizetype i = 1; i < shape.points.size(); ++i) {
                path.lineTo(shape.points.at(i) * scale);
            }
            QPen pen(strokeColor, 3.0 * scale, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
            painter.setPen(pen);
            painter.setBrush(Qt::NoBrush);
            painter.drawPath(path);
            drawBadge(shape.points.first() * scale, shape.badgeNumber, strokeColor, shape.note);
        } else if (shape.tool == DevAnnotationTool::Box && shape.points.size() >= 2) {
            const QRectF rect = QRectF(shape.points.first() * scale, shape.points.last() * scale).normalized();
            QColor fill = strokeColor;
            fill.setAlphaF(0.14);
            painter.setPen(QPen(strokeColor, 2.5 * scale));
            painter.setBrush(fill);
            painter.drawRoundedRect(rect, uiDesign::scmRadiusInput * scale, uiDesign::scmRadiusInput * scale);
            drawBadge(rect.topLeft(), shape.badgeNumber, strokeColor, shape.note);
        } else if (shape.tool == DevAnnotationTool::Arrow && shape.points.size() >= 2) {
            const QPointF p1 = shape.points.first() * scale;
            const QPointF p2 = shape.points.last() * scale;
            painter.setPen(QPen(strokeColor, 2.8 * scale, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            painter.drawLine(p1, p2);
            const qreal angle = std::atan2(p2.y() - p1.y(), p2.x() - p1.x());
            const qreal headLen = 13.0 * scale;
            const qreal spread = 0.45;
            const QPointF wing1(p2.x() - headLen * std::cos(angle - spread), p2.y() - headLen * std::sin(angle - spread));
            const QPointF wing2(p2.x() - headLen * std::cos(angle + spread), p2.y() - headLen * std::sin(angle + spread));
            QPolygonF head;
            head << p2 << wing1 << wing2;
            painter.setBrush(strokeColor);
            painter.setPen(Qt::NoPen);
            painter.drawPolygon(head);
            drawBadge(p1, shape.badgeNumber, strokeColor, shape.note);
        } else if (shape.tool == DevAnnotationTool::Pin) {
            drawBadge(shape.points.first() * scale, shape.badgeNumber, strokeColor, shape.note);
        }
    }
}

void DevAnnotationOverlay::paintEvent(QPaintEvent* pEvent)
{
    Q_UNUSED(pEvent)
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    const uiDesign::ThemeTokens tokens = uiDesign::themeTokens();

    // Very subtle veil so the user immediately knows annotation capture mode is active
    QColor veil = tokens.page;
    veil.setAlphaF(tokens.darkPage ? 0.14 : 0.08);
    painter.fillRect(rect(), veil);

    // Subtle crisp frame around the active window edge
    painter.setPen(QPen(tokens.focus, 2.0));
    painter.setBrush(Qt::NoBrush);
    painter.drawRect(rect().adjusted(1, 1, -1, -1));

    // Live hovered Qt widget bounding outline + floating metadata HUD (rich multi-line inspector in Inspect/Ctrl+Hover)
    if (mHoverWidgetRect.isValid() && !mHoverWidgetSummary.isEmpty()) {
        QColor hoverFill = tokens.focus;
        hoverFill.setAlphaF(0.10);
        painter.setPen(QPen(tokens.focus, 1.5, Qt::DashLine));
        painter.setBrush(hoverFill);
        painter.drawRect(mHoverWidgetRect);

        QFont hudBoldFont = font();
        hudBoldFont.setPointSize(uiDesign::typeSize(uiDesign::TypeStep::Caption));
        hudBoldFont.setWeight(QFont::DemiBold);
        QFont hudDetailFont = font();
        hudDetailFont.setPointSize(uiDesign::typeSize(uiDesign::TypeStep::Caption));
        const QFontMetrics fmBold(hudBoldFont);
        const QFontMetrics fmDetail(hudDetailFont);

        const QStringList lines = mHoverHudLines.isEmpty() ? QStringList{mHoverWidgetSummary} : mHoverHudLines;
        int maxW = 0;
        for (qsizetype i = 0; i < lines.size(); ++i) {
            maxW = qMax(maxW, (i == 0 ? fmBold : fmDetail).horizontalAdvance(lines.at(i)));
        }
        const int lineH = qMax(fmBold.height(), fmDetail.height()) + 2;
        const int hudW = qMin(width() - 16, maxW + 16);
        const int hudH = static_cast<int>(lines.size()) * lineH + 10;
        int hudX = qBound(8, mHoverWidgetRect.left(), qMax(8, width() - hudW - 8));
        int hudY = mHoverWidgetRect.top() - hudH - 4;
        if (hudY < (mpToolbar ? mpToolbar->geometry().bottom() + 6 : 8)) {
            hudY = qMin(height() - hudH - 8, mHoverWidgetRect.bottom() + 4);
        }
        const QRect hudRect(hudX, hudY, hudW, hudH);
        painter.setPen(QPen(tokens.focus, 1.0));
        painter.setBrush(tokens.card);
        painter.drawRoundedRect(hudRect, uiDesign::scmRadiusChip, uiDesign::scmRadiusChip);
        const QColor primaryInk = uiDesign::readableOn(tokens.card, tokens.text, tokens.text, uiDesign::scmTextMinimumRatio);
        const QColor secondaryInk = uiDesign::readableOn(tokens.card, tokens.mutedText, tokens.text, uiDesign::scmTextMinimumRatio);
        int y = hudRect.top() + 5;
        for (qsizetype i = 0; i < lines.size(); ++i) {
            painter.setFont(i == 0 ? hudBoldFont : hudDetailFont);
            painter.setPen(i == 0 ? primaryInk : secondaryInk);
            painter.drawText(QRect(hudRect.left() + 8, y, hudRect.width() - 16, lineH), Qt::AlignVCenter | Qt::AlignLeft, lines.at(i));
            y += lineH;
        }
    }

    QList<DevAnnotationShape> all = mShapes;
    if (mDrawing) {
        all.append(mActiveShape);
    }
    paintShapes(painter, all, 1.0);
}

bool DevAnnotationOverlay::buildCapture(QImage& cleanImage, QImage& annotatedImage, QJsonArray& annotationsJson, QJsonObject& widgetsDump)
{
    commitInlineNote();
    if (!mpTargetWindow) {
        return false;
    }

    // Hide the overlay (and any floating dev pill) briefly to capture a pristine screenshot of the underlying window
    const bool wasVisible = isVisible();
    hide();
    QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
    const QPixmap cleanPix = grabWindowClean(mpTargetWindow);
    cleanImage = cleanPix.toImage().convertToFormat(QImage::Format_ARGB32);

    annotatedImage = cleanImage.copy();
    if (!annotatedImage.isNull() && !mShapes.isEmpty()) {
        QPainter compositor(&annotatedImage);
        paintShapes(compositor, mShapes, 1.0);
    }

    annotationsJson = QJsonArray();
    for (const DevAnnotationShape& shape : mShapes) {
        QJsonObject sObj;
        sObj[qsl("badgeNumber")] = shape.badgeNumber;
        sObj[qsl("tool")] = toolToString(shape.tool);
        sObj[qsl("colorSlot")] = shape.colorSlot;
        if (!shape.note.isEmpty()) {
            sObj[qsl("note")] = shape.note;
        }
        QJsonArray pts;
        for (const QPointF& p : shape.points) {
            pts.append(QJsonObject{{qsl("x"), qRound(p.x())}, {qsl("y"), qRound(p.y())}});
        }
        sObj[qsl("points")] = pts;
        if (!shape.widgetHit.isEmpty()) {
            sObj[qsl("widgetHit")] = shape.widgetHit;
        }
        annotationsJson.append(sObj);
    }

    widgetsDump = DevUiInspector::inspectWindowWidgets(mpTargetWindow, QString(), true, 8, this);
    widgetsDump[qsl("annotations")] = annotationsJson;

    if (wasVisible) {
        show();
    }
    return !cleanImage.isNull();
}

void DevAnnotationOverlay::finishAndCapture()
{
    QImage cleanImg;
    QImage annotatedImg;
    QJsonArray annotationsJson;
    QJsonObject widgetsDump;
    if (buildCapture(cleanImg, annotatedImg, annotationsJson, widgetsDump)) {
        QPointer<QWidget> target = mpTargetWindow;
        hide();
        emit captureCompleted(target, cleanImg, annotatedImg, annotationsJson, widgetsDump);
    }
    close();
}

// ============================================================================
// DevWidgetSpotlight
// ============================================================================

DevWidgetSpotlight::DevWidgetSpotlight(QWidget* pTargetWindow, const QRect& rectInWindow, const QString& label, const int durationMs)
: QWidget(pTargetWindow)
, mHighlightRect(rectInWindow)
, mLabel(label)
{
    setObjectName(qsl("devWidgetSpotlight"));
    setAttribute(Qt::WA_TransparentForMouseEvents, true);
    setAutoFillBackground(false);
    if (pTargetWindow) {
        setGeometry(pTargetWindow->rect());
    }
    raise();
    show();
    QTimer::singleShot(qMax(500, durationMs), this, &QObject::deleteLater);
}

void DevWidgetSpotlight::paintEvent(QPaintEvent* pEvent)
{
    Q_UNUSED(pEvent)
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    const uiDesign::ThemeTokens tokens = uiDesign::themeTokens();
    const QColor ring = uiDesign::stateColor(uiDesign::scmStateHue_warning, tokens.darkPage);
    QColor wash = ring;
    wash.setAlphaF(0.18);

    const QRect padded = mHighlightRect.adjusted(-3, -3, 3, 3);
    painter.setPen(QPen(ring, 3.0));
    painter.setBrush(wash);
    painter.drawRoundedRect(padded, uiDesign::scmRadiusInput, uiDesign::scmRadiusInput);

    if (!mLabel.isEmpty()) {
        QFont f = font();
        f.setPointSize(uiDesign::typeSize(uiDesign::TypeStep::Caption));
        f.setWeight(QFont::Bold);
        const QFontMetrics fm(f);
        const int w = fm.horizontalAdvance(mLabel) + 14;
        const int h = fm.height() + 8;
        const int x = qBound(6, padded.left(), qMax(6, width() - w - 6));
        const int y = padded.top() > h + 8 ? padded.top() - h - 4 : qMin(height() - h - 6, padded.bottom() + 4);
        const QRect badge(x, y, w, h);
        painter.setPen(QPen(ring, 1.5));
        painter.setBrush(tokens.card);
        painter.drawRoundedRect(badge, uiDesign::scmRadiusChip, uiDesign::scmRadiusChip);
        painter.setFont(f);
        painter.setPen(uiDesign::readableOn(tokens.card, tokens.text, tokens.text, uiDesign::scmTextMinimumRatio));
        painter.drawText(badge, Qt::AlignCenter, mLabel);
    }
}

// ============================================================================
// DevChatPanel
// ============================================================================

DevChatPanel::DevChatPanel(DevFeedbackStore* pStore, DevAiDispatcher* pDispatcher, QWidget* parent)
: QWidget(parent, Qt::Tool)
, mpStore(pStore)
, mpDispatcher(pDispatcher)
{
    setObjectName(qsl("devFeedbackChatPanel"));
    //: Window title for the integrated Dev Chat & UI Annotation panel
    setWindowTitle(tr("Mudlet Dev Chat & UI Annotations"));
    resize(480, 680);

    auto* pRoot = new QVBoxLayout(this);
    pRoot->setContentsMargins(12, 12, 12, 12);
    pRoot->setSpacing(10);

    // 0. Session Thread switcher bar (keeps multi-feature UI iterations isolated)
    auto* pThreadRow = new QHBoxLayout();
    pThreadRow->setContentsMargins(0, 0, 0, 0);
    pThreadRow->setSpacing(6);
    //: Label preceding the named session thread dropdown in Dev Chat
    auto* pThreadLbl = new QLabel(tr("Thread:"), this);
    pThreadRow->addWidget(pThreadLbl);
    mpThreadCombo = new QComboBox(this);
    mpThreadCombo->setObjectName(qsl("devChatThreadCombo"));
    mpThreadCombo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    //: Tooltip explaining session threads in Dev Chat
    mpThreadCombo->setToolTip(utils::richText(tr("Switch between named Dev Chat session threads to isolate UI tasks.")));
    connect(mpThreadCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](const int idx) {
        if (!mpStore || idx < 0) {
            return;
        }
        const QString thId = mpThreadCombo->itemData(idx).toString();
        if (!thId.isEmpty() && thId != mpStore->activeThreadId()) {
            mpStore->setActiveThreadId(thId);
        }
    });
    pThreadRow->addWidget(mpThreadCombo, 1);

    //: Button in Dev Chat to create a new named session thread
    mpNewThreadBtn = new QToolButton(this);
    mpNewThreadBtn->setObjectName(qsl("devChatNewThreadBtn"));
    mpNewThreadBtn->setProperty(scmProp_devChip, true);
    mpNewThreadBtn->setText(tr("+ New"));
    //: Tooltip for creating a new Dev Chat session thread
    mpNewThreadBtn->setToolTip(utils::richText(tr("Start a new named Dev Chat thread.")));
    connect(mpNewThreadBtn, &QToolButton::clicked, this, [this]() {
        if (!mpStore) {
            return;
        }
        bool ok = false;
        //: Prompt asking user for the name of a new Dev Chat session thread
        const QString title = QInputDialog::getText(this, tr("New Dev Chat Thread"), tr("Thread name (e.g. Toolbar Polish, Mapper UI):"), QLineEdit::Normal, QString(), &ok);
        if (ok) {
            mpStore->createThread(title);
        }
    });
    pThreadRow->addWidget(mpNewThreadBtn);

    //: Menu button in Dev Chat to rename or archive the active thread
    mpThreadMenuBtn = new QToolButton(this);
    mpThreadMenuBtn->setObjectName(qsl("devChatThreadMenuBtn"));
    mpThreadMenuBtn->setProperty(scmProp_devChip, true);
    mpThreadMenuBtn->setText(tr("Manage \u25be"));
    connect(mpThreadMenuBtn, &QToolButton::clicked, this, &DevChatPanel::showThreadMenu);
    pThreadRow->addWidget(mpThreadMenuBtn);
    pRoot->addLayout(pThreadRow);

    // 1. AI Assistant Provider & Auto-Connect card (uses installed local subscription CLIs)
    auto* pAiCard = new QFrame(this);
    pAiCard->setObjectName(qsl("devChatAiCard"));
    pAiCard->setProperty(scmProp_devCard, true);
    auto* pAiLayout = new QVBoxLayout(pAiCard);
    pAiLayout->setContentsMargins(10, 8, 10, 8);
    pAiLayout->setSpacing(6);

    auto* pAiTop = new QHBoxLayout();
    pAiTop->setContentsMargins(0, 0, 0, 0);
    pAiTop->setSpacing(6);
    //: Label preceding the dropdown that chooses which local AI harness (Antigravity, Claude, ChatGPT, or All) answers Dev Chat messages
    auto* pAiLbl = new QLabel(tr("AI:"), pAiCard);
    pAiTop->addWidget(pAiLbl);

    mpProviderCombo = new QComboBox(pAiCard);
    mpProviderCombo->setObjectName(qsl("devChatProviderCombo"));
    mpProviderCombo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    //: Tooltip for the AI provider selector dropdown in Dev Chat
    mpProviderCombo->setToolTip(utils::richText(
            tr("Choose which local AI CLI harness answers when you click Send, or choose All Providers to query all enabled harnesses in parallel using your existing subscriptions.")));
    connect(mpProviderCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](const int idx) {
        if (!mpDispatcher || idx < 0) {
            return;
        }
        const QString key = mpProviderCombo->itemData(idx).toString();
        if (!key.isEmpty()) {
            mpDispatcher->setSelectedProviderKey(key);
            refreshAiStatus();
            refreshMcpStatus();
        }
    });
    pAiTop->addWidget(mpProviderCombo, 1);

    //: Button in Dev Chat opening provider options (which providers join All, read-only vs edit mode, project folder, MCP linking)
    mpProviderOptionsBtn = new QToolButton(pAiCard);
    mpProviderOptionsBtn->setObjectName(qsl("devChatProviderOptionsBtn"));
    mpProviderOptionsBtn->setProperty(scmProp_devChip, true);
    mpProviderOptionsBtn->setText(tr("Options \u25be"));
    //: Tooltip for the Dev Chat AI provider options menu button
    mpProviderOptionsBtn->setToolTip(utils::richText(tr("Choose which providers are included in All, toggle edit mode, set project folder, reset sessions, or link MCP.")));
    connect(mpProviderOptionsBtn, &QToolButton::clicked, this, &DevChatPanel::showProviderOptionsMenu);
    pAiTop->addWidget(mpProviderOptionsBtn);

    //: Button in Dev Chat to cancel in-flight AI provider requests
    mpCancelAiBtn = new QPushButton(tr("Cancel"), pAiCard);
    mpCancelAiBtn->setObjectName(qsl("devChatCancelAiBtn"));
    mpCancelAiBtn->setAutoDefault(false);
    mpCancelAiBtn->hide();
    connect(mpCancelAiBtn, &QPushButton::clicked, this, &DevChatPanel::requestCancelAi);
    pAiTop->addWidget(mpCancelAiBtn);
    pAiLayout->addLayout(pAiTop);

    mpAiStatusLabel = new QLabel(pAiCard);
    mpAiStatusLabel->setObjectName(qsl("devChatAiStatus"));
    mpAiStatusLabel->setWordWrap(true);
    pAiLayout->addWidget(mpAiStatusLabel);
    pRoot->addWidget(pAiCard);

    // 2. Live MCP Server quick-control strip
    auto* pMcpCard = new QFrame(this);
    pMcpCard->setObjectName(qsl("devChatMcpCard"));
    pMcpCard->setProperty(scmProp_devCard, true);
    auto* pMcpLayout = new QVBoxLayout(pMcpCard);
    pMcpLayout->setContentsMargins(10, 8, 10, 8);
    pMcpLayout->setSpacing(6);

    auto* pMcpTop = new QHBoxLayout();
    pMcpTop->setContentsMargins(0, 0, 0, 0);
    pMcpTop->setSpacing(6);
    mpMcpStatusLabel = new QLabel(pMcpCard);
    mpMcpStatusLabel->setObjectName(qsl("devChatMcpStatus"));
    pMcpTop->addWidget(mpMcpStatusLabel, 1);

    mpMcpPortSpin = new QSpinBox(pMcpCard);
    mpMcpPortSpin->setObjectName(qsl("devChatMcpPortSpin"));
    mpMcpPortSpin->setRange(1024, 65535);
    mpMcpPortSpin->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
#ifdef INCLUDE_MCPSERVER
    mpMcpPortSpin->setValue(mudlet::self() ? mudlet::self()->mcpServerPort() : 11235);
#else
    mpMcpPortSpin->setValue(11235);
    mpMcpPortSpin->setEnabled(false);
#endif
    //: Tooltip for the TCP port spin box in Dev Chat's MCP server controls
    mpMcpPortSpin->setToolTip(utils::richText(tr("Localhost TCP port for Mudlet's MCP server (auto-steps if already in use).")));
    pMcpTop->addWidget(mpMcpPortSpin);

    //: Button in Dev Chat header to start or stop Mudlet's built-in MCP server
    mpMcpToggleBtn = new QPushButton(tr("Start MCP"), pMcpCard);
    mpMcpToggleBtn->setObjectName(qsl("devChatMcpToggle"));
    mpMcpToggleBtn->setAutoDefault(false);
    connect(mpMcpToggleBtn, &QPushButton::clicked, this, [this]() {
#ifdef INCLUDE_MCPSERVER
        const bool isRunning = mudlet::self() && !mudlet::self()->mcpEndpoint().isEmpty();
        const quint16 requestedPort = mpMcpPortSpin ? static_cast<quint16>(mpMcpPortSpin->value()) : static_cast<quint16>(11235);
        emit requestToggleMcpServer(!isRunning, requestedPort);
        refreshMcpStatus();
#endif
    });
    pMcpTop->addWidget(mpMcpToggleBtn);
    pMcpLayout->addLayout(pMcpTop);

    mpMcpClientStatusLabel = new QLabel(pMcpCard);
    mpMcpClientStatusLabel->setObjectName(qsl("devChatMcpClientStatus"));
    mpMcpClientStatusLabel->setWordWrap(true);
    pMcpLayout->addWidget(mpMcpClientStatusLabel);

    mpMcpNoticeLabel = new QLabel(pMcpCard);
    mpMcpNoticeLabel->setObjectName(qsl("devChatMcpNotice"));
    mpMcpNoticeLabel->setWordWrap(true);
    mpMcpNoticeLabel->hide();
    pMcpLayout->addWidget(mpMcpNoticeLabel);

    auto* pStatusTick = new QTimer(this);
    pStatusTick->setInterval(1000);
    connect(pStatusTick, &QTimer::timeout, this, [this, tickCount = 0]() mutable {
        if (!isVisible()) {
            return;
        }
        ++tickCount;
        if (mpDispatcher && mpDispatcher->busy()) {
            refreshAiStatus();
        }
        if (tickCount % 5 == 0) {
            refreshMcpStatus();
        }
    });
    pStatusTick->start();

    auto* pMcpBtns = new QHBoxLayout();
    pMcpBtns->setContentsMargins(0, 0, 0, 0);
    pMcpBtns->setSpacing(6);
    //: Button in Dev Chat to copy the live MCP HTTP endpoint URL
    mpCopyEndpointBtn = new QPushButton(tr("Copy URL"), pMcpCard);
    mpCopyEndpointBtn->setObjectName(qsl("devChatCopyEndpoint"));
    mpCopyEndpointBtn->setAutoDefault(false);
    connect(mpCopyEndpointBtn, &QPushButton::clicked, this, [this]() {
#ifdef INCLUDE_MCPSERVER
        if (mudlet::self() && !mudlet::self()->mcpEndpoint().isEmpty()) {
            QApplication::clipboard()->setText(mudlet::self()->mcpEndpoint());
            //: Confirmation shown in Dev Chat after copying the live MCP endpoint URL
            setMcpNotice(tr("Copied live MCP URL to clipboard."), false);
        }
#endif
    });
    pMcpBtns->addWidget(mpCopyEndpointBtn);

    //: Button in Dev Chat to copy the stdio `mudlet --mcp-bridge` command for MCP clients
    mpCopyBridgeBtn = new QPushButton(tr("Copy Bridge"), pMcpCard);
    mpCopyBridgeBtn->setObjectName(qsl("devChatCopyBridge"));
    mpCopyBridgeBtn->setAutoDefault(false);
    connect(mpCopyBridgeBtn, &QPushButton::clicked, this, [this]() {
#ifdef INCLUDE_MCPSERVER
        const QString bin = TMCPBridge::mudletBinaryPath();
        QApplication::clipboard()->setText(bin.isEmpty() ? qsl("mudlet --mcp-bridge") : qsl("\"%1\" --mcp-bridge").arg(bin));
        //: Confirmation shown in Dev Chat after copying the stdio MCP bridge command
        setMcpNotice(tr("Copied --mcp-bridge command to clipboard."), false);
#endif
    });
    pMcpBtns->addWidget(mpCopyBridgeBtn);

    //: Button in Dev Chat to open the persistent dev-feedback folder on disk
    mpOpenFolderBtn = new QPushButton(tr("Open Folder"), pMcpCard);
    mpOpenFolderBtn->setObjectName(qsl("devChatOpenFolder"));
    mpOpenFolderBtn->setAutoDefault(false);
    connect(mpOpenFolderBtn, &QPushButton::clicked, this, [this]() {
        if (mpStore) {
            QDir().mkpath(mpStore->baseDir());
            QDesktopServices::openUrl(QUrl::fromLocalFile(mpStore->baseDir()));
        }
    });
    pMcpBtns->addWidget(mpOpenFolderBtn);
    pMcpBtns->addStretch();
    pMcpLayout->addLayout(pMcpBtns);
    pRoot->addWidget(pMcpCard);

    // 2b. Workspace dirty-files & one-click Rebuild & Relaunch / Test / Commit / Revert bar
    mpBuildBar = new QFrame(this);
    mpBuildBar->setObjectName(qsl("devChatBuildBar"));
    mpBuildBar->setProperty(scmProp_devCard, true);
    auto* pBuildOuter = new QVBoxLayout(mpBuildBar);
    pBuildOuter->setContentsMargins(10, 6, 10, 8);
    pBuildOuter->setSpacing(6);

    auto* pBuildTop = new QHBoxLayout();
    pBuildTop->setContentsMargins(0, 0, 0, 0);
    pBuildTop->setSpacing(6);

    mpBuildStatusLabel = new QLabel(mpBuildBar);
    mpBuildStatusLabel->setObjectName(qsl("devChatBuildStatus"));
    mpBuildStatusLabel->setWordWrap(true);
    pBuildTop->addWidget(mpBuildStatusLabel, 1);

    //: Button in Dev Chat build bar to cancel an active local rebuild or test run
    mpBuildCancelBtn = new QPushButton(tr("Cancel"), mpBuildBar);
    mpBuildCancelBtn->setObjectName(qsl("devChatBuildCancelBtn"));
    mpBuildCancelBtn->setAutoDefault(false);
    mpBuildCancelBtn->hide();
    connect(mpBuildCancelBtn, &QPushButton::clicked, this, [this]() {
        if (rebuilding()) {
            cancelRebuild();
        }
        if (runningTests()) {
            cancelTests();
        }
    });
    pBuildTop->addWidget(mpBuildCancelBtn);
    pBuildOuter->addLayout(pBuildTop);

    auto* pBuildActions = new uiDesign::FlowLayout(nullptr, 6, 4);
    pBuildActions->setContentsMargins(0, 0, 0, 0);

    //: Button in Dev Chat build bar to rebuild Mudlet and relaunch into the updated binary/AppImage
    mpRebuildBtn = new QPushButton(tr("Rebuild && Relaunch"), mpBuildBar);
    mpRebuildBtn->setObjectName(qsl("devChatRebuildBtn"));
    mpRebuildBtn->setAutoDefault(false);
    connect(mpRebuildBtn, &QPushButton::clicked, this, &DevChatPanel::startRebuildAndRelaunch);
    pBuildActions->addWidget(mpRebuildBtn);

    //: Button in Dev Chat build bar to run targeted tests for the modified workspace files
    mpRunTestsBtn = new QPushButton(tr("Test"), mpBuildBar);
    mpRunTestsBtn->setObjectName(qsl("devChatRunTestsBtn"));
    mpRunTestsBtn->setAutoDefault(false);
    //: Tooltip for the one-click targeted test button in the Dev Chat workspace bar
    mpRunTestsBtn->setToolTip(utils::richText(tr("Run DesignColourLiteralTest, CMakeListsConsistencyTest, and targeted functional tests for your modified files.")));
    connect(mpRunTestsBtn, &QPushButton::clicked, this, &DevChatPanel::startTargetedTests);
    pBuildActions->addWidget(mpRunTestsBtn);

    //: Button in Dev Chat build bar to view uncommitted git diff in the workspace
    mpViewDiffBtn = new QPushButton(tr("View diff"), mpBuildBar);
    mpViewDiffBtn->setObjectName(qsl("devChatViewDiffBtn"));
    mpViewDiffBtn->setAutoDefault(false);
    connect(mpViewDiffBtn, &QPushButton::clicked, this, &DevChatPanel::showWorkspaceDiffDialog);
    pBuildActions->addWidget(mpViewDiffBtn);

    //: Button in Dev Chat build bar to stage and commit modified workspace files
    mpCommitBtn = new QPushButton(tr("Commit\u2026"), mpBuildBar);
    mpCommitBtn->setObjectName(qsl("devChatCommitBtn"));
    mpCommitBtn->setAutoDefault(false);
    //: Tooltip for the quick commit button in the Dev Chat workspace bar
    mpCommitBtn->setToolTip(utils::richText(tr("Stage and commit the modified files in your workspace.")));
    connect(mpCommitBtn, &QPushButton::clicked, this, &DevChatPanel::showCommitDialog);
    pBuildActions->addWidget(mpCommitBtn);

    //: Button in Dev Chat build bar to revert uncommitted changes after confirmation
    mpRevertBtn = new QPushButton(tr("Revert"), mpBuildBar);
    mpRevertBtn->setObjectName(qsl("devChatRevertBtn"));
    mpRevertBtn->setAutoDefault(false);
    //: Tooltip for the revert button in the Dev Chat workspace bar
    mpRevertBtn->setToolTip(utils::richText(tr("Discard uncommitted changes in the workspace (asks for confirmation first).")));
    connect(mpRevertBtn, &QPushButton::clicked, this, &DevChatPanel::showRevertConfirmDialog);
    pBuildActions->addWidget(mpRevertBtn);

    //: Button in Dev Chat build bar to inspect the full build or test output log
    mpBuildLogBtn = new QPushButton(tr("Build log"), mpBuildBar);
    mpBuildLogBtn->setObjectName(qsl("devChatBuildLogBtn"));
    mpBuildLogBtn->setAutoDefault(false);
    mpBuildLogBtn->hide();
    connect(mpBuildLogBtn, &QPushButton::clicked, this, [this]() {
        showBuildLogDialog(mLastLogIsTest);
    });
    pBuildActions->addWidget(mpBuildLogBtn);

    //: Button in Dev Chat build bar shown after a targeted test failure to ask the AI to fix it
    mpFixTestFailureBtn = new QPushButton(tr("Fix failure with AI"), mpBuildBar);
    mpFixTestFailureBtn->setObjectName(qsl("devChatFixTestFailureBtn"));
    mpFixTestFailureBtn->setAutoDefault(false);
    mpFixTestFailureBtn->hide();
    connect(mpFixTestFailureBtn, &QPushButton::clicked, this, [this]() {
        emit requestFixErrorWithAi(qsl("test"), mTestFullLog);
    });
    pBuildActions->addWidget(mpFixTestFailureBtn);

    pBuildOuter->addLayout(pBuildActions);
    mpBuildBar->hide();
    pRoot->addWidget(mpBuildBar);

    // 3. Target window selector + capture & filter toolbar
    auto* pTargetRow = new QHBoxLayout();
    pTargetRow->setContentsMargins(0, 0, 0, 0);
    pTargetRow->setSpacing(6);
    //: Label preceding the dropdown that chooses which open Mudlet window to annotate or capture
    auto* pTargetLbl = new QLabel(tr("Target:"), this);
    pTargetRow->addWidget(pTargetLbl);
    mpTargetWindowCombo = new QComboBox(this);
    mpTargetWindowCombo->setObjectName(qsl("devChatTargetWindowCombo"));
    pTargetRow->addWidget(mpTargetWindowCombo, 1);
    pRoot->addLayout(pTargetRow);

    auto* pActionRow = new QHBoxLayout();
    pActionRow->setContentsMargins(0, 0, 0, 0);
    pActionRow->setSpacing(6);
    //: Primary button in Dev Chat to start drawing annotations over the selected Mudlet window
    mpAnnotateBtn = new QPushButton(tr("Annotate Window"), this);
    mpAnnotateBtn->setObjectName(qsl("devChatAnnotateBtn"));
    mpAnnotateBtn->setProperty(uiDesign::scmProp_primaryButton, true);
    mpAnnotateBtn->setAutoDefault(false);
    //: Tooltip explaining shortcut for drawing on-app annotations
    mpAnnotateBtn->setToolTip(utils::richText(tr("Draw boxes, arrows, freehand strokes, or callout pins on the selected Mudlet window (Ctrl+Shift+A).")));
    connect(mpAnnotateBtn, &QPushButton::clicked, this, [this]() {
        emit requestAnnotateWindow(selectedTargetWindow());
    });
    pActionRow->addWidget(mpAnnotateBtn);

    //: Button in Dev Chat to snap a clean screenshot of the selected window
    mpSnapBtn = new QPushButton(tr("Snap"), this);
    mpSnapBtn->setObjectName(qsl("devChatSnapBtn"));
    mpSnapBtn->setAutoDefault(false);
    connect(mpSnapBtn, &QPushButton::clicked, this, [this]() {
        emit requestQuickScreenshot(selectedTargetWindow());
    });
    pActionRow->addWidget(mpSnapBtn);

    //: Button in Dev Chat to capture the target window in both Dark and Light appearances with an inline contrast check
    mpSnapPairBtn = new QPushButton(tr("Dark+Light"), this);
    mpSnapPairBtn->setObjectName(qsl("devChatSnapPairBtn"));
    mpSnapPairBtn->setAutoDefault(false);
    //: Tooltip explaining the Dark + Light pair capture button in Dev Chat
    mpSnapPairBtn->setToolTip(utils::richText(tr("Capture the target window in both Dark and Light themes side by side and run a quick WCAG contrast check.")));
    connect(mpSnapPairBtn, &QPushButton::clicked, this, [this]() {
        emit requestCaptureDarkLightPair(selectedTargetWindow());
    });
    pActionRow->addWidget(mpSnapPairBtn);

    pActionRow->addStretch();

    //: Toggle filter chip in Dev Chat to show only open (unresolved) feedback items
    mpOpenOnlyChip = new QToolButton(this);
    mpOpenOnlyChip->setObjectName(qsl("devChatOpenOnly"));
    mpOpenOnlyChip->setCheckable(true);
    mpOpenOnlyChip->setProperty(scmProp_devChip, true);
    mpOpenOnlyChip->setText(tr("Open only"));
    connect(mpOpenOnlyChip, &QToolButton::toggled, this, [this](const bool checked) {
        mFilterOpenOnly = checked;
        refreshMessages();
    });
    pActionRow->addWidget(mpOpenOnlyChip);

    //: Menu button in Dev Chat to clear resolved messages or clear the entire thread
    mpClearMenuBtn = new QToolButton(this);
    mpClearMenuBtn->setObjectName(qsl("devChatClearMenu"));
    mpClearMenuBtn->setProperty(scmProp_devChip, true);
    mpClearMenuBtn->setText(tr("Clear \u25be"));
    //: Tooltip for the Clear menu button in Dev Chat
    mpClearMenuBtn->setToolTip(utils::richText(tr("Clear resolved messages or clear all messages from Dev Chat.")));
    connect(mpClearMenuBtn, &QToolButton::clicked, this, &DevChatPanel::showClearMenu);
    pActionRow->addWidget(mpClearMenuBtn);
    pRoot->addLayout(pActionRow);

    // 3. Scrollable chat thread
    mpThreadScroll = new QScrollArea(this);
    mpThreadScroll->setObjectName(qsl("devChatThreadScroll"));
    mpThreadScroll->setWidgetResizable(true);
    mpThreadScroll->setFrameShape(QFrame::NoFrame);
    mpThreadScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    mpThreadContent = new QWidget(mpThreadScroll);
    mpThreadContent->setObjectName(qsl("devChatThreadContent"));
    mpThreadLayout = new QVBoxLayout(mpThreadContent);
    mpThreadLayout->setContentsMargins(0, 0, 4, 0);
    mpThreadLayout->setSpacing(8);
    mpThreadLayout->addStretch();
    mpThreadScroll->setWidget(mpThreadContent);
    pRoot->addWidget(mpThreadScroll, 1);

    // 4. Staged annotation attachment preview bar (hidden until user annotates or snaps)
    mpStagedBar = new QFrame(this);
    mpStagedBar->setObjectName(qsl("devChatStagedBar"));
    mpStagedBar->setProperty(scmProp_devCard, true);
    auto* pStagedLayout = new QHBoxLayout(mpStagedBar);
    pStagedLayout->setContentsMargins(8, 6, 8, 6);
    pStagedLayout->setSpacing(8);
    mpStagedThumb = new QLabel(mpStagedBar);
    mpStagedThumb->setObjectName(qsl("devChatStagedThumb"));
    mpStagedThumb->setFixedSize(72, 46);
    mpStagedThumb->setAlignment(Qt::AlignCenter);
    pStagedLayout->addWidget(mpStagedThumb);
    mpStagedSummary = new QLabel(mpStagedBar);
    mpStagedSummary->setObjectName(qsl("devChatStagedSummary"));
    mpStagedSummary->setWordWrap(true);
    pStagedLayout->addWidget(mpStagedSummary, 1);
    //: Button to discard a staged annotated screenshot before sending
    mpStagedClearBtn = new QToolButton(mpStagedBar);
    mpStagedClearBtn->setObjectName(qsl("devChatStagedClear"));
    mpStagedClearBtn->setProperty(scmProp_devChip, true);
    mpStagedClearBtn->setText(tr("Remove"));
    connect(mpStagedClearBtn, &QToolButton::clicked, this, &DevChatPanel::clearStagedCapture);
    pStagedLayout->addWidget(mpStagedClearBtn);
    mpStagedBar->hide();
    pRoot->addWidget(mpStagedBar);

    // 5. Composer
    auto* pCompRow = new QHBoxLayout();
    pCompRow->setContentsMargins(0, 0, 0, 0);
    pCompRow->setSpacing(6);
    mpComposer = new QPlainTextEdit(this);
    mpComposer->setObjectName(qsl("devChatComposer"));
    //: Placeholder inside the Dev Chat message input
    mpComposer->setPlaceholderText(tr("Describe what to refine or annotate a problem area above (Ctrl+Enter to send)..."));
    mpComposer->setMaximumHeight(86);
    mpComposer->installEventFilter(this);
    pCompRow->addWidget(mpComposer, 1);

    //: Button in Dev Chat to send a feedback message and staged annotation
    mpSendBtn = new QPushButton(tr("Send"), this);
    mpSendBtn->setObjectName(qsl("devChatSendBtn"));
    mpSendBtn->setAutoDefault(false);
    connect(mpSendBtn, &QPushButton::clicked, this, &DevChatPanel::sendStagedOrTextMessage);
    pCompRow->addWidget(mpSendBtn, 0, Qt::AlignBottom);
    pRoot->addLayout(pCompRow);

    if (mpStore) {
        connect(mpStore, &DevFeedbackStore::messagesChanged, this, &DevChatPanel::refreshMessages);
        connect(mpStore, &DevFeedbackStore::messagesChanged, this, &DevChatPanel::refreshThreads);
        connect(mpStore, &DevFeedbackStore::threadsChanged, this, &DevChatPanel::refreshThreads);
    }
    if (mpDispatcher) {
        connect(mpDispatcher, &DevAiDispatcher::providersChanged, this, &DevChatPanel::refreshAiProviders);
        connect(mpDispatcher, &DevAiDispatcher::dispatchStateChanged, this, &DevChatPanel::refreshAiStatus);
    }

    if (auto* pSettings = MudletApp::getQSettings()) {
        const QByteArray savedGeom = pSettings->value(QLatin1String(scmSettingsKey_chatGeom)).toByteArray();
        if (!savedGeom.isEmpty()) {
            restoreGeometry(savedGeom);
        }
    }

    restyle();
    refreshThreads();
    refreshAiProviders();
    refreshAiStatus();
    refreshMcpStatus();
    refreshMessages();
}

bool DevChatPanel::eventFilter(QObject* pWatched, QEvent* pEvent)
{
    if (pWatched == mpComposer && pEvent->type() == QEvent::KeyPress) {
        auto* pKey = static_cast<QKeyEvent*>(pEvent);
        if ((pKey->key() == Qt::Key_Return || pKey->key() == Qt::Key_Enter) && (pKey->modifiers() & Qt::ControlModifier)) {
            sendStagedOrTextMessage();
            return true;
        }
    }
    return QWidget::eventFilter(pWatched, pEvent);
}

void DevChatPanel::restyle()
{
    const uiDesign::ThemeTokens tokens = uiDesign::themeTokens();
    const QColor cardBodyInk = uiDesign::readableOn(tokens.card, tokens.text, tokens.text, uiDesign::scmTextMinimumRatio);
    const QColor cardMutedInk = uiDesign::readableOn(tokens.card, tokens.mutedText, tokens.text, uiDesign::scmTextMinimumRatio);
    const QColor assistBg = uiDesign::blend(tokens.card, tokens.accent, uiDesign::scmSoftWashStrength);
    const QColor assistInk = uiDesign::readableOn(assistBg, tokens.text, tokens.text, uiDesign::scmTextMinimumRatio);
    const QColor errorCardBg = uiDesign::blend(tokens.card, uiDesign::errorInk(tokens), uiDesign::scmSoftWashStrength);
    const QColor errorCardBorder = uiDesign::errorInk(tokens);
    const QColor errorCardInk = uiDesign::readableOn(errorCardBg, tokens.text, tokens.text, uiDesign::scmTextMinimumRatio);
    const QColor chipCheckedBg = uiDesign::blend(tokens.card, tokens.accent, uiDesign::scmSoftWashStrength);
    const QColor chipCheckedInk = uiDesign::readableOn(chipCheckedBg, tokens.accentText, tokens.text, uiDesign::scmTextMinimumRatio);
    const QColor mcpErrInk = uiDesign::readableOn(tokens.card, uiDesign::errorInk(tokens), tokens.text, uiDesign::scmTextMinimumRatio);
    const QColor deliverySavedInk = uiDesign::readableOn(tokens.card, uiDesign::stateColor(uiDesign::scmStateHue_warning, tokens.darkPage), tokens.text, uiDesign::scmTextMinimumRatio);
    const QColor deliverySeenInk = uiDesign::readableOn(tokens.card, uiDesign::stateColor(uiDesign::scmStateHue_ok, tokens.darkPage), tokens.text, uiDesign::scmTextMinimumRatio);
    const QColor deliveryRepliedInk = uiDesign::readableOn(tokens.card, uiDesign::stateColor(uiDesign::scmStateHue_update, tokens.darkPage), tokens.text, uiDesign::scmTextMinimumRatio);
    const QColor aiBusyInk = uiDesign::readableOn(tokens.card, uiDesign::stateColor(uiDesign::scmStateHue_ok, tokens.darkPage), tokens.text, uiDesign::scmTextMinimumRatio);
    const QColor badgeAgyInk = uiDesign::readableOn(assistBg, uiDesign::stateColor(uiDesign::scmStateHue_ok, tokens.darkPage), tokens.text, uiDesign::scmTextMinimumRatio);
    const QColor badgeClaudeInk = uiDesign::readableOn(assistBg, uiDesign::stateColor(uiDesign::scmStateHue_warning, tokens.darkPage), tokens.text, uiDesign::scmTextMinimumRatio);
    const QColor badgeChatGptInk = uiDesign::readableOn(assistBg, uiDesign::stateColor(uiDesign::scmStateHue_update, tokens.darkPage), tokens.text, uiDesign::scmTextMinimumRatio);
    const QColor badgeDefaultInk = uiDesign::readableOn(assistBg, tokens.accentText, tokens.text, uiDesign::scmTextMinimumRatio);
    const QColor badgeErrInk = uiDesign::readableOn(errorCardBg, uiDesign::errorInk(tokens), tokens.text, uiDesign::scmTextMinimumRatio);

    const QString captionPt = QString::number(uiDesign::typeSize(uiDesign::TypeStep::Caption));
    const QString panelRadius = QString::number(uiDesign::scmRadiusPanel);
    const QString chipRadius = QString::number(uiDesign::scmRadiusChip);

    const QString panelSheet = qsl("QWidget#devFeedbackChatPanel, QScrollArea#devChatThreadScroll, QWidget#devChatThreadContent { background-color: %1; color: %2; }"
                                   "QFrame[%3=\"true\"] { background-color: %4; border: 1px solid %5; border-radius: %6px; }"
                                   "QFrame[%7=\"true\"] { background-color: %8; border: 1px solid %9; border-radius: %6px; }"
                                   "QFrame[%10=\"true\"] { background-color: %11; border: 1px solid %12; border-radius: %6px; }"
                                   "QFrame[%3=\"true\"] QLabel { color: %13; background: transparent; }"
                                   "QFrame[%7=\"true\"] QLabel { color: %14; background: transparent; }"
                                   "QFrame[%10=\"true\"] QLabel { color: %15; background: transparent; }")
                                       .arg(tokens.page.name(),
                                            tokens.text.name(),
                                            QString::fromLatin1(scmProp_devCard),
                                            tokens.card.name(),
                                            tokens.border.name(),
                                            panelRadius,
                                            QString::fromLatin1(scmProp_devAssistant),
                                            assistBg.name(),
                                            tokens.accent.name(),
                                            QString::fromLatin1(scmProp_devErrorCard),
                                            errorCardBg.name(),
                                            errorCardBorder.name(),
                                            cardBodyInk.name(),
                                            assistInk.name(),
                                            errorCardInk.name());

    const QString statusSheet = qsl("QLabel#devChatMcpStatus { font-weight: 600; }"
                                    "QLabel#devChatAiStatus { font-size: %1pt; color: %2; }"
                                    "QLabel#devChatAiStatus[aiState=\"ready\"] { color: %3; font-weight: 600; }"
                                    "QLabel#devChatAiStatus[aiState=\"busy\"] { color: %4; font-weight: 600; }"
                                    "QLabel#devChatBuildStatus { font-size: %1pt; color: %6; font-weight: 600; }"
                                    "QLabel#devChatBuildStatus[buildState=\"building\"] { color: %4; font-weight: 600; }"
                                    "QLabel#devChatBuildStatus[buildState=\"ok\"] { color: %3; font-weight: 600; }"
                                    "QLabel#devChatBuildStatus[buildState=\"error\"] { color: %5; font-weight: 600; }"
                                    "QLabel#devChatMcpClientStatus { font-size: %1pt; color: %2; }"
                                    "QLabel#devChatMcpClientStatus[mcpClientLive=\"true\"] { color: %3; font-weight: 600; }"
                                    "QLabel#devChatMcpNotice { font-size: %1pt; color: %2; }"
                                    "QLabel#devChatMcpNotice[mcpError=\"true\"] { color: %5; font-weight: 600; }"
                                    "QLabel[devDelivery=\"saved\"] { font-size: %1pt; color: %6; font-weight: 600; }"
                                    "QLabel[devDelivery=\"dispatching\"] { font-size: %1pt; color: %4; font-weight: 600; }"
                                    "QLabel[devDelivery=\"seen\"] { font-size: %1pt; color: %7; font-weight: 600; }"
                                    "QLabel[devDelivery=\"replied\"] { font-size: %1pt; color: %3; font-weight: 600; }")
                                        .arg(captionPt, cardMutedInk.name(), deliveryRepliedInk.name(), aiBusyInk.name(), mcpErrInk.name(), deliverySavedInk.name(), deliverySeenInk.name());

    const QString badgeAndChipSheet = qsl("QLabel[devProviderBadge=\"antigravity\"] { font-size: %1pt; font-weight: 700; color: %2; }"
                                          "QLabel[devProviderBadge=\"claude\"] { font-size: %1pt; font-weight: 700; color: %3; }"
                                          "QLabel[devProviderBadge=\"chatgpt\"] { font-size: %1pt; font-weight: 700; color: %4; }"
                                          "QLabel[devProviderBadge=\"default\"] { font-size: %1pt; font-weight: 700; color: %5; }"
                                          "QLabel[devProviderBadge=\"error\"] { font-size: %1pt; font-weight: 700; color: %6; }"
                                          "QToolButton[%7=\"true\"] { background-color: %8; color: %9; border: 1px solid %10; border-radius: %11px; padding: 2px 8px; font-size: %1pt; }"
                                          "QToolButton[%7=\"true\"]:hover { background-color: %12; color: %13; }"
                                          "QToolButton[%7=\"true\"]:checked { background-color: %14; color: %15; border-color: %16; font-weight: 600; }")
                                              .arg(captionPt,
                                                   badgeAgyInk.name(),
                                                   badgeClaudeInk.name(),
                                                   badgeChatGptInk.name(),
                                                   badgeDefaultInk.name(),
                                                   badgeErrInk.name(),
                                                   QString::fromLatin1(scmProp_devChip),
                                                   tokens.card.name(),
                                                   cardMutedInk.name(),
                                                   tokens.border.name(),
                                                   chipRadius,
                                                   tokens.hoverSoft,
                                                   tokens.text.name(),
                                                   chipCheckedBg.name(),
                                                   chipCheckedInk.name(),
                                                   tokens.accent.name());

    setStyleSheet(uiDesign::inputStyleSheet(tokens, uiDesign::inputContentHeight(this)) + uiDesign::buttonStyleSheet(tokens, uiDesign::inputContentHeight(this))
                  + uiDesign::scrollBarStyleSheet(qsl("QScrollArea#devChatThreadScroll"), tokens, tokens.page) + panelSheet + statusSheet + badgeAndChipSheet);
    if (mpMcpPortSpin) {
        const QFontMetricsF spinFm(mpMcpPortSpin->font());
        const int portW = qMax(98, static_cast<int>(std::ceil(spinFm.horizontalAdvance(qsl("65535")))) + 46);
        mpMcpPortSpin->setMinimumWidth(portW);
        mpMcpPortSpin->setFixedWidth(portW);
    }
    uiDesign::letPopupsTakeTheFieldsCorner(this);
    uiDesign::keepClickFocusOffControls(this);
}

void DevChatPanel::refreshAiProviders()
{
    if (!mpProviderCombo) {
        return;
    }
    const QSignalBlocker blocker(mpProviderCombo);
    mpProviderCombo->clear();

    if (!mpDispatcher) {
        //: Provider dropdown item when no local AI CLI dispatcher is attached
        mpProviderCombo->addItem(tr("Inbox only (manual MCP)"), QString::fromLatin1(DevAiDispatcher::scmProviderKeyManual));
        refreshAiStatus();
        return;
    }

    const QList<DevAiProviderInfo> installed = mpDispatcher->installedProviders();
    const QList<DevAiProviderInfo> allActive = mpDispatcher->activeAllProviders();

    if (installed.size() >= 2) {
        QStringList activeNames;
        for (const DevAiProviderInfo& info : allActive) {
            activeNames.append(info.displayName);
        }
        const QString allLabel = activeNames.isEmpty()
                                         //: Provider dropdown option to query all enabled local AI providers (none currently checked)
                                         ? tr("All Providers (none enabled)")
                                         //: Provider dropdown option to query all enabled local AI providers in parallel; %1 is count, %2 is provider names
                                         : tr("All Providers (%1: %2)").arg(activeNames.size()).arg(activeNames.join(qsl(", ")));
        mpProviderCombo->addItem(allLabel, QString::fromLatin1(DevAiDispatcher::scmProviderKeyAll));
    }

    for (const DevAiProviderInfo& info : installed) {
        //: Individual local AI CLI provider entry in Dev Chat dropdown; %1 is display name, %2 is CLI binary name
        mpProviderCombo->addItem(tr("%1 (%2)").arg(info.displayName, info.binaryName), info.id);
    }

    //: Provider dropdown option to save feedback to chat.json without automatically invoking an AI CLI
    mpProviderCombo->addItem(tr("Inbox only (manual MCP)"), QString::fromLatin1(DevAiDispatcher::scmProviderKeyManual));

    const QString desired = mpDispatcher->selectedProviderKey();
    int matchIdx = mpProviderCombo->findData(desired);
    if (matchIdx < 0) {
        matchIdx = 0;
    }
    mpProviderCombo->setCurrentIndex(matchIdx);
    refreshAiStatus();
}

void DevChatPanel::refreshAiStatus()
{
    if (!mpAiStatusLabel) {
        return;
    }
    const bool busy = mpDispatcher && mpDispatcher->busy();
    if (mpCancelAiBtn) {
        mpCancelAiBtn->setVisible(busy);
    }
    if (!mpDispatcher) {
        mpAiStatusLabel->setProperty("aiState", qsl("idle"));
        uiDesign::repolish(mpAiStatusLabel);
        //: Status caption in Dev Chat when AI auto-dispatch is inactive
        mpAiStatusLabel->setText(tr("\u25cb Manual MCP inbox mode."));
        return;
    }

    if (busy) {
        const QStringList running = mpDispatcher->runningProviderNames();
        const QString detail = mpDispatcher->runningProgressDetail();
        const int done = mpDispatcher->activeBatchCompleted();
        const int total = qMax(done + static_cast<int>(running.size()), mpDispatcher->activeBatchTotal());
        const qint64 elapsed = mpDispatcher->activeBatchElapsedSecs();
        mpAiStatusLabel->setProperty("aiState", qsl("busy"));
        uiDesign::repolish(mpAiStatusLabel);
        const QString detailSuffix = detail.isEmpty() ? QString() : qsl(" \u00b7 %1").arg(detail);
        if (total > 1) {
            //: Live progress caption in Dev Chat while multiple AI providers are answering in parallel; %1 is running names, %2 done, %3 total, %4 elapsed seconds, %5 optional live activity
            mpAiStatusLabel->setText(tr("\u27f3 Waiting for %1\u2026 (%2/%3 replied \u00b7 %4s%5)").arg(running.join(qsl(", "))).arg(done).arg(total).arg(elapsed).arg(detailSuffix));
        } else {
            //: Live progress caption in Dev Chat while a single AI provider is answering; %1 is provider name, %2 elapsed seconds, %3 optional live activity
            mpAiStatusLabel->setText(tr("\u27f3 Waiting for %1\u2026 (%2s%3)").arg(running.join(qsl(", "))).arg(elapsed).arg(detailSuffix));
        }
        for (auto it = mLiveDeliveryLabels.cbegin(); it != mLiveDeliveryLabels.cend(); ++it) {
            if (!it.value()) {
                continue;
            }
            const QString liveLine = mpDispatcher->runningProgressForMessage(it.key());
            if (!liveLine.isEmpty()) {
                it.value()->setText(qsl("\u27f3 %1").arg(liveLine));
            }
        }
        return;
    }

    const QString selKey = selectedProviderKey();
    const QList<DevAiProviderInfo> installed = mpDispatcher->installedProviders();
    if (selKey == QLatin1String(DevAiDispatcher::scmProviderKeyManual)) {
        mpAiStatusLabel->setProperty("aiState", qsl("idle"));
        uiDesign::repolish(mpAiStatusLabel);
        if (installed.isEmpty()) {
            //: Caption in Dev Chat when no local AI CLI harnesses were found on PATH
            mpAiStatusLabel->setText(tr("\u25cb No local AI CLIs found (install agy, claude, codex, or gemini) \u2014 using manual MCP inbox."));
        } else {
            //: Caption in Dev Chat when user chose manual inbox mode despite installed CLIs
            mpAiStatusLabel->setText(tr("\u25cb Inbox only \u2014 pick a provider above to auto-connect using your local subscriptions."));
        }
        return;
    }

    mpAiStatusLabel->setProperty("aiState", qsl("ready"));
    uiDesign::repolish(mpAiStatusLabel);
    const QString modeStr = (mpDispatcher->allowCodeEdits() && selKey != QLatin1String(DevAiDispatcher::scmProviderKeyAll))
                                    //: Short mode tag in Dev Chat AI status when single-provider code edits are allowed
                                    ? tr("can edit")
                                    //: Short mode tag in Dev Chat AI status when providers run in read-only inspection mode
                                    : tr("read-only");
    if (selKey == QLatin1String(DevAiDispatcher::scmProviderKeyAll)) {
        const QList<DevAiProviderInfo> activeAll = mpDispatcher->activeAllProviders();
        QStringList names;
        for (const DevAiProviderInfo& info : activeAll) {
            names.append(info.displayName);
        }
        if (names.isEmpty()) {
            mpAiStatusLabel->setProperty("aiState", qsl("idle"));
            uiDesign::repolish(mpAiStatusLabel);
            //: Caption in Dev Chat when All Providers is selected but no provider is enabled in Options
            mpAiStatusLabel->setText(tr("\u25cb Enable at least one provider under Options \u25be."));
        } else {
            //: Status caption when Dev Chat is auto-connected in All Providers mode; %1 is comma-separated provider names
            mpAiStatusLabel->setText(tr("\u25cf Auto-connected (%1 \u00b7 parallel read-only via local subscriptions)").arg(names.join(qsl(", "))));
        }
    } else {
        const DevAiProviderInfo chosen = mpDispatcher->providerById(selKey);
        const QString effortTag = mpDispatcher->reasoningEffort() != DevAiEffort::Balanced ? qsl(" \u00b7 %1").arg(DevAiDispatcher::effortLabel(mpDispatcher->reasoningEffort()).toLower()) : QString();
        const QString repoTag = mpDispatcher->workspaceDirectory().isEmpty() ? QString() : qsl(" \u00b7 %1").arg(QFileInfo(mpDispatcher->workspaceDirectory()).fileName());
        //: Status caption when Dev Chat is auto-connected to a single local AI CLI harness; %1 is display name, %2 is CLI binary, %3 is mode, %4 is optional effort tag, %5 is optional repo tag
        mpAiStatusLabel->setText(tr("\u25cf Auto-connected: %1 (%2 \u00b7 %3%4%5)").arg(chosen.displayName, chosen.binaryName, modeStr, effortTag, repoTag));
    }
}

QString DevChatPanel::selectedProviderKey() const
{
    if (mpProviderCombo && mpProviderCombo->currentIndex() >= 0) {
        const QString data = mpProviderCombo->currentData().toString();
        if (!data.isEmpty()) {
            return data;
        }
    }
    return mpDispatcher ? mpDispatcher->selectedProviderKey() : QString::fromLatin1(DevAiDispatcher::scmProviderKeyManual);
}

void DevChatPanel::showProviderOptionsMenu()
{
    if (!mpDispatcher) {
        return;
    }
    const uiDesign::ThemeTokens tokens = uiDesign::themeTokens();
    QMenu menu(this);
    menu.setObjectName(qsl("devChatProviderOptionsMenu"));
    menu.setStyleSheet(uiDesign::menuStyleSheet(tokens));
    uiDesign::letPopupsTakeTheFieldsCorner(&menu);

    //: Section header in Dev Chat provider options menu listing harnesses included in All Providers mode
    QAction* pAllHeader = menu.addAction(tr("Include in \"All Providers\":"));
    pAllHeader->setEnabled(false);

    for (const DevAiProviderInfo& info : mpDispatcher->providers()) {
        if (info.available) {
            QAction* pToggle = menu.addAction(qsl("%1 (%2)").arg(info.displayName, info.binaryName));
            pToggle->setObjectName(qsl("devChatIncludeAll_%1").arg(info.id));
            pToggle->setCheckable(true);
            pToggle->setChecked(info.includedInAll);
            connect(pToggle, &QAction::toggled, this, [this, id = info.id](const bool checked) {
                if (mpDispatcher) {
                    mpDispatcher->setProviderIncludedInAll(id, checked);
                }
            });
        } else {
            //: Disabled item in Dev Chat provider options menu for a supported CLI harness not currently installed
            QAction* pMissing = menu.addAction(tr("%1 (%2) \u2014 not installed").arg(info.displayName, info.binaryName));
            pMissing->setEnabled(false);
        }
    }

    menu.addSeparator();

    //: Checkable option in Dev Chat to allow a single selected AI provider to edit files in the workspace
    QAction* pEditAct = menu.addAction(tr("Allow code edits (single provider only)"));
    pEditAct->setObjectName(qsl("devChatAllowEditsAction"));
    pEditAct->setCheckable(true);
    pEditAct->setChecked(mpDispatcher->allowCodeEdits());
    connect(pEditAct, &QAction::toggled, this, [this](const bool checked) {
        if (mpDispatcher) {
            mpDispatcher->setAllowCodeEdits(checked);
        }
    });

    //: Checkable option in Dev Chat to control whether the floating/docked Annotate & Dev Chat pill appears when Mudlet starts
    QAction* pPillStartupAct = menu.addAction(tr("Show Annotate / Dev Chat pill on startup"));
    pPillStartupAct->setObjectName(qsl("devChatShowPillOnStartupAction"));
    pPillStartupAct->setCheckable(true);
    pPillStartupAct->setChecked(DevFeedbackController::showLauncherPillOnStartup());
    connect(pPillStartupAct, &QAction::toggled, this, [this](const bool checked) {
        if (auto* pCtrl = DevFeedbackController::instance()) {
            pCtrl->setShowLauncherPillOnStartup(checked);
        } else if (auto* pSettings = MudletApp::getQSettings()) {
            pSettings->setValue(QLatin1String(scmSettingsKey_pillShowOnStartup), checked);
        }
        //: Notice in Dev Chat after toggling startup visibility of the Annotate / Dev Chat launcher pill
        setMcpNotice(checked ? tr("Annotate / Dev Chat pill will appear on startup.") : tr("Annotate / Dev Chat pill hidden on startup — use Ctrl+Shift+A, Ctrl+Shift+D, or Ctrl+K anytime."), false);
    });

    //: Submenu in Dev Chat provider options to choose Fast, Balanced, or Deep AI reasoning effort
    QMenu* pEffortMenu = menu.addMenu(tr("Reasoning effort: %1").arg(DevAiDispatcher::effortLabel(mpDispatcher->reasoningEffort())));
    pEffortMenu->setObjectName(qsl("devChatEffortSubmenu"));
    pEffortMenu->setStyleSheet(uiDesign::menuStyleSheet(tokens));
    auto* pEffortGroup = new QActionGroup(pEffortMenu);
    pEffortGroup->setExclusive(true);
    const struct
    {
        DevAiEffort effort;
        const char* objName;
        QString label;
    } effortChoices[] = {
            //: Fast reasoning effort option in Dev Chat Options menu
            {DevAiEffort::Fast, "devChatEffort_fast", tr("Fast (quick UI tweaks)")},
            //: Balanced default reasoning effort option in Dev Chat Options menu
            {DevAiEffort::Balanced, "devChatEffort_balanced", tr("Balanced (default)")},
            //: Deep reasoning effort option in Dev Chat Options menu
            {DevAiEffort::Deep, "devChatEffort_deep", tr("Deep (complex refactors)")},
    };
    for (const auto& choice : effortChoices) {
        QAction* pAct = pEffortMenu->addAction(choice.label);
        pAct->setObjectName(QString::fromLatin1(choice.objName));
        pAct->setCheckable(true);
        pAct->setChecked(mpDispatcher->reasoningEffort() == choice.effort);
        pEffortGroup->addAction(pAct);
        connect(pAct, &QAction::triggered, this, [this, eff = choice.effort]() {
            if (mpDispatcher) {
                mpDispatcher->setReasoningEffort(eff);
            }
        });
    }

    const QString wsLabel = mpDispatcher->workspaceDirectory().isEmpty()
                                    //: Label in Dev Chat options menu when no source workspace folder is set
                                    ? tr("Set project folder\u2026")
                                    //: Label in Dev Chat options menu showing current project folder name; %1 is folder basename
                                    : tr("Project folder: %1\u2026").arg(QFileInfo(mpDispatcher->workspaceDirectory()).fileName());
    QAction* pWsAct = menu.addAction(wsLabel);
    pWsAct->setObjectName(qsl("devChatSetWorkspaceAction"));
    connect(pWsAct, &QAction::triggered, this, [this]() {
        if (!mpDispatcher) {
            return;
        }
        const QString startDir = mpDispatcher->workspaceDirectory().isEmpty() ? QDir::homePath() : mpDispatcher->workspaceDirectory();
        //: Directory picker title for choosing the codebase folder passed to Dev Chat AI harnesses
        const QString picked = QFileDialog::getExistingDirectory(this, tr("Choose Project Folder for Dev Chat AI"), startDir);
        if (!picked.isEmpty()) {
            mpDispatcher->setWorkspaceDirectory(picked);
            refreshWorkspaceDirtyStatus();
        }
    });

    //: Action in Dev Chat options menu to rebuild Mudlet and relaunch into the fresh binary or AppImage
    QAction* pRebuildAct = menu.addAction(tr("Rebuild && Relaunch Mudlet"));
    pRebuildAct->setObjectName(qsl("devChatMenuRebuildAction"));
    pRebuildAct->setEnabled(!mpDispatcher->workspaceDirectory().isEmpty() && !rebuilding());
    connect(pRebuildAct, &QAction::triggered, this, &DevChatPanel::startRebuildAndRelaunch);

    //: Action in Dev Chat options menu to clear saved provider conversation IDs and start fresh threads
    QAction* pResetAct = menu.addAction(tr("Reset AI conversation sessions"));
    pResetAct->setObjectName(qsl("devChatResetSessionsAction"));
    connect(pResetAct, &QAction::triggered, this, [this]() {
        if (mpDispatcher) {
            mpDispatcher->resetSessions();
            //: Confirmation shown in Dev Chat after resetting AI session IDs
            setMcpNotice(tr("Cleared AI session memory \u2014 next message starts fresh threads."), false);
        }
    });

    //: Action in Dev Chat options menu to re-scan PATH for newly installed AI CLI harnesses
    QAction* pRescanAct = menu.addAction(tr("Rescan installed AI CLIs"));
    pRescanAct->setObjectName(qsl("devChatRescanProvidersAction"));
    connect(pRescanAct, &QAction::triggered, this, [this]() {
        if (mpDispatcher) {
            mpDispatcher->discoverProviders();
        }
    });

#ifdef INCLUDE_MCPSERVER
    menu.addSeparator();
    const bool agyLinked = DevAiDispatcher::antigravityMcpRegistered();
    //: Action in Dev Chat options menu to write Mudlet's --mcp-bridge entry into Antigravity's mcp_config.json
    QAction* pLinkAgy = menu.addAction(agyLinked ? tr("\u2713 Refresh Mudlet MCP in Antigravity (agy)") : tr("Link Mudlet MCP to Antigravity (agy)"));
    pLinkAgy->setObjectName(qsl("devChatLinkAntigravityMcp"));
    connect(pLinkAgy, &QAction::triggered, this, &DevChatPanel::requestConnectAntigravityMcp);

    const bool codexLinked = TMCPBridge::codexRegistered();
    //: Action in Dev Chat options menu to write Mudlet's --mcp-bridge entry into Codex's config.toml
    QAction* pLinkCodex = menu.addAction(codexLinked ? tr("\u2713 Refresh Mudlet MCP in Codex") : tr("Link Mudlet MCP to ChatGPT / Codex"));
    pLinkCodex->setObjectName(qsl("devChatLinkCodexMcp"));
    connect(pLinkCodex, &QAction::triggered, this, [this]() {
        const auto outcome = TMCPBridge::connectCodex();
        if (outcome == TMCPBridge::ConnectOutcome::Written) {
            //: Confirmation in Dev Chat after registering Mudlet's MCP bridge with Codex
            setMcpNotice(tr("Linked Mudlet MCP bridge into ~/.codex/config.toml."), false);
        } else {
            //: Error in Dev Chat when registering Mudlet's MCP bridge with Codex failed
            setMcpNotice(tr("Could not link Mudlet MCP into Codex config (check ~/.codex/config.toml)."), true);
        }
    });

    const bool claudeDeskLinked = TMCPBridge::claudeDesktopRegistered();
    //: Action in Dev Chat options menu to write Mudlet's --mcp-bridge entry into Claude Desktop config
    QAction* pLinkClaudeDesk = menu.addAction(claudeDeskLinked ? tr("\u2713 Refresh Mudlet MCP in Claude Desktop") : tr("Link Mudlet MCP to Claude Desktop"));
    pLinkClaudeDesk->setObjectName(qsl("devChatLinkClaudeDesktopMcp"));
    connect(pLinkClaudeDesk, &QAction::triggered, this, [this]() {
        const auto outcome = TMCPBridge::connectClaudeDesktop();
        if (outcome == TMCPBridge::ConnectOutcome::Written) {
            //: Confirmation in Dev Chat after registering Mudlet's MCP bridge with Claude Desktop
            setMcpNotice(tr("Linked Mudlet MCP bridge into Claude Desktop."), false);
        } else {
            //: Error in Dev Chat when registering Mudlet's MCP bridge with Claude Desktop failed
            setMcpNotice(tr("Claude Desktop config folder not found or unreadable."), true);
        }
    });
#endif

    const QPoint popupPos = mpProviderOptionsBtn ? mpProviderOptionsBtn->mapToGlobal(QPoint(0, mpProviderOptionsBtn->height())) : QCursor::pos();
    menu.exec(popupPos);
}

void DevChatPanel::showClearMenu()
{
    if (!mpStore) {
        return;
    }
    const uiDesign::ThemeTokens tokens = uiDesign::themeTokens();
    QMenu menu(this);
    menu.setObjectName(qsl("devChatClearMenuPopup"));
    menu.setStyleSheet(uiDesign::menuStyleSheet(tokens));
    uiDesign::letPopupsTakeTheFieldsCorner(&menu);

    const QList<DevFeedbackMessage> allMsgs = mpStore->messages();
    const bool hasAny = !allMsgs.isEmpty();
    bool hasResolved = false;
    for (const DevFeedbackMessage& msg : allMsgs) {
        if (msg.status == qsl("resolved")) {
            hasResolved = true;
            break;
        }
    }

    //: Menu action in Dev Chat to remove only messages marked as resolved
    QAction* pClearResolvedAct = menu.addAction(tr("Clear resolved"));
    pClearResolvedAct->setObjectName(qsl("devChatClearResolvedAction"));
    pClearResolvedAct->setEnabled(hasResolved);
    connect(pClearResolvedAct, &QAction::triggered, this, [this]() {
        if (mpStore) {
            mpStore->clearResolved();
        }
    });

    //: Menu action in Dev Chat to remove all messages (including open/unresolved ones)
    QAction* pClearAllAct = menu.addAction(tr("Clear all messages\u2026"));
    pClearAllAct->setObjectName(qsl("devChatClearAllAction"));
    pClearAllAct->setEnabled(hasAny);
    connect(pClearAllAct, &QAction::triggered, this, [this]() {
        if (!mpStore || mpStore->messages().isEmpty()) {
            return;
        }
        //: Confirmation dialog title before clearing every message in Dev Chat
        const QString title = tr("Clear all Dev Chat messages?");
        //: Confirmation dialog body before clearing every message in Dev Chat
        const QString body = tr("This will remove all open and resolved messages from the Dev Chat thread.");
        if (QMessageBox::question(this, title, body, QMessageBox::Yes | QMessageBox::No, QMessageBox::No) == QMessageBox::Yes) {
            mpStore->clearAll();
        }
    });

    const QPoint popupPos = mpClearMenuBtn ? mpClearMenuBtn->mapToGlobal(QPoint(0, mpClearMenuBtn->height())) : QCursor::pos();
    menu.exec(popupPos);
}

QString DevChatPanel::markdownToRichHtml(const QString& markdown)
{
    if (markdown.trimmed().isEmpty()) {
        return {};
    }
    QTextDocument doc;
    doc.setMarkdown(markdown, QTextDocument::MarkdownDialectGitHub);
    const QString fullHtml = doc.toHtml();

    QString inner = fullHtml;
    static const QRegularExpression bodyOpenRe(qsl("<body[^>]*>"), QRegularExpression::CaseInsensitiveOption);
    const QRegularExpressionMatch openMatch = bodyOpenRe.match(fullHtml);
    const qsizetype closeIdx = fullHtml.lastIndexOf(qsl("</body>"), -1, Qt::CaseInsensitive);
    if (openMatch.hasMatch() && closeIdx > openMatch.capturedEnd()) {
        inner = fullHtml.mid(openMatch.capturedEnd(), closeIdx - openMatch.capturedEnd()).trimmed();
    }

    const uiDesign::ThemeTokens tokens = uiDesign::themeTokens();
    const QColor assistBg = uiDesign::blend(tokens.card, tokens.accent, uiDesign::scmSoftWashStrength);
    const QColor linkInk = uiDesign::readableOn(assistBg, tokens.accentText, tokens.text, uiDesign::scmTextMinimumRatio);
    const QColor codeBg = uiDesign::blend(tokens.page, tokens.card, 0.45);
    const QColor codeInk = uiDesign::readableOn(codeBg, tokens.text, tokens.text, uiDesign::scmTextMinimumRatio);

    // Strip hardcoded default foreground attributes emitted by QTextDocument so the label theme ink wins.
    static const QRegularExpression colorAttrRe(qsl("color:#[0-9a-fA-F]{3,8};?"));
    inner.remove(colorAttrRe);

    return qsl("<style>"
               "a { color: %1; text-decoration: underline; }"
               "code { background-color: %2; color: %3; font-family: monospace; }"
               "pre { background-color: %2; color: %3; border: 1px solid %4; padding: 6px; font-family: monospace; white-space: pre-wrap; }"
               "p { margin-top: 2px; margin-bottom: 4px; }"
               "ul, ol { margin-top: 2px; margin-bottom: 4px; margin-left: 14px; }"
               "li { margin-bottom: 2px; }"
               "</style>%5")
            .arg(linkInk.name(), codeBg.name(), codeInk.name(), tokens.border.name(), inner);
}

void DevChatPanel::refreshWorkspaceDirtyStatus(const bool force)
{
    if (!mpDispatcher || mpDispatcher->workspaceDirectory().isEmpty() || (!force && isHeadlessTestPlatform())) {
        return;
    }
    const QString wsDir = mpDispatcher->workspaceDirectory();
    if (!QFileInfo(wsDir).isDir()) {
        return;
    }
    if (mpGitStatusProc && mpGitStatusProc->state() != QProcess::NotRunning && !force) {
        return;
    }
    const QString gitBin = DevAiDispatcher::findHarnessExecutable(qsl("git"));
    if (gitBin.isEmpty()) {
        return;
    }

    auto* pProc = new QProcess(this);
    mpGitStatusProc = pProc;
    pProc->setWorkingDirectory(wsDir);
    pProc->setProcessEnvironment(DevAiDispatcher::sanitizedHostEnvironment(QProcessEnvironment::systemEnvironment()));
    connect(pProc, &QProcess::finished, this, [this, pProc](const int exitCode, const QProcess::ExitStatus exitStatus) {
        const QByteArray stdoutBytes = pProc->readAllStandardOutput();
        pProc->deleteLater();
        if (mpGitStatusProc != pProc) {
            return;
        }
        mpGitStatusProc = nullptr;
        if (exitStatus == QProcess::NormalExit && exitCode == 0) {
            mDirtyStatus = DevAiDispatcher::parseGitPorcelain(stdoutBytes);
        } else {
            mDirtyStatus = DevWorkspaceDirtyStatus{};
        }
        updateBuildBarUi();
    });
    connect(pProc, &QProcess::errorOccurred, this, [this, pProc]() {
        if (mpGitStatusProc == pProc) {
            mpGitStatusProc = nullptr;
        }
        pProc->deleteLater();
    });
    // --no-optional-locks avoids creating .git/index.lock so background refreshes never race with revert/commit.
    pProc->start(gitBin, {qsl("--no-optional-locks"), qsl("status"), qsl("--porcelain")});
}

void DevChatPanel::setWorkspaceDirtyStatusForTesting(const DevWorkspaceDirtyStatus& status)
{
    mDirtyStatus = status;
    if (status.modifiedFiles.isEmpty()) {
        mLastBuildFailed = false;
        mLastTestOutcome = 0;
        mBuildFullLog.clear();
        mTestFullLog.clear();
        mLastTestSummary.clear();
    }
    updateBuildBarUi();
}

void DevChatPanel::setBuildFailureForTesting(const QString& fullLog)
{
    mBuildFullLog = fullLog;
    mLastBuildFailed = !fullLog.isEmpty();
    mLastLogIsTest = false;
    updateBuildBarUi();
}

void DevChatPanel::setTestCommandOverrideForTesting(const QString& shellCommand)
{
    mTestCommandOverride = shellCommand;
}

bool DevChatPanel::rebuilding() const
{
    return mpBuildProc && mpBuildProc->state() != QProcess::NotRunning;
}

bool DevChatPanel::runningTests() const
{
    return mpTestProc && mpTestProc->state() != QProcess::NotRunning;
}

bool DevChatPanel::gitActionRunning() const
{
    return mpGitActionProc && mpGitActionProc->state() != QProcess::NotRunning;
}

void DevChatPanel::updateBuildBarUi()
{
    if (!mpBuildBar || !mpBuildStatusLabel) {
        return;
    }
    const bool activeBuild = rebuilding();
    const bool activeTest = runningTests();
    const bool activeGit = gitActionRunning();
    const bool activeAny = activeBuild || activeTest || activeGit;
    const bool hasChanges = !mDirtyStatus.modifiedFiles.isEmpty();
    const bool hasFailureLog = (mLastBuildFailed && !mBuildFullLog.isEmpty()) || (mLastTestOutcome < 0 && !mTestFullLog.isEmpty());
    const bool showBar = activeAny || hasChanges || mLastBuildFailed || mLastTestOutcome != 0;
    if (!showBar) {
        mpBuildBar->hide();
        return;
    }

    mpBuildBar->show();
    if (mpBuildCancelBtn) {
        mpBuildCancelBtn->setVisible(activeBuild || activeTest);
    }
    if (mpRebuildBtn) {
        mpRebuildBtn->setVisible(!activeAny && (hasChanges || mLastBuildFailed));
        mpRebuildBtn->setProperty(uiDesign::scmProp_primaryButton, mDirtyStatus.hasCompiledSourceChanges && !mLastBuildFailed && mLastTestOutcome >= 0);
        uiDesign::repolish(mpRebuildBtn);
    }
    if (mpRunTestsBtn) {
        mpRunTestsBtn->setVisible(!activeAny && (hasChanges || mLastTestOutcome != 0));
    }
    if (mpViewDiffBtn) {
        mpViewDiffBtn->setVisible(!activeAny && hasChanges);
    }
    if (mpCommitBtn) {
        mpCommitBtn->setVisible(!activeAny && hasChanges);
    }
    if (mpRevertBtn) {
        mpRevertBtn->setVisible(!activeAny && hasChanges);
    }
    if (mpBuildLogBtn) {
        const bool showLog = !activeAny && (hasFailureLog || (mLastTestOutcome > 0 && !mTestFullLog.isEmpty()));
        mpBuildLogBtn->setVisible(showLog);
        //: Button label in Dev Chat workspace bar to open the full test or build log dialog
        mpBuildLogBtn->setText(mLastLogIsTest ? tr("View log") : tr("Build log"));
    }
    if (mpFixTestFailureBtn) {
        mpFixTestFailureBtn->setVisible(!activeAny && mLastTestOutcome < 0 && !mTestFullLog.isEmpty());
    }

    if (activeBuild) {
        mpBuildStatusLabel->setProperty("buildState", qsl("building"));
        uiDesign::repolish(mpBuildStatusLabel);
        const QString step = mBuildProgressLine.isEmpty()
                                     //: Status label in Dev Chat build bar right after starting a local rebuild
                                     ? tr("Building Mudlet\u2026")
                                     : truncatedText(mBuildProgressLine, 64);
        //: Live status text in Dev Chat build bar while compiling or repacking Mudlet; %1 is current step text
        mpBuildStatusLabel->setText(tr("\u27f3 %1").arg(step));
        return;
    }

    if (activeTest) {
        mpBuildStatusLabel->setProperty("buildState", qsl("building"));
        uiDesign::repolish(mpBuildStatusLabel);
        const QString step = mTestProgressLine.isEmpty()
                                     //: Status label in Dev Chat build bar right after starting targeted tests
                                     ? tr("Running targeted tests\u2026")
                                     : truncatedText(mTestProgressLine, 64);
        //: Live status text in Dev Chat build bar while running targeted tests; %1 is current test progress line
        mpBuildStatusLabel->setText(tr("\u27f3 %1").arg(step));
        return;
    }

    if (activeGit) {
        mpBuildStatusLabel->setProperty("buildState", qsl("building"));
        uiDesign::repolish(mpBuildStatusLabel);
        //: Live status text in Dev Chat build bar while git revert or git commit is running; %1 is action description
        mpBuildStatusLabel->setText(tr("\u27f3 %1").arg(mGitActionProgress.isEmpty() ? tr("Running git command\u2026") : mGitActionProgress));
        return;
    }

    if (mLastBuildFailed && !mLastLogIsTest) {
        mpBuildStatusLabel->setProperty("buildState", qsl("error"));
        uiDesign::repolish(mpBuildStatusLabel);
        //: Status text in Dev Chat build bar when the most recent Mudlet rebuild failed
        mpBuildStatusLabel->setText(tr("\u2715 Rebuild failed \u2014 inspect Build log or send error to AI"));
        return;
    }

    if (mLastTestOutcome < 0) {
        mpBuildStatusLabel->setProperty("buildState", qsl("error"));
        uiDesign::repolish(mpBuildStatusLabel);
        const QString detail = mLastTestSummary.isEmpty()
                                       //: Fallback test failure status in Dev Chat workspace bar
                                       ? tr("Targeted tests failed \u2014 view log or fix with AI")
                                       : mLastTestSummary;
        mpBuildStatusLabel->setText(qsl("\u2715 %1").arg(detail));
        return;
    }

    if (mLastTestOutcome > 0 && !mLastTestSummary.isEmpty()) {
        mpBuildStatusLabel->setProperty("buildState", qsl("ok"));
        uiDesign::repolish(mpBuildStatusLabel);
        mpBuildStatusLabel->setText(qsl("\u2713 %1").arg(mLastTestSummary));
        return;
    }

    mpBuildStatusLabel->setProperty("buildState", qsl("dirty"));
    uiDesign::repolish(mpBuildStatusLabel);
    QStringList shortNames;
    for (int i = 0; i < mDirtyStatus.modifiedFiles.size() && i < 2; ++i) {
        shortNames.append(QFileInfo(mDirtyStatus.modifiedFiles.at(i)).fileName());
    }
    if (mDirtyStatus.modifiedFiles.size() > 2) {
        //: Overflow suffix when more than 2 files are modified in the Dev Chat workspace bar; %1 is remaining count
        shortNames.append(tr("+%1 more").arg(mDirtyStatus.modifiedFiles.size() - 2));
    }
    const QString filePreview = shortNames.join(qsl(", "));
    if (mDirtyStatus.hasCompiledSourceChanges) {
        //: Status text in Dev Chat build bar when C++ or resource files have uncommitted edits; %1 is count, %2 is file summary
        mpBuildStatusLabel->setText(tr("\u25cf %n file(s) changed (%1) \u2014 rebuild to apply in app", "", mDirtyStatus.modifiedFiles.size()).arg(filePreview));
    } else {
        //: Status text in Dev Chat build bar when non-compiled files have uncommitted edits; %1 is file summary
        mpBuildStatusLabel->setText(tr("\u25cf %n file(s) changed (%1)", "", mDirtyStatus.modifiedFiles.size()).arg(filePreview));
    }
}

void DevChatPanel::showBuildLogDialog(const bool forTestLog)
{
    const QString rawLog = forTestLog ? (!mTestFullLog.isEmpty() ? mTestFullLog : mBuildFullLog) : (!mBuildFullLog.isEmpty() ? mBuildFullLog : mTestFullLog);
    const QString cleanLog = stripAnsiSequences(rawLog);
    const QString kind = forTestLog ? qsl("test") : qsl("build");

    auto* pDlg = new QDialog(this);
    pDlg->setObjectName(qsl("devChatBuildLogDialog"));
    pDlg->setAttribute(Qt::WA_DeleteOnClose, true);
    //: Window title for the build or test output log dialog in Dev Chat
    pDlg->setWindowTitle(forTestLog ? tr("Targeted Test Log") : tr("Mudlet Build Log"));
    pDlg->resize(840, 560);

    const uiDesign::ThemeTokens tokens = uiDesign::themeTokens();
    pDlg->setStyleSheet(uiDesign::inputStyleSheet(tokens, uiDesign::inputContentHeight(pDlg)) + uiDesign::buttonStyleSheet(tokens, uiDesign::inputContentHeight(pDlg)));

    auto* pLayout = new QVBoxLayout(pDlg);
    auto* pView = new QPlainTextEdit(pDlg);
    pView->setObjectName(qsl("devChatBuildLogText"));
    pView->setReadOnly(true);
    pView->setLineWrapMode(QPlainTextEdit::NoWrap);
    pView->setFont(uiDesign::fixedPitchFont(pView->font()));
    //: Fallback text when build or test log is empty
    pView->setPlainText(cleanLog.trimmed().isEmpty() ? tr("(No log output recorded yet)") : cleanLog);
    if (auto* pBar = pView->verticalScrollBar()) {
        pBar->setValue(pBar->maximum());
    }
    pLayout->addWidget(pView, 1);

    auto* pBtns = new QHBoxLayout();
    //: Button in the Dev Chat build/test log dialog to copy the full log to clipboard
    auto* pCopyBtn = new QPushButton(tr("Copy log"), pDlg);
    pCopyBtn->setObjectName(qsl("devChatCopyBuildLogBtn"));
    connect(pCopyBtn, &QPushButton::clicked, pDlg, [this, cleanLog]() {
        QApplication::clipboard()->setText(cleanLog);
        //: Confirmation shown in Dev Chat after copying the build or test log to clipboard
        setMcpNotice(tr("Copied log output to clipboard."), false);
    });
    pBtns->addWidget(pCopyBtn);

    //: Primary button in the Dev Chat build/test log dialog to dispatch the failure log to the AI in edit mode
    auto* pSendAiBtn = new QPushButton(forTestLog ? tr("Fix failure with AI") : tr("Send error to AI"), pDlg);
    pSendAiBtn->setObjectName(qsl("devChatSendBuildErrorBtn"));
    pSendAiBtn->setProperty(uiDesign::scmProp_primaryButton, true);
    pSendAiBtn->setEnabled(!cleanLog.trimmed().isEmpty());
    connect(pSendAiBtn, &QPushButton::clicked, pDlg, [this, pDlg, kind, cleanLog]() {
        emit requestFixErrorWithAi(kind, cleanLog);
        pDlg->accept();
    });
    pBtns->addWidget(pSendAiBtn);
    pBtns->addStretch();

    //: Close button in the Dev Chat build/test log dialog
    auto* pCloseBtn = new QPushButton(tr("Close"), pDlg);
    connect(pCloseBtn, &QPushButton::clicked, pDlg, &QDialog::accept);
    pBtns->addWidget(pCloseBtn);
    pLayout->addLayout(pBtns);

    uiDesign::keepClickFocusOffControls(pDlg);
    pDlg->show();
}

void DevChatPanel::showRevertConfirmDialog()
{
    if (gitActionRunning() || rebuilding() || runningTests() || mDirtyStatus.modifiedFiles.isEmpty()) {
        return;
    }
    auto* pDlg = new QDialog(this);
    pDlg->setObjectName(qsl("devChatRevertDialog"));
    pDlg->setAttribute(Qt::WA_DeleteOnClose, true);
    //: Window title for the Dev Chat workspace revert confirmation dialog
    pDlg->setWindowTitle(tr("Revert uncommitted changes?"));
    pDlg->resize(520, 320);

    const uiDesign::ThemeTokens tokens = uiDesign::themeTokens();
    pDlg->setStyleSheet(uiDesign::inputStyleSheet(tokens, uiDesign::inputContentHeight(pDlg)) + uiDesign::buttonStyleSheet(tokens, uiDesign::inputContentHeight(pDlg))
                        + uiDesign::choiceStyleSheet(tokens));

    auto* pLayout = new QVBoxLayout(pDlg);
    pLayout->setSpacing(8);
    //: Explanation label inside the Dev Chat revert confirmation dialog; %n is the count of changed files
    auto* pInfo = new QLabel(tr("This will discard all unstaged modifications across %n file(s) using `git checkout -- .`:", "", mDirtyStatus.modifiedFiles.size()), pDlg);
    pInfo->setWordWrap(true);
    pLayout->addWidget(pInfo);

    auto* pFiles = new QPlainTextEdit(pDlg);
    pFiles->setObjectName(qsl("devChatRevertFilesList"));
    pFiles->setReadOnly(true);
    pFiles->setFont(uiDesign::fixedPitchFont(pFiles->font()));
    pFiles->setPlainText(mDirtyStatus.modifiedFiles.join(QLatin1Char('\n')));
    pLayout->addWidget(pFiles, 1);

    QCheckBox* pCleanUntracked = nullptr;
    if (!mDirtyStatus.untrackedFiles.isEmpty()) {
        //: Optional checkbox in the Dev Chat revert dialog to also delete untracked files with git clean -fd
        pCleanUntracked = new QCheckBox(tr("Also delete %n untracked file(s) (git clean -fd)", "", mDirtyStatus.untrackedFiles.size()), pDlg);
        pCleanUntracked->setObjectName(qsl("devChatRevertUntrackedCheck"));
        pCleanUntracked->setChecked(false);
        pLayout->addWidget(pCleanUntracked);
    }

    auto* pBtns = new QHBoxLayout();
    pBtns->addStretch();
    //: Cancel button in the Dev Chat workspace revert dialog
    auto* pCancelBtn = new QPushButton(tr("Cancel"), pDlg);
    connect(pCancelBtn, &QPushButton::clicked, pDlg, &QDialog::reject);
    pBtns->addWidget(pCancelBtn);

    //: Destructive confirm button in the Dev Chat workspace revert dialog
    auto* pConfirmBtn = new QPushButton(tr("Revert changes"), pDlg);
    pConfirmBtn->setObjectName(qsl("devChatRevertConfirmBtn"));
    pConfirmBtn->setProperty(uiDesign::scmProp_primaryButton, true);
    connect(pConfirmBtn, &QPushButton::clicked, pDlg, [this, pDlg, pCleanUntracked]() {
        const bool cleanUntracked = pCleanUntracked && pCleanUntracked->isChecked();
        pDlg->accept();
        revertWorkspaceChanges(cleanUntracked);
    });
    pBtns->addWidget(pConfirmBtn);
    pLayout->addLayout(pBtns);

    uiDesign::keepClickFocusOffControls(pDlg);
    pDlg->show();
}

void DevChatPanel::revertWorkspaceChanges(const bool removeUntracked)
{
    if (gitActionRunning() || !mpDispatcher || mpDispatcher->workspaceDirectory().isEmpty()) {
        return;
    }
    const QString wsDir = QDir(mpDispatcher->workspaceDirectory()).absolutePath();
    const QString gitBin = DevAiDispatcher::findHarnessExecutable(qsl("git"));
    if (gitBin.isEmpty()) {
        //: Error notice in Dev Chat when git is missing on PATH during workspace revert
        setMcpNotice(tr("Could not find git on PATH to revert changes."), true);
        return;
    }

    auto* pProc = new QProcess(this);
    mpGitActionProc = pProc;
    //: Progress text in Dev Chat workspace bar while reverting tracked workspace edits
    mGitActionProgress = tr("Reverting workspace changes\u2026");
    pProc->setWorkingDirectory(wsDir);
    pProc->setProcessChannelMode(QProcess::MergedChannels);
    pProc->setProcessEnvironment(DevAiDispatcher::sanitizedHostEnvironment(QProcessEnvironment::systemEnvironment()));

    connect(pProc, &QProcess::finished, this, [this, pProc, wsDir, gitBin, removeUntracked](const int exitCode, const QProcess::ExitStatus exitStatus) {
        const QString out = QString::fromUtf8(pProc->readAllStandardOutput()).trimmed();
        pProc->deleteLater();
        mpGitActionProc = nullptr;
        if (exitStatus != QProcess::NormalExit || exitCode != 0) {
            mGitActionProgress.clear();
            updateBuildBarUi();
            //: Error notice in Dev Chat when git checkout -- . failed; %1 is git output
            setMcpNotice(tr("Revert failed: %1").arg(truncatedText(out.isEmpty() ? tr("exit code %1").arg(exitCode) : out, 140)), true);
            return;
        }
        if (removeUntracked) {
            auto* pCleanProc = new QProcess(this);
            mpGitActionProc = pCleanProc;
            //: Progress text in Dev Chat workspace bar while removing confirmed untracked files
            mGitActionProgress = tr("Cleaning untracked files\u2026");
            pCleanProc->setWorkingDirectory(wsDir);
            pCleanProc->setProcessChannelMode(QProcess::MergedChannels);
            pCleanProc->setProcessEnvironment(DevAiDispatcher::sanitizedHostEnvironment(QProcessEnvironment::systemEnvironment()));
            connect(pCleanProc, &QProcess::finished, this, [this, pCleanProc](const int cleanCode, const QProcess::ExitStatus cleanStatus) {
                const QString cleanOut = QString::fromUtf8(pCleanProc->readAllStandardOutput()).trimmed();
                pCleanProc->deleteLater();
                mpGitActionProc = nullptr;
                mGitActionProgress.clear();
                if (cleanStatus != QProcess::NormalExit || cleanCode != 0) {
                    updateBuildBarUi();
                    //: Error notice in Dev Chat when git clean -fd failed; %1 is git output
                    setMcpNotice(tr("Tracked files reverted, but cleaning untracked files failed: %1").arg(truncatedText(cleanOut, 120)), true);
                } else {
                    mLastBuildFailed = false;
                    mLastTestOutcome = 0;
                    mLastTestSummary.clear();
                    //: Confirmation notice in Dev Chat after reverting tracked and untracked workspace changes
                    setMcpNotice(tr("Reverted workspace changes and cleaned untracked files."), false);
                }
                refreshWorkspaceDirtyStatus(true);
            });
            connect(pCleanProc, &QProcess::errorOccurred, this, [this, pCleanProc](const QProcess::ProcessError err) {
                if (err == QProcess::FailedToStart) {
                    pCleanProc->deleteLater();
                    mpGitActionProc = nullptr;
                    mGitActionProgress.clear();
                    updateBuildBarUi();
                }
            });
            pCleanProc->start(gitBin, {qsl("clean"), qsl("-fd")});
            updateBuildBarUi();
            return;
        }

        mGitActionProgress.clear();
        mLastBuildFailed = false;
        mLastTestOutcome = 0;
        mLastTestSummary.clear();
        //: Confirmation notice in Dev Chat after reverting tracked workspace edits
        setMcpNotice(tr("Reverted uncommitted workspace changes."), false);
        refreshWorkspaceDirtyStatus(true);
    });
    connect(pProc, &QProcess::errorOccurred, this, [this, pProc](const QProcess::ProcessError err) {
        if (err == QProcess::FailedToStart) {
            //: Error notice in Dev Chat when launching git revert failed
            setMcpNotice(tr("Could not start git revert: %1").arg(pProc->errorString()), true);
            pProc->deleteLater();
            mpGitActionProc = nullptr;
            mGitActionProgress.clear();
            updateBuildBarUi();
        }
    });
    pProc->start(gitBin, {qsl("checkout"), qsl("--"), qsl(".")});
    updateBuildBarUi();
}

void DevChatPanel::showCommitDialog()
{
    if (gitActionRunning() || rebuilding() || runningTests() || mDirtyStatus.modifiedFiles.isEmpty()) {
        return;
    }
    auto* pDlg = new QDialog(this);
    pDlg->setObjectName(qsl("devChatCommitDialog"));
    pDlg->setAttribute(Qt::WA_DeleteOnClose, true);
    //: Window title for the Dev Chat quick commit dialog
    pDlg->setWindowTitle(tr("Commit Workspace Changes"));
    pDlg->resize(560, 420);

    const uiDesign::ThemeTokens tokens = uiDesign::themeTokens();
    const QColor mutedInk = uiDesign::readableOn(tokens.page, tokens.mutedText, tokens.text, uiDesign::scmTextMinimumRatio);
    pDlg->setStyleSheet(uiDesign::inputStyleSheet(tokens, uiDesign::inputContentHeight(pDlg)) + uiDesign::buttonStyleSheet(tokens, uiDesign::inputContentHeight(pDlg))
                        + qsl("QLabel#devChatCommitTrailerNote { color: %1; font-size: %2pt; }").arg(mutedInk.name(), QString::number(uiDesign::typeSize(uiDesign::TypeStep::Caption))));

    auto* pLayout = new QVBoxLayout(pDlg);
    pLayout->setSpacing(8);

    //: Heading above the list of modified files that will be staged and committed in Dev Chat
    auto* pFilesHdr = new QLabel(tr("Files to stage and commit (%n):", "", mDirtyStatus.modifiedFiles.size()), pDlg);
    pLayout->addWidget(pFilesHdr);

    auto* pFilesList = new QPlainTextEdit(pDlg);
    pFilesList->setObjectName(qsl("devChatCommitFilesList"));
    pFilesList->setReadOnly(true);
    pFilesList->setMaximumHeight(110);
    pFilesList->setFont(uiDesign::fixedPitchFont(pFilesList->font()));
    pFilesList->setPlainText(mDirtyStatus.modifiedFiles.join(QLatin1Char('\n')));
    pLayout->addWidget(pFilesList);

    //: Label above the commit message editor in the Dev Chat quick commit dialog
    auto* pMsgHdr = new QLabel(tr("Commit message:"), pDlg);
    pLayout->addWidget(pMsgHdr);

    auto* pMsgEdit = new QPlainTextEdit(pDlg);
    pMsgEdit->setObjectName(qsl("devChatCommitMessageEdit"));
    //: Placeholder inside the Dev Chat quick commit message box
    pMsgEdit->setPlaceholderText(tr("Summarize what changed and why\u2026"));
    pLayout->addWidget(pMsgEdit, 1);

    //: Caption explaining that Assisted-by is appended automatically and Signed-off-by is never fabricated
    auto* pTrailerNote = new QLabel(tr("Appends \"Assisted-by: Antigravity:Gemini\" automatically (never adds Signed-off-by)."), pDlg);
    pTrailerNote->setObjectName(qsl("devChatCommitTrailerNote"));
    pTrailerNote->setWordWrap(true);
    pLayout->addWidget(pTrailerNote);

    auto* pBtns = new QHBoxLayout();
    pBtns->addStretch();
    //: Cancel button in the Dev Chat quick commit dialog
    auto* pCancelBtn = new QPushButton(tr("Cancel"), pDlg);
    connect(pCancelBtn, &QPushButton::clicked, pDlg, &QDialog::reject);
    pBtns->addWidget(pCancelBtn);

    //: Primary submit button in the Dev Chat quick commit dialog
    auto* pCommitBtn = new QPushButton(tr("Commit"), pDlg);
    pCommitBtn->setObjectName(qsl("devChatCommitSubmitBtn"));
    pCommitBtn->setProperty(uiDesign::scmProp_primaryButton, true);
    pCommitBtn->setEnabled(false);
    connect(pMsgEdit, &QPlainTextEdit::textChanged, pCommitBtn, [pMsgEdit, pCommitBtn]() {
        pCommitBtn->setEnabled(!pMsgEdit->toPlainText().trimmed().isEmpty());
    });
    connect(pCommitBtn, &QPushButton::clicked, pDlg, [this, pDlg, pMsgEdit]() {
        const QString msg = pMsgEdit->toPlainText();
        pDlg->accept();
        commitWorkspaceChanges(msg);
    });
    pBtns->addWidget(pCommitBtn);
    pLayout->addLayout(pBtns);

    uiDesign::keepClickFocusOffControls(pDlg);
    pMsgEdit->setFocus();
    pDlg->show();
}

void DevChatPanel::commitWorkspaceChanges(const QString& rawCommitMessage)
{
    if (gitActionRunning() || !mpDispatcher || mpDispatcher->workspaceDirectory().isEmpty()) {
        return;
    }
    const QString formattedMsg = DevAiDispatcher::formatCommitMessageWithTrailer(rawCommitMessage);
    if (formattedMsg.isEmpty()) {
        //: Error notice in Dev Chat when attempting to commit with an empty commit message
        setMcpNotice(tr("Enter a commit message before committing."), true);
        return;
    }
    if (mDirtyStatus.modifiedFiles.isEmpty()) {
        return;
    }
    const QString wsDir = QDir(mpDispatcher->workspaceDirectory()).absolutePath();
    const QString gitBin = DevAiDispatcher::findHarnessExecutable(qsl("git"));
    if (gitBin.isEmpty()) {
        //: Error notice in Dev Chat when git is missing on PATH during quick commit
        setMcpNotice(tr("Could not find git on PATH to commit changes."), true);
        return;
    }

    const QStringList filesToStage = mDirtyStatus.modifiedFiles;
    auto* pAddProc = new QProcess(this);
    mpGitActionProc = pAddProc;
    //: Progress text in Dev Chat workspace bar while staging modified files
    mGitActionProgress = tr("Staging %n file(s)\u2026", "", filesToStage.size());
    pAddProc->setWorkingDirectory(wsDir);
    pAddProc->setProcessChannelMode(QProcess::MergedChannels);
    pAddProc->setProcessEnvironment(DevAiDispatcher::sanitizedHostEnvironment(QProcessEnvironment::systemEnvironment()));

    connect(pAddProc, &QProcess::finished, this, [this, pAddProc, wsDir, gitBin, formattedMsg](const int addCode, const QProcess::ExitStatus addStatus) {
        const QString addOut = QString::fromUtf8(pAddProc->readAllStandardOutput()).trimmed();
        pAddProc->deleteLater();
        mpGitActionProc = nullptr;
        if (addStatus != QProcess::NormalExit || addCode != 0) {
            mGitActionProgress.clear();
            updateBuildBarUi();
            //: Error notice in Dev Chat when git add failed; %1 is git output
            setMcpNotice(tr("Could not stage files: %1").arg(truncatedText(addOut.isEmpty() ? tr("exit code %1").arg(addCode) : addOut, 140)), true);
            return;
        }

        auto* pCommitProc = new QProcess(this);
        mpGitActionProc = pCommitProc;
        //: Progress text in Dev Chat workspace bar while running git commit
        mGitActionProgress = tr("Committing changes\u2026");
        pCommitProc->setWorkingDirectory(wsDir);
        pCommitProc->setProcessChannelMode(QProcess::MergedChannels);
        pCommitProc->setProcessEnvironment(DevAiDispatcher::sanitizedHostEnvironment(QProcessEnvironment::systemEnvironment()));
        connect(pCommitProc, &QProcess::finished, this, [this, pCommitProc](const int commitCode, const QProcess::ExitStatus commitStatus) {
            const QString commitOut = QString::fromUtf8(pCommitProc->readAllStandardOutput()).trimmed();
            pCommitProc->deleteLater();
            mpGitActionProc = nullptr;
            mGitActionProgress.clear();
            if (commitStatus != QProcess::NormalExit || commitCode != 0) {
                updateBuildBarUi();
                //: Error notice in Dev Chat when git commit failed; %1 is git output
                setMcpNotice(tr("Commit failed: %1").arg(truncatedText(commitOut.isEmpty() ? tr("exit code %1").arg(commitCode) : commitOut, 140)), true);
            } else {
                const QString firstLine = commitOut.section(QLatin1Char('\n'), 0, 0).trimmed();
                //: Confirmation notice in Dev Chat after committing workspace changes; %1 is git's short commit summary
                setMcpNotice(tr("Committed: %1").arg(truncatedText(firstLine.isEmpty() ? tr("changes saved") : firstLine, 120)), false);
                mLastBuildFailed = false;
                mLastTestOutcome = 0;
                mLastTestSummary.clear();
            }
            refreshWorkspaceDirtyStatus(true);
        });
        connect(pCommitProc, &QProcess::errorOccurred, this, [this, pCommitProc](const QProcess::ProcessError err) {
            if (err == QProcess::FailedToStart) {
                //: Error notice in Dev Chat when starting git commit failed
                setMcpNotice(tr("Could not start git commit: %1").arg(pCommitProc->errorString()), true);
                pCommitProc->deleteLater();
                mpGitActionProc = nullptr;
                mGitActionProgress.clear();
                updateBuildBarUi();
            }
        });
        pCommitProc->start(gitBin, {qsl("commit"), qsl("-m"), formattedMsg});
        updateBuildBarUi();
    });
    connect(pAddProc, &QProcess::errorOccurred, this, [this, pAddProc](const QProcess::ProcessError err) {
        if (err == QProcess::FailedToStart) {
            //: Error notice in Dev Chat when starting git add failed
            setMcpNotice(tr("Could not start git add: %1").arg(pAddProc->errorString()), true);
            pAddProc->deleteLater();
            mpGitActionProc = nullptr;
            mGitActionProgress.clear();
            updateBuildBarUi();
        }
    });

    QStringList addArgs{qsl("add"), qsl("--")};
    addArgs.append(filesToStage);
    pAddProc->start(gitBin, addArgs);
    updateBuildBarUi();
}

void DevChatPanel::startApplyVerifyPipeline(const QString& autoCompareMessageId)
{
    mAutoRebuildAfterVerifyTests = true;
    mPendingAutoCompareMessageId = autoCompareMessageId;
    startTargetedTests();
}

void DevChatPanel::startTargetedTests()
{
    if (runningTests() || rebuilding() || gitActionRunning()) {
        return;
    }
    if (!mpDispatcher || mpDispatcher->workspaceDirectory().isEmpty() || !QFileInfo(mpDispatcher->workspaceDirectory()).isDir()) {
        mAutoRebuildAfterVerifyTests = false;
        mPendingAutoCompareMessageId.clear();
        //: Error notice in Dev Chat when running targeted tests without a valid project folder set
        setMcpNotice(tr("Set the Mudlet project folder under Options \u25be before running tests."), true);
        return;
    }

    const QString wsDir = QDir(mpDispatcher->workspaceDirectory()).absolutePath();
    const QString parentDir = QFileInfo(wsDir).absolutePath();
    const QString repoName = QFileInfo(wsDir).fileName();
    const DevTargetedTestPlan plan = DevAiDispatcher::targetedTestsForModifiedFiles(mDirtyStatus.modifiedFiles);

    mTestProgressLine.clear();
    mTestFullLog.clear();
    mLastTestSummary.clear();
    mLastTestOutcome = 0;
    mLastLogIsTest = true;

    auto* pProc = new QProcess(this);
    mpTestProc = pProc;
    pProc->setWorkingDirectory(wsDir);
    pProc->setProcessChannelMode(QProcess::MergedChannels);
    pProc->setProcessEnvironment(DevAiDispatcher::sanitizedHostEnvironment(QProcessEnvironment::systemEnvironment()));

    connect(pProc, &QProcess::readyReadStandardOutput, this, [this, pProc]() {
        const QString chunk = QString::fromUtf8(pProc->readAllStandardOutput());
        mTestFullLog.append(chunk);
        const QStringList lines = stripAnsiSequences(chunk).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
        for (const QString& raw : lines) {
            const QString line = raw.trimmed();
            if (!line.isEmpty()) {
                mTestProgressLine = line;
            }
        }
        updateBuildBarUi();
    });

    connect(pProc, &QProcess::finished, this, [this, pProc](const int exitCode, const QProcess::ExitStatus exitStatus) {
        const bool wasCancelled = pProc->property("cancelledByUser").toBool();
        pProc->deleteLater();
        mpTestProc = nullptr;

        if (wasCancelled) {
            mLastTestOutcome = 0;
            mLastTestSummary.clear();
            mAutoRebuildAfterVerifyTests = false;
            mPendingAutoCompareMessageId.clear();
            updateBuildBarUi();
            //: Notice in Dev Chat when user cancels a running targeted test suite
            setMcpNotice(tr("Cancelled targeted tests."), false);
            return;
        }

        const QString cleanLog = stripAnsiSequences(mTestFullLog);
        static const QRegularExpression summaryRe(qsl("(\\d+)%\\s+tests passed,\\s+(\\d+)\\s+tests failed out of\\s+(\\d+)"));
        const QRegularExpressionMatch sm = summaryRe.match(cleanLog);

        const bool shouldAutoRebuild = mAutoRebuildAfterVerifyTests;
        mAutoRebuildAfterVerifyTests = false;

        if (exitStatus == QProcess::NormalExit && exitCode == 0) {
            mLastTestOutcome = 1;
            if (sm.hasMatch()) {
                const int total = sm.captured(3).toInt();
                const int failed = sm.captured(2).toInt();
                //: Green summary shown in Dev Chat workspace bar when all targeted tests pass; %1 is passed count, %2 is total count
                mLastTestSummary = tr("Tests passed (%1/%2)").arg(total - failed).arg(total);
            } else {
                //: Green summary shown in Dev Chat workspace bar when targeted tests exit 0 without a ctest count line
                mLastTestSummary = tr("Targeted tests passed");
            }
            //: Notice in Dev Chat when targeted tests succeed; %1 is the test summary
            setMcpNotice(mLastTestSummary, false);
            if (shouldAutoRebuild) {
                updateBuildBarUi();
                startRebuildAndRelaunch();
                return;
            }
        } else {
            mPendingAutoCompareMessageId.clear();
            mLastTestOutcome = -1;
            if (sm.hasMatch()) {
                const int failed = sm.captured(2).toInt();
                const int total = sm.captured(3).toInt();
                //: Red summary shown in Dev Chat workspace bar when targeted tests fail; %1 is failed count, %2 is total count
                mLastTestSummary = tr("Tests failed (%1/%2 failed)").arg(failed).arg(total);
            } else {
                const QStringList logLines = cleanLog.trimmed().split(QLatin1Char('\n'), Qt::SkipEmptyParts);
                const QString tail = logLines.isEmpty() ? tr("exit code %1").arg(exitCode) : logLines.constLast().trimmed();
                //: Red summary shown in Dev Chat workspace bar when targeted tests fail without a ctest count line; %1 is last error line
                mLastTestSummary = tr("Tests failed: %1").arg(truncatedText(tail, 72));
            }
            //: Error notice in Dev Chat when targeted tests fail; %1 is failure summary
            setMcpNotice(tr("%1 \u2014 click View log or Fix failure with AI.").arg(mLastTestSummary), true);
        }
        updateBuildBarUi();
    });

    connect(pProc, &QProcess::errorOccurred, this, [this, pProc](const QProcess::ProcessError err) {
        if (err == QProcess::FailedToStart) {
            //: Error notice in Dev Chat when launching the targeted test runner failed
            setMcpNotice(tr("Could not start tests: %1").arg(pProc->errorString()), true);
            pProc->deleteLater();
            mpTestProc = nullptr;
            mLastTestOutcome = -1;
            updateBuildBarUi();
        }
    });

    if (!mTestCommandOverride.isEmpty()) {
        pProc->start(qsl("/bin/sh"), {qsl("-c"), mTestCommandOverride});
        updateBuildBarUi();
        return;
    }

    static const QString testScript = qsl("set -eu\n"
                                          "WS=\"$1\"\n"
                                          "PARENT=\"$2\"\n"
                                          "REPO=\"$3\"\n"
                                          "TARGETS=\"$4\"\n"
                                          "REGEX=\"$5\"\n"
                                          "if command -v podman >/dev/null 2>&1 && podman image exists localhost/mudlet-deps:local >/dev/null 2>&1; then\n"
                                          "  echo 'Building & running targeted tests via podman...'\n"
                                          "  podman run --rm --cgroups=disabled --security-opt label=disable --userns=keep-id:uid=$(id -u),gid=$(id -g) \\\n"
                                          "    -v \"$PARENT:/work\" -w \"/work/$REPO\" -e QT_QPA_PLATFORM=offscreen localhost/mudlet-deps:local \\\n"
                                          "    sh -c \"if [ ! -f build-linux-debug-nosan/build.ninja ]; then cmake --preset linux-debug-nosan; fi && "
                                          "cmake --build --preset linux-debug-nosan --target $TARGETS -- -j 4 && "
                                          "cd build-linux-debug-nosan && ctest --output-on-failure -R '$REGEX'\"\n"
                                          "else\n"
                                          "  echo 'Building & running targeted tests natively...'\n"
                                          "  cd \"$WS\"\n"
                                          "  if [ ! -f build-linux-debug-nosan/build.ninja ]; then cmake --preset linux-debug-nosan; fi\n"
                                          "  cmake --build --preset linux-debug-nosan --target $TARGETS -- -j 4\n"
                                          "  cd build-linux-debug-nosan\n"
                                          "  QT_QPA_PLATFORM=offscreen ctest --output-on-failure -R \"$REGEX\"\n"
                                          "fi\n");

    pProc->start(qsl("/bin/sh"), {qsl("-c"), testScript, qsl("mudlet-targeted-tests"), wsDir, parentDir, repoName, plan.buildTargets.join(QLatin1Char(' ')), plan.ctestRegex});
    updateBuildBarUi();
}

void DevChatPanel::cancelTests()
{
    if (!mpTestProc || mpTestProc->state() == QProcess::NotRunning) {
        return;
    }
    mpTestProc->setProperty("cancelledByUser", true);
    mpTestProc->terminate();
    QPointer<QProcess> proc = mpTestProc;
    QTimer::singleShot(1500, proc, [proc]() {
        if (proc && proc->state() != QProcess::NotRunning) {
            proc->kill();
        }
    });
}

void DevChatPanel::showWorkspaceDiffDialog()
{
    if (!mpDispatcher || mpDispatcher->workspaceDirectory().isEmpty()) {
        return;
    }
    const QString wsDir = mpDispatcher->workspaceDirectory();
    const QString gitBin = DevAiDispatcher::findHarnessExecutable(qsl("git"));
    if (gitBin.isEmpty()) {
        //: Error notice in Dev Chat when git is not found on PATH while trying to view workspace diff
        setMcpNotice(tr("Could not find git on PATH to display diff."), true);
        return;
    }

    QProcess proc;
    proc.setWorkingDirectory(wsDir);
    proc.setProcessEnvironment(DevAiDispatcher::sanitizedHostEnvironment(QProcessEnvironment::systemEnvironment()));
    proc.start(gitBin, {qsl("--no-optional-locks"), qsl("diff"), qsl("--no-color")});
    proc.waitForFinished(5000);
    QString diffText = QString::fromUtf8(proc.readAllStandardOutput());
    if (diffText.trimmed().isEmpty()) {
        proc.start(gitBin, {qsl("--no-optional-locks"), qsl("status"), qsl("--short")});
        proc.waitForFinished(3000);
        diffText = QString::fromUtf8(proc.readAllStandardOutput());
    }
    if (diffText.trimmed().isEmpty()) {
        //: Fallback message in Dev Chat diff dialog when no tracked diff lines exist
        diffText = tr("(No tracked git diff in %1)").arg(wsDir);
    }

    auto* pDlg = new QDialog(this);
    pDlg->setAttribute(Qt::WA_DeleteOnClose, true);
    //: Window title of the Dev Chat workspace git diff dialog
    pDlg->setWindowTitle(tr("Workspace Changes \u2014 %1").arg(QFileInfo(wsDir).fileName()));
    pDlg->resize(820, 560);

    const uiDesign::ThemeTokens tokens = uiDesign::themeTokens();
    pDlg->setStyleSheet(uiDesign::inputStyleSheet(tokens, uiDesign::inputContentHeight(pDlg)) + uiDesign::buttonStyleSheet(tokens, uiDesign::inputContentHeight(pDlg)));

    auto* pLayout = new QVBoxLayout(pDlg);
    auto* pView = new QPlainTextEdit(pDlg);
    pView->setReadOnly(true);
    pView->setLineWrapMode(QPlainTextEdit::NoWrap);
    QFont monoFont = pView->font();
    monoFont.setStyleHint(QFont::Monospace);
    pView->setFont(monoFont);
    pView->setPlainText(diffText);
    pLayout->addWidget(pView, 1);

    auto* pBtns = new QHBoxLayout();
    //: Button in Dev Chat diff viewer to copy the full diff to clipboard
    auto* pCopyBtn = new QPushButton(tr("Copy diff"), pDlg);
    connect(pCopyBtn, &QPushButton::clicked, pDlg, [diffText]() {
        QApplication::clipboard()->setText(diffText);
    });
    pBtns->addWidget(pCopyBtn);
    pBtns->addStretch();
    //: Close button in Dev Chat diff viewer
    auto* pCloseBtn = new QPushButton(tr("Close"), pDlg);
    connect(pCloseBtn, &QPushButton::clicked, pDlg, &QDialog::accept);
    pBtns->addWidget(pCloseBtn);
    pLayout->addLayout(pBtns);
    pDlg->show();
}

void DevChatPanel::startRebuildAndRelaunch()
{
    if (rebuilding()) {
        return;
    }
    if (!mpDispatcher || mpDispatcher->workspaceDirectory().isEmpty() || !QFileInfo(mpDispatcher->workspaceDirectory()).isDir()) {
        //: Error notice in Dev Chat when clicking Rebuild without a valid Mudlet repository folder configured
        setMcpNotice(tr("Set the Mudlet project folder under Options \u25be before rebuilding."), true);
        return;
    }
    const QString wsDir = QDir(mpDispatcher->workspaceDirectory()).absolutePath();
    const QString parentDir = QFileInfo(wsDir).absolutePath();
    const QString repoName = QFileInfo(wsDir).fileName();
#ifdef INCLUDE_MCPSERVER
    const QString currentBin = TMCPBridge::mudletBinaryPath();
#else
    const QString currentBin = QCoreApplication::applicationFilePath();
#endif
    const QString appImagePath = currentBin.endsWith(qsl(".AppImage"), Qt::CaseInsensitive) ? currentBin : QString();
    const QString releaseBin = QDir(wsDir).filePath(qsl("build-linux-release/src/mudlet"));
    mBuildLaunchTarget = !appImagePath.isEmpty() ? appImagePath : releaseBin;
    mBuildProgressLine.clear();
    mBuildFullLog.clear();
    mLastBuildFailed = false;
    mLastLogIsTest = false;

    // Build cleanly using podman mudlet-deps:local when present (with --cgroups=disabled and -j 4),
    // otherwise host cmake; if running from an AppImage and appimagetool is available, atomically repack it.
    static const QString buildScript =
            qsl("set -eu\n"
                "WS=\"$1\"\n"
                "PARENT=\"$2\"\n"
                "REPO=\"$3\"\n"
                "APPIMG=\"$4\"\n"
                "if command -v podman >/dev/null 2>&1 && podman image exists localhost/mudlet-deps:local >/dev/null 2>&1; then\n"
                "  echo 'Building Mudlet release binary via podman...'\n"
                "  podman run --rm --cgroups=disabled --security-opt label=disable --userns=keep-id:uid=$(id -u),gid=$(id -g) \\\n"
                "    -v \"$PARENT:/work\" -w \"/work/$REPO\" localhost/mudlet-deps:local \\\n"
                "    sh -c 'if [ ! -f build-linux-release/build.ninja ]; then cmake --preset linux-release; fi && cmake --build --preset linux-release --target mudlet -- -j 4'\n"
                "else\n"
                "  echo 'Building Mudlet release binary natively...'\n"
                "  cd \"$WS\"\n"
                "  if [ ! -f build-linux-release/build.ninja ]; then cmake --preset linux-release; fi\n"
                "  cmake --build --preset linux-release --target mudlet -- -j 4\n"
                "fi\n"
                "if [ -n \"$APPIMG\" ] && [ -x \"$APPIMG\" ]; then\n"
                "  TOOL=\"\"\n"
                "  RUNTIME=\"\"\n"
                "  for cand in \\\n"
                "    \"$(command -v appimagetool 2>/dev/null || true)\" \\\n"
                "    \"$(command -v appimagetool.AppImage 2>/dev/null || true)\" \\\n"
                "    \"$HOME/.local/bin/appimagetool\" \\\n"
                "    \"$HOME/.local/bin/appimagetool.AppImage\" \\\n"
                "    \"$HOME/.local/share/mudlet/appimage-tools/appimagetool.AppImage\" \\\n"
                "    \"$HOME\"/.gemini/antigravity-cli/brain/*/scratch/appimage-tools/appimagetool.AppImage; do\n"
                "    if [ -n \"$cand\" ] && [ -x \"$cand\" ]; then\n"
                "      TOOL=\"$cand\"\n"
                "      TOOLDIR=\"$(dirname \"$cand\")\"\n"
                "      if [ -f \"$TOOLDIR/runtime-x86_64\" ]; then RUNTIME=\"$TOOLDIR/runtime-x86_64\"; fi\n"
                "      break\n"
                "    fi\n"
                "  done\n"
                "  if [ -n \"$TOOL\" ]; then\n"
                "    echo 'Repacking AppImage...'\n"
                "    WORK=\"$(mktemp -d /tmp/mudlet-repack-XXXXXX)\"\n"
                "    trap 'rm -rf \"$WORK\"' EXIT\n"
                "    cd \"$WORK\"\n"
                "    \"$APPIMG\" --appimage-extract >/dev/null\n"
                "    cp \"$WS/build-linux-release/src/mudlet\" \"$WORK/squashfs-root/mudlet\"\n"
                "    command -v strip >/dev/null 2>&1 && strip --strip-unneeded \"$WORK/squashfs-root/mudlet\" || true\n"
                "    command -v patchelf >/dev/null 2>&1 && patchelf --set-rpath '$ORIGIN/lib' \"$WORK/squashfs-root/mudlet\" || true\n"
                "    chmod -R a+rX \"$WORK/squashfs-root\" && chmod a+rx \"$WORK/squashfs-root/mudlet\"\n"
                "    if [ -n \"$RUNTIME\" ]; then\n"
                "      ARCH=x86_64 APPIMAGE_EXTRACT_AND_RUN=1 \"$TOOL\" -n --runtime-file \"$RUNTIME\" \"$WORK/squashfs-root\" \"$APPIMG.new\"\n"
                "    else\n"
                "      ARCH=x86_64 APPIMAGE_EXTRACT_AND_RUN=1 \"$TOOL\" -n \"$WORK/squashfs-root\" \"$APPIMG.new\"\n"
                "    fi\n"
                "    chmod +x \"$APPIMG.new\" && mv -f \"$APPIMG.new\" \"$APPIMG\"\n"
                "    echo \"LAUNCH_TARGET=$APPIMG\"\n"
                "  else\n"
                "    echo \"LAUNCH_TARGET=$WS/build-linux-release/src/mudlet\"\n"
                "  fi\n"
                "else\n"
                "  echo \"LAUNCH_TARGET=$WS/build-linux-release/src/mudlet\"\n"
                "fi\n");

    auto* pProc = new QProcess(this);
    mpBuildProc = pProc;
    pProc->setWorkingDirectory(wsDir);
    pProc->setProcessChannelMode(QProcess::MergedChannels);
    pProc->setProcessEnvironment(DevAiDispatcher::sanitizedHostEnvironment(QProcessEnvironment::systemEnvironment()));

    connect(pProc, &QProcess::readyReadStandardOutput, this, [this, pProc]() {
        const QString chunk = QString::fromUtf8(pProc->readAllStandardOutput());
        mBuildFullLog.append(chunk);
        const QStringList lines = chunk.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
        for (const QString& raw : lines) {
            const QString line = raw.trimmed();
            if (line.startsWith(qsl("LAUNCH_TARGET="))) {
                mBuildLaunchTarget = line.mid(14).trimmed();
            } else if (!line.isEmpty()) {
                mBuildProgressLine = line;
            }
        }
        updateBuildBarUi();
    });

    connect(pProc, &QProcess::finished, this, [this, pProc](const int exitCode, const QProcess::ExitStatus exitStatus) {
        const bool wasCancelled = pProc->property("cancelledByUser").toBool();
        pProc->deleteLater();
        mpBuildProc = nullptr;

        if (wasCancelled) {
            mLastBuildFailed = false;
            updateBuildBarUi();
            //: Notice in Dev Chat when user cancels an active Mudlet rebuild
            setMcpNotice(tr("Cancelled rebuild."), false);
            return;
        }
        if (exitStatus != QProcess::NormalExit || exitCode != 0) {
            mLastBuildFailed = true;
            mLastLogIsTest = false;
            updateBuildBarUi();
            const QStringList logLines = stripAnsiSequences(mBuildFullLog).trimmed().split(QLatin1Char('\n'), Qt::SkipEmptyParts);
            const QString tail = logLines.last(qMin<qsizetype>(2, logLines.size())).join(qsl(" | "));
            //: Error notice in Dev Chat when local rebuild failed; %1 is short build output summary
            setMcpNotice(tr("Rebuild failed: %1").arg(truncatedText(tail.isEmpty() ? tr("exit code %1").arg(exitCode) : tail, 140)), true);
            return;
        }
        mLastBuildFailed = false;
        updateBuildBarUi();
        if (!mBuildLaunchTarget.isEmpty() && QFileInfo(mBuildLaunchTarget).isExecutable()) {
            //: Notice in Dev Chat right before relaunching into the freshly built Mudlet binary/AppImage
            setMcpNotice(tr("Rebuild succeeded \u2014 relaunching Mudlet\u2026"), false);
            QProcess relaunch;
            relaunch.setProgram(mBuildLaunchTarget);
            QProcessEnvironment relaunchEnv = DevAiDispatcher::sanitizedHostEnvironment(QProcessEnvironment::systemEnvironment());
            relaunchEnv.insert(qsl("MUDLET_REOPEN_DEV_CHAT"), qsl("1"));
            if (!mPendingAutoCompareMessageId.isEmpty()) {
                relaunchEnv.insert(qsl("MUDLET_AUTO_COMPARE_MSG"), mPendingAutoCompareMessageId);
                mPendingAutoCompareMessageId.clear();
            }
            relaunch.setProcessEnvironment(relaunchEnv);
            if (relaunch.startDetached()) {
                QTimer::singleShot(350, qApp, &QCoreApplication::quit);
                return;
            }
        }
        //: Notice in Dev Chat when rebuild finished cleanly without auto-relaunch
        setMcpNotice(tr("Rebuild succeeded. Restart Mudlet to run the updated build."), false);
    });

    connect(pProc, &QProcess::errorOccurred, this, [this, pProc](const QProcess::ProcessError err) {
        if (err == QProcess::FailedToStart) {
            //: Error notice in Dev Chat when launching the rebuild shell failed
            setMcpNotice(tr("Could not start rebuild: %1").arg(pProc->errorString()), true);
            pProc->deleteLater();
            mpBuildProc = nullptr;
            updateBuildBarUi();
        }
    });

    pProc->start(qsl("/bin/sh"), {qsl("-c"), buildScript, qsl("mudlet-rebuild"), wsDir, parentDir, repoName, appImagePath});
    updateBuildBarUi();
}

void DevChatPanel::cancelRebuild()
{
    if (!mpBuildProc || mpBuildProc->state() == QProcess::NotRunning) {
        return;
    }
    mpBuildProc->setProperty("cancelledByUser", true);
    mpBuildProc->terminate();
    QPointer<QProcess> proc = mpBuildProc;
    QTimer::singleShot(1500, proc, [proc]() {
        if (proc && proc->state() != QProcess::NotRunning) {
            proc->kill();
        }
    });
}

void DevChatPanel::refreshTargetWindows(const QList<QWidget*>& windows, QWidget* pPreferred)
{
    if (!mpTargetWindowCombo) {
        return;
    }
    QWidget* pPrevious = selectedTargetWindow();
    mTargetWindows.clear();
    mpTargetWindowCombo->blockSignals(true);
    mpTargetWindowCombo->clear();

    int chosenIndex = 0;
    for (int i = 0; i < windows.size(); ++i) {
        QWidget* pWin = windows.at(i);
        if (!pWin) {
            continue;
        }
        mTargetWindows.append(pWin);
        mpTargetWindowCombo->addItem(DevUiInspector::friendlyWindowLabel(pWin));
        if (pPreferred && pWin == pPreferred) {
            chosenIndex = mTargetWindows.size() - 1;
        } else if (!pPreferred && pPrevious && pWin == pPrevious) {
            chosenIndex = mTargetWindows.size() - 1;
        }
    }
    if (mpTargetWindowCombo->count() > 0) {
        mpTargetWindowCombo->setCurrentIndex(qBound(0, chosenIndex, mpTargetWindowCombo->count() - 1));
    }
    mpTargetWindowCombo->setEnabled(mpTargetWindowCombo->count() > 0);
    mpTargetWindowCombo->blockSignals(false);
}

QWidget* DevChatPanel::selectedTargetWindow() const
{
    if (!mpTargetWindowCombo) {
        return nullptr;
    }
    const int idx = mpTargetWindowCombo->currentIndex();
    if (idx >= 0 && idx < mTargetWindows.size()) {
        return mTargetWindows.at(idx).data();
    }
    return nullptr;
}

void DevChatPanel::setMcpClientActivity(const QDateTime& whenUtc, const QString& lastTool)
{
    mLastMcpActivityUtc = whenUtc;
    mLastMcpToolName = lastTool;
    refreshMcpStatus();
}

void DevChatPanel::setMcpNotice(const QString& message, const bool isError)
{
    if (!mpMcpNoticeLabel) {
        return;
    }
    if (message.trimmed().isEmpty()) {
        mpMcpNoticeLabel->clear();
        mpMcpNoticeLabel->hide();
        return;
    }
    mpMcpNoticeLabel->setProperty("mcpError", isError);
    uiDesign::repolish(mpMcpNoticeLabel);
    mpMcpNoticeLabel->setText(message.trimmed());
    mpMcpNoticeLabel->show();
}

void DevChatPanel::refreshMcpStatus()
{
#ifdef INCLUDE_MCPSERVER
    const bool running = mudlet::self() && !mudlet::self()->mcpEndpoint().isEmpty();
    if (mpMcpPortSpin && mudlet::self()) {
        const QSignalBlocker blocker(mpMcpPortSpin);
        mpMcpPortSpin->setValue(mudlet::self()->mcpServerPort());
        mpMcpPortSpin->setEnabled(!running);
    }
    if (running) {
        //: Status label in Dev Chat when the built-in MCP server is running; %1 is the port number
        mpMcpStatusLabel->setText(tr("\u25cf MCP Live on 127.0.0.1:%1").arg(mudlet::self()->mcpServerPort()));
        //: Button label to stop the running MCP server
        mpMcpToggleBtn->setText(tr("Stop MCP"));
        mpCopyEndpointBtn->setEnabled(true);
    } else {
        //: Status label in Dev Chat when the built-in MCP server is off
        mpMcpStatusLabel->setText(tr("\u25cb MCP Server Off (disk inbox still active)"));
        //: Button label to start the built-in MCP server
        mpMcpToggleBtn->setText(tr("Start MCP"));
        mpCopyEndpointBtn->setEnabled(false);
        if (mudlet::self() && !mudlet::self()->mcpLastError().isEmpty() && mpMcpNoticeLabel && mpMcpNoticeLabel->text().isEmpty()) {
            setMcpNotice(mudlet::self()->mcpLastError(), true);
        }
    }
    if (mpMcpClientStatusLabel) {
        const qint64 secsAgo = mLastMcpActivityUtc.isValid() ? mLastMcpActivityUtc.secsTo(QDateTime::currentDateTimeUtc()) : -1;
        const bool clientLive = running && secsAgo >= 0 && secsAgo < 300;
        mpMcpClientStatusLabel->setProperty("mcpClientLive", clientLive);
        uiDesign::repolish(mpMcpClientStatusLabel);
        if (mLastMcpActivityUtc.isValid() && secsAgo >= 0) {
            QString ago;
            if (secsAgo < 5) {
                //: Relative time shown for a very recent MCP client request
                ago = tr("just now");
            } else if (secsAgo < 60) {
                //: Relative time in seconds since last MCP client request; %1 is seconds
                ago = tr("%1s ago").arg(secsAgo);
            } else if (secsAgo < 3600) {
                //: Relative time in minutes since last MCP client request; %1 is minutes
                ago = tr("%1m ago").arg(secsAgo / 60);
            } else {
                ago = mLastMcpActivityUtc.toLocalTime().toString(qsl("HH:mm"));
            }
            //: Live MCP client activity caption in Dev Chat; %1 is relative time, %2 is the last MCP tool called
            mpMcpClientStatusLabel->setText(tr("AI client active \u00b7 last request %1 (%2)").arg(ago, mLastMcpToolName));
        } else if (running) {
            const bool autoCliActive = mpDispatcher && selectedProviderKey() != QLatin1String(DevAiDispatcher::scmProviderKeyManual);
            if (autoCliActive) {
                //: Caption in Dev Chat when auto-dispatch CLI mode is active and the MCP server is also ready for bridged or external clients
                mpMcpClientStatusLabel->setText(tr("Auto-dispatch active above \u00b7 MCP server ready for bridged CLI tools & external clients."));
            } else {
                //: Caption in Dev Chat when MCP server is listening in manual inbox mode and no external AI MCP client has polled it yet
                mpMcpClientStatusLabel->setText(tr("No AI MCP client connected yet \u2014 messages save to dev-feedback/ and are read when your assistant checks or connects via --mcp-bridge."));
            }
        } else {
            //: Caption in Dev Chat when MCP server is off and feedback uses the persistent disk inbox
            mpMcpClientStatusLabel->setText(tr("Local inbox active \u2014 tell your assistant to check dev-feedback/ or click Start MCP above."));
        }
    }
#else
    //: Status label when Mudlet was built without MCP server support
    mpMcpStatusLabel->setText(tr("\u25cb MCP Server unavailable in this build"));
    mpMcpToggleBtn->setEnabled(false);
    mpCopyEndpointBtn->setEnabled(false);
    mpCopyBridgeBtn->setEnabled(false);
#endif
}

void DevChatPanel::refreshThreads()
{
    if (!mpThreadCombo || !mpStore) {
        return;
    }
    const QSignalBlocker blocker(mpThreadCombo);
    mpThreadCombo->clear();
    const QString activeId = mpStore->activeThreadId();
    const QList<DevFeedbackThread> allThreads = mpStore->threads(true);
    int selectIdx = 0;
    for (const DevFeedbackThread& th : allThreads) {
        if (th.archived && th.id != activeId) {
            continue;
        }
        const int count = static_cast<int>(mpStore->messages(qsl("all"), th.id).size());
        const QString label = th.archived ? tr("%1 (archived, %2)").arg(th.title).arg(count) : tr("%1 (%2)").arg(th.title).arg(count);
        mpThreadCombo->addItem(label, th.id);
        if (th.id == activeId) {
            selectIdx = mpThreadCombo->count() - 1;
        }
    }
    if (mpThreadCombo->count() > 0) {
        mpThreadCombo->setCurrentIndex(selectIdx);
    }
}

void DevChatPanel::showThreadMenu()
{
    if (!mpStore || !mpThreadMenuBtn) {
        return;
    }
    QMenu menu(this);
    const QString activeId = mpStore->activeThreadId();
    const bool isDefault = (activeId == QLatin1String(DevFeedbackStore::scmDefaultThreadId));
    DevFeedbackThread activeThread;
    for (const DevFeedbackThread& th : mpStore->threads(true)) {
        if (th.id == activeId) {
            activeThread = th;
            break;
        }
    }

    //: Menu action to rename the active Dev Chat session thread
    QAction* pRenameAct = menu.addAction(tr("Rename thread\u2026"));
    connect(pRenameAct, &QAction::triggered, this, [this, activeId, currentTitle = activeThread.title]() {
        bool ok = false;
        //: Prompt asking for a new title for the active Dev Chat thread
        const QString title = QInputDialog::getText(this, tr("Rename Thread"), tr("Thread name:"), QLineEdit::Normal, currentTitle, &ok);
        if (ok && !title.trimmed().isEmpty() && mpStore) {
            mpStore->renameThread(activeId, title);
        }
    });

    if (!isDefault) {
        //: Menu action to archive or unarchive the current Dev Chat thread
        QAction* pArchiveAct = menu.addAction(activeThread.archived ? tr("Unarchive thread") : tr("Archive thread"));
        connect(pArchiveAct, &QAction::triggered, this, [this, activeId, archived = activeThread.archived]() {
            if (mpStore) {
                mpStore->setThreadArchived(activeId, !archived);
            }
        });
    }

    QList<DevFeedbackThread> archivedThreads;
    for (const DevFeedbackThread& th : mpStore->threads(true)) {
        if (th.archived && th.id != activeId) {
            archivedThreads.append(th);
        }
    }
    if (!archivedThreads.isEmpty()) {
        menu.addSeparator();
        //: Submenu listing archived Dev Chat threads so the user can reopen one
        QMenu* pArchMenu = menu.addMenu(tr("Archived threads (%1)").arg(archivedThreads.size()));
        for (const DevFeedbackThread& th : archivedThreads) {
            QAction* pOpenAct = pArchMenu->addAction(th.title);
            connect(pOpenAct, &QAction::triggered, this, [this, id = th.id]() {
                if (mpStore) {
                    mpStore->setActiveThreadId(id);
                }
            });
        }
    }

    menu.setStyleSheet(uiDesign::menuStyleSheet(uiDesign::themeTokens()));
    uiDesign::letPopupsTakeTheFieldsCorner(&menu);
    menu.exec(mpThreadMenuBtn->mapToGlobal(QPoint(0, mpThreadMenuBtn->height())));
}

void DevChatPanel::stageCapture(
        QWidget* pTargetWindow, const QImage& cleanImage, const QImage& annotatedImage, const QJsonArray& annotations, const QJsonObject& widgetsDump, const QString& prefillNote)
{
    mHasStagedCapture = !annotatedImage.isNull() || !cleanImage.isNull();
    mStagedWindowTitle = pTargetWindow ? pTargetWindow->windowTitle() : QString();
    mStagedWindowClass = pTargetWindow ? QString::fromLatin1(pTargetWindow->metaObject()->className()) : QString();
    mStagedWindowObjectName = pTargetWindow ? pTargetWindow->objectName() : QString();
    mStagedWindowSize = pTargetWindow ? pTargetWindow->size() : QSize();
    mStagedAppearance = DevUiInspector::currentAppearanceName();
    mStagedCleanImage = cleanImage;
    mStagedAnnotatedImage = annotatedImage;
    mStagedAnnotations = annotations;
    mStagedWidgetsDump = widgetsDump;

    const QImage& preview = !annotatedImage.isNull() ? annotatedImage : cleanImage;
    if (!preview.isNull()) {
        mpStagedThumb->setPixmap(QPixmap::fromImage(preview).scaled(mpStagedThumb->size(), Qt::KeepAspectRatio, Qt::SmoothTransformation));
    }

    QStringList widgetTags;
    for (const QJsonValue& val : annotations) {
        const QString tag = DevUiInspector::widgetSummaryTag(val.toObject().value(qsl("widgetHit")).toObject());
        if (!tag.isEmpty() && !widgetTags.contains(tag)) {
            widgetTags.append(tag);
        }
    }
    const QString winName = !mStagedWindowTitle.isEmpty() ? mStagedWindowTitle : mStagedWindowClass;
    //: Summary shown on the staged annotation bar before sending; %1 is annotation count, %2 is window title
    QString summary = tr("%1 annotation(s) on %2").arg(annotations.size()).arg(winName);
    if (!widgetTags.isEmpty()) {
        summary += qsl("\n") + widgetTags.mid(0, 3).join(qsl(" \u00b7 "));
    }
    mpStagedSummary->setText(summary);
    mpStagedBar->setVisible(mHasStagedCapture);
    if (!prefillNote.isEmpty() && mpComposer && mpComposer->toPlainText().trimmed().isEmpty()) {
        mpComposer->setPlainText(prefillNote);
    }
    mpComposer->setFocus();
}

void DevChatPanel::clearStagedCapture()
{
    mHasStagedCapture = false;
    mStagedCleanImage = QImage();
    mStagedAnnotatedImage = QImage();
    mStagedAnnotations = QJsonArray();
    mStagedWidgetsDump = QJsonObject();
    mpStagedThumb->clear();
    mpStagedSummary->clear();
    mpStagedBar->hide();
}

void DevChatPanel::sendStagedOrTextMessage()
{
    if (!mpStore) {
        return;
    }
    const QString text = mpComposer->toPlainText().trimmed();
    if (text.isEmpty() && !mHasStagedCapture) {
        return;
    }

    const DevFeedbackMessage saved = mpStore->appendUserMessage(text.isEmpty()
                                                                        //: Fallback message text when sending an annotated capture with no typed note
                                                                        ? tr("(Annotated UI capture attached)")
                                                                        : text,
                                                                mStagedWindowTitle,
                                                                mStagedWindowClass,
                                                                mStagedWindowObjectName,
                                                                mStagedWindowSize,
                                                                mStagedAppearance,
                                                                mStagedCleanImage,
                                                                mStagedAnnotatedImage,
                                                                mStagedAnnotations,
                                                                mStagedWidgetsDump);
    mpComposer->clear();
    clearStagedCapture();

    const QString providerKey = selectedProviderKey();
    if (mpDispatcher && providerKey != QLatin1String(DevAiDispatcher::scmProviderKeyManual)) {
        emit requestDispatchMessage(saved.id, providerKey);
        return;
    }

    const bool clientRecent = mLastMcpActivityUtc.isValid() && mLastMcpActivityUtc.secsTo(QDateTime::currentDateTimeUtc()) < 300;
    if (clientRecent) {
        //: Confirmation shown in Dev Chat right after saving a message when an MCP client was recently active; %1 is message ID
        setMcpNotice(tr("Saved %1 to inbox \u2014 ready for connected AI MCP client.").arg(saved.id), false);
    } else {
        //: Confirmation shown in Dev Chat right after saving a message when no AI MCP client has polled yet; %1 is message ID
        setMcpNotice(tr("Saved %1 to inbox \u2014 waiting for AI to read (MCP does not auto-push; select a provider above to auto-dispatch).").arg(saved.id), false);
    }
}

void DevChatPanel::openImagePreviewDialog(const QString& title, const QString& annotatedPath, const QString& cleanPath)
{
    auto* pDlg = new QDialog(this);
    pDlg->setAttribute(Qt::WA_DeleteOnClose, true);
    pDlg->setWindowTitle(title);
    pDlg->resize(920, 620);

    auto* pLayout = new QVBoxLayout(pDlg);
    auto* pTop = new QHBoxLayout();
    //: Toggle button inside full-size capture preview to compare annotated vs clean image
    auto* pToggleClean = new QToolButton(pDlg);
    pToggleClean->setCheckable(true);
    pToggleClean->setText(tr("Show clean (unannotated)"));
    pToggleClean->setEnabled(!cleanPath.isEmpty() && QFileInfo::exists(cleanPath));
    pTop->addWidget(pToggleClean);
    pTop->addStretch();
    pLayout->addLayout(pTop);

    auto* pScroll = new QScrollArea(pDlg);
    pScroll->setWidgetResizable(true);
    auto* pImgLabel = new QLabel(pScroll);
    pImgLabel->setAlignment(Qt::AlignCenter);
    const auto showPath = [pImgLabel](const QString& path) {
        const QPixmap pix(path);
        if (!pix.isNull()) {
            pImgLabel->setPixmap(pix);
        }
    };
    showPath(!annotatedPath.isEmpty() ? annotatedPath : cleanPath);
    connect(pToggleClean, &QToolButton::toggled, pDlg, [showPath, annotatedPath, cleanPath](const bool showClean) {
        showPath(showClean && !cleanPath.isEmpty() ? cleanPath : annotatedPath);
    });
    pScroll->setWidget(pImgLabel);
    pLayout->addWidget(pScroll, 1);
    pDlg->show();
}

namespace {

class DevImageWipeCanvas : public QWidget
{
public:
    explicit DevImageWipeCanvas(QWidget* parent = nullptr)
    : QWidget(parent)
    {
        setObjectName(qsl("devChatCompareWipeCanvas"));
        setMouseTracking(true);
        setCursor(Qt::SplitHCursor);
        setFocusPolicy(Qt::StrongFocus);
    }

    void setImages(const QImage& before, const QImage& after)
    {
        mBefore = before;
        mAfter = after;
        const int w = qMax(before.width(), after.width());
        const int h = qMax(before.height(), after.height());
        if (w > 0 && h > 0) {
            setMinimumSize(qMin(w, 960), qMin(h, 540));
            resize(w, h);
        }
        update();
    }

    qreal splitRatio() const { return mSplitRatio; }
    void setSplitRatio(const qreal ratio)
    {
        mSplitRatio = qBound(0.0, ratio, 1.0);
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);
        const uiDesign::ThemeTokens tokens = uiDesign::themeTokens();
        painter.fillRect(rect(), tokens.page);
        if (mBefore.isNull() && mAfter.isNull()) {
            return;
        }
        const QSize srcSize(qMax(mBefore.width(), mAfter.width()), qMax(mBefore.height(), mAfter.height()));
        const QSize scaled = srcSize.scaled(size(), Qt::KeepAspectRatio);
        const QRect dst((width() - scaled.width()) / 2, (height() - scaled.height()) / 2, scaled.width(), scaled.height());
        mImageRect = dst;
        const int splitX = dst.left() + qRound(dst.width() * mSplitRatio);

        if (!mAfter.isNull()) {
            painter.drawImage(dst, mAfter);
        }
        if (!mBefore.isNull() && splitX > dst.left()) {
            painter.save();
            painter.setClipRect(QRect(dst.left(), dst.top(), splitX - dst.left(), dst.height()));
            painter.drawImage(dst, mBefore);
            painter.restore();
        }

        // Curtain divider line & grab handle
        painter.setPen(QPen(tokens.accent, 2.0));
        painter.drawLine(splitX, dst.top(), splitX, dst.bottom());
        const QRect handle(splitX - 10, dst.center().y() - 16, 20, 32);
        painter.setBrush(tokens.card);
        painter.setPen(QPen(tokens.accent, 1.5));
        painter.drawRoundedRect(handle, uiDesign::scmRadiusChip, uiDesign::scmRadiusChip);
        painter.setPen(uiDesign::readableOn(tokens.card, tokens.text, tokens.text, uiDesign::scmTextMinimumRatio));
        painter.drawText(handle, Qt::AlignCenter, qsl("\u2194"));

        // Corner labels
        QFont badgeFont = font();
        badgeFont.setPointSize(uiDesign::typeSize(uiDesign::TypeStep::Caption));
        badgeFont.setWeight(QFont::DemiBold);
        painter.setFont(badgeFont);
        const auto drawCornerBadge = [&](const QPoint& topLeft, const QString& text) {
            const QFontMetrics fm(badgeFont);
            const QRect box(topLeft.x(), topLeft.y(), fm.horizontalAdvance(text) + 12, fm.height() + 6);
            painter.setPen(QPen(tokens.border, 1.0));
            painter.setBrush(tokens.card);
            painter.drawRoundedRect(box, uiDesign::scmRadiusChip, uiDesign::scmRadiusChip);
            painter.setPen(uiDesign::readableOn(tokens.card, tokens.text, tokens.text, uiDesign::scmTextMinimumRatio));
            painter.drawText(box, Qt::AlignCenter, text);
        };
        drawCornerBadge(QPoint(dst.left() + 8, dst.top() + 8), qsl("Before"));
        const QFontMetrics fm(badgeFont);
        const int afterBadgeW = fm.horizontalAdvance(qsl("After")) + 12;
        drawCornerBadge(QPoint(dst.right() - afterBadgeW - 8, dst.top() + 8), qsl("After"));
    }

    void mousePressEvent(QMouseEvent* pEvent) override
    {
        if (pEvent->button() == Qt::LeftButton) {
            mDragging = true;
            updateSplitFromX(pEvent->position().x());
            pEvent->accept();
        }
    }

    void mouseMoveEvent(QMouseEvent* pEvent) override
    {
        if (mDragging) {
            updateSplitFromX(pEvent->position().x());
            pEvent->accept();
        }
    }

    void mouseReleaseEvent(QMouseEvent* pEvent) override
    {
        if (pEvent->button() == Qt::LeftButton) {
            mDragging = false;
            pEvent->accept();
        }
    }

    void keyPressEvent(QKeyEvent* pEvent) override
    {
        if (pEvent->key() == Qt::Key_Left) {
            setSplitRatio(mSplitRatio - 0.05);
            pEvent->accept();
            return;
        }
        if (pEvent->key() == Qt::Key_Right) {
            setSplitRatio(mSplitRatio + 0.05);
            pEvent->accept();
            return;
        }
        QWidget::keyPressEvent(pEvent);
    }

private:
    void updateSplitFromX(const qreal x)
    {
        if (mImageRect.width() > 0) {
            setSplitRatio((x - mImageRect.left()) / static_cast<qreal>(mImageRect.width()));
        }
    }

    QImage mBefore;
    QImage mAfter;
    QRect mImageRect;
    qreal mSplitRatio = 0.5;
    bool mDragging = false;
};

} // namespace

QImage DevChatPanel::buildPixelDiffImage(const QImage& beforeImg, const QImage& afterImg, double* pChangedPercent)
{
    if (pChangedPercent) {
        *pChangedPercent = 0.0;
    }
    if (beforeImg.isNull() || afterImg.isNull()) {
        return {};
    }
    const QImage a = beforeImg.convertToFormat(QImage::Format_ARGB32);
    const QImage b = afterImg.convertToFormat(QImage::Format_ARGB32);
    const int w = qMax(a.width(), b.width());
    const int h = qMax(a.height(), b.height());
    QImage out(w, h, QImage::Format_ARGB32);
    const uiDesign::ThemeTokens tokens = uiDesign::themeTokens();
    const QColor diffInk = uiDesign::stateColor(uiDesign::scmStateHue_error, tokens.darkPage);
    const QRgb diffRgb = diffInk.rgb();

    qint64 changed = 0;
    const qint64 total = static_cast<qint64>(w) * static_cast<qint64>(h);
    constexpr int threshold = 6;
    for (int y = 0; y < h; ++y) {
        const QRgb* rowA = (y < a.height()) ? reinterpret_cast<const QRgb*>(a.constScanLine(y)) : nullptr;
        const QRgb* rowB = (y < b.height()) ? reinterpret_cast<const QRgb*>(b.constScanLine(y)) : nullptr;
        auto* rowOut = reinterpret_cast<QRgb*>(out.scanLine(y));
        for (int x = 0; x < w; ++x) {
            const bool inA = rowA && x < a.width();
            const bool inB = rowB && x < b.width();
            if (!inA || !inB) {
                rowOut[x] = diffRgb;
                ++changed;
                continue;
            }
            const QRgb pa = rowA[x];
            const QRgb pb = rowB[x];
            const int dr = std::abs(qRed(pa) - qRed(pb));
            const int dg = std::abs(qGreen(pa) - qGreen(pb));
            const int db = std::abs(qBlue(pa) - qBlue(pb));
            if (dr > threshold || dg > threshold || db > threshold) {
                rowOut[x] = diffRgb;
                ++changed;
            } else {
                const int lum = (qRed(pb) * 299 + qGreen(pb) * 587 + qBlue(pb) * 114) / 1000;
                const int dim = tokens.darkPage ? (lum / 2 + 18) : (lum / 2 + 115);
                rowOut[x] = qRgb(dim, dim, dim);
            }
        }
    }
    if (pChangedPercent && total > 0) {
        *pChangedPercent = (100.0 * static_cast<double>(changed)) / static_cast<double>(total);
    }
    return out;
}

void DevChatPanel::openBeforeAfterCompareDialog(const DevFeedbackMessage& message)
{
    const QString beforePath = (!message.cleanImagePath.isEmpty() && QFileInfo::exists(message.cleanImagePath)) ? message.cleanImagePath : message.annotatedImagePath;
    if (beforePath.isEmpty() || !QFileInfo::exists(beforePath)) {
        //: Error notice in Dev Chat when Before screenshot file is missing on disk
        setMcpNotice(tr("Could not find saved Before screenshot for %1.").arg(message.id), true);
        return;
    }
    const QImage beforeImg(beforePath);
    if (beforeImg.isNull()) {
        //: Error notice in Dev Chat when Before screenshot image could not be decoded
        setMcpNotice(tr("Could not load Before screenshot for %1.").arg(message.id), true);
        return;
    }

    const QList<QWidget*> exclude{this};
    QWidget* pTarget = nullptr;
    for (const QString& hint : {message.windowObjectName, message.windowTitle, message.windowClass}) {
        if (!hint.trimmed().isEmpty()) {
            pTarget = DevUiInspector::findTargetWindow(hint, exclude);
            if (pTarget) {
                break;
            }
        }
    }
    if (!pTarget) {
        pTarget = selectedTargetWindow();
    }
    if (!pTarget) {
        pTarget = DevUiInspector::findTargetWindow(QString(), exclude);
    }
    if (!pTarget) {
        //: Error notice in Dev Chat when no visible target window is open for Before/After comparison
        setMcpNotice(tr("No open Mudlet window was found to capture an After screenshot."), true);
        return;
    }

    auto pTargetPtr = QPointer<QWidget>(pTarget);
    auto pState =
            std::make_shared<QPair<QImage, QJsonObject>>(grabWindowClean(pTarget).toImage().convertToFormat(QImage::Format_ARGB32), DevUiInspector::inspectWindowWidgets(pTarget, QString(), true, 8));

    auto* pDlg = new QDialog(this);
    pDlg->setObjectName(qsl("devChatCompareDialog"));
    pDlg->setAttribute(Qt::WA_DeleteOnClose, true);
    //: Window title for the Dev Chat Before/After visual comparison dialog; %1 is window label
    pDlg->setWindowTitle(tr("Before / After \u2014 %1").arg(DevUiInspector::friendlyWindowLabel(pTarget)));
    pDlg->resize(1040, 680);

    const uiDesign::ThemeTokens tokens = uiDesign::themeTokens();
    const QColor mutedInk = uiDesign::readableOn(tokens.page, tokens.mutedText, tokens.text, uiDesign::scmTextMinimumRatio);
    const QColor chipCheckedBg = uiDesign::blend(tokens.card, tokens.accent, uiDesign::scmSoftWashStrength);
    const QColor chipCheckedInk = uiDesign::readableOn(chipCheckedBg, tokens.accentText, tokens.text, uiDesign::scmTextMinimumRatio);
    pDlg->setStyleSheet(uiDesign::buttonStyleSheet(tokens, uiDesign::inputContentHeight(pDlg))
                        + qsl("QDialog#devChatCompareDialog { background-color: %1; color: %2; }"
                              "QLabel[compareHeading=\"true\"] { color: %3; font-size: %4pt; font-weight: 600; }"
                              "QToolButton[compareMode=\"true\"] { background-color: %5; color: %3; border: 1px solid %6; border-radius: %7px; padding: 3px 10px; font-size: %4pt; }"
                              "QToolButton[compareMode=\"true\"]:hover { background-color: %8; color: %2; }"
                              "QToolButton[compareMode=\"true\"]:checked { background-color: %9; color: %10; border-color: %11; font-weight: 600; }")
                                  .arg(tokens.page.name(),
                                       tokens.text.name(),
                                       mutedInk.name(),
                                       QString::number(uiDesign::typeSize(uiDesign::TypeStep::Caption)),
                                       tokens.card.name(),
                                       tokens.border.name(),
                                       QString::number(uiDesign::scmRadiusChip),
                                       tokens.hoverSoft,
                                       chipCheckedBg.name(),
                                       chipCheckedInk.name(),
                                       tokens.accent.name()));

    auto* pRoot = new QVBoxLayout(pDlg);
    pRoot->setContentsMargins(12, 10, 12, 12);
    pRoot->setSpacing(8);

    auto* pTopBar = new QHBoxLayout();
    pTopBar->setSpacing(6);

    auto* pModeGroup = new QButtonGroup(pDlg);
    pModeGroup->setExclusive(true);

    //: Mode toggle in Before/After visual compare dialog showing both images side by side
    auto* pSideBtn = new QToolButton(pDlg);
    pSideBtn->setObjectName(qsl("devChatCompareSideBySideBtn"));
    pSideBtn->setProperty("compareMode", true);
    pSideBtn->setCheckable(true);
    pSideBtn->setChecked(true);
    pSideBtn->setText(tr("Side-by-side"));
    pModeGroup->addButton(pSideBtn, 0);
    pTopBar->addWidget(pSideBtn);

    //: Mode toggle in Before/After visual compare dialog switching between Before and After in place
    auto* pToggleBtn = new QToolButton(pDlg);
    pToggleBtn->setObjectName(qsl("devChatCompareToggleBtn"));
    pToggleBtn->setProperty("compareMode", true);
    pToggleBtn->setCheckable(true);
    pToggleBtn->setText(tr("Before / After toggle"));
    pModeGroup->addButton(pToggleBtn, 1);
    pTopBar->addWidget(pToggleBtn);

    //: Mode toggle in Before/After visual compare dialog showing a draggable split wipe curtain
    auto* pWipeBtn = new QToolButton(pDlg);
    pWipeBtn->setObjectName(qsl("devChatCompareWipeBtn"));
    pWipeBtn->setProperty("compareMode", true);
    pWipeBtn->setCheckable(true);
    pWipeBtn->setText(tr("Wipe slider"));
    pModeGroup->addButton(pWipeBtn, 2);
    pTopBar->addWidget(pWipeBtn);

    //: Mode toggle in Before/After visual compare dialog highlighting every changed pixel
    auto* pDiffBtn = new QToolButton(pDlg);
    pDiffBtn->setObjectName(qsl("devChatCompareDiffBtn"));
    pDiffBtn->setProperty("compareMode", true);
    pDiffBtn->setCheckable(true);
    pDiffBtn->setText(tr("Pixel diff"));
    pModeGroup->addButton(pDiffBtn, 3);
    pTopBar->addWidget(pDiffBtn);

    //: Button in Before/After toggle mode to flip instantaneously between the Before and After screenshots
    auto* pFlipBtn = new QPushButton(tr("Showing: After (Space to flip)"), pDlg);
    pFlipBtn->setObjectName(qsl("devChatCompareFlipBtn"));
    pFlipBtn->setAutoDefault(false);
    pFlipBtn->hide();
    pTopBar->addWidget(pFlipBtn);

    //: Button in Before/After compare dialog to snap a fresh live After screenshot
    auto* pRetakeBtn = new QPushButton(tr("Retake After"), pDlg);
    pRetakeBtn->setObjectName(qsl("devChatCompareRetakeBtn"));
    pRetakeBtn->setAutoDefault(false);
    pTopBar->addWidget(pRetakeBtn);

    pTopBar->addStretch();

    //: Primary button in Before/After compare dialog to stage the fresh After screenshot into the Dev Chat composer
    auto* pAttachBtn = new QPushButton(tr("Attach After to Dev Chat"), pDlg);
    pAttachBtn->setObjectName(qsl("devChatCompareAttachBtn"));
    pAttachBtn->setProperty(uiDesign::scmProp_primaryButton, true);
    pAttachBtn->setAutoDefault(false);
    pTopBar->addWidget(pAttachBtn);

    //: Close button in Before/After compare dialog
    auto* pCloseBtn = new QPushButton(tr("Close"), pDlg);
    pCloseBtn->setAutoDefault(false);
    connect(pCloseBtn, &QPushButton::clicked, pDlg, &QDialog::accept);
    pTopBar->addWidget(pCloseBtn);
    pRoot->addLayout(pTopBar);

    auto* pStack = new QStackedWidget(pDlg);
    pStack->setObjectName(qsl("devChatCompareStack"));

    // Page 0: Side-by-side view
    auto* pSplit = new QSplitter(Qt::Horizontal, pStack);
    auto makeImagePane = [](const QString& heading, const QString& labelObjName, QWidget* parent) -> QPair<QWidget*, QLabel*> {
        auto* pBox = new QWidget(parent);
        auto* pBoxLayout = new QVBoxLayout(pBox);
        pBoxLayout->setContentsMargins(0, 0, 0, 0);
        pBoxLayout->setSpacing(4);
        auto* pHeading = new QLabel(heading, pBox);
        pHeading->setProperty("compareHeading", true);
        pBoxLayout->addWidget(pHeading);
        auto* pScroll = new QScrollArea(pBox);
        pScroll->setWidgetResizable(true);
        auto* pImgLbl = new QLabel(pScroll);
        pImgLbl->setObjectName(labelObjName);
        pImgLbl->setAlignment(Qt::AlignCenter);
        pScroll->setWidget(pImgLbl);
        pBoxLayout->addWidget(pScroll, 1);
        return {pBox, pImgLbl};
    };

    const QString beforeTime = message.timestamp.isValid() ? message.timestamp.toLocalTime().toString(qsl("HH:mm")) : QString();
    //: Column heading above the original Before screenshot in the Dev Chat compare dialog; %1 is time string
    const QString beforeTitle = beforeTime.isEmpty() ? tr("Before") : tr("Before (%1)").arg(beforeTime);
    //: Column heading above the newly captured live After screenshot in the Dev Chat compare dialog
    const QString afterTitle = tr("After (live)");

    const auto beforePane = makeImagePane(beforeTitle, qsl("devChatCompareBeforeImg"), pSplit);
    const auto afterPane = makeImagePane(afterTitle, qsl("devChatCompareAfterImg"), pSplit);
    pSplit->addWidget(beforePane.first);
    pSplit->addWidget(afterPane.first);
    pSplit->setSizes({500, 500});
    pStack->addWidget(pSplit);

    // Page 1: Single-canvas Before / After toggle view
    auto* pTogglePage = new QWidget(pStack);
    auto* pToggleLayout = new QVBoxLayout(pTogglePage);
    pToggleLayout->setContentsMargins(0, 0, 0, 0);
    pToggleLayout->setSpacing(4);
    auto* pToggleHeading = new QLabel(afterTitle, pTogglePage);
    pToggleHeading->setObjectName(qsl("devChatCompareToggleTitle"));
    pToggleHeading->setProperty("compareHeading", true);
    pToggleLayout->addWidget(pToggleHeading);
    auto* pToggleScroll = new QScrollArea(pTogglePage);
    pToggleScroll->setWidgetResizable(true);
    auto* pToggleImg = new QLabel(pToggleScroll);
    pToggleImg->setObjectName(qsl("devChatCompareToggleImg"));
    pToggleImg->setAlignment(Qt::AlignCenter);
    pToggleScroll->setWidget(pToggleImg);
    pToggleLayout->addWidget(pToggleScroll, 1);
    pStack->addWidget(pTogglePage);

    // Page 2: Interactive Wipe slider curtain
    auto* pWipePage = new QWidget(pStack);
    auto* pWipeLayout = new QVBoxLayout(pWipePage);
    pWipeLayout->setContentsMargins(0, 0, 0, 0);
    pWipeLayout->setSpacing(4);
    //: Instruction heading above the draggable Before/After wipe curtain
    auto* pWipeHeading = new QLabel(tr("Drag curtain or use Left/Right arrows to compare Before vs After"), pWipePage);
    pWipeHeading->setProperty("compareHeading", true);
    pWipeLayout->addWidget(pWipeHeading);
    auto* pWipeCanvas = new DevImageWipeCanvas(pWipePage);
    pWipeLayout->addWidget(pWipeCanvas, 1);
    pStack->addWidget(pWipePage);

    // Page 3: Highlighted Pixel Diff view
    auto* pDiffPage = new QWidget(pStack);
    auto* pDiffLayout = new QVBoxLayout(pDiffPage);
    pDiffLayout->setContentsMargins(0, 0, 0, 0);
    pDiffLayout->setSpacing(4);
    auto* pDiffHeading = new QLabel(pDiffPage);
    pDiffHeading->setObjectName(qsl("devChatCompareDiffSummary"));
    pDiffHeading->setProperty("compareHeading", true);
    pDiffLayout->addWidget(pDiffHeading);
    auto* pDiffScroll = new QScrollArea(pDiffPage);
    pDiffScroll->setWidgetResizable(true);
    auto* pDiffImgLbl = new QLabel(pDiffScroll);
    pDiffImgLbl->setObjectName(qsl("devChatCompareDiffImg"));
    pDiffImgLbl->setAlignment(Qt::AlignCenter);
    pDiffScroll->setWidget(pDiffImgLbl);
    pDiffLayout->addWidget(pDiffScroll, 1);
    pStack->addWidget(pDiffPage);

    pRoot->addWidget(pStack, 1);

    auto pShowingAfter = std::make_shared<bool>(true);
    const auto refreshImages = [beforeImg, pState, beforePane, afterPane, pToggleHeading, pToggleImg, pWipeCanvas, pDiffHeading, pDiffImgLbl, pFlipBtn, beforeTitle, afterTitle, pShowingAfter]() {
        const QPixmap beforePix = QPixmap::fromImage(beforeImg);
        const QPixmap afterPix = QPixmap::fromImage(pState->first);
        beforePane.second->setPixmap(beforePix);
        afterPane.second->setPixmap(afterPix);
        pWipeCanvas->setImages(beforeImg, pState->first);
        double changedPct = 0.0;
        const QImage diffImg = DevChatPanel::buildPixelDiffImage(beforeImg, pState->first, &changedPct);
        pDiffImgLbl->setPixmap(QPixmap::fromImage(diffImg));
        //: Summary heading above the highlighted pixel diff view; %1 is percentage of changed pixels, %2x%3 is image size
        pDiffHeading->setText(tr("Pixel diff: %1% changed (%2\u00d7%3)").arg(QString::number(changedPct, 'f', 2)).arg(diffImg.width()).arg(diffImg.height()));
        if (*pShowingAfter) {
            pToggleHeading->setText(afterTitle);
            pToggleImg->setPixmap(afterPix);
            //: Flip button label when Before/After toggle view is currently displaying the After screenshot
            pFlipBtn->setText(tr("Showing: After (Space to flip)"));
        } else {
            pToggleHeading->setText(beforeTitle);
            pToggleImg->setPixmap(beforePix);
            //: Flip button label when Before/After toggle view is currently displaying the Before screenshot
            pFlipBtn->setText(tr("Showing: Before (Space to flip)"));
        }
    };
    refreshImages();

    connect(pModeGroup, &QButtonGroup::idToggled, pDlg, [pStack, pFlipBtn](const int id, const bool checked) {
        if (!checked) {
            return;
        }
        pStack->setCurrentIndex(id);
        pFlipBtn->setVisible(id == 1);
    });

    const auto flipBeforeAfter = [pStack, pShowingAfter, refreshImages]() {
        if (pStack->currentIndex() != 1) {
            return;
        }
        *pShowingAfter = !(*pShowingAfter);
        refreshImages();
    };
    connect(pFlipBtn, &QPushButton::clicked, pDlg, flipBeforeAfter);
    auto* pSpaceFlip = new QShortcut(QKeySequence(Qt::Key_Space), pDlg);
    connect(pSpaceFlip, &QShortcut::activated, pDlg, flipBeforeAfter);

    connect(pRetakeBtn, &QPushButton::clicked, pDlg, [pTargetPtr, pState, refreshImages]() {
        if (!pTargetPtr) {
            return;
        }
        pState->first = grabWindowClean(pTargetPtr.data()).toImage().convertToFormat(QImage::Format_ARGB32);
        pState->second = DevUiInspector::inspectWindowWidgets(pTargetPtr.data(), QString(), true, 8);
        refreshImages();
    });

    connect(pAttachBtn, &QPushButton::clicked, pDlg, [this, pDlg, pTargetPtr, pState]() {
        if (!pState->first.isNull()) {
            stageCapture(pTargetPtr.data(), pState->first, pState->first, QJsonArray(), pState->second);
        }
        pDlg->accept();
    });

    uiDesign::keepClickFocusOffControls(pDlg);
    pDlg->show();
}

void DevChatPanel::refreshMessages()
{
    if (!mpThreadLayout || !mpStore) {
        return;
    }
    mLiveDeliveryLabels.clear();
    while (mpThreadLayout->count() > 0) {
        QLayoutItem* pItem = mpThreadLayout->takeAt(0);
        if (pItem->widget()) {
            pItem->widget()->deleteLater();
        }
        delete pItem;
    }

    const QList<DevFeedbackMessage> msgs = mpStore->messages(mFilterOpenOnly ? qsl("open") : QString());
    if (msgs.isEmpty()) {
        //: Empty state guidance inside the Dev Chat thread when no feedback entries exist yet
        auto* pEmpty = new QLabel(tr("No feedback notes yet.\nClick \"Annotate Window\" (Ctrl+Shift+A) to draw directly on any Mudlet window, drop numbered pins, and capture widget metadata for your "
                                     "AI assistant over MCP."),
                                  mpThreadContent);
        pEmpty->setWordWrap(true);
        pEmpty->setAlignment(Qt::AlignCenter);
        pEmpty->setContentsMargins(16, 28, 16, 28);
        mpThreadLayout->addWidget(pEmpty);
        mpThreadLayout->addStretch();
        return;
    }

    // Build a lookup of which providers have answered each user message so delivery footers can name them.
    QHash<QString, QStringList> repliedByProviders;
    for (const DevFeedbackMessage& m : msgs) {
        if (m.role == qsl("assistant") && !m.errorReply && !m.inReplyTo.isEmpty() && !m.providerName.isEmpty()) {
            QStringList& list = repliedByProviders[m.inReplyTo];
            if (!list.contains(m.providerName)) {
                list.append(m.providerName);
            }
        }
    }

    for (const DevFeedbackMessage& msg : msgs) {
        const bool isAssistant = (msg.role == qsl("assistant"));
        auto* pCard = new QFrame(mpThreadContent);
        pCard->setObjectName(qsl("devChatCard_%1").arg(msg.id));
        if (isAssistant && msg.errorReply) {
            pCard->setProperty(scmProp_devErrorCard, true);
        } else {
            pCard->setProperty(isAssistant ? scmProp_devAssistant : scmProp_devCard, true);
        }

        auto* pCardLayout = new QVBoxLayout(pCard);
        pCardLayout->setContentsMargins(10, 8, 10, 8);
        pCardLayout->setSpacing(6);

        // Header line: author/provider · time · window + status or retry chip
        auto* pHeader = new QHBoxLayout();
        pHeader->setContentsMargins(0, 0, 0, 0);
        pHeader->setSpacing(6);
        //: Author tag for user vs AI assistant messages in Dev Chat
        const QString author = isAssistant ? (!msg.providerName.isEmpty() ? msg.providerName : tr("AI Dev")) : tr("You");
        const QString timeStr = msg.timestamp.toLocalTime().toString(qsl("HH:mm"));
        QString headerText = qsl("%1 \u00b7 %2").arg(author, timeStr);
        if (isAssistant && msg.errorReply) {
            //: Suffix added on an error card header in Dev Chat when an AI CLI provider failed
            headerText += qsl(" \u00b7 %1").arg(tr("error"));
        }
        if (!msg.windowTitle.isEmpty()) {
            headerText += qsl(" \u00b7 %1").arg(truncatedText(msg.windowTitle, 28));
        }
        auto* pMeta = new QLabel(headerText, pCard);
        if (isAssistant) {
            QString badgeKind = qsl("default");
            if (msg.errorReply) {
                badgeKind = qsl("error");
            } else if (msg.providerId == qsl("antigravity") || msg.providerId == qsl("claude") || msg.providerId == qsl("chatgpt")) {
                badgeKind = msg.providerId;
            }
            pMeta->setProperty("devProviderBadge", badgeKind);
        } else {
            QFont mf = pMeta->font();
            mf.setPointSize(uiDesign::typeSize(uiDesign::TypeStep::Caption));
            mf.setWeight(QFont::DemiBold);
            pMeta->setFont(mf);
        }
        pHeader->addWidget(pMeta, 1);

        if (!isAssistant) {
            const bool hasSavedCapture = (!msg.cleanImagePath.isEmpty() && QFileInfo::exists(msg.cleanImagePath)) || (!msg.annotatedImagePath.isEmpty() && QFileInfo::exists(msg.annotatedImagePath));
            if (hasSavedCapture) {
                auto* pCompareBtn = new QToolButton(pCard);
                pCompareBtn->setObjectName(qsl("devChatCompare_%1").arg(msg.id));
                pCompareBtn->setProperty(scmProp_devChip, true);
                //: Chip button on a user message card with a screenshot to snap a live After shot and compare Before vs After
                pCompareBtn->setText(tr("Compare"));
                //: Tooltip for the Before/After visual compare button on a user message card in Dev Chat
                pCompareBtn->setToolTip(utils::richText(tr("Capture a fresh screenshot of this window and compare Before vs After side-by-side or via toggle.")));
                connect(pCompareBtn, &QToolButton::clicked, this, [this, msg]() {
                    openBeforeAfterCompareDialog(msg);
                });
                pHeader->addWidget(pCompareBtn);
            }

            const bool activeNow = mpDispatcher && mpDispatcher->busy() && msg.deliveryState == qsl("dispatching");
            if (mpDispatcher && !activeNow) {
                auto* pResendBtn = new QToolButton(pCard);
                pResendBtn->setObjectName(qsl("devChatResend_%1").arg(msg.id));
                pResendBtn->setProperty(scmProp_devChip, true);
                //: Chip button on a user message in Dev Chat to re-send it to the currently selected AI provider (or All Providers)
                pResendBtn->setText(tr("Retry"));
                //: Tooltip for the Retry button on a user message card in Dev Chat
                pResendBtn->setToolTip(utils::richText(tr("Send this message and its screenshot again to the currently selected AI provider above.")));
                connect(pResendBtn, &QToolButton::clicked, this, [this, id = msg.id]() {
                    emit requestDispatchMessage(id, selectedProviderKey());
                });
                pHeader->addWidget(pResendBtn);
            }

            auto* pStatusBtn = new QToolButton(pCard);
            pStatusBtn->setProperty(scmProp_devChip, true);
            const bool resolved = (msg.status == qsl("resolved"));
            //: Status chip on a feedback item in Dev Chat
            pStatusBtn->setText(resolved ? tr("Resolved") : tr("Open"));
            pStatusBtn->setChecked(resolved);
            connect(pStatusBtn, &QToolButton::clicked, this, [this, id = msg.id, resolved]() {
                if (mpStore) {
                    mpStore->setMessageStatus(id, resolved ? qsl("open") : qsl("resolved"));
                }
            });
            pHeader->addWidget(pStatusBtn);

            if (!activeNow) {
                auto* pRemoveBtn = new QToolButton(pCard);
                pRemoveBtn->setObjectName(qsl("devChatRemove_%1").arg(msg.id));
                pRemoveBtn->setProperty(scmProp_devChip, true);
                pRemoveBtn->setText(qsl("\u00d7"));
                //: Accessible name for the button that removes a single user message and its replies in Dev Chat
                pRemoveBtn->setAccessibleName(tr("Remove message"));
                //: Tooltip for the button that removes a single user message and its replies in Dev Chat
                pRemoveBtn->setToolTip(utils::richText(tr("Remove this message and its replies")));
                connect(pRemoveBtn, &QToolButton::clicked, this, [this, id = msg.id]() {
                    if (mpStore) {
                        mpStore->removeMessage(id, true);
                    }
                });
                pHeader->addWidget(pRemoveBtn);
            }
        } else if (msg.errorReply) {
            const bool parentExists = !msg.inReplyTo.isEmpty() && !mpStore->messageById(msg.inReplyTo).id.isEmpty();
            if (parentExists && !msg.providerId.isEmpty()) {
                auto* pRetryBtn = new QToolButton(pCard);
                pRetryBtn->setObjectName(qsl("devChatRetry_%1").arg(msg.id));
                pRetryBtn->setProperty(scmProp_devChip, true);
                //: Retry button shown on a failed AI provider card in Dev Chat
                pRetryBtn->setText(tr("Retry"));
                connect(pRetryBtn, &QToolButton::clicked, this, [this, errId = msg.id, origId = msg.inReplyTo, provId = msg.providerId]() {
                    if (mpStore) {
                        mpStore->removeMessage(errId);
                    }
                    emit requestDispatchMessage(origId, provId);
                });
                pHeader->addWidget(pRetryBtn);

                auto* pRemoveBtn = new QToolButton(pCard);
                pRemoveBtn->setObjectName(qsl("devChatRemove_%1").arg(msg.id));
                pRemoveBtn->setProperty(scmProp_devChip, true);
                pRemoveBtn->setText(qsl("\u00d7"));
                //: Accessible name for the button that removes a single reply in Dev Chat
                pRemoveBtn->setAccessibleName(tr("Remove reply"));
                //: Tooltip for the button that removes a single reply in Dev Chat
                pRemoveBtn->setToolTip(utils::richText(tr("Remove this reply")));
                connect(pRemoveBtn, &QToolButton::clicked, this, [this, id = msg.id]() {
                    if (mpStore) {
                        mpStore->removeMessage(id);
                    }
                });
                pHeader->addWidget(pRemoveBtn);
            } else {
                auto* pDismissBtn = new QToolButton(pCard);
                pDismissBtn->setObjectName(qsl("devChatDismiss_%1").arg(msg.id));
                pDismissBtn->setProperty(scmProp_devChip, true);
                //: Dismiss button shown on an orphaned error card whose original message was already cleared
                pDismissBtn->setText(tr("Dismiss"));
                connect(pDismissBtn, &QToolButton::clicked, this, [this, errId = msg.id]() {
                    if (mpStore) {
                        mpStore->removeMessage(errId);
                    }
                });
                pHeader->addWidget(pDismissBtn);
            }
        } else {
            const bool parentExists = !msg.inReplyTo.isEmpty() && !mpStore->messageById(msg.inReplyTo).id.isEmpty();
            const bool providerAvailable = mpDispatcher && !msg.providerId.isEmpty() && mpDispatcher->providerById(msg.providerId).available;
            const bool multiProviderThread = !msg.inReplyTo.isEmpty() && repliedByProviders.value(msg.inReplyTo).size() > 1;
            const bool readOnlyMode = mpDispatcher && !mpDispatcher->allowCodeEdits();
            if (parentExists && providerAvailable && (multiProviderThread || readOnlyMode)) {
                auto* pApplyBtn = new QToolButton(pCard);
                pApplyBtn->setObjectName(qsl("devChatApply_%1").arg(msg.id));
                pApplyBtn->setProperty(scmProp_devChip, true);
                //: Action chip on a read-only or All Providers AI reply card in Dev Chat to apply that specific provider's plan in edit mode
                pApplyBtn->setText(tr("Apply"));
                const QString provLabel = !msg.providerName.isEmpty() ? msg.providerName : tr("AI");
                //: Tooltip for the Apply button on an AI reply card; %1 is provider display name
                pApplyBtn->setToolTip(utils::richText(tr("Apply this plan in edit mode using %1.").arg(provLabel)));
                connect(pApplyBtn, &QToolButton::clicked, this, [this, id = msg.id]() {
                    emit requestApplyPlan(id);
                });
                pHeader->addWidget(pApplyBtn);

                auto* pApplyVerifyBtn = new QToolButton(pCard);
                pApplyVerifyBtn->setObjectName(qsl("devChatApplyVerify_%1").arg(msg.id));
                pApplyVerifyBtn->setProperty(scmProp_devChip, true);
                //: Action chip on an AI reply card to apply the plan, run targeted tests, rebuild/relaunch, and open Before/After Compare automatically
                pApplyVerifyBtn->setText(tr("Apply && Verify"));
                //: Tooltip for the Apply & Verify button on an AI reply card; %1 is provider display name
                pApplyVerifyBtn->setToolTip(utils::richText(tr("Apply this plan with %1, run targeted tests, rebuild & relaunch, and auto-open Before/After Compare.").arg(provLabel)));
                connect(pApplyVerifyBtn, &QToolButton::clicked, this, [this, id = msg.id]() {
                    emit requestApplyAndVerifyPlan(id);
                });
                pHeader->addWidget(pApplyVerifyBtn);
            }

            auto* pRemoveBtn = new QToolButton(pCard);
            pRemoveBtn->setObjectName(qsl("devChatRemove_%1").arg(msg.id));
            pRemoveBtn->setProperty(scmProp_devChip, true);
            pRemoveBtn->setText(qsl("\u00d7"));
            //: Accessible name for the button that removes a single reply in Dev Chat
            pRemoveBtn->setAccessibleName(tr("Remove reply"));
            //: Tooltip for the button that removes a single reply in Dev Chat
            pRemoveBtn->setToolTip(utils::richText(tr("Remove this reply")));
            connect(pRemoveBtn, &QToolButton::clicked, this, [this, id = msg.id]() {
                if (mpStore) {
                    mpStore->removeMessage(id);
                }
            });
            pHeader->addWidget(pRemoveBtn);
        }
        pCardLayout->addLayout(pHeader);

        // Message body (render non-error AI replies as themed Markdown with clickable file/web links)
        if (!msg.text.isEmpty()) {
            auto* pBody = new QLabel(pCard);
            pBody->setObjectName(qsl("devChatBody_%1").arg(msg.id));
            pBody->setWordWrap(true);
            if (isAssistant && !msg.errorReply) {
                pBody->setTextFormat(Qt::RichText);
                pBody->setText(markdownToRichHtml(msg.text));
                pBody->setOpenExternalLinks(false);
                pBody->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::LinksAccessibleByMouse);
                connect(pBody, &QLabel::linkActivated, this, [](const QString& href) {
                    const QUrl url(href);
                    if (url.isLocalFile()) {
                        // Strip #L123 line-number fragment so desktop file/editor handlers open the file cleanly
                        QDesktopServices::openUrl(QUrl::fromLocalFile(url.toLocalFile()));
                    } else if (url.isValid()) {
                        QDesktopServices::openUrl(url);
                    }
                });
            } else {
                pBody->setTextFormat(Qt::PlainText);
                pBody->setText(msg.text);
                pBody->setTextInteractionFlags(Qt::TextSelectableByMouse);
            }
            pCardLayout->addWidget(pBody);
        }

        // Pin callout notes summary
        QStringList pinLines;
        for (const QJsonValue& val : msg.annotations) {
            const QJsonObject obj = val.toObject();
            const int num = obj.value(qsl("badgeNumber")).toInt();
            const QString note = obj.value(qsl("note")).toString();
            const QString widgetTag = DevUiInspector::widgetSummaryTag(obj.value(qsl("widgetHit")).toObject());
            if (!note.isEmpty() || !widgetTag.isEmpty()) {
                pinLines.append(qsl("#%1 %2%3").arg(num).arg(note, !widgetTag.isEmpty() ? qsl(" (%1)").arg(widgetTag) : QString()));
            }
        }
        if (!pinLines.isEmpty()) {
            auto* pPins = new QLabel(pinLines.join(QLatin1Char('\n')), pCard);
            QFont pf = pPins->font();
            pf.setPointSize(uiDesign::typeSize(uiDesign::TypeStep::Caption));
            pPins->setFont(pf);
            pPins->setWordWrap(true);
            pPins->setTextInteractionFlags(Qt::TextSelectableByMouse);
            pCardLayout->addWidget(pPins);
        }

        // Clickable screenshot thumbnail
        const QString thumbPath = !msg.annotatedImagePath.isEmpty() ? msg.annotatedImagePath : msg.cleanImagePath;
        if (!thumbPath.isEmpty() && QFileInfo::exists(thumbPath)) {
            const QPixmap pix(thumbPath);
            if (!pix.isNull()) {
                auto* pThumbBtn = new QToolButton(pCard);
                pThumbBtn->setIcon(QIcon(pix.scaled(360, 200, Qt::KeepAspectRatio, Qt::SmoothTransformation)));
                pThumbBtn->setIconSize(QSize(340, 180));
                pThumbBtn->setToolButtonStyle(Qt::ToolButtonIconOnly);
                //: Tooltip on screenshot thumbnail in Dev Chat
                pThumbBtn->setToolTip(utils::richText(tr("Click to inspect full-size annotated & clean screenshot")));
                connect(pThumbBtn, &QToolButton::clicked, this, [this, msg]() {
                    openImagePreviewDialog(qsl("%1 — %2").arg(msg.id, msg.windowTitle), msg.annotatedImagePath, msg.cleanImagePath);
                });
                pCardLayout->addWidget(pThumbBtn);
            }
        }

        // Delivery lifecycle footer on user messages so it's always clear whether the AI has read or replied
        if (!isAssistant) {
            QString stateKey = msg.deliveryState;
            if (stateKey.isEmpty()) {
                stateKey = (msg.status == qsl("resolved")) ? qsl("replied") : qsl("saved");
            }
            if (msg.status == qsl("resolved") && stateKey == qsl("saved")) {
                stateKey = qsl("replied");
            }
            QString deliveryText;
            if (stateKey == qsl("replied")) {
                const QStringList responders = repliedByProviders.value(msg.id);
                if (msg.status == qsl("resolved")) {
                    //: Delivery status footer on a user message in Dev Chat after the AI replied and resolved it
                    deliveryText = tr("\u2713 Replied & resolved");
                } else if (!responders.isEmpty()) {
                    //: Delivery status footer naming which local AI providers replied to this message; %1 is comma-separated provider names
                    deliveryText = tr("\u2713 Replied by %1").arg(responders.join(qsl(", ")));
                } else {
                    //: Delivery status footer on a user message in Dev Chat after the AI replied
                    deliveryText = tr("\u2713 Replied by AI");
                }
            } else if (stateKey == qsl("dispatching")) {
                if (mpDispatcher && mpDispatcher->busy()) {
                    const QString liveLine = mpDispatcher->runningProgressForMessage(msg.id);
                    if (!liveLine.isEmpty()) {
                        deliveryText = qsl("\u27f3 %1").arg(liveLine);
                    } else {
                        const QString targets = msg.dispatchedProviders.isEmpty() ? tr("AI") : msg.dispatchedProviders.join(qsl(", "));
                        //: Delivery status footer on a user message while local AI harnesses are actively processing it; %1 is provider names
                        deliveryText = tr("\u27f3 Sent to %1 \u00b7 Waiting for reply\u2026").arg(targets);
                    }
                } else {
                    stateKey = qsl("saved");
                    //: Delivery status footer on a user message whose prior AI dispatch was interrupted or cancelled
                    deliveryText = tr("\u25cf Saved to inbox \u00b7 Click Retry to run again");
                }
            } else if (stateKey == qsl("seen")) {
                const QString seenStr = msg.seenAt.isValid() ? msg.seenAt.toLocalTime().toString(qsl("HH:mm")) : QString();
                //: Delivery status footer on a user message in Dev Chat once an MCP client has fetched it; %1 is local HH:mm time
                deliveryText = seenStr.isEmpty() ? tr("\u2713 Seen by AI via MCP") : tr("\u2713 Seen by AI via MCP \u00b7 %1").arg(seenStr);
            } else {
                //: Delivery status footer on a user message in Dev Chat saved to disk but not yet fetched by an AI client
                deliveryText = tr("\u25cf Saved to inbox \u00b7 Waiting for AI");
            }
            auto* pDelivery = new QLabel(deliveryText, pCard);
            pDelivery->setObjectName(qsl("devChatDelivery_%1").arg(msg.id));
            pDelivery->setProperty("devDelivery", stateKey);
            if (stateKey == qsl("dispatching")) {
                mLiveDeliveryLabels.insert(msg.id, pDelivery);
            }
            //: Tooltip explaining the message delivery lifecycle in Dev Chat
            pDelivery->setToolTip(utils::richText(tr("Saved in %1. Updates to 'Seen by AI' when an MCP client reads it, and 'Replied' when the AI responds.").arg(mpStore->chatFilePath())));
            pCardLayout->addWidget(pDelivery);
        }

        mpThreadLayout->addWidget(pCard);
    }

    mpThreadLayout->addStretch();
    QTimer::singleShot(0, this, [this]() {
        if (mpThreadScroll && mpThreadScroll->verticalScrollBar()) {
            mpThreadScroll->verticalScrollBar()->setValue(mpThreadScroll->verticalScrollBar()->maximum());
        }
    });
}

// ============================================================================
// DevFeedbackPill
// ============================================================================

DevFeedbackPill::DevFeedbackPill(QWidget* parent)
: QWidget(parent)
{
    setObjectName(qsl("devFeedbackLauncherPill"));
    setFocusPolicy(Qt::NoFocus);
    setAttribute(Qt::WA_StyledBackground, false);

    auto* pOuter = new QHBoxLayout(this);
    pOuter->setContentsMargins(0, 0, 0, 0);

    mpFrame = new QFrame(this);
    mpFrame->setObjectName(qsl("devFeedbackPillFrame"));
    mpFrame->setCursor(Qt::OpenHandCursor);
    mpFrameLayout = new QHBoxLayout(mpFrame);
    mpFrameLayout->setContentsMargins(6, 5, 8, 5);
    mpFrameLayout->setSpacing(6);

    mpDragHandle = new QLabel(qsl("\u22ee"), mpFrame);
    mpDragHandle->setObjectName(qsl("devPillDragHandle"));
    mpDragHandle->setCursor(Qt::OpenHandCursor);
    mpFrameLayout->addWidget(mpDragHandle);

    //: Floating pill button to start annotating the active Mudlet window
    mpAnnotateBtn = new QToolButton(mpFrame);
    mpAnnotateBtn->setObjectName(qsl("devPillAnnotateBtn"));
    mpAnnotateBtn->setProperty(scmProp_devChip, true);
    mpAnnotateBtn->setFocusPolicy(Qt::NoFocus);
    mpAnnotateBtn->setCursor(Qt::ArrowCursor);
    mpAnnotateBtn->setText(tr("Annotate"));
    //: Tooltip for floating Annotate pill button
    mpAnnotateBtn->setToolTip(utils::richText(tr("Draw annotations on the active Mudlet window (Ctrl+Shift+A)")));
    connect(mpAnnotateBtn, &QToolButton::clicked, this, &DevFeedbackPill::annotateClicked);
    mpFrameLayout->addWidget(mpAnnotateBtn);

    //: Floating pill button to open the integrated Dev Chat & MCP drawer
    mpChatBtn = new QToolButton(mpFrame);
    mpChatBtn->setObjectName(qsl("devPillChatBtn"));
    mpChatBtn->setProperty(scmProp_devChip, true);
    mpChatBtn->setFocusPolicy(Qt::NoFocus);
    mpChatBtn->setCursor(Qt::ArrowCursor);
    mpChatBtn->setText(tr("Dev Chat"));
    //: Tooltip for floating Dev Chat pill button
    mpChatBtn->setToolTip(utils::richText(tr("Open Mudlet Dev Chat & MCP panel (Ctrl+Shift+D)")));
    connect(mpChatBtn, &QToolButton::clicked, this, &DevFeedbackPill::chatClicked);
    mpFrameLayout->addWidget(mpChatBtn);

    mpDockBtn = new QToolButton(mpFrame);
    mpDockBtn->setObjectName(qsl("devPillDockBtn"));
    mpDockBtn->setProperty(scmProp_devChip, true);
    mpDockBtn->setCheckable(true);
    mpDockBtn->setAutoRaise(true);
    mpDockBtn->setFocusPolicy(Qt::NoFocus);
    mpDockBtn->setCursor(Qt::ArrowCursor);
    mpDockBtn->setIconSize(QSize(14, 14));
    connect(mpDockBtn, &QToolButton::clicked, this, [this]() {
        emit dockToggleRequested(!mDocked);
    });
    mpFrameLayout->addWidget(mpDockBtn);

    pOuter->addWidget(mpFrame);

    setContextMenuPolicy(Qt::CustomContextMenu);
    connect(this, &QWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
        const uiDesign::ThemeTokens tokens = uiDesign::themeTokens();
        QMenu menu(this);
        menu.setObjectName(qsl("devFeedbackPillContextMenu"));
        menu.setStyleSheet(uiDesign::menuStyleSheet(tokens));
        //: Context menu item on the Annotate / Dev Chat pill to dock or undock it from the main toolbar
        QAction* pDockAct = menu.addAction(mDocked ? tr("Undock to floating pill") : tr("Dock in main toolbar"));
        pDockAct->setObjectName(qsl("devPillMenuToggleDock"));
        connect(pDockAct, &QAction::triggered, this, [this]() {
            emit dockToggleRequested(!mDocked);
        });
        menu.addSeparator();
        //: Context menu item on the Annotate / Dev Chat pill to hide it and stop showing it automatically on startup
        QAction* pHideStartupAct = menu.addAction(tr("Hide pill (don't show on startup)"));
        pHideStartupAct->setObjectName(qsl("devPillMenuHideOnStartup"));
        connect(pHideStartupAct, &QAction::triggered, this, &DevFeedbackPill::hideOnStartupRequested);
        menu.exec(mapToGlobal(pos));
    });

    if (auto* pSettings = MudletApp::getQSettings(); pSettings && pSettings->contains(QLatin1String(scmSettingsKey_pillRelPos))) {
        const QPointF saved = pSettings->value(QLatin1String(scmSettingsKey_pillRelPos)).toPointF();
        mCustomRelPos = QPointF(qBound(0.0, saved.x(), 1.0), qBound(0.0, saved.y(), 1.0));
        mHasCustomRelPos = true;
    }

    updateDockControlState();
    restyle();
    adjustSize();
    if (parent) {
        attachToHostWindow(parent);
    }
}

void DevFeedbackPill::updateDockControlState()
{
    if (mpDockBtn) {
        const QSignalBlocker blocker(mpDockBtn);
        mpDockBtn->setChecked(mDocked);
        if (mDocked) {
            //: Tooltip for button on Dev Chat pill when docked in the main toolbar
            mpDockBtn->setToolTip(utils::richText(tr("Undock to floating pill")));
            //: Accessible name for button on Dev Chat pill when docked in the main toolbar
            mpDockBtn->setAccessibleName(tr("Undock to floating pill"));
        } else {
            //: Tooltip for button on floating Dev Chat pill to dock it into the main toolbar
            mpDockBtn->setToolTip(utils::richText(tr("Dock in main toolbar")));
            //: Accessible name for button on floating Dev Chat pill to dock it into the main toolbar
            mpDockBtn->setAccessibleName(tr("Dock in main toolbar"));
        }
    }
    if (mpDragHandle) {
        if (mDocked) {
            //: Tooltip for drag handle on the Dev Chat pill while docked in the main toolbar
            mpDragHandle->setToolTip(utils::richText(tr("Drag out of the toolbar to undock into a floating pill")));
        } else {
            //: Tooltip for drag handle on the floating Dev Chat pill
            mpDragHandle->setToolTip(utils::richText(tr("Drag to reposition, or drop onto the main toolbar to dock")));
        }
    }
}

QToolBar* DevFeedbackPill::dockedToolBar() const
{
    return mpDockedToolBar.data();
}

void DevFeedbackPill::setDockedInToolBar(const bool docked, QToolBar* pToolBar, const bool persistSetting)
{
    if (docked && pToolBar) {
        if (mDocked && mpDockedToolBar == pToolBar) {
            updateDockControlState();
            if (!mSuppressedForOverlay) {
                show();
            }
            return;
        }
        if (mDocked) {
            setDockedInToolBar(false, nullptr, false);
        }
        if (mpHostWindow) {
            mpHostWindow->removeEventFilter(this);
        }
        mDocked = true;
        mDragging = false;
        mPendingUndockDrag = false;
        mpDockedToolBar = pToolBar;
        mpHostWindow = pToolBar->window();

        // Bare QWidget with no layout so ToolBarOverflow::countedActions() skips it
        mpToolBarSpacer = new QWidget(pToolBar);
        mpToolBarSpacer->setObjectName(qsl("devFeedbackToolBarSpacer"));
        mpToolBarSpacer->setMinimumWidth(0);
        mpToolBarSpacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
        mpToolBarSpacer->setAttribute(Qt::WA_TransparentForMouseEvents);
        mpToolBarSpacerAction = pToolBar->addWidget(mpToolBarSpacer);

        // Wrapper owns the QWidgetAction lifetime so undocking never deletes this pill
        mpToolBarHost = new QWidget(pToolBar);
        mpToolBarHost->setObjectName(qsl("devFeedbackToolBarHost"));
        auto* pHostLayout = new QHBoxLayout(mpToolBarHost);
        pHostLayout->setContentsMargins(0, 0, 0, 0);
        pHostLayout->setSpacing(0);
        pHostLayout->addWidget(this);
        mpToolBarPillAction = pToolBar->addWidget(mpToolBarHost);

        if (persistSetting) {
            if (auto* pSettings = MudletApp::getQSettings()) {
                pSettings->setValue(QLatin1String(scmSettingsKey_pillDocked), true);
            }
        }
        updateDockControlState();
        restyle();
        adjustSize();
        setVisible(!mSuppressedForOverlay);
        if (auto* pMudlet = mudlet::self(); pMudlet && pMudlet->mpMainToolBar == pToolBar) {
            pMudlet->fitMainToolBar();
        }
        return;
    }

    if (persistSetting) {
        if (auto* pSettings = MudletApp::getQSettings()) {
            pSettings->setValue(QLatin1String(scmSettingsKey_pillDocked), false);
        }
    }
    if (!mDocked) {
        updateDockControlState();
        return;
    }

    mDocked = false;
    mPendingUndockDrag = false;
    QPointer<QToolBar> pOldBar = mpDockedToolBar;
    QPointer<QWidget> pOldHost = mpToolBarHost;
    QPointer<QAction> pOldSpacerAction = mpToolBarSpacerAction;
    QPointer<QAction> pOldPillAction = mpToolBarPillAction;
    mpDockedToolBar = nullptr;
    mpToolBarHost = nullptr;
    mpToolBarSpacer = nullptr;
    mpToolBarSpacerAction = nullptr;
    mpToolBarPillAction = nullptr;
    mpHostWindow = nullptr;

    if (pOldHost && pOldHost->layout()) {
        pOldHost->layout()->removeWidget(this);
    }
    setParent(nullptr);
    if (pOldBar) {
        if (pOldPillAction) {
            pOldBar->removeAction(pOldPillAction);
        }
        if (pOldSpacerAction) {
            pOldBar->removeAction(pOldSpacerAction);
        }
    }
    if (pOldPillAction) {
        pOldPillAction->deleteLater();
    }
    if (pOldSpacerAction) {
        pOldSpacerAction->deleteLater();
    }

    updateDockControlState();
    restyle();
    adjustSize();
    if (auto* pMudlet = mudlet::self(); pMudlet && pMudlet->mpMainToolBar == pOldBar) {
        pMudlet->fitMainToolBar();
    }
}

void DevFeedbackPill::attachToHostWindow(QWidget* pHost)
{
    if (mDocked) {
        return;
    }
    if (pHost) {
        const Qt::WindowType winType = pHost->windowType();
        if ((winType != Qt::Window && winType != Qt::Dialog) || pHost->windowFlags().testFlag(Qt::WindowDoesNotAcceptFocus) || pHost->testAttribute(Qt::WA_ShowWithoutActivating)
            || pHost->inherits("QTipLabel")) {
            return;
        }
    }
    if (mpHostWindow == pHost) {
        if (pHost) {
            repositionInHost();
            if (!mSuppressedForOverlay && pHost->isVisible()) {
                show();
                raise();
            }
        }
        return;
    }

    if (mpHostWindow) {
        mpHostWindow->removeEventFilter(this);
    }
    mpHostWindow = pHost;
    setParent(pHost);

    if (!pHost) {
        hide();
        return;
    }

    pHost->installEventFilter(this);
    restyle();
    repositionInHost();
    if (!mSuppressedForOverlay && pHost->isVisible()) {
        show();
        raise();
    } else {
        hide();
    }
}

void DevFeedbackPill::setSuppressedForOverlay(const bool suppressed)
{
    if (mSuppressedForOverlay == suppressed) {
        return;
    }
    mSuppressedForOverlay = suppressed;
    if (mDocked) {
        setVisible(!mSuppressedForOverlay);
        return;
    }
    if (mSuppressedForOverlay) {
        hide();
    } else if (mpHostWindow && mpHostWindow->isVisible()) {
        repositionInHost();
        show();
        raise();
    }
}

void DevFeedbackPill::repositionInHost()
{
    if (mDocked) {
        adjustSize();
        return;
    }
    if (!mpHostWindow) {
        return;
    }
    adjustSize();
    constexpr int margin = 10;
    const int hostW = mpHostWindow->width();
    const int hostH = mpHostWindow->height();
    const int maxX = qMax(margin, hostW - width() - margin);
    const int maxY = qMax(margin, hostH - height() - margin);

    int targetX = maxX;
    int targetY = maxY;
    if (mHasCustomRelPos) {
        targetX = qRound(margin + mCustomRelPos.x() * qMax(0, maxX - margin));
        targetY = qRound(margin + mCustomRelPos.y() * qMax(0, maxY - margin));
    } else if (qobject_cast<QDialog*>(mpHostWindow.data()) && hostW >= width() + 520) {
        // Sit centered in the empty bottom button gutter of dialogs (e.g. Profile Manager)
        targetX = (hostW - width()) / 2;
        targetY = hostH - height() - margin;
    } else {
        // Float near bottom-right above bottom controls / command line
        targetX = hostW - width() - 16;
        targetY = hostH - height() - 48;
    }

    move(qBound(margin, targetX, maxX), qBound(margin, targetY, maxY));
}

void DevFeedbackPill::scheduleRaise()
{
    if (mDocked || mRaisePending) {
        return;
    }
    mRaisePending = true;
    QTimer::singleShot(0, this, [this]() {
        mRaisePending = false;
        if (mDocked || !mpHostWindow || mSuppressedForOverlay || !isVisible()) {
            return;
        }
        // Keep below active annotation/spotlight overlays when present on the same host
        for (QObject* pChildObj : mpHostWindow->children()) {
            if (auto* pChild = qobject_cast<QWidget*>(pChildObj); pChild && pChild != this && pChild->isVisible() && isInternalDevOverlayClass(pChild)) {
                return;
            }
        }
        raise();
    });
}

void DevFeedbackPill::setUnreadReplies(const bool hasUnread)
{
    mHasUnread = hasUnread;
    if (mpChatBtn) {
        //: Floating pill Dev Chat label with unread dot when an AI reply arrived via MCP
        mpChatBtn->setText(mHasUnread ? tr("\u25cf Dev Chat") : tr("Dev Chat"));
    }
    restyle();
    if (mDocked) {
        if (auto* pMudlet = mudlet::self(); pMudlet && pMudlet->mpMainToolBar == mpDockedToolBar) {
            pMudlet->fitMainToolBar();
        }
    } else {
        repositionInHost();
    }
}

void DevFeedbackPill::restyle()
{
    const uiDesign::ThemeTokens tokens = uiDesign::themeTokens();
    const QColor frameFill = mDocked ? tokens.pane : tokens.card;
    const QColor frameBorder = mDocked ? tokens.border : tokens.accent;
    const QColor ink = uiDesign::readableOn(tokens.card, tokens.text, tokens.text, uiDesign::scmTextMinimumRatio);
    const QColor mutedInk = uiDesign::readableOn(frameFill, tokens.mutedText, tokens.text, uiDesign::scmTextMinimumRatio);
    if (mpFrameLayout) {
        if (mDocked) {
            mpFrameLayout->setContentsMargins(3, 2, 3, 2);
            mpFrameLayout->setSpacing(2);
        } else {
            mpFrameLayout->setContentsMargins(6, 5, 8, 5);
            mpFrameLayout->setSpacing(6);
        }
    }
    if (mpDockBtn) {
        mpDockBtn->setIconSize(mDocked ? QSize(12, 12) : QSize(14, 14));
        mpDockBtn->setIcon(uiDesign::tintedIcon(qsl(":/icons/menu-reattach-windows.svg"), tokens));
    }
    const int chipPadH = mDocked ? 4 : 9;
    const int captionPt = uiDesign::typeSize(uiDesign::TypeStep::Caption);
    const QString btnPad = mDocked ? qsl("2px 4px") : qsl("3px 9px");
    const QString dragPad = mDocked ? qsl("0 1px") : qsl("0 2px");
    const QString dockPad = mDocked ? qsl("2px 3px") : qsl("2px 4px");
    setStyleSheet(
            qsl("QFrame#devFeedbackPillFrame { background-color: %1; border: 1px solid %2; border-radius: %3px; }"
                "QLabel#devPillDragHandle { color: %10; background: transparent; font-weight: 700; padding: %15; }"
                "QFrame#devFeedbackPillFrame QToolButton[%4=\"true\"] { background-color: %11; color: %5; border: 1px solid %6; border-radius: %7px; padding: %12; font-size: %8pt; font-weight: 600; }"
                "QFrame#devFeedbackPillFrame QToolButton[%4=\"true\"]:hover { background-color: %9; color: %5; }"
                "QFrame#devFeedbackPillFrame QToolButton#devPillDockBtn { padding: %16; }"
                "QFrame#devFeedbackPillFrame QToolButton#devPillDockBtn:checked { background-color: %13; border-color: %14; }")
                    .arg(frameFill.name(),
                         frameBorder.name(),
                         QString::number(uiDesign::scmRadiusPanel),
                         QString::fromLatin1(scmProp_devChip),
                         ink.name(),
                         tokens.border.name(),
                         QString::number(uiDesign::scmRadiusChip),
                         QString::number(captionPt),
                         tokens.hoverSoft,
                         mutedInk.name(),
                         tokens.card.name(),
                         btnPad,
                         tokens.accentSoft,
                         tokens.accent.name(),
                         dragPad,
                         dockPad));

    // Bound chip QToolButtons to true text extent so Qt's 2-space padding doesn't bloat the docked pill
    auto fitPillChip = [chipPadH, captionPt](QToolButton* pBtn) {
        if (!pBtn) {
            return;
        }
        QFont f = pBtn->font();
        f.setPointSize(captionPt);
        f.setWeight(QFont::DemiBold);
        const int textW = QFontMetrics(f).size(Qt::TextShowMnemonic, pBtn->text()).width();
        pBtn->setMaximumWidth(textW + 2 * chipPadH + 6);
    };
    fitPillChip(mpAnnotateBtn);
    fitPillChip(mpChatBtn);
    if (mpToolBarHost) {
        mpToolBarHost->updateGeometry();
    }
}

bool DevFeedbackPill::eventFilter(QObject* pWatched, QEvent* pEvent)
{
    if (!mDocked && pWatched == mpHostWindow) {
        const QEvent::Type type = pEvent->type();
        if (type == QEvent::Resize || type == QEvent::Show) {
            repositionInHost();
            if (!mSuppressedForOverlay && mpHostWindow && mpHostWindow->isVisible()) {
                show();
                scheduleRaise();
            }
        } else if (type == QEvent::ChildAdded) {
            scheduleRaise();
        }
    }
    return QWidget::eventFilter(pWatched, pEvent);
}

void DevFeedbackPill::mousePressEvent(QMouseEvent* pEvent)
{
    if (pEvent->button() == Qt::LeftButton && mpHostWindow) {
        if (mDocked) {
            mPendingUndockDrag = true;
            mDockDragStartGlobal = pEvent->globalPosition().toPoint();
            pEvent->accept();
            return;
        }
        mDragging = true;
        mDragOffset = pEvent->globalPosition().toPoint() - pos();
        setCursor(Qt::ClosedHandCursor);
        raise();
        pEvent->accept();
        return;
    }
    QWidget::mousePressEvent(pEvent);
}

void DevFeedbackPill::mouseMoveEvent(QMouseEvent* pEvent)
{
    if (mDocked && mPendingUndockDrag && (pEvent->buttons() & Qt::LeftButton)) {
        const QPoint globalPos = pEvent->globalPosition().toPoint();
        if ((globalPos - mDockDragStartGlobal).manhattanLength() >= QApplication::startDragDistance()) {
            mPendingUndockDrag = false;
            const QPoint localPressOffset = pEvent->position().toPoint();
            emit dockToggleRequested(false);
            if (!mDocked && mpHostWindow) {
                const QPoint hostLocal = mpHostWindow->mapFromGlobal(globalPos) - localPressOffset;
                move(hostLocal);
                mDragOffset = globalPos - pos();
                mDragging = true;
                setCursor(Qt::ClosedHandCursor);
                raise();
            }
        }
        pEvent->accept();
        return;
    }
    if (mDragging && (pEvent->buttons() & Qt::LeftButton) && mpHostWindow) {
        constexpr int margin = 10;
        const int maxX = qMax(margin, mpHostWindow->width() - width() - margin);
        const int maxY = qMax(margin, mpHostWindow->height() - height() - margin);
        const QPoint nextPos = pEvent->globalPosition().toPoint() - mDragOffset;
        const int clampedX = qBound(margin, nextPos.x(), maxX);
        const int clampedY = qBound(margin, nextPos.y(), maxY);
        move(clampedX, clampedY);
        raise();

        const double spanX = static_cast<double>(qMax(1, maxX - margin));
        const double spanY = static_cast<double>(qMax(1, maxY - margin));
        mCustomRelPos = QPointF(qBound(0.0, (clampedX - margin) / spanX, 1.0), qBound(0.0, (clampedY - margin) / spanY, 1.0));
        mHasCustomRelPos = true;
        if (auto* pSettings = MudletApp::getQSettings()) {
            pSettings->setValue(QLatin1String(scmSettingsKey_pillRelPos), mCustomRelPos);
        }
        pEvent->accept();
        return;
    }
    QWidget::mouseMoveEvent(pEvent);
}

void DevFeedbackPill::mouseReleaseEvent(QMouseEvent* pEvent)
{
    if (pEvent->button() == Qt::LeftButton) {
        mPendingUndockDrag = false;
        if (mDragging) {
            mDragging = false;
            unsetCursor();
            if (auto* pMain = qobject_cast<mudlet*>(mpHostWindow.data()); pMain && pMain->mpMainToolBar && pMain->mpMainToolBar->isVisible()) {
                if (pMain->mpMainToolBar->geometry().adjusted(0, -4, 0, 8).contains(geometry().center())) {
                    emit dockToggleRequested(true);
                }
            }
            pEvent->accept();
            return;
        }
    }
    QWidget::mouseReleaseEvent(pEvent);
}

// ============================================================================
// DevFeedbackController & MCP Dev Tools
// ============================================================================

DevFeedbackController* DevFeedbackController::initialize(mudlet* pMudlet, const QString& storeBaseDir)
{
    if (!pMudlet) {
        return nullptr;
    }
    const auto scheduleReopen = [](DevFeedbackController* pCtrl) {
        const QString autoCompareId = qEnvironmentVariable("MUDLET_AUTO_COMPARE_MSG").trimmed();
        const bool reopen = qEnvironmentVariableIsSet("MUDLET_REOPEN_DEV_CHAT") || !autoCompareId.isEmpty();
        if (!reopen || !pCtrl) {
            return;
        }
        qunsetenv("MUDLET_REOPEN_DEV_CHAT");
        qunsetenv("MUDLET_AUTO_COMPARE_MSG");
        QTimer::singleShot(700, pCtrl, [pCtrl, autoCompareId]() {
            pCtrl->showChatPanel();
            if (!autoCompareId.isEmpty() && pCtrl->store() && pCtrl->chatPanel()) {
                const DevFeedbackMessage srcMsg = pCtrl->store()->messageById(autoCompareId);
                if (!srcMsg.id.isEmpty()) {
                    pCtrl->chatPanel()->openBeforeAfterCompareDialog(srcMsg);
                }
            }
        });
    };

    if (sInstance) {
        scheduleReopen(sInstance.data());
        return sInstance.data();
    }
    const QString dir = storeBaseDir.isEmpty() ? QDir(MudletApp::getMudletPath(enums::mainPath)).filePath(qsl("dev-feedback")) : storeBaseDir;
    auto* pController = new DevFeedbackController(dir, pMudlet);
    sInstance = pController;

    connect(pMudlet, &mudlet::signal_appearanceChanged, pController, &DevFeedbackController::applyAppearance);

    // Show the unobtrusive floating launcher pill only in interactive desktop sessions
    // (never in offscreen/minimal test runners, and honoring the user's startup preference).
    const QString platform = QGuiApplication::platformName();
    if (platform != qsl("offscreen") && platform != qsl("minimal") && !qEnvironmentVariableIsSet("MUDLET_DISABLE_DEV_PILL") && showLauncherPillOnStartup()) {
        QTimer::singleShot(600, pController, [pController]() {
            if (showLauncherPillOnStartup()) {
                pController->ensureLauncherPill();
            }
        });
    }
    scheduleReopen(pController);
    return pController;
}

DevFeedbackController* DevFeedbackController::instance()
{
    return sInstance.data();
}

DevFeedbackController::DevFeedbackController(const QString& storeBaseDir, QObject* parent)
: QObject(parent)
, mpStore(new DevFeedbackStore(storeBaseDir, this))
, mpAiDispatcher(new DevAiDispatcher(QDir(storeBaseDir).filePath(qsl("runs")), this))
{
    connect(mpAiDispatcher,
            &DevAiDispatcher::providerReplied,
            this,
            [this](const QString& inReplyTo, const QString& providerId, const QString& providerName, const QString& replyText, const bool errorReply) {
                if (!mpStore) {
                    return;
                }
                // Avoid a duplicate card if the provider already called dev_chat_reply over MCP with the same text.
                if (!errorReply && !inReplyTo.isEmpty()) {
                    const QList<DevFeedbackMessage> existing = mpStore->messages(qsl("all"));
                    for (qsizetype i = existing.size() - 1; i >= 0; --i) {
                        const DevFeedbackMessage& m = existing.at(i);
                        if (m.role == qsl("assistant") && m.inReplyTo == inReplyTo && m.text.trimmed() == replyText.trimmed()) {
                            return;
                        }
                    }
                }
                mpStore->appendAssistantReply(replyText, inReplyTo, false, providerId, providerName, errorReply);
                if (mpLauncherPill && (!mpChatPanel || !mpChatPanel->isVisible())) {
                    mpLauncherPill->setUnreadReplies(true);
                }
                if (mpChatPanel && !mpAiDispatcher->busy()) {
                    if (errorReply) {
                        if (inReplyTo == mPendingVerifyFollowUpId) {
                            mPendingVerifyFollowUpId.clear();
                            mPendingVerifySourceMsgId.clear();
                        }
                        //: Notice shown in Dev Chat when an AI CLI provider reported an error; %1 is provider name
                        mpChatPanel->setMcpNotice(tr("%1 returned an error \u2014 see card below to retry.").arg(providerName), true);
                    } else {
                        //: Notice shown in Dev Chat when all dispatched AI providers have replied
                        mpChatPanel->setMcpNotice(tr("Received response from %1.").arg(providerName), false);
                        if (!mPendingVerifyFollowUpId.isEmpty() && inReplyTo == mPendingVerifyFollowUpId) {
                            const QString compareMsgId = mPendingVerifySourceMsgId;
                            mPendingVerifyFollowUpId.clear();
                            mPendingVerifySourceMsgId.clear();
                            mpChatPanel->refreshWorkspaceDirtyStatus(true);
                            //: Notice in Dev Chat when Apply & Verify moves automatically from AI edit to targeted tests and rebuild
                            mpChatPanel->setMcpNotice(tr("Edit finished \u2014 running targeted tests before rebuild & compare\u2026"), false);
                            QTimer::singleShot(250, mpChatPanel.data(), [pPanel = mpChatPanel, compareMsgId]() {
                                if (pPanel) {
                                    pPanel->startApplyVerifyPipeline(compareMsgId);
                                }
                            });
                            return;
                        }
                    }
                    mpChatPanel->refreshWorkspaceDirtyStatus();
                }
            });

    // Any message left in 'dispatching' from a previous process exited mid-run; reset it to 'saved'
    // so it renders cleanly with a Retry action rather than looking permanently stuck.
    if (mpStore) {
        mpStore->resetStaleDispatching();
    }

    if (!isHeadlessTestPlatform()) {
        mpAiDispatcher->discoverProviders();
    } else {
        mpAiDispatcher->setSelectedProviderKey(QString::fromLatin1(DevAiDispatcher::scmProviderKeyManual));
    }

    if (auto* pApp = QCoreApplication::instance()) {
        pApp->installEventFilter(this);
    }
}

DevFeedbackController::~DevFeedbackController()
{
#ifdef INCLUDE_MCPSERVER
    if (mpMCPServer) {
        mpMCPServer->unregisterToolProvider(this);
    }
#endif
    if (mpChatPanel && MudletApp::getQSettings()) {
        MudletApp::getQSettings()->setValue(QLatin1String(scmSettingsKey_chatGeom), mpChatPanel->saveGeometry());
    }
    delete mpActiveOverlay.data();
    delete mpActiveSpotlight.data();
    delete mpChatPanel.data();
    delete mpLauncherPill.data();
    if (sInstance == this) {
        sInstance = nullptr;
    }
}

QList<QWidget*> DevFeedbackController::internalWidgets() const
{
    QList<QWidget*> list;
    if (mpChatPanel) {
        list.append(mpChatPanel.data());
    }
    if (mpLauncherPill) {
        list.append(mpLauncherPill.data());
    }
    if (mpActiveOverlay) {
        list.append(mpActiveOverlay.data());
    }
    if (mpActiveSpotlight) {
        list.append(mpActiveSpotlight.data());
    }
    return list;
}

void DevFeedbackController::ensureChatPanel()
{
    if (mpChatPanel) {
        return;
    }
    mpChatPanel = new DevChatPanel(mpStore, mpAiDispatcher, nullptr);
    connect(mpChatPanel, &DevChatPanel::requestAnnotateWindow, this, [this](QWidget* pTarget) {
        startAnnotation(pTarget);
    });
    connect(mpChatPanel, &DevChatPanel::requestQuickScreenshot, this, [this](QWidget* pTarget) {
        captureQuickScreenshot(pTarget);
    });
    connect(mpChatPanel, &DevChatPanel::requestCaptureDarkLightPair, this, [this](QWidget* pTarget) {
        captureDarkLightPair(pTarget);
    });
    connect(mpChatPanel, &DevChatPanel::requestDispatchMessage, this, [this](const QString& messageId, const QString& providerKey) {
        dispatchMessageToAi(messageId, providerKey);
    });
    connect(mpChatPanel, &DevChatPanel::requestApplyPlan, this, [this](const QString& assistantMessageId) {
        applyAssistantPlan(assistantMessageId, false);
    });
    connect(mpChatPanel, &DevChatPanel::requestApplyAndVerifyPlan, this, [this](const QString& assistantMessageId) {
        applyAssistantPlan(assistantMessageId, true);
    });
    connect(mpChatPanel, &DevChatPanel::requestFixErrorWithAi, this, [this](const QString& kind, const QString& fullLog) {
        fixErrorWithAi(kind, fullLog);
    });
    connect(mpChatPanel, &DevChatPanel::requestCancelAi, this, [this]() {
        if (mpAiDispatcher) {
            mpAiDispatcher->cancelAll();
            if (mpStore) {
                mpStore->resetStaleDispatching();
            }
            if (mpChatPanel) {
                //: Notice shown in Dev Chat after cancelling in-flight AI provider requests
                mpChatPanel->setMcpNotice(tr("Cancelled pending AI requests."), false);
            }
        }
    });
    connect(mpChatPanel, &DevChatPanel::requestConnectAntigravityMcp, this, [this]() {
#ifdef INCLUDE_MCPSERVER
        QString err;
        if (DevAiDispatcher::connectAntigravityMcp(TMCPBridge::mudletBinaryPath(), &err)) {
            if (mpChatPanel) {
                //: Confirmation shown in Dev Chat after adding Mudlet's --mcp-bridge to Antigravity's mcp_config.json
                mpChatPanel->setMcpNotice(tr("Linked Mudlet MCP bridge into ~/.gemini/config/mcp_config.json for Antigravity."), false);
            }
        } else if (mpChatPanel) {
            mpChatPanel->setMcpNotice(err.isEmpty() ? tr("Could not link Mudlet MCP into Antigravity config.") : err, true);
        }
#endif
    });
    connect(mpChatPanel, &DevChatPanel::requestToggleMcpServer, this, [this](const bool enable, const quint16 requestedPort) {
#ifdef INCLUDE_MCPSERVER
        if (!mudlet::self()) {
            return;
        }
        QString err;
        if (!enable) {
            mMcpAutoStartSuppressed = true;
            mudlet::self()->setMCPEnabled(false, requestedPort, err);
            if (auto* pSettings = MudletApp::getQSettings()) {
                pSettings->setValue(qsl("mcpServerEnabled"), false);
            }
            if (mpChatPanel) {
                mpChatPanel->setMcpNotice(QString(), false);
            }
            return;
        }
        mMcpAutoStartSuppressed = false;

        quint16 activePort = requestedPort;
        bool ok = mudlet::self()->setMCPEnabled(true, activePort, err);
        bool fellBack = false;
        // If the requested port is already held (e.g. by another Mudlet instance), automatically
        // scan the next 20 ports so clicking Start MCP works immediately without manual port hunting.
        if (!ok && mudlet::self()->mcpEndpoint().isEmpty()) {
            for (int offset = 1; offset <= 20; ++offset) {
                const int candidate = static_cast<int>(requestedPort) + offset;
                if (candidate > 65535) {
                    break;
                }
                QString tryErr;
                if (mudlet::self()->setMCPEnabled(true, static_cast<quint16>(candidate), tryErr)) {
                    activePort = static_cast<quint16>(candidate);
                    ok = true;
                    fellBack = true;
                    err.clear();
                    break;
                }
            }
        }
        if (ok) {
            if (auto* pSettings = MudletApp::getQSettings()) {
                pSettings->setValue(qsl("mcpServerEnabled"), true);
                pSettings->setValue(qsl("mcpServerPort"), activePort);
            }
            if (mpChatPanel) {
                if (fellBack) {
                    //: Notice shown in Dev Chat when the requested MCP port was busy and another free port was selected automatically; %1 is busy port, %2 is active port
                    mpChatPanel->setMcpNotice(tr("Port %1 was already in use \u2014 started on port %2 instead.").arg(requestedPort).arg(activePort), false);
                } else {
                    mpChatPanel->setMcpNotice(QString(), false);
                }
            }
        } else if (mpChatPanel) {
            const QString msg = !err.isEmpty() ? err : mudlet::self()->mcpLastError();
            //: Fallback error shown in Dev Chat when starting the MCP server failed without a detail string
            mpChatPanel->setMcpNotice(msg.isEmpty() ? tr("Could not start MCP server.") : msg, true);
        }
#else
        Q_UNUSED(enable)
        Q_UNUSED(requestedPort)
#endif
    });
}

bool DevFeedbackController::ensureMcpRunning()
{
#ifdef INCLUDE_MCPSERVER
    if (!mudlet::self()) {
        return false;
    }
    if (!mudlet::self()->mcpEndpoint().isEmpty()) {
        return true;
    }
    if (mMcpAutoStartSuppressed) {
        return false;
    }
    const quint16 requestedPort = mudlet::self()->mcpServerPort();
    quint16 activePort = requestedPort;
    QString err;
    bool ok = mudlet::self()->setMCPEnabled(true, activePort, err);
    if (!ok && mudlet::self()->mcpEndpoint().isEmpty()) {
        for (int offset = 1; offset <= 20; ++offset) {
            const int candidate = static_cast<int>(requestedPort) + offset;
            if (candidate > 65535) {
                break;
            }
            QString tryErr;
            if (mudlet::self()->setMCPEnabled(true, static_cast<quint16>(candidate), tryErr)) {
                activePort = static_cast<quint16>(candidate);
                ok = true;
                break;
            }
        }
    }
    if (ok) {
        if (auto* pSettings = MudletApp::getQSettings()) {
            pSettings->setValue(qsl("mcpServerEnabled"), true);
            pSettings->setValue(qsl("mcpServerPort"), activePort);
        }
    }
    if (mpChatPanel) {
        mpChatPanel->refreshMcpStatus();
    }
    return ok;
#else
    return false;
#endif
}

void DevFeedbackController::dispatchMessageToAi(const QString& messageId, const QString& providerKey)
{
    if (!mpStore || !mpAiDispatcher) {
        return;
    }
    const DevFeedbackMessage msg = mpStore->messageById(messageId);
    if (msg.id.isEmpty()) {
        if (mpChatPanel) {
            //: Error notice in Dev Chat when clicking Retry for a message that was already cleared from history
            mpChatPanel->setMcpNotice(tr("Cannot retry \u2014 the original message was cleared from history."), true);
        }
        return;
    }
    const QString key = providerKey.isEmpty() ? mpAiDispatcher->selectedProviderKey() : providerKey;
    if (key.isEmpty() || key == QLatin1String(DevAiDispatcher::scmProviderKeyManual)) {
        if (mpChatPanel) {
            //: Notice in Dev Chat when clicking Retry while the provider dropdown is set to Inbox only
            mpChatPanel->setMcpNotice(tr("Choose an AI provider above (not 'Inbox only') to send this message to AI."), true);
        }
        return;
    }

    bool mcpLive = false;
    QString bridgeBinary;
#ifdef INCLUDE_MCPSERVER
    if (mpStore && (!mpAiDispatcher || !mpAiDispatcher->busy())) {
        mpStore->resetStaleDispatching();
    }

    if (!isHeadlessTestPlatform()) {
        ensureMcpRunning();
    }
    mcpLive = mudlet::self() && !mudlet::self()->mcpEndpoint().isEmpty();
    bridgeBinary = TMCPBridge::mudletBinaryPath();
#endif

    const QStringList launched = mpAiDispatcher->dispatchMessage(msg, key, bridgeBinary, mcpLive);
    if (!launched.isEmpty()) {
        mpStore->markMessageDispatched(msg.id, launched);
        if (mpChatPanel) {
            //: Confirmation shown in Dev Chat right after dispatching a message to one or more local AI CLI providers; %1 is message ID, %2 is provider names
            mpChatPanel->setMcpNotice(tr("Sent %1 to %2\u2026").arg(msg.id, launched.join(qsl(", "))), false);
            mpChatPanel->refreshAiStatus();
        }
    } else if (mpChatPanel) {
        //: Warning shown in Dev Chat when user clicks Send with an AI provider selected that is not installed or enabled
        mpChatPanel->setMcpNotice(tr("Saved %1, but no enabled AI CLI matched '%2'. Check Options \u25be.").arg(msg.id, key), true);
    }
}

void DevFeedbackController::applyAssistantPlan(const QString& assistantMessageId, const bool autoVerify)
{
    if (!mpStore || !mpAiDispatcher) {
        return;
    }
    const DevFeedbackMessage reply = mpStore->messageById(assistantMessageId);
    if (reply.id.isEmpty() || reply.role != qsl("assistant") || reply.providerId.isEmpty()) {
        return;
    }
    const DevFeedbackMessage original = mpStore->messageById(reply.inReplyTo);
    const QString provName = !reply.providerName.isEmpty() ? reply.providerName : reply.providerId;
    //: User message appended in Dev Chat when clicking Apply on a read-only or All Providers reply; %1 is provider name
    const QString summaryText = autoVerify ? tr("Apply and verify the proposed changes from %1 above.").arg(provName) : tr("Apply the proposed changes from %1 above.").arg(provName);
    const DevFeedbackMessage followUp = mpStore->appendUserMessage(
            summaryText, original.windowTitle, original.windowClass, original.windowObjectName, original.windowSize, original.appearance, QImage(), QImage(), original.annotations, QJsonObject());
    if (autoVerify) {
        mPendingVerifyFollowUpId = followUp.id;
        mPendingVerifySourceMsgId = original.id;
    } else {
        mPendingVerifyFollowUpId.clear();
        mPendingVerifySourceMsgId.clear();
    }

    QStringList promptLines;
    promptLines << DevAiDispatcher::buildPrompt(original.id.isEmpty() ? followUp : original, false, true);
    promptLines << QString();
    promptLines << qsl("Previously, %1 proposed the following plan:").arg(provName);
    promptLines << reply.text;
    promptLines << QString();
    promptLines << qsl("Now apply that plan cleanly to the repository files, then concisely report the exact files you modified.");

    bool mcpLive = false;
    QString bridgeBinary;
#ifdef INCLUDE_MCPSERVER
    if (!isHeadlessTestPlatform()) {
        ensureMcpRunning();
    }
    mcpLive = mudlet::self() && !mudlet::self()->mcpEndpoint().isEmpty();
    bridgeBinary = TMCPBridge::mudletBinaryPath();
#endif

    const QStringList launched = mpAiDispatcher->dispatchMessage(followUp, reply.providerId, bridgeBinary, mcpLive, true, promptLines.join(QLatin1Char('\n')));
    if (!launched.isEmpty()) {
        mpStore->markMessageDispatched(followUp.id, launched);
        if (mpChatPanel) {
            //: Notice in Dev Chat when applying a provider's proposed plan in edit mode; %1 is provider display name
            mpChatPanel->setMcpNotice(tr("Applying plan with %1 in edit mode\u2026").arg(launched.join(qsl(", "))), false);
            mpChatPanel->refreshAiStatus();
        }
    } else if (mpChatPanel) {
        //: Error notice in Dev Chat when Apply failed because the provider CLI is not available
        mpChatPanel->setMcpNotice(tr("Could not launch %1 to apply this plan.").arg(provName), true);
    }
}

void DevFeedbackController::fixErrorWithAi(const QString& kind, const QString& fullLog)
{
    if (!mpStore || !mpAiDispatcher) {
        return;
    }
    const QString cleanLog = stripAnsiSequences(fullLog).trimmed();
    if (cleanLog.isEmpty()) {
        return;
    }

    QString targetProviderId;
    const QString selected = mpChatPanel ? mpChatPanel->selectedProviderKey() : mpAiDispatcher->selectedProviderKey();
    if (!selected.isEmpty() && selected != QLatin1String(DevAiDispatcher::scmProviderKeyAll) && selected != QLatin1String(DevAiDispatcher::scmProviderKeyManual)
        && mpAiDispatcher->providerById(selected).available) {
        targetProviderId = selected;
    } else if (const QList<DevAiProviderInfo> activeAll = mpAiDispatcher->activeAllProviders(); !activeAll.isEmpty()) {
        targetProviderId = activeAll.first().id;
    } else if (const QList<DevAiProviderInfo> installed = mpAiDispatcher->installedProviders(); !installed.isEmpty()) {
        targetProviderId = installed.first().id;
    }
    if (targetProviderId.isEmpty()) {
        if (mpChatPanel) {
            //: Error notice in Dev Chat when trying to send a build or test error to AI but no local AI CLI is installed
            mpChatPanel->setMcpNotice(tr("No local AI CLI provider is available to fix this error."), true);
        }
        return;
    }

    QStringList lines = cleanLog.split(QLatin1Char('\n'));
    if (lines.size() > 80) {
        lines = lines.mid(lines.size() - 80);
    }
    QString tail = lines.join(QLatin1Char('\n'));
    if (tail.size() > 6000) {
        tail = tail.right(6000);
    }

    const bool isTestError = (kind == qsl("test"));
    //: User message appended to Dev Chat when sending a failed build or test log to AI; %1 is the tail of the log
    const QString msgText = isTestError ? tr("Fix the targeted test failure below:\n```\n%1\n```").arg(tail) : tr("Fix the build error below:\n```\n%1\n```").arg(tail);
    const DevFeedbackMessage errMsg =
            mpStore->appendUserMessage(msgText, QString(), QString(), QString(), QSize(), DevUiInspector::currentAppearanceName(), QImage(), QImage(), QJsonArray(), QJsonObject());

    QStringList promptLines;
    promptLines << qsl("The local Mudlet %1 failed with the following error log tail:").arg(isTestError ? qsl("targeted test run") : qsl("release build"));
    promptLines << qsl("```");
    promptLines << tail;
    promptLines << qsl("```");
    promptLines << QString();
    promptLines << qsl("Diagnose the root cause and fix the code directly in the workspace, preserving all Mudlet coding and uiDesign conventions. Concisely summarize the exact files you fixed.");

    bool mcpLive = false;
    QString bridgeBinary;
#ifdef INCLUDE_MCPSERVER
    if (!isHeadlessTestPlatform()) {
        ensureMcpRunning();
    }
    mcpLive = mudlet::self() && !mudlet::self()->mcpEndpoint().isEmpty();
    bridgeBinary = TMCPBridge::mudletBinaryPath();
#endif

    const QStringList launched = mpAiDispatcher->dispatchMessage(errMsg, targetProviderId, bridgeBinary, mcpLive, true, promptLines.join(QLatin1Char('\n')));
    if (!launched.isEmpty()) {
        mpStore->markMessageDispatched(errMsg.id, launched);
        if (mpChatPanel) {
            //: Notice in Dev Chat when sending a build or test error log to an AI provider in edit mode; %1 is provider display name
            mpChatPanel->setMcpNotice(tr("Sent %1 error to %2 in edit mode\u2026").arg(isTestError ? tr("test") : tr("build"), launched.join(qsl(", "))), false);
            mpChatPanel->refreshAiStatus();
        }
    } else if (mpChatPanel) {
        //: Error notice in Dev Chat when dispatching a build or test error to AI failed
        mpChatPanel->setMcpNotice(tr("Could not launch %1 to fix the error.").arg(targetProviderId), true);
    }
}

void DevFeedbackController::ensureLauncherPill()
{
    if (!mpLauncherPill) {
        mpLauncherPill = new DevFeedbackPill(nullptr);
        connect(mpLauncherPill, &DevFeedbackPill::annotateClicked, this, [this]() {
            QWidget* pTarget = nullptr;
            if (mpLauncherPill && mpLauncherPill->dockedInToolBar() && mLastInteractedWindow && mLastInteractedWindow->isVisible()) {
                pTarget = mLastInteractedWindow.data();
            } else if (mpLauncherPill) {
                pTarget = mpLauncherPill->hostWindow();
            }
            startAnnotation(pTarget);
        });
        connect(mpLauncherPill, &DevFeedbackPill::chatClicked, this, &DevFeedbackController::toggleChatPanel);
        connect(mpLauncherPill, &DevFeedbackPill::dockToggleRequested, this, &DevFeedbackController::setLauncherPillDocked);
        connect(mpLauncherPill, &DevFeedbackPill::hideOnStartupRequested, this, [this]() {
            setShowLauncherPillOnStartup(false);
        });
        if (auto* pSettings = MudletApp::getQSettings(); pSettings && pSettings->value(QLatin1String(scmSettingsKey_pillDocked), false).toBool()) {
            setLauncherPillDocked(true);
            return;
        }
    }
    syncLauncherPillHost();
}

void DevFeedbackController::hideLauncherPill()
{
    if (!mpLauncherPill) {
        return;
    }
    QPointer<DevFeedbackPill> pPill = mpLauncherPill;
    mpLauncherPill = nullptr;
    if (pPill->dockedInToolBar()) {
        // Preserve the user's docked preference so re-enabling the pill restores where it lived
        pPill->setDockedInToolBar(false, nullptr, false);
    }
    pPill->attachToHostWindow(nullptr);
    pPill->hide();
    pPill->deleteLater();
}

bool DevFeedbackController::showLauncherPillOnStartup()
{
    if (auto* pSettings = MudletApp::getQSettings()) {
        return pSettings->value(QLatin1String(scmSettingsKey_pillShowOnStartup), true).toBool();
    }
    return true;
}

void DevFeedbackController::setShowLauncherPillOnStartup(const bool show)
{
    if (auto* pSettings = MudletApp::getQSettings()) {
        pSettings->setValue(QLatin1String(scmSettingsKey_pillShowOnStartup), show);
        pSettings->sync();
    }
    if (show) {
        ensureLauncherPill();
    } else {
        hideLauncherPill();
    }
}

void DevFeedbackController::setLauncherPillDocked(const bool dock)
{
    if (!mpLauncherPill) {
        if (!dock) {
            if (auto* pSettings = MudletApp::getQSettings()) {
                pSettings->setValue(QLatin1String(scmSettingsKey_pillDocked), false);
            }
            return;
        }
        ensureLauncherPill();
    }
    if (!mpLauncherPill) {
        return;
    }
    if (dock) {
        if (auto* pMain = mudlet::self(); pMain && pMain->mpMainToolBar) {
            mpLauncherPill->setDockedInToolBar(true, pMain->mpMainToolBar);
            return;
        }
    }
    mpLauncherPill->setDockedInToolBar(false, nullptr);
    syncLauncherPillHost(mudlet::self());
}

void DevFeedbackController::syncLauncherPillHost(QWidget* pPreferredHost, QWidget* pExcludingHost)
{
    if (!mpLauncherPill) {
        return;
    }
    if (mpActiveOverlay && mpActiveOverlay->isVisible()) {
        mpLauncherPill->setSuppressedForOverlay(true);
        return;
    }
    mpLauncherPill->setSuppressedForOverlay(false);
    if (mpLauncherPill->dockedInToolBar()) {
        return;
    }

    QList<QWidget*> exclude = internalWidgets();
    if (pExcludingHost) {
        exclude.append(pExcludingHost);
    }
    QWidget* pHost = nullptr;
    if (pPreferredHost && !isExcludedTargetWindow(pPreferredHost, exclude)) {
        pHost = pPreferredHost;
    } else {
        pHost = DevUiInspector::findTargetWindow(QString(), exclude, mLastInteractedWindow.data());
    }
    mpLauncherPill->attachToHostWindow(pHost);
}

void DevFeedbackController::toggleChatPanel()
{
    ensureChatPanel();
    if (mpChatPanel->isVisible()) {
        mpChatPanel->hide();
    } else {
        showChatPanel();
    }
}

void DevFeedbackController::showChatPanel()
{
    ensureChatPanel();
    if (mpStore && (!mpAiDispatcher || !mpAiDispatcher->busy())) {
        mpStore->resetStaleDispatching();
    }

    if (!isHeadlessTestPlatform()) {
        ensureMcpRunning();
    }
    const QList<QWidget*> targets = DevUiInspector::listTargetWindows(internalWidgets());
    QWidget* pPreferred = DevUiInspector::findTargetWindow(QString(), internalWidgets(), mLastInteractedWindow.data());
    mpChatPanel->refreshTargetWindows(targets, pPreferred);
    mpChatPanel->refreshAiProviders();
    mpChatPanel->refreshAiStatus();
#ifdef INCLUDE_MCPSERVER
    if (mLastMcpActivityUtc.isValid()) {
        mpChatPanel->setMcpClientActivity(mLastMcpActivityUtc, mLastMcpToolName);
    }
#endif
    mpChatPanel->refreshMcpStatus();
    mpChatPanel->refreshMessages();
    mpChatPanel->refreshWorkspaceDirtyStatus();
    mpChatPanel->show();
    mpChatPanel->raise();
    mpChatPanel->activateWindow();
    if (mpLauncherPill) {
        mpLauncherPill->setUnreadReplies(false);
    }
}

void DevFeedbackController::startAnnotation(QWidget* pTargetWindow)
{
    stopAnnotation();
    QWidget* pTarget = pTargetWindow ? pTargetWindow : DevUiInspector::findTargetWindow(QString(), internalWidgets(), mLastInteractedWindow.data());
    if (!pTarget) {
        return;
    }
    mLastInteractedWindow = pTarget;
    pTarget->raise();
    pTarget->activateWindow();

    if (mpLauncherPill) {
        mpLauncherPill->setSuppressedForOverlay(true);
    }
    mpActiveOverlay = new DevAnnotationOverlay(pTarget);
    const QList<QWidget*> targets = DevUiInspector::listTargetWindows(internalWidgets());
    mpActiveOverlay->setSwitchWindowAvailable(targets.size() > 1);
    mpActiveOverlay->setGeometry(pTarget->rect());
    mpActiveOverlay->raise();
    mpActiveOverlay->show();
    mpActiveOverlay->setFocus(Qt::OtherFocusReason);

    connect(mpActiveOverlay, &QObject::destroyed, this, [this]() {
        QTimer::singleShot(0, this, [this]() {
            syncLauncherPillHost();
        });
    });
    connect(mpActiveOverlay, &DevAnnotationOverlay::requestSwitchWindow, this, &DevFeedbackController::switchAnnotationTargetWindow);
    connect(mpActiveOverlay,
            &DevAnnotationOverlay::captureCompleted,
            this,
            [this](QWidget* pWin, const QImage& clean, const QImage& annotated, const QJsonArray& annotations, const QJsonObject& widgetsDump) {
                showChatPanel();
                if (mpChatPanel) {
                    mpChatPanel->stageCapture(pWin, clean, annotated, annotations, widgetsDump);
                }
            });
}

void DevFeedbackController::switchAnnotationTargetWindow()
{
    const QList<QWidget*> targets = DevUiInspector::listTargetWindows(internalWidgets());
    if (targets.size() < 2) {
        return;
    }
    QWidget* pCurrent = mpActiveOverlay ? mpActiveOverlay->targetWindow() : nullptr;
    const int idx = targets.indexOf(pCurrent);
    QWidget* pNext = targets.at((idx + 1) % targets.size());
    startAnnotation(pNext);
}

void DevFeedbackController::stopAnnotation()
{
    if (mpActiveOverlay) {
        mpActiveOverlay->close();
        mpActiveOverlay->deleteLater();
        mpActiveOverlay = nullptr;
    }
    syncLauncherPillHost();
}

void DevFeedbackController::captureQuickScreenshot(QWidget* pTargetWindow)
{
    QWidget* pTarget = pTargetWindow ? pTargetWindow : DevUiInspector::findTargetWindow(QString(), internalWidgets(), mLastInteractedWindow.data());
    if (!pTarget) {
        return;
    }
    const QImage clean = grabWindowClean(pTarget).toImage().convertToFormat(QImage::Format_ARGB32);
    const QJsonObject dump = DevUiInspector::inspectWindowWidgets(pTarget, QString(), true, 8, mpActiveOverlay.data());
    showChatPanel();
    if (mpChatPanel) {
        mpChatPanel->stageCapture(pTarget, clean, clean, QJsonArray(), dump);
    }
}

void DevFeedbackController::captureDarkLightPair(QWidget* pTargetWindow)
{
    QWidget* pTarget = pTargetWindow ? pTargetWindow : DevUiInspector::findTargetWindow(QString(), internalWidgets(), mLastInteractedWindow.data());
    if (!pTarget || !mudlet::self()) {
        return;
    }
    const enums::Appearance savedAppearance = mudlet::self()->mAppearance;
    const auto switchAndSettle = [](const enums::Appearance app) {
        mudlet::self()->setAppearance(app);
        QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
        QCoreApplication::sendPostedEvents();
        QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
    };

    switchAndSettle(enums::Appearance::dark);
    const QImage darkImg = grabWindowClean(pTarget).toImage().convertToFormat(QImage::Format_ARGB32);
    const QStringList darkWarnings = DevUiInspector::auditWindowContrast(pTarget);

    switchAndSettle(enums::Appearance::light);
    const QImage lightImg = grabWindowClean(pTarget).toImage().convertToFormat(QImage::Format_ARGB32);
    const QStringList lightWarnings = DevUiInspector::auditWindowContrast(pTarget);

    switchAndSettle(savedAppearance);
    const QImage cleanCurrent = (savedAppearance == enums::Appearance::light) ? lightImg : darkImg;
    const QJsonObject dump = DevUiInspector::inspectWindowWidgets(pTarget, QString(), true, 8, mpActiveOverlay.data());

    const int gap = 12;
    const int headerH = 26;
    const int outW = darkImg.width() + lightImg.width() + gap;
    const int outH = qMax(darkImg.height(), lightImg.height()) + headerH;
    QImage pairImg(outW, outH, QImage::Format_ARGB32);
    const uiDesign::ThemeTokens tokens = uiDesign::themeTokens();
    pairImg.fill(tokens.page);
    {
        QPainter p(&pairImg);
        p.setRenderHint(QPainter::Antialiasing, true);
        QFont hf = pTarget->font();
        hf.setPointSize(uiDesign::typeSize(uiDesign::TypeStep::Caption));
        hf.setWeight(QFont::DemiBold);
        p.setFont(hf);
        p.setPen(uiDesign::readableOn(tokens.page, tokens.text, tokens.text, uiDesign::scmTextMinimumRatio));
        p.drawText(QRect(0, 0, darkImg.width(), headerH), Qt::AlignCenter, tr("Dark appearance"));
        p.drawText(QRect(darkImg.width() + gap, 0, lightImg.width(), headerH), Qt::AlignCenter, tr("Light appearance"));
        p.drawImage(0, headerH, darkImg);
        p.drawImage(darkImg.width() + gap, headerH, lightImg);
        p.setPen(QPen(tokens.border, 1.0));
        p.drawLine(darkImg.width() + gap / 2, 0, darkImg.width() + gap / 2, outH);
    }

    QStringList allWarnings = darkWarnings;
    allWarnings.append(lightWarnings);
    QString prefill;
    if (allWarnings.isEmpty()) {
        //: Prefilled Dev Chat composer note after capturing a Dark + Light theme pair with zero contrast warnings
        prefill = tr("Dark + Light pair captured (%1). Inline contrast audit: all sampled controls >= 4.5:1.").arg(DevUiInspector::friendlyWindowLabel(pTarget));
    } else {
        //: Prefilled Dev Chat composer note after capturing a Dark + Light theme pair with contrast warnings; %1 is window label, %2 is warning list
        prefill = tr("Dark + Light pair captured (%1). Potential contrast warnings:\n- %2").arg(DevUiInspector::friendlyWindowLabel(pTarget), allWarnings.join(qsl("\n- ")));
    }

    showChatPanel();
    if (mpChatPanel) {
        mpChatPanel->stageCapture(pTarget, cleanCurrent, pairImg, QJsonArray(), dump, prefill);
    }
}

bool DevFeedbackController::spotlightWidget(const QString& objectName, const QString& windowHint, const QString& label, const int durationMs)
{
    QWidget* pTarget = DevUiInspector::findTargetWindow(windowHint, internalWidgets());
    if (!pTarget || objectName.isEmpty()) {
        return false;
    }
    QWidget* pFound = pTarget->objectName() == objectName ? pTarget : pTarget->findChild<QWidget*>(objectName);
    if (!pFound || !pFound->isVisible()) {
        return false;
    }
    if (mpActiveSpotlight) {
        mpActiveSpotlight->deleteLater();
    }
    const QRect rectInWin(pFound->mapTo(pTarget, QPoint(0, 0)), pFound->size());
    mpActiveSpotlight = new DevWidgetSpotlight(pTarget, rectInWin, label.isEmpty() ? objectName : label, durationMs);
    return true;
}

void DevFeedbackController::applyAppearance()
{
    if (mpChatPanel) {
        mpChatPanel->restyle();
    }
    if (mpLauncherPill) {
        mpLauncherPill->restyle();
    }
    if (mpActiveOverlay) {
        mpActiveOverlay->restyle();
    }
}

bool DevFeedbackController::eventFilter(QObject* pWatched, QEvent* pEvent)
{
    if (pWatched && pWatched->isWidgetType()) {
        auto* pWidget = static_cast<QWidget*>(pWatched);
        const QEvent::Type evType = pEvent->type();

        // Detach the floating pill before its host window hides or closes (WA_DeleteOnClose)
        // so the pill survives dialog dismissal and immediately moves onto the remaining window.
        if (mpLauncherPill && !mpLauncherPill->dockedInToolBar() && pWidget == mpLauncherPill->hostWindow()
            && (evType == QEvent::Hide || evType == QEvent::Close || evType == QEvent::DeferredDelete)) {
            syncLauncherPillHost(nullptr, pWidget);
        }

        QWidget* pTopWin = pWidget->window();
        const QList<QWidget*> internal = internalWidgets();
        const bool clickedInternalSubtree = (mpLauncherPill && isDescendantOf(pWidget, mpLauncherPill.data())) || (mpActiveOverlay && isDescendantOf(pWidget, mpActiveOverlay.data()))
                                            || (mpActiveSpotlight && isDescendantOf(pWidget, mpActiveSpotlight.data()));
        const bool isInternal = clickedInternalSubtree || !pTopWin || isExcludedTargetWindow(pTopWin, internal);

        if (pWidget == pTopWin && evType == QEvent::Show && !isInternal && mpLauncherPill) {
            QPointer<QWidget> shownWin(pTopWin);
            QTimer::singleShot(0, this, [this, shownWin]() {
                if (shownWin && shownWin->isVisible()) {
                    syncLauncherPillHost(shownWin.data());
                }
            });
        }

        if ((evType == QEvent::WindowActivate || evType == QEvent::MouseButtonPress) && !isInternal) {
            mLastInteractedWindow = pTopWin;
            if (mpLauncherPill && (!mpActiveOverlay || !mpActiveOverlay->isVisible())) {
                syncLauncherPillHost(pTopWin);
            }
            // If annotation mode is active on another window with no strokes drawn yet, clicking
            // onto a different Mudlet window (e.g., the Profile Manager) seamlessly transfers
            // the annotation overlay onto that window so you can draw/select there immediately.
            if (evType == QEvent::MouseButtonPress && mpActiveOverlay && mpActiveOverlay->isVisible() && mpActiveOverlay->targetWindow() != pTopWin && mpActiveOverlay->shapes().isEmpty()) {
                QPointer<QWidget> clickedWin(pTopWin);
                QTimer::singleShot(0, this, [this, clickedWin]() {
                    if (clickedWin && mpActiveOverlay && mpActiveOverlay->isVisible() && mpActiveOverlay->shapes().isEmpty()) {
                        startAnnotation(clickedWin.data());
                    }
                });
                return true;
            }
        }

        if (evType == QEvent::KeyPress) {
            auto* pKey = static_cast<QKeyEvent*>(pEvent);
            const Qt::KeyboardModifiers mods = pKey->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier | Qt::AltModifier | Qt::MetaModifier);
            if (!pKey->isAutoRepeat() && mods == (Qt::ControlModifier | Qt::ShiftModifier)) {
                if (pKey->key() == Qt::Key_A) {
                    if (mpActiveOverlay && mpActiveOverlay->isVisible()) {
                        stopAnnotation();
                    } else {
                        startAnnotation(isInternal ? nullptr : pTopWin);
                    }
                    return true;
                }
                if (pKey->key() == Qt::Key_D) {
                    toggleChatPanel();
                    return true;
                }
            }
        }
    }
    return QObject::eventFilter(pWatched, pEvent);
}

#ifdef INCLUDE_MCPSERVER

void DevFeedbackController::attachToMCPServer(TMCPServer* pServer)
{
    if (mpMCPServer == pServer) {
        return;
    }
    if (mpMCPServer) {
        mpMCPServer->unregisterToolProvider(this);
    }
    mpMCPServer = pServer;
    if (mpMCPServer) {
        mpMCPServer->registerToolProvider(this);
    }
    if (mpChatPanel) {
        mpChatPanel->refreshMcpStatus();
    }
}

QJsonArray DevFeedbackController::availableTools() const
{
    QJsonArray tools;

    // 1. dev_chat_list
    {
        QJsonObject props;
        props[qsl("status")] = QJsonObject{
                {qsl("type"), qsl("string")},
                {qsl("enum"), QJsonArray{qsl("open"), qsl("resolved"), qsl("all")}},
                {qsl("description"), qsl("Filter Dev Chat entries by status. Defaults to 'open' so unresolved user feedback surfaces first.")},
        };
        props[qsl("limit")] = QJsonObject{
                {qsl("type"), qsl("integer")},
                {qsl("description"), qsl("Maximum number of most recent messages to return (1-50, default 20).")},
        };
        QJsonObject tool;
        tool[qsl("name")] = qsl("dev_chat_list");
        tool[qsl("description")] = qsl("List user feedback notes and AI replies from Mudlet's integrated Dev Chat inbox. "
                                       "Use this first to see pending UI refinements, annotation counts, hit-tested Qt widget tags, and image paths. "
                                       "Call dev_annotation_get with a specific message id to view its annotated PNG screenshot and full widget metadata.");
        tool[qsl("inputSchema")] = QJsonObject{{qsl("type"), qsl("object")}, {qsl("properties"), props}};
        tools.append(tool);
    }

    // 2. dev_annotation_get
    {
        QJsonObject props;
        props[qsl("id")] = QJsonObject{
                {qsl("type"), qsl("string")},
                {qsl("description"), qsl("Feedback message ID returned by dev_chat_list (e.g. 'fb-20261219-042512-001').")},
        };
        props[qsl("include_clean")] = QJsonObject{
                {qsl("type"), qsl("boolean")},
                {qsl("description"), qsl("Also attach the clean unannotated PNG screenshot alongside the annotated screenshot (default false).")},
        };
        QJsonObject tool;
        tool[qsl("name")] = qsl("dev_annotation_get");
        tool[qsl("description")] = qsl("Retrieve complete details for one Dev Chat feedback entry, including every drawn pen/box/arrow/pin annotation, "
                                       "exact hit-tested Qt widget metadata (objectName, className, geometry, parentChain, item row), and the annotated PNG image.");
        tool[qsl("inputSchema")] = QJsonObject{
                {qsl("type"), qsl("object")},
                {qsl("properties"), props},
                {qsl("required"), QJsonArray{qsl("id")}},
        };
        tools.append(tool);
    }

    // 3. dev_chat_reply
    {
        QJsonObject props;
        props[qsl("text")] = QJsonObject{
                {qsl("type"), qsl("string")},
                {qsl("description"), qsl("Concise reply shown directly inside Mudlet's live Dev Chat panel.")},
        };
        props[qsl("in_reply_to")] = QJsonObject{
                {qsl("type"), qsl("string")},
                {qsl("description"), qsl("Optional user feedback message ID this reply answers.")},
        };
        props[qsl("mark_resolved")] = QJsonObject{
                {qsl("type"), qsl("boolean")},
                {qsl("description"), qsl("When true and in_reply_to is set, marks that user feedback entry as resolved.")},
        };
        QJsonObject tool;
        tool[qsl("name")] = qsl("dev_chat_reply");
        tool[qsl("description")] = qsl("Post a developer reply straight into Mudlet's live in-app Dev Chat drawer and persist it to chat.json. "
                                       "Use this after investigating or fixing an annotated UI issue to report back to the user inside the app.");
        tool[qsl("inputSchema")] = QJsonObject{
                {qsl("type"), qsl("object")},
                {qsl("properties"), props},
                {qsl("required"), QJsonArray{qsl("text")}},
        };
        tools.append(tool);
    }

    // 4. ui_screenshot
    {
        QJsonObject props;
        props[qsl("window")] = QJsonObject{
                {qsl("type"), qsl("string")},
                {qsl("description"), qsl("Optional target window hint such as 'connection', 'main', 'preferences', 'editor', or a window title/objectName substring. Defaults to the active window.")},
        };
        QJsonObject tool;
        tool[qsl("name")] = qsl("ui_screenshot");
        tool[qsl("description")] = qsl("Capture a live PNG screenshot of an open Mudlet window right now (including dlgConnectionProfiles, Preferences, Trigger Editor, or main window). "
                                       "Returns window metadata, appearance (dark/light), saved file path, and the PNG image.");
        tool[qsl("inputSchema")] = QJsonObject{{qsl("type"), qsl("object")}, {qsl("properties"), props}};
        tools.append(tool);
    }

    // 5. ui_inspect_widgets
    {
        QJsonObject props;
        props[qsl("window")] = QJsonObject{
                {qsl("type"), qsl("string")},
                {qsl("description"), qsl("Optional target window hint ('connection', 'main', 'preferences', etc.). Defaults to the active window.")},
        };
        props[qsl("filter")] = QJsonObject{
                {qsl("type"), qsl("string")},
                {qsl("description"), qsl("Optional case-insensitive filter matching objectName, className, text, or accessibleName.")},
        };
        props[qsl("x")] = QJsonObject{
                {qsl("type"), qsl("integer")},
                {qsl("description"), qsl("Optional window-local X coordinate for an exact single-point widget hit-test (pair with y).")},
        };
        props[qsl("y")] = QJsonObject{
                {qsl("type"), qsl("integer")},
                {qsl("description"), qsl("Optional window-local Y coordinate for an exact single-point widget hit-test (pair with x).")},
        };
        props[qsl("visible_only")] = QJsonObject{
                {qsl("type"), qsl("boolean")},
                {qsl("description"), qsl("Only include visible widgets (default true).")},
        };
        props[qsl("max_depth")] = QJsonObject{
                {qsl("type"), qsl("integer")},
                {qsl("description"), qsl("Maximum widget tree depth to traverse (default 10).")},
        };
        QJsonObject tool;
        tool[qsl("name")] = qsl("ui_inspect_widgets");
        tool[qsl("description")] = qsl("Inspect live Qt widgets inside an open Mudlet window (className, objectName, geometry, font, dynamic properties, and list row info). "
                                       "Pass x and y for an exact point hit-test, or pass filter to locate specific controls. Password fields are always redacted.");
        tool[qsl("inputSchema")] = QJsonObject{{qsl("type"), qsl("object")}, {qsl("properties"), props}};
        tools.append(tool);
    }

    // 6. dev_annotations_trigger
    {
        QJsonObject props;
        props[qsl("action")] = QJsonObject{
                {qsl("type"), qsl("string")},
                {qsl("enum"), QJsonArray{qsl("start"), qsl("stop"), qsl("spotlight"), qsl("open_chat")}},
                {qsl("description"),
                 qsl("'start' opens the drawable annotation overlay on the window, 'stop' closes it, 'spotlight' pulses a visual highlight ring around object_name, and 'open_chat' reveals the Dev "
                     "Chat drawer.")},
        };
        props[qsl("window")] = QJsonObject{
                {qsl("type"), qsl("string")},
                {qsl("description"), qsl("Optional target window hint ('connection', 'main', etc.).")},
        };
        props[qsl("object_name")] = QJsonObject{
                {qsl("type"), qsl("string")},
                {qsl("description"), qsl("Qt widget objectName to highlight when action is 'spotlight'.")},
        };
        props[qsl("label")] = QJsonObject{
                {qsl("type"), qsl("string")},
                {qsl("description"), qsl("Optional short callout text shown on the spotlight ring.")},
        };
        props[qsl("duration_ms")] = QJsonObject{
                {qsl("type"), qsl("integer")},
                {qsl("description"), qsl("Spotlight duration in milliseconds (default 3500).")},
        };
        QJsonObject tool;
        tool[qsl("name")] = qsl("dev_annotations_trigger");
        tool[qsl("description")] = qsl("Control Mudlet's in-app annotation overlay and visual widget spotlight remotely. "
                                       "Use action='spotlight' with a widget object_name to visually highlight a control on the user's screen while discussing it in Dev Chat.");
        tool[qsl("inputSchema")] = QJsonObject{
                {qsl("type"), qsl("object")},
                {qsl("properties"), props},
                {qsl("required"), QJsonArray{qsl("action")}},
        };
        tools.append(tool);
    }

    return tools;
}

bool DevFeedbackController::hasTool(const QString& toolName) const
{
    return toolName == qsl("dev_chat_list") || toolName == qsl("dev_annotation_get") || toolName == qsl("dev_chat_reply") || toolName == qsl("ui_screenshot") || toolName == qsl("ui_inspect_widgets")
           || toolName == qsl("dev_annotations_trigger");
}

MCPExtraToolResult DevFeedbackController::callTool(const QString& toolName, const QJsonObject& arguments)
{
    mLastMcpActivityUtc = QDateTime::currentDateTimeUtc();
    mLastMcpToolName = toolName;
    if (mpChatPanel) {
        mpChatPanel->setMcpClientActivity(mLastMcpActivityUtc, mLastMcpToolName);
    }
    if (toolName == qsl("dev_chat_list")) {
        return toolDevChatList(arguments);
    }
    if (toolName == qsl("dev_annotation_get")) {
        return toolDevAnnotationGet(arguments);
    }
    if (toolName == qsl("dev_chat_reply")) {
        return toolDevChatReply(arguments);
    }
    if (toolName == qsl("ui_screenshot")) {
        return toolUiScreenshot(arguments);
    }
    if (toolName == qsl("ui_inspect_widgets")) {
        return toolUiInspectWidgets(arguments);
    }
    if (toolName == qsl("dev_annotations_trigger")) {
        return toolDevAnnotationsTrigger(arguments);
    }
    return {false, {{qsl("text"), qsl("Unknown dev feedback tool: %1").arg(toolName), QString(), QString()}}};
}

MCPExtraToolResult DevFeedbackController::toolDevChatList(const QJsonObject& args)
{
    if (!mpStore) {
        return {false, {{qsl("text"), qsl("Dev feedback store is not initialized."), QString(), QString()}}};
    }
    const QString status = args.value(qsl("status")).toString(qsl("open"));
    const int limit = qBound(1, args.value(qsl("limit")).toInt(20), 50);
    const QList<DevFeedbackMessage> all = mpStore->messages(status);
    const qsizetype start = qMax<qsizetype>(0, all.size() - limit);

    QStringList seenIds;
    QJsonArray items;
    for (qsizetype i = start; i < all.size(); ++i) {
        const DevFeedbackMessage& msg = all.at(i);
        if (msg.role == qsl("user")) {
            seenIds.append(msg.id);
        }
        QJsonObject summary;
        summary[qsl("id")] = msg.id;
        summary[qsl("role")] = msg.role;
        summary[qsl("status")] = msg.status;
        summary[qsl("deliveryState")] = (msg.role == qsl("user") && (msg.deliveryState.isEmpty() || msg.deliveryState == qsl("saved"))) ? qsl("seen") : msg.deliveryState;
        summary[qsl("timestamp")] = msg.timestamp.toUTC().toString(Qt::ISODate);
        summary[qsl("text")] = msg.text;
        if (!msg.inReplyTo.isEmpty()) {
            summary[qsl("inReplyTo")] = msg.inReplyTo;
        }
        if (!msg.windowClass.isEmpty()) {
            summary[qsl("windowClass")] = msg.windowClass;
            summary[qsl("windowTitle")] = msg.windowTitle;
        }
        summary[qsl("annotationCount")] = msg.annotations.size();
        if (!msg.hitWidgetSummaries.isEmpty()) {
            QJsonArray tags;
            for (const QString& t : msg.hitWidgetSummaries) {
                tags.append(t);
            }
            summary[qsl("hitWidgets")] = tags;
        }
        if (!msg.annotatedImagePath.isEmpty()) {
            summary[qsl("annotatedImagePath")] = msg.annotatedImagePath;
        }
        if (!msg.cleanImagePath.isEmpty()) {
            summary[qsl("cleanImagePath")] = msg.cleanImagePath;
        }
        items.append(summary);
    }
    mpStore->markMessagesSeen(seenIds);

    QJsonObject out;
    out[qsl("inboxDir")] = mpStore->baseDir();
    out[qsl("statusFilter")] = status;
    out[qsl("totalMatching")] = all.size();
    out[qsl("messages")] = items;
    return {true, {{qsl("text"), QString::fromUtf8(QJsonDocument(out).toJson(QJsonDocument::Compact)), QString(), QString()}}};
}

MCPExtraToolResult DevFeedbackController::toolDevAnnotationGet(const QJsonObject& args)
{
    if (!mpStore) {
        return {false, {{qsl("text"), qsl("Dev feedback store is not initialized."), QString(), QString()}}};
    }
    const QString id = args.value(qsl("id")).toString().trimmed();
    if (id.isEmpty()) {
        return {false, {{qsl("text"), qsl("The 'id' argument is required. Call dev_chat_list first to obtain a message id."), QString(), QString()}}};
    }
    DevFeedbackMessage msg = mpStore->messageById(id);
    if (msg.id.isEmpty()) {
        return {false, {{qsl("text"), qsl("No feedback message found with id '%1'. Call dev_chat_list(status='all') to list available IDs.").arg(id), QString(), QString()}}};
    }
    if (msg.role == qsl("user") && mpStore->markMessagesSeen({msg.id})) {
        msg = mpStore->messageById(id);
    }

    QList<MCPToolContent> content;
    content.append({qsl("text"), QString::fromUtf8(QJsonDocument(msg.toJson()).toJson(QJsonDocument::Compact)), QString(), QString()});

    const QString primaryImg = !msg.annotatedImagePath.isEmpty() ? msg.annotatedImagePath : msg.cleanImagePath;
    if (!primaryImg.isEmpty() && QFileInfo::exists(primaryImg)) {
        const QString b64 = encodeFileBase64(primaryImg);
        if (!b64.isEmpty()) {
            content.append({qsl("image"), QString(), b64, qsl("image/png")});
        }
    }
    if (args.value(qsl("include_clean")).toBool(false) && !msg.cleanImagePath.isEmpty() && msg.cleanImagePath != primaryImg && QFileInfo::exists(msg.cleanImagePath)) {
        const QString b64 = encodeFileBase64(msg.cleanImagePath);
        if (!b64.isEmpty()) {
            content.append({qsl("image"), QString(), b64, qsl("image/png")});
        }
    }
    return {true, content};
}

MCPExtraToolResult DevFeedbackController::toolDevChatReply(const QJsonObject& args)
{
    if (!mpStore) {
        return {false, {{qsl("text"), qsl("Dev feedback store is not initialized."), QString(), QString()}}};
    }
    const QString text = args.value(qsl("text")).toString().trimmed();
    if (text.isEmpty()) {
        return {false, {{qsl("text"), qsl("The 'text' argument is required and must not be empty."), QString(), QString()}}};
    }
    const QString inReplyTo = args.value(qsl("in_reply_to")).toString().trimmed();
    const bool markResolved = args.value(qsl("mark_resolved")).toBool(false);
    const DevFeedbackMessage reply = mpStore->appendAssistantReply(text, inReplyTo, markResolved);

    if (mpLauncherPill && (!mpChatPanel || !mpChatPanel->isVisible())) {
        mpLauncherPill->setUnreadReplies(true);
    }

    QJsonObject out;
    out[qsl("replyId")] = reply.id;
    out[qsl("status")] = reply.status;
    out[qsl("inReplyTo")] = inReplyTo;
    out[qsl("markedResolved")] = markResolved && !inReplyTo.isEmpty();
    return {true, {{qsl("text"), QString::fromUtf8(QJsonDocument(out).toJson(QJsonDocument::Compact)), QString(), QString()}}};
}

MCPExtraToolResult DevFeedbackController::toolUiScreenshot(const QJsonObject& args) const
{
    const QString hint = args.value(qsl("window")).toString();
    QWidget* pTarget = DevUiInspector::findTargetWindow(hint, internalWidgets());
    if (!pTarget) {
        return {false, {{qsl("text"), qsl("No visible Mudlet window matched '%1'.").arg(hint), QString(), QString()}}};
    }
    const QImage shot = grabWindowClean(pTarget).toImage().convertToFormat(QImage::Format_ARGB32);
    if (shot.isNull()) {
        return {false, {{qsl("text"), qsl("Could not capture a screenshot of '%1'.").arg(pTarget->windowTitle()), QString(), QString()}}};
    }

    QString savedPath;
    if (mpStore) {
        QDir().mkpath(mpStore->capturesDirPath());
        savedPath = QDir(mpStore->capturesDirPath()).filePath(qsl("live-%1.png").arg(QDateTime::currentDateTimeUtc().toString(qsl("yyyyMMdd-HHmmss-zzz"))));
        shot.save(savedPath, "PNG");
    }

    QJsonObject meta;
    meta[qsl("windowClass")] = QString::fromLatin1(pTarget->metaObject()->className());
    meta[qsl("windowObjectName")] = pTarget->objectName();
    meta[qsl("windowTitle")] = pTarget->windowTitle();
    meta[qsl("windowSize")] = QJsonObject{{qsl("width"), pTarget->width()}, {qsl("height"), pTarget->height()}};
    meta[qsl("appearance")] = DevUiInspector::currentAppearanceName();
    if (!savedPath.isEmpty()) {
        meta[qsl("savedPath")] = savedPath;
    }

    QList<MCPToolContent> content;
    content.append({qsl("text"), QString::fromUtf8(QJsonDocument(meta).toJson(QJsonDocument::Compact)), QString(), QString()});
    const QString b64 = encodeImageBase64Png(shot);
    if (!b64.isEmpty()) {
        content.append({qsl("image"), QString(), b64, qsl("image/png")});
    }
    return {true, content};
}

MCPExtraToolResult DevFeedbackController::toolUiInspectWidgets(const QJsonObject& args) const
{
    const QString hint = args.value(qsl("window")).toString();
    QWidget* pTarget = DevUiInspector::findTargetWindow(hint, internalWidgets());
    if (!pTarget) {
        return {false, {{qsl("text"), qsl("No visible Mudlet window matched '%1'.").arg(hint), QString(), QString()}}};
    }

    if (args.contains(qsl("x")) && args.contains(qsl("y"))) {
        const QPoint pt(args.value(qsl("x")).toInt(), args.value(qsl("y")).toInt());
        const QJsonObject hit = DevUiInspector::inspectWidgetAt(pTarget, pt, mpActiveOverlay.data());
        return {true, {{qsl("text"), QString::fromUtf8(QJsonDocument(hit).toJson(QJsonDocument::Compact)), QString(), QString()}}};
    }

    const QString filter = args.value(qsl("filter")).toString();
    const bool visibleOnly = args.value(qsl("visible_only")).toBool(true);
    const int maxDepth = qBound(1, args.value(qsl("max_depth")).toInt(10), 20);
    const QJsonObject dump = DevUiInspector::inspectWindowWidgets(pTarget, filter, visibleOnly, maxDepth, mpActiveOverlay.data());
    return {true, {{qsl("text"), QString::fromUtf8(QJsonDocument(dump).toJson(QJsonDocument::Compact)), QString(), QString()}}};
}

MCPExtraToolResult DevFeedbackController::toolDevAnnotationsTrigger(const QJsonObject& args)
{
    const QString action = args.value(qsl("action")).toString().trimmed().toLower();
    const QString hint = args.value(qsl("window")).toString();

    if (action == qsl("start")) {
        QWidget* pTarget = DevUiInspector::findTargetWindow(hint, internalWidgets());
        if (!pTarget) {
            return {false, {{qsl("text"), qsl("No visible Mudlet window matched '%1' to annotate.").arg(hint), QString(), QString()}}};
        }
        startAnnotation(pTarget);
        return {true, {{qsl("text"), qsl("Annotation overlay opened on %1 (%2).").arg(pTarget->windowTitle(), QString::fromLatin1(pTarget->metaObject()->className())), QString(), QString()}}};
    }
    if (action == qsl("stop")) {
        stopAnnotation();
        return {true, {{qsl("text"), qsl("Annotation overlay closed."), QString(), QString()}}};
    }
    if (action == qsl("open_chat")) {
        showChatPanel();
        return {true, {{qsl("text"), qsl("Dev Chat panel opened."), QString(), QString()}}};
    }
    if (action == qsl("spotlight")) {
        const QString objName = args.value(qsl("object_name")).toString().trimmed();
        if (objName.isEmpty()) {
            return {false, {{qsl("text"), qsl("The 'object_name' argument is required when action is 'spotlight'."), QString(), QString()}}};
        }
        const QString label = args.value(qsl("label")).toString();
        const int durationMs = qBound(500, args.value(qsl("duration_ms")).toInt(3500), 15000);
        if (!spotlightWidget(objName, hint, label, durationMs)) {
            return {false, {{qsl("text"), qsl("Could not find a visible widget named '%1'. Call ui_inspect_widgets to verify exact objectName.").arg(objName), QString(), QString()}}};
        }
        return {true, {{qsl("text"), qsl("Spotlight displayed on widget '%1' for %2ms.").arg(objName).arg(durationMs), QString(), QString()}}};
    }
    return {false, {{qsl("text"), qsl("Invalid action '%1'. Expected one of: start, stop, spotlight, open_chat.").arg(action), QString(), QString()}}};
}

#endif // INCLUDE_MCPSERVER

#ifndef MUDLET_DEVFEEDBACKTOOLS_H
#define MUDLET_DEVFEEDBACKTOOLS_H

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

#include <QDateTime>
#include <QHash>
#include <QImage>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QPair>
#include <QPointF>
#include <QPointer>
#include <QProcessEnvironment>
#include <QRect>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QWidget>

#ifdef INCLUDE_MCPSERVER
#include "TMCPServer.h"
#endif

class QAction;
class QComboBox;
class QFileSystemWatcher;
class QFrame;
class QHBoxLayout;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QProcess;
class QPushButton;
class QScrollArea;
class QSpinBox;
class QTimer;
class QToolBar;
class QToolButton;
class QVBoxLayout;
class mudlet;

enum class DevAnnotationTool {
    Pen = 0,
    Box = 1,
    Arrow = 2,
    Pin = 3,
    Inspect = 4,
};

enum class DevAiEffort {
    Fast = 0,
    Balanced = 1,
    Deep = 2,
};

struct DevWorkspaceDirtyStatus
{
    QStringList modifiedFiles;
    bool hasCompiledSourceChanges = false;
    QStringList untrackedFiles;
};

struct DevTargetedTestPlan
{
    QStringList buildTargets;
    QString ctestRegex;
};

struct DevAnnotationShape
{
    DevAnnotationTool tool = DevAnnotationTool::Pen;
    int colorSlot = 0; // 0 = error red, 1 = warning amber, 2 = ok blue, 3 = update green
    QList<QPointF> points;
    int badgeNumber = 0;
    QString note;
    QJsonObject widgetHit;
};

struct DevFeedbackThread
{
    QString id;
    QString title;
    bool archived = false;
    QDateTime createdUtc;

    QJsonObject toJson() const;
    static DevFeedbackThread fromJson(const QJsonObject& obj);
};

struct DevFeedbackMessage
{
    QString id;
    QString threadId;      // Named session thread id (defaults to "default")
    QString role;          // "user" or "assistant"
    QString status;        // "open" or "resolved"
    QString deliveryState; // "saved", "dispatching", "seen", or "replied" (user messages)
    QString inReplyTo;
    QString providerId;
    QString providerName;
    QStringList dispatchedProviders;
    bool errorReply = false;
    QDateTime timestamp;
    QDateTime seenAt;
    QString text;
    QString windowTitle;
    QString windowClass;
    QString windowObjectName;
    QSize windowSize;
    QString appearance;
    QString cleanImagePath;
    QString annotatedImagePath;
    QString widgetsJsonPath;
    QJsonArray annotations;
    QStringList hitWidgetSummaries;

    QJsonObject toJson() const;
    static DevFeedbackMessage fromJson(const QJsonObject& obj);
};

struct DevAiParsedOutput
{
    QString replyText;
    QString sessionId;
    QString errorMessage;
    bool structured = false;
    bool hasError = false;
};

struct DevAiProviderInfo
{
    QString id;          // "antigravity", "claude", "chatgpt", "gemini", "amp"
    QString displayName; // "Antigravity", "Claude", "ChatGPT (Codex)", "Gemini CLI", "Amp"
    QString binaryName;  // "agy", "claude", "codex", "gemini", "amp"
    QString executablePath;
    bool available = false;
    bool defaultInAll = true;
    bool includedInAll = true;
    bool supportsMcpBridge = false;
    bool supportsNativeImage = false;
};

// Persistent JSON + PNG feedback inbox shared between the in-app Dev Chat drawer,
// Mudlet's built-in TMCPServer, and external developer tools.
class DevFeedbackStore : public QObject
{
    Q_OBJECT

public:
    explicit DevFeedbackStore(const QString& baseDir, QObject* parent = nullptr);

    QString baseDir() const { return mBaseDir; }
    QString chatFilePath() const;
    QString capturesDirPath() const;

    static constexpr const char* scmDefaultThreadId = "default";
    QList<DevFeedbackThread> threads(bool includeArchived = false) const;
    QString activeThreadId() const { return mActiveThreadId; }
    bool setActiveThreadId(const QString& threadId);
    DevFeedbackThread createThread(const QString& title);
    bool renameThread(const QString& threadId, const QString& newTitle);
    bool setThreadArchived(const QString& threadId, bool archived);

    QList<DevFeedbackMessage> messages(const QString& statusFilter = QString(), const QString& threadFilter = QString()) const;
    DevFeedbackMessage messageById(const QString& id) const;
    QString nextMessageId() const;

    bool saveCaptureFiles(
            const QString& messageId, const QImage& cleanImage, const QImage& annotatedImage, const QJsonObject& widgetsDump, QString* pCleanPath, QString* pAnnotatedPath, QString* pWidgetsPath);

    DevFeedbackMessage appendUserMessage(const QString& text,
                                         const QString& windowTitle,
                                         const QString& windowClass,
                                         const QString& windowObjectName,
                                         const QSize& windowSize,
                                         const QString& appearance,
                                         const QImage& cleanImage,
                                         const QImage& annotatedImage,
                                         const QJsonArray& annotations,
                                         const QJsonObject& widgetsDump);

    DevFeedbackMessage appendAssistantReply(const QString& text,
                                            const QString& inReplyTo = QString(),
                                            bool markResolved = false,
                                            const QString& providerId = QString(),
                                            const QString& providerName = QString(),
                                            bool errorReply = false);
    bool markMessageDispatched(const QString& id, const QStringList& providerNames);
    bool resetStaleDispatching(const QString& id = QString());
    bool markMessagesSeen(const QStringList& ids);
    bool setMessageStatus(const QString& id, const QString& status);
    bool removeMessage(const QString& id, bool removeReplies = false);
    int clearResolved();
    void clearAll();
    void reloadFromDisk();

signals:
    void messagesChanged();
    void threadsChanged();

private:
    void ensureDefaultThread();
    bool saveToDisk();
    void ensureWatcher();

    QString mBaseDir;
    QList<DevFeedbackThread> mThreads;
    QString mActiveThreadId;
    QList<DevFeedbackMessage> mMessages;
    QFileSystemWatcher* mpWatcher = nullptr;
    bool mWritingInternally = false;
    mutable int mIdSequence = 0;
};

// Discovers and dispatches Dev Chat prompts + annotated screenshots to the user's
// locally installed, subscription-authenticated AI CLI harnesses (Antigravity, Claude,
// ChatGPT/Codex, Gemini CLI, Amp), individually or concurrently across all providers.
class DevAiDispatcher : public QObject
{
    Q_OBJECT

public:
    static constexpr const char* scmProviderKeyAll = "all";
    static constexpr const char* scmProviderKeyManual = "manual";

    explicit DevAiDispatcher(const QString& runsBaseDir, QObject* parent = nullptr);
    ~DevAiDispatcher() override;

    void discoverProviders(const QStringList& extraSearchDirs = {});
    void setProviderExecutableOverrideForTesting(const QString& providerId, const QString& executablePath);
    void setCommandTimeoutMs(int timeoutMs);

    QList<DevAiProviderInfo> providers() const { return mProviders; }
    QList<DevAiProviderInfo> installedProviders() const;
    QList<DevAiProviderInfo> activeAllProviders() const;
    DevAiProviderInfo providerById(const QString& providerId) const;

    bool providerIncludedInAll(const QString& providerId) const;
    void setProviderIncludedInAll(const QString& providerId, bool included);

    QString selectedProviderKey() const { return mSelectedProviderKey; }
    void setSelectedProviderKey(const QString& key);

    bool allowCodeEdits() const { return mAllowCodeEdits; }
    void setAllowCodeEdits(bool allow);

    DevAiEffort reasoningEffort() const { return mEffort; }
    void setReasoningEffort(DevAiEffort effort);

    QString workspaceDirectory() const { return mWorkspaceDir; }
    void setWorkspaceDirectory(const QString& dir);

    void resetSessions();
    QString sessionIdForProvider(const QString& providerId) const;

    bool busy() const { return !mActiveRuns.isEmpty(); }
    QStringList runningProviderNames() const;
    QString runningProgressDetail() const;
    QString runningProgressForMessage(const QString& messageId) const;
    int activeBatchTotal() const { return mBatchTotal; }
    int activeBatchCompleted() const { return mBatchCompleted; }
    qint64 activeBatchElapsedSecs() const;

    QStringList dispatchMessage(const DevFeedbackMessage& message,
                                const QString& targetKey = QString(),
                                const QString& mudletBridgeBinary = QString(),
                                bool mcpLive = false,
                                bool forceAllowEdits = false,
                                const QString& promptOverride = QString());
    void cancelAll();

    static QProcessEnvironment sanitizedHostEnvironment(const QProcessEnvironment& baseEnv, const QString& homeDir = QString());
    static QString findHarnessExecutable(const QString& binaryName, const QStringList& extraSearchDirs = {});
    static QString detectWorkspaceDirectory(const QString& binaryPath = QString(), const QString& currentPath = QString());
    static QString effortCliValue(DevAiEffort effort);
    static QString effortLabel(DevAiEffort effort);
    static DevWorkspaceDirtyStatus parseGitPorcelain(const QByteArray& output);
    static DevTargetedTestPlan targetedTestsForModifiedFiles(const QStringList& modifiedFiles);
    static QString formatCommitMessageWithTrailer(const QString& rawMessage);
    static QString buildPrompt(const DevFeedbackMessage& message, bool hasMcpBridge, bool allowEdits);
    static QString describeStreamActivity(const QString& providerId, const QJsonObject& ev, QStringList* pEditedFiles = nullptr);
    static DevAiParsedOutput parseProviderResult(const QString& providerId, const QByteArray& stdoutBytes, const QString& fallbackFileText = QString());
    static QPair<QString, QString> parseProviderOutput(const QString& providerId, const QByteArray& stdoutBytes, const QString& fallbackFileText = QString());
    static QString antigravityMcpConfigPath();
    static bool antigravityMcpRegistered();
    static bool connectAntigravityMcp(const QString& mudletBinary, QString* pError = nullptr);

signals:
    void providersChanged();
    void dispatchStateChanged();
    void providerReplied(const QString& inReplyTo, const QString& providerId, const QString& providerName, const QString& replyText, bool errorReply);

private:
    struct ActiveRun
    {
        QString providerId;
        QString providerName;
        QString inReplyTo;
        QPointer<QProcess> process;
        QPointer<QTimer> stallTimer;
        QPointer<QTimer> maxWallTimer;
        QString tempRunDir;
        QString codexLastMessagePath;
        QByteArray stdoutData;
        QByteArray stderrData;
        qsizetype parsedStdoutOffset = 0;
        QString liveProgress;
        QStringList editedFiles;
        int stallTimeoutMs = 180000;
        int maxWallTimeoutMs = 300000;
        QDateTime startedUtc;
        bool usedResume = false;
        bool timedOut = false;
        bool timedOutByStall = false;
        bool cancelled = false;
    };

    void loadSettings();
    void saveIncludedInAllSettings();
    void launchProviderRun(const DevAiProviderInfo& info, const DevFeedbackMessage& message, bool allowEdits, const QString& mudletBridgeBinary, bool mcpLive, const QString& promptOverride);
    void updateLiveProgressFromStdout(ActiveRun& run);
    void finalizeRun(int runId, int exitCode, bool crashed);
    void cleanupRunTempDir(const QString& dirPath);

    QString mRunsBaseDir;
    QString mWorkspaceDir;
    QString mSelectedProviderKey;
    bool mAllowCodeEdits = false;
    DevAiEffort mEffort = DevAiEffort::Balanced;
    int mCommandTimeoutMs = 180000;
    QList<DevAiProviderInfo> mProviders;
    QHash<QString, QString> mTestExecutableOverrides;
    QHash<QString, QString> mSessionIds;
    QHash<int, ActiveRun> mActiveRuns;
    int mNextRunId = 1;
    int mBatchTotal = 0;
    int mBatchCompleted = 0;
    QDateTime mBatchStartedUtc;
};

// Widget inspection helpers usable by both the live annotation overlay and MCP tools.
namespace DevUiInspector {

QJsonObject inspectWidgetAt(QWidget* pTargetWindow, const QPoint& posInWindow, QWidget* pIgnoreSubtree = nullptr);
QJsonObject inspectWidget(QWidget* pTargetWindow, QWidget* pWidget);
QJsonObject inspectWindowWidgets(QWidget* pTargetWindow, const QString& filter = QString(), bool visibleOnly = true, int maxDepth = 10, QWidget* pIgnoreSubtree = nullptr);
QList<QWidget*> listTargetWindows(const QList<QWidget*>& excludeWidgets = {});
QString friendlyWindowLabel(QWidget* pWindow);
QWidget* findTargetWindow(const QString& windowHint = QString(), const QList<QWidget*>& excludeWidgets = {}, QWidget* pPreferredWindow = nullptr);
QString currentAppearanceName();
QString widgetSummaryTag(const QJsonObject& hit);
QString effectiveStyleSheetSnippet(QWidget* pWidget, QWidget* pStopAt = nullptr);
QString findSourceHintForWidget(const QString& objectName, const QString& workspaceDir);
QStringList auditWindowContrast(QWidget* pTargetWindow);

} // namespace DevUiInspector

// Full-window translucent annotation canvas attached directly over any active Mudlet window.
class DevAnnotationOverlay : public QWidget
{
    Q_OBJECT

public:
    explicit DevAnnotationOverlay(QWidget* pTargetWindow);
    ~DevAnnotationOverlay() override;

    QWidget* targetWindow() const { return mpTargetWindow.data(); }
    void setActiveTool(DevAnnotationTool tool);
    DevAnnotationTool activeTool() const { return mActiveTool; }
    void setActiveColorSlot(int slot);
    int activeColorSlot() const { return mActiveColorSlot; }
    void addAnnotationShape(const DevAnnotationShape& shape);
    const QList<DevAnnotationShape>& shapes() const { return mShapes; }
    void undoLastShape();
    void clearShapes();
    void beginEditingShapeNote(int shapeIndex);
    void commitInlineNote();
    void cancelInlineNote();
    QLineEdit* inlineNoteEdit() const { return mpInlineNoteEdit; }
    void setSwitchWindowAvailable(bool available);
    void restyle();

    // Captures clean + composited annotated PNGs and hit-tested widget metadata for every shape.
    bool buildCapture(QImage& cleanImage, QImage& annotatedImage, QJsonArray& annotationsJson, QJsonObject& widgetsDump);
    void finishAndCapture();

signals:
    void captureCompleted(QWidget* pTargetWindow, const QImage& cleanImage, const QImage& annotatedImage, const QJsonArray& annotations, const QJsonObject& widgetsDump);
    void requestSwitchWindow();
    void cancelled();

protected:
    bool eventFilter(QObject* pWatched, QEvent* pEvent) override;
    void paintEvent(QPaintEvent* pEvent) override;
    void mousePressEvent(QMouseEvent* pEvent) override;
    void mouseDoubleClickEvent(QMouseEvent* pEvent) override;
    void mouseMoveEvent(QMouseEvent* pEvent) override;
    void mouseReleaseEvent(QMouseEvent* pEvent) override;
    void keyPressEvent(QKeyEvent* pEvent) override;

private:
    void buildToolbar();
    void positionToolbar();
    void updateToolSelectionUi();
    void updateHoverWidget(const QPoint& pos);
    void paintShapes(QPainter& painter, const QList<DevAnnotationShape>& shapes, qreal scale = 1.0) const;
    QColor colorForSlot(int slot) const;
    QPointF focalPointForShape(const DevAnnotationShape& shape) const;
    QPointF badgeAnchorForShape(const DevAnnotationShape& shape) const;
    int shapeIndexAtBadge(const QPoint& pos) const;
    int shapeIndexAtPoint(const QPoint& pos) const;
    int nextBadgeNumber() const;

    QPointer<QWidget> mpTargetWindow;
    DevAnnotationTool mActiveTool = DevAnnotationTool::Box;
    int mActiveColorSlot = 0;
    QList<DevAnnotationShape> mShapes;
    bool mDrawing = false;
    DevAnnotationShape mActiveShape;
    QPoint mHoverPos;
    QRect mHoverWidgetRect;
    QString mHoverWidgetSummary;
    QStringList mHoverHudLines;

    QFrame* mpToolbar = nullptr;
    QLabel* mpTargetLabel = nullptr;
    QToolButton* mpSwitchWindowBtn = nullptr;
    QToolButton* mpPenBtn = nullptr;
    QToolButton* mpBoxBtn = nullptr;
    QToolButton* mpArrowBtn = nullptr;
    QToolButton* mpPinBtn = nullptr;
    QToolButton* mpInspectBtn = nullptr;
    QLineEdit* mpInlineNoteEdit = nullptr;
    int mEditingShapeIndex = -1;
    QList<QToolButton*> mColorButtons;
    QToolButton* mpUndoBtn = nullptr;
    QToolButton* mpClearBtn = nullptr;
    QPushButton* mpCaptureBtn = nullptr;
    QPushButton* mpCancelBtn = nullptr;
};

// Temporary click-through visual spotlight painted over a specific widget when an MCP client
// calls dev_annotations_trigger(action: "spotlight", object_name: "...").
class DevWidgetSpotlight : public QWidget
{
    Q_OBJECT

public:
    DevWidgetSpotlight(QWidget* pTargetWindow, const QRect& rectInWindow, const QString& label, int durationMs = 3500);

protected:
    void paintEvent(QPaintEvent* pEvent) override;

private:
    QRect mHighlightRect;
    QString mLabel;
};

// Dockable / floating Dev Chat panel showing live MCP status, annotated feedback thread,
// clickable screenshot previews, widget chips, and composer.
class DevChatPanel : public QWidget
{
    Q_OBJECT

public:
    explicit DevChatPanel(DevFeedbackStore* pStore, DevAiDispatcher* pDispatcher = nullptr, QWidget* parent = nullptr);

    void
    stageCapture(QWidget* pTargetWindow, const QImage& cleanImage, const QImage& annotatedImage, const QJsonArray& annotations, const QJsonObject& widgetsDump, const QString& prefillNote = QString());
    void refreshTargetWindows(const QList<QWidget*>& windows, QWidget* pPreferred = nullptr);
    QWidget* selectedTargetWindow() const;
    void refreshAiProviders();
    void refreshAiStatus();
    QString selectedProviderKey() const;
    void refreshMcpStatus();
    void setMcpClientActivity(const QDateTime& whenUtc, const QString& lastTool);
    void setMcpNotice(const QString& message, bool isError = false);
    void refreshThreads();
    void refreshMessages();
    void refreshWorkspaceDirtyStatus(bool force = false);
    void setWorkspaceDirtyStatusForTesting(const DevWorkspaceDirtyStatus& status);
    void setBuildFailureForTesting(const QString& fullLog);
    void setTestCommandOverrideForTesting(const QString& shellCommand);
    void startRebuildAndRelaunch();
    void cancelRebuild();
    bool rebuilding() const;
    void startTargetedTests();
    void startApplyVerifyPipeline(const QString& autoCompareMessageId);
    void cancelTests();
    bool runningTests() const;
    void revertWorkspaceChanges(bool removeUntracked = false);
    void commitWorkspaceChanges(const QString& rawCommitMessage);
    bool gitActionRunning() const;
    void openBeforeAfterCompareDialog(const DevFeedbackMessage& message);
    void showBuildLogDialog(bool forTestLog = false);
    void showRevertConfirmDialog();
    void showCommitDialog();
    void restyle();

    static QString markdownToRichHtml(const QString& markdown);
    static QImage buildPixelDiffImage(const QImage& beforeImg, const QImage& afterImg, double* pChangedPercent = nullptr);

signals:
    void requestAnnotateWindow(QWidget* pTargetWindow);
    void requestQuickScreenshot(QWidget* pTargetWindow);
    void requestCaptureDarkLightPair(QWidget* pTargetWindow);
    void requestToggleMcpServer(bool enable, quint16 port);
    void requestDispatchMessage(const QString& messageId, const QString& providerKey);
    void requestApplyPlan(const QString& assistantMessageId);
    void requestApplyAndVerifyPlan(const QString& assistantMessageId);
    void requestFixErrorWithAi(const QString& kind, const QString& fullLog);
    void requestCancelAi();
    void requestConnectAntigravityMcp();

private:
    void sendStagedOrTextMessage();
    void clearStagedCapture();
    void openImagePreviewDialog(const QString& title, const QString& annotatedPath, const QString& cleanPath);
    void showProviderOptionsMenu();
    void showThreadMenu();
    void showClearMenu();
    void showWorkspaceDiffDialog();
    void updateBuildBarUi();
    bool eventFilter(QObject* pWatched, QEvent* pEvent) override;

    DevFeedbackStore* mpStore = nullptr;
    DevAiDispatcher* mpDispatcher = nullptr;
    QComboBox* mpThreadCombo = nullptr;
    QToolButton* mpNewThreadBtn = nullptr;
    QToolButton* mpThreadMenuBtn = nullptr;
    QComboBox* mpProviderCombo = nullptr;
    QToolButton* mpProviderOptionsBtn = nullptr;
    QPushButton* mpCancelAiBtn = nullptr;
    QLabel* mpAiStatusLabel = nullptr;
    QFrame* mpBuildBar = nullptr;
    QLabel* mpBuildStatusLabel = nullptr;
    QPushButton* mpViewDiffBtn = nullptr;
    QPushButton* mpRunTestsBtn = nullptr;
    QPushButton* mpCommitBtn = nullptr;
    QPushButton* mpRevertBtn = nullptr;
    QPushButton* mpRebuildBtn = nullptr;
    QPushButton* mpBuildLogBtn = nullptr;
    QPushButton* mpFixTestFailureBtn = nullptr;
    QPushButton* mpBuildCancelBtn = nullptr;
    QPointer<QProcess> mpGitStatusProc;
    QPointer<QProcess> mpBuildProc;
    QPointer<QProcess> mpTestProc;
    QPointer<QProcess> mpGitActionProc;
    DevWorkspaceDirtyStatus mDirtyStatus;
    QString mBuildProgressLine;
    QString mBuildFullLog;
    QString mBuildLaunchTarget;
    QString mTestProgressLine;
    QString mTestFullLog;
    QString mTestCommandOverride;
    QString mLastTestSummary;
    QString mGitActionProgress;
    bool mLastBuildFailed = false;
    int mLastTestOutcome = 0; // 0 = none, 1 = passed, -1 = failed
    bool mLastLogIsTest = false;
    bool mAutoRebuildAfterVerifyTests = false;
    QString mPendingAutoCompareMessageId;
    QLabel* mpMcpStatusLabel = nullptr;
    QLabel* mpMcpClientStatusLabel = nullptr;
    QLabel* mpMcpNoticeLabel = nullptr;
    QSpinBox* mpMcpPortSpin = nullptr;
    QDateTime mLastMcpActivityUtc;
    QString mLastMcpToolName;
    QPushButton* mpMcpToggleBtn = nullptr;
    QPushButton* mpCopyEndpointBtn = nullptr;
    QPushButton* mpCopyBridgeBtn = nullptr;
    QPushButton* mpOpenFolderBtn = nullptr;
    QComboBox* mpTargetWindowCombo = nullptr;
    QList<QPointer<QWidget>> mTargetWindows;
    QPushButton* mpAnnotateBtn = nullptr;
    QPushButton* mpSnapBtn = nullptr;
    QPushButton* mpSnapPairBtn = nullptr;
    QToolButton* mpOpenOnlyChip = nullptr;
    QToolButton* mpClearMenuBtn = nullptr;
    QScrollArea* mpThreadScroll = nullptr;
    QWidget* mpThreadContent = nullptr;
    QVBoxLayout* mpThreadLayout = nullptr;
    QHash<QString, QPointer<QLabel>> mLiveDeliveryLabels;

    QFrame* mpStagedBar = nullptr;
    QLabel* mpStagedThumb = nullptr;
    QLabel* mpStagedSummary = nullptr;
    QToolButton* mpStagedClearBtn = nullptr;
    QPlainTextEdit* mpComposer = nullptr;
    QPushButton* mpSendBtn = nullptr;

    bool mFilterOpenOnly = false;
    bool mHasStagedCapture = false;
    QString mStagedWindowTitle;
    QString mStagedWindowClass;
    QString mStagedWindowObjectName;
    QSize mStagedWindowSize;
    QString mStagedAppearance;
    QImage mStagedCleanImage;
    QImage mStagedAnnotatedImage;
    QJsonArray mStagedAnnotations;
    QJsonObject mStagedWidgetsDump;
};

// Compact floating launcher pill embedded inside the active Mudlet top-level window
// so it stays strictly on top of Profile Manager and dialogs on Wayland, X11, macOS,
// and Windows without compositor z-order issues, while staying draggable and excluded
// from captures and widget inspection.
class DevFeedbackPill : public QWidget
{
    Q_OBJECT

public:
    explicit DevFeedbackPill(QWidget* parent = nullptr);

    QWidget* hostWindow() const { return mpHostWindow.data(); }
    void attachToHostWindow(QWidget* pHost);
    bool dockedInToolBar() const { return mDocked; }
    QToolBar* dockedToolBar() const;
    void setDockedInToolBar(bool docked, QToolBar* pToolBar = nullptr, bool persistSetting = true);
    void setSuppressedForOverlay(bool suppressed);
    void repositionInHost();
    void setUnreadReplies(bool hasUnread);
    void restyle();

signals:
    void annotateClicked();
    void chatClicked();
    void dockToggleRequested(bool dock);
    void hideOnStartupRequested();

protected:
    bool eventFilter(QObject* pWatched, QEvent* pEvent) override;
    void mousePressEvent(QMouseEvent* pEvent) override;
    void mouseMoveEvent(QMouseEvent* pEvent) override;
    void mouseReleaseEvent(QMouseEvent* pEvent) override;

private:
    void scheduleRaise();
    void updateDockControlState();

    QPointer<QWidget> mpHostWindow;
    QPointer<QToolBar> mpDockedToolBar;
    QPointer<QWidget> mpToolBarHost;
    QPointer<QWidget> mpToolBarSpacer;
    QPointer<QAction> mpToolBarSpacerAction;
    QPointer<QAction> mpToolBarPillAction;
    QFrame* mpFrame = nullptr;
    QHBoxLayout* mpFrameLayout = nullptr;
    QLabel* mpDragHandle = nullptr;
    QToolButton* mpAnnotateBtn = nullptr;
    QToolButton* mpChatBtn = nullptr;
    QToolButton* mpDockBtn = nullptr;
    bool mHasUnread = false;
    bool mSuppressedForOverlay = false;
    bool mDocked = false;
    bool mDragging = false;
    bool mPendingUndockDrag = false;
    bool mRaisePending = false;
    bool mHasCustomRelPos = false;
    QPointF mCustomRelPos;
    QPoint mDragOffset;
    QPoint mDockDragStartGlobal;
};

// Coordinates global hotkeys (Ctrl+Shift+A / Ctrl+Shift+D), annotation overlays, Dev Chat panel,
// persistent feedback inbox, and Mudlet's extended MCP dev tools.
class DevFeedbackController : public QObject
#ifdef INCLUDE_MCPSERVER
,
                              public IMCPToolProvider
#endif
{
    Q_OBJECT

public:
    static DevFeedbackController* initialize(mudlet* pMudlet, const QString& storeBaseDir = QString());
    static DevFeedbackController* instance();

    explicit DevFeedbackController(const QString& storeBaseDir, QObject* parent = nullptr);
    ~DevFeedbackController() override;

    DevFeedbackStore* store() const { return mpStore; }
    DevAiDispatcher* aiDispatcher() const { return mpAiDispatcher; }
    DevChatPanel* chatPanel() const { return mpChatPanel; }
    DevAnnotationOverlay* activeOverlay() const { return mpActiveOverlay.data(); }

    void toggleChatPanel();
    void showChatPanel();
    void ensureLauncherPill();
    void hideLauncherPill();
    void syncLauncherPillHost(QWidget* pPreferredHost = nullptr, QWidget* pExcludingHost = nullptr);
    void setLauncherPillDocked(bool dock);
    static bool showLauncherPillOnStartup();
    void setShowLauncherPillOnStartup(bool show);
    DevFeedbackPill* launcherPill() const { return mpLauncherPill.data(); }
    bool ensureMcpRunning();
    void dispatchMessageToAi(const QString& messageId, const QString& providerKey = QString());
    void applyAssistantPlan(const QString& assistantMessageId, bool autoVerify = false);
    void fixErrorWithAi(const QString& kind, const QString& fullLog);
    void startAnnotation(QWidget* pTargetWindow = nullptr);
    void switchAnnotationTargetWindow();
    void stopAnnotation();
    void captureQuickScreenshot(QWidget* pTargetWindow = nullptr);
    void captureDarkLightPair(QWidget* pTargetWindow = nullptr);
    bool spotlightWidget(const QString& objectName, const QString& windowHint = QString(), const QString& label = QString(), int durationMs = 3500);
    void applyAppearance();

#ifdef INCLUDE_MCPSERVER
    void attachToMCPServer(TMCPServer* pServer);
    QJsonArray availableTools() const override;
    bool hasTool(const QString& toolName) const override;
    MCPExtraToolResult callTool(const QString& toolName, const QJsonObject& arguments) override;
#endif

protected:
    bool eventFilter(QObject* pWatched, QEvent* pEvent) override;

private:
    QList<QWidget*> internalWidgets() const;
    void ensureChatPanel();

#ifdef INCLUDE_MCPSERVER
    MCPExtraToolResult toolDevChatList(const QJsonObject& args);
    MCPExtraToolResult toolDevAnnotationGet(const QJsonObject& args);
    MCPExtraToolResult toolDevChatReply(const QJsonObject& args);
    MCPExtraToolResult toolUiScreenshot(const QJsonObject& args) const;
    MCPExtraToolResult toolUiInspectWidgets(const QJsonObject& args) const;
    MCPExtraToolResult toolDevAnnotationsTrigger(const QJsonObject& args);

    QPointer<TMCPServer> mpMCPServer;
    QDateTime mLastMcpActivityUtc;
    QString mLastMcpToolName;
#endif

    DevFeedbackStore* mpStore = nullptr;
    DevAiDispatcher* mpAiDispatcher = nullptr;
    QPointer<DevChatPanel> mpChatPanel;
    QPointer<DevFeedbackPill> mpLauncherPill;
    QPointer<DevAnnotationOverlay> mpActiveOverlay;
    QPointer<DevWidgetSpotlight> mpActiveSpotlight;
    QPointer<QWidget> mLastInteractedWindow;
    bool mMcpAutoStartSuppressed = false;
    QString mPendingVerifyFollowUpId;
    QString mPendingVerifySourceMsgId;
};

#endif // MUDLET_DEVFEEDBACKTOOLS_H

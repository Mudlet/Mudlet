#ifndef MUDLET_TCONSOLE_H
#define MUDLET_TCONSOLE_H

/***************************************************************************
 *   Copyright (C) 2008-2012 by Heiko Koehn - KoehnHeiko@googlemail.com    *
 *   Copyright (C) 2014 by Ahmed Charles - acharles@outlook.com            *
 *   Copyright (C) 2014-2016, 2018-2023 by Stephen Lyons                   *
 *                                               - slysven@virginmedia.com *
 *   Copyright (C) 2016 by Ian Adkins - ieadkins@gmail.com                 *
 *   Copyright (C) 2020 by Matthias Urlichs matthias@urlichs.de            *
 *   Copyright (C) 2022 by Thiago Jung Bauermann - bauermann@kolabnow.com  *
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


#include "TBuffer.h"
#include "TConsoleModel.h"
#include "TDebug.h"
#include "TGlyphCache.h"
#include "TPrintSink.h"
#include "enums.h"

#include <QElapsedTimer>
#include <QFont>
#include <QPixmap>
#include <QPointer>
#include <QWidget>

#include <map>
#include <memory>
#include <vector>

class TCaretPane;
class QCloseEvent;
class QHBoxLayout;
class QLineEdit;
class QScrollBar;
class QShortcut;
class QSplitter;
class QTimer;
class QToolButton;
class QVideoWidget;

class dlgMapper;
class Host;
class TTextEdit;
class TCommandLine;
class TDocumentPanes;
class TDockWidget;
class TLabel;
class TScrollBox;
class TSplitter;
class dlgNotepad;


// QWidget stays first so moc sees the QObject base.
class TConsole : public QWidget, public TPrintSink, public TDebug::Sink
{
    Q_OBJECT

public:
    enum ConsoleTypeFlag {
        UnknownType = 0x0,         // Should not be encountered but left as a trap value
        CentralDebugConsole = 0x1, // One of these for whole application
        ErrorConsole = 0x2,        // The bottom right corner of the Editor, one per profile
        MainConsole = 0x4,         // One per profile
        SubConsole = 0x8,          // Overlaid on top of MainConsole instance, should be uniquely named in pool of SubConsole/UserWindow/Buffers AND Labels
        UserWindow = 0x10,         // Floatable/Dockable console, should be uniquely named in pool of SubConsole/UserWindow/Buffers AND Labels
        Buffer = 0x20              // Non-visible store for data that can be copied to/from other per profile TConsoles, should be uniquely named in pool of SubConsole/UserWindow/Buffers AND Labels
    };
    Q_DECLARE_FLAGS(ConsoleType, ConsoleTypeFlag)

    Q_DISABLE_COPY(TConsole)
    // A model handed in keeps its own name, and may already hold lines
    explicit TConsole(Host*, const QString&, const ConsoleType type = UnknownType, QWidget* parent = nullptr, std::unique_ptr<TConsoleModel> handedModel = {});
    ~TConsole() override;

    void reset();
    void resizeConsole();
    Host* getHost();
    TConsoleModel& model() { return *mpModel; }
    const TConsoleModel& model() const { return *mpModel; }
    void insertText(const QString&);
    void clear();
    // The view's half of clear(), for a buffer something else has already cleared: drops the selection,
    // split and horizontal scroll, which index lines that are gone.
    void bufferCleared();
    void closeEvent(QCloseEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void clearSelection() const;

    void setWrapAt(int pos) { mpModel->setWrapAt(pos); }
    int getWrapAt();

    void setIndentCount(int count) { mpModel->setIndentCount(count); }

    void setHangingIndentCount(int count) { mpModel->setHangingIndentCount(count); }

    TLinkStore& getLinkStore() { return buffer.mLinkStore; }
    bool moveCursor(int x, int y);
    void setFgColor(int, int, int);
    void setFgColor(const QColor&);
    void setBgColor(int, int, int, int);
    void setBgColor(const QColor&);
    void setCommandBgColor(const QColor&);
    void setCommandBgColor(int, int, int, int);
    void setCommandFgColor(const QColor&);
    void setCommandFgColor(int, int, int, int);
    void setScrollBarVisible(bool);
    void setHorizontalScrollBar(bool);
    void setScrolling(const bool state);

    // Model state, not view state: the main console shares Host's, so a link
    // concealed while the profile was open stays concealed once the widget has
    // gone.
    THyperlinkCompactManager& getHyperlinkCompactManager() { return mpModel->mHyperlinkCompactManager; }
    THyperlinkSelectionManager& getHyperlinkSelectionManager() { return mpModel->mHyperlinkSelectionManager; }
    THyperlinkVisibilityManager& getHyperlinkVisibilityManager() { return mpModel->mHyperlinkVisibilityManager; }

    void setCmdVisible(bool);
    // Whether a script has taken the main command line out of the footer row; only a main console ever answers true
    virtual bool mainCommandLinePlaced() const { return false; }
    int commandLineLayerHeight(const int commandLineHeight) const;
    void changeColors();
    // The main console's foot and find bar in the input line's colours, the debug console's find bar in the application's. Run again
    // when a script's sheet changes: one that names QToolButton or QLineEdit takes those controls from the design
    void applyFootStyle();
    // Whether a wheel turn that way is the console's: never with scrolling disabled; always while scrolled back, so it
    // keeps the wheel until back at its bottom; otherwise only up, with lines above the screen. False lets it go on to the parent
    bool usesWheel(bool up);
    // Whether the document view shows in place of the grid panes
    bool documentShown() const;
    void setDocumentShown(bool shown);
    // Lines a page key scrolls by
    int pageRows() const;
    // Return what usesWheel() did before the scroll; scrollUp() also does nothing when that was false
    bool scrollDown(int lines);
    bool scrollUp(int lines);
    // To an absolute buffer position, as the scroll bar does, splitting the screen if it is not split yet
    // The column, where given, is the character on the line before `line` that must be in view
    void scrollTo(int line, int column = -1);
    void print(const QString& msg);
    void print(const char*);
    // timeStampOverride keeps the arrival time for held-back content being replayed; csmNoTimeStamp stamps it now.
    void print(const QString& msg, QColor fgColor, QColor bgColor, qint64 timeStampOverride = TBuffer::csmNoTimeStamp);
    // The repaint cues for text the model wrote: showNewLines() for lines appended to it, and
    // showCommandEcho() for whatever TConsoleModel::printCommand() did.
    void showNewLines();
    void showCommandEcho(const TConsoleModel::CommandEcho&);
    // A find bar is hidden until this is called: the Central Debug Console's from Ctrl+F or its context menu, the main
    // console's from openSearch() while a script has the main command line placed.
    void showSearchBar();
    // Find from a command line: the selection, if any, and the keyboard into the search field, in the footer row or,
    // while a script has the main command line out of that row, in the find bar.
    void openSearch();
    void printFormatted(const QString& text, const std::vector<TChar>& formatting, const TLinkStore& sourceLinkStore) override;
    void printDebugLine(const QString& text, const QColor& foreground, const QColor& background, qint64 arrivalMSecs) override;
    void discardAll() override;
    void discardLastLine() override;
    void printSystemMessage(const QString& msg);
    void printCommand(QString&);
    int getLastLineNumber();
    void refresh();
    void refreshView() const;
    // Repaint just the lines the current selection covers, for the callers that
    // change their text where it stands instead of appending new text.
    void markSelectionDirty();
    // Repaint the given buffer lines in both panes.
    void markLinesDirty(int firstLine, int lastLine);
    // A screen reader hears the task on this row with its new state: the box changing is seen, not heard
    void announceTaskChange(int row);
    void raiseMudletMousePressOrReleaseEvent(QMouseEvent*, const bool);
    void setFontSize(int);
    // Ctrl+wheel and Ctrl+= / Ctrl+- / Ctrl+0: the game window steps the profile's display font, a user window its own
    void stepTextSize(int steps);
    void resetTextSize();
    bool setConsoleBackgroundImage(const QString&, int);
    bool resetConsoleBackgroundImage();
    bool setWindowBackgroundImage(const QString&, int);
    bool resetWindowBackgroundImage();
    void updateMainFrameTransparency();
    // False only when a scale failed; no source or an unsized widget defers to the next resize
    bool updateWindowBackgroundCoverPixmap();
    static QRect coverSourceRect(const QSize& sourceSize, const QSize& targetSize);
    void setBorderColor(const QColor&);
    QColor borderColor() const { return mBorderColor; }
    void lowerMainDisplay();
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    void setConsoleBgColor(int, int, int, int);
    QColor getConsoleBgColor() const { return mBgColor; }
    // Not used:    void setConsoleFgColor(int, int, int);
    // Returns the size of the main buffer area (excluding the command line and toolbars).
    QSize getMainWindowSize() const;
    // For a MainConsole hidden by a tab switch, which gets no resize events: NAWS-reports its restored size.
    void syncHiddenScreenDimensions();
    // Not pushed back by a later call, so changes that never stop still reach a hidden console every 100 ms
    void syncHiddenScreenDimensionsSoon();
    // What a MainConsole hidden by a tab switch will measure when it comes back
    QSize sizeComingBackTo() const;
    ConsoleType getType() const { return mType; }
    virtual void setProfileName(const QString&);
    void setCaretMode(bool enabled);
    // The view caret mode works in: the document view's upper pane while it shows, else the grid's
    TCaretPane* caretPane() const;
    void setSearchOptions(const enums::BufferSearchOptions);
    void setF3SearchEnabled(const bool enabled);
    void setProxyForFocus(TCommandLine*);
    void setCompactInputLine(const bool state);
    void repaintPanes() const;
    void raiseMudletSysWindowResizeEvent(const int overallWidth, const int overallHeight);
    // Raises an event if the number of lines (in the
    // (QStringList) TBuffer::lineBuffer) exceeds the number of rows in a
    // non-scrolling window:
    void handleLinesOverflowEvent(const int lineCount);
    void clearSplit();
    bool showTimeStamps() const { return mpModel->mShowTimeStamps; }
    void raiseMudletResizeEvent();
    // Shows the model's timestamp flag as it now stands.
    void applyTimeStamps();
    // This hides QWidget::setFont(const QFont&) rather than overriding it
    // (QWidget::setFont is non-virtual). The forceChange parameter is needed
    // when calling from setFontSize(...) because that modifies
    // mDisplayFontDetails before calling this, and the TFontAttributes
    // comparison would otherwise see no change:
    void setFont(const QFont&, const bool forceChange = false);


    QPointer<Host> mpHost;

    // Initialised in the constructor:
    TFontAttributes mDisplayFontDetails;

    // Only assigned a value for user windows:
    QPointer<TDockWidget> mpDockWidget;
    QPointer<TCommandLine> mpCommandLine;
    // Floating over the bottom right of the text: the Central Debug Console's, and the main console's once a placed
    // command line has needed one.
    QPointer<QWidget> mpFindBar;
    // The bar's card lets the text behind it show through, so a rule or a line under it still reads as one
    static constexpr qreal scmFindBarCardOpacity = 0.8;

    // Empty for the main console, whose model is its Host's, as Host runs triggers through it; other consoles own theirs.
    // The members below alias the model, so these must be declared first.
    std::unique_ptr<TConsoleModel> mpOwnModel;
    TConsoleModel* mpModel = nullptr;
    TBuffer& buffer;
    std::unique_ptr<TGlyphCache> mpGlyphCache;
    TTextEdit* mUpperPane = nullptr;
    // The document view, made only for a main console and only when TDocumentPanes::wanted()
    TDocumentPanes* mpDocument = nullptr;
    TTextEdit* mLowerPane = nullptr;

    QToolButton* emergencyStop = nullptr;
    QWidget* layer = nullptr;
    QWidget* layerCommandLine = nullptr;
    QHBoxLayout* layoutLayer2 = nullptr;

    QColor& mBgColor;
    QColor& mFgColor;
    QColor& mCommandBgColor;
    QColor& mCommandFgColor;

    int& mButtonState;

    QString& mConsoleName;
    QString& mCurrentLine;
    int& mEngineCursor;

    int& mIndentCount;
    int& mHangingIndentCount;
    QMargins mBorders;
    int mOldX = 0;
    int mOldY = 0;

    TChar& mFormatCurrent;
    QString mFormatSequenceRest;

    QWidget* mpBaseVFrame = nullptr;
    QWidget* mpTopToolBar = nullptr;
    QWidget* mpBaseHFrame = nullptr;
    QWidget* mpLeftToolBar = nullptr;
    QWidget* mpMainFrame = nullptr;
    QWidget* mpRightToolBar = nullptr;
    QWidget* mpMainDisplay = nullptr;
    QWidget* mpWindowBackground = nullptr;

    QPointer<dlgMapper> mpMapper;

    QScrollBar* mpScrollBar = nullptr;
    QScrollBar* mpHScrollBar = nullptr;

    QElapsedTimer mProcessingTimer;

    bool& mTriggerEngineMode;

    QPoint& mUserCursor;
    int& mWrapAt;
    QLineEdit* mpLineEdit_networkLatency = nullptr;
    QPoint& P_begin;
    QPoint& P_end;
    QString& mProfileName;
    TSplitter* splitter = nullptr;
    bool& mIsPromptLine;
    QToolButton* logButton = nullptr;
    QToolButton* timeStampButton = nullptr;
    QToolButton* replayButton = nullptr;
    QLineEdit* mpBufferSearchBox = nullptr;
    QAction* mpAction_searchCaseSensitive = nullptr;
    QToolButton* mpBufferSearchUp = nullptr;
    QToolButton* mpBufferSearchDown = nullptr;
    int& mCurrentSearchResult;
    // Not used:
    // QList<int> mSearchResults;
    // The term that is currently being search for (currently only for the main
    // console):
    QString mSearchQuery;
    QWidget* mpButtonMainLayer = nullptr;
    int mBgImageMode = 0;
    QString mBgImagePath;
    int mWindowBgImageMode = 0;
    QString mWindowBgImagePath;
    QPixmap mWindowBgSourcePixmap;
    bool mHScrollBarEnabled = false;
    bool& mScrollBarEnabled;
    ControlCharacterMode mControlCharacter = ControlCharacterMode::AsIs;
    QVideoWidget* mpVideoWidget = nullptr;
    QSplitter* commandSplitter = nullptr;

public slots:
    void slot_searchBufferUp();
    void slot_searchBufferDown();
    void slot_toggleReplayRecording();
    void slot_stopAllItems(bool);
    void slot_toggleLogging();
    void slot_changeControlCharacterHandling(const ControlCharacterMode);
    void slot_toggleSearchCaseSensitivity(bool);
    void slot_toggleTimeStamps(const bool);
    void slot_saveCommandSearchSettings();

signals:
    void resized(QResizeEvent* event);

protected:
    // For a console with a command line, which the output area is laid out above
    void layoutMainDisplay();
    // The latency readout's words with no connection; applyFootStyle() keeps room for them whatever the readout shows
    static QString latencyReadoutDisconnected();
    // The search field's leading glyph by its width alone, so the words do not move aside as the first character is
    // typed, and its clear cross only while it holds text and, in the main console, is wide enough for it
    void fitSearchSideWidgets();
    // The row holding the main console's command line and the search box; null for other consoles
    QWidget* foot() const { return mpFoot; }
    void positionFindBar();
    // The main console's find bar put away and its search widgets back in their places in the footer row; true when
    // the search field had the keyboard, which the move takes from it
    bool returnSearchWidgetsToFoot();
    void dragEnterEvent(QDragEnterEvent*) override;
    void dragMoveEvent(QDragMoveEvent*) override;
    void dropEvent(QDropEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void mousePressEvent(QMouseEvent*) override;

    bool mAlertOnNewData = true;

private slots:
    void slot_adjustAccessibleNames();
    void slot_clearSearchResults();
    void slot_hyperlinkVisibilityChanged();
    void focusOnSearchResultAndAnnounce(int searchX, int searchY);
    void hideSearchBar();

private:
    void createFindBar();
    // The main console's: made the first time it is needed, as the search widgets stay in the footer row until then
    void moveSearchWidgetsIntoFindBar();
    bool findBarShown() const;
    // MainConsole only: subtract the profile's main window borders. The height spans a
    // scrollback split as well, since that is what the game is told.
    int upperPaneWidthFor(const int consoleWidth) const;
    int upperPaneHeightFor(const int consoleHeight) const;
    void syncHostScreenDimensions(const int paneWidthPx, const int paneHeightPx);
    int textSize() const;
    void applyTextSize(int size, const QString& notice);
    void raiseFontChangeEvent();
    void raiseResizeEvents(const int overallWidth, const int overallHeight);
    void restoreCommandSearchSettings();
    void updateScrollBarStyle();
    void applyFootSeamColour();
    int footSeamHeightShown() const;
    // The height the command line at the foot takes off the console, with or without the seam above it
    int footHeight(const bool withSeam) const;
    // Returns whether the lower pane was hidden
    bool showLowerPane();

    ConsoleType mType = UnknownType;
    // the size the last resize reported to Lua
    QSize mOldSize;
    // MainConsole only: a hidden profile is resized at most every 100 ms, however fast a drag steps
    QTimer* mpHiddenSyncTimer = nullptr;
    // only ever written from a size that was really measured, so what
    // getMainWindowSize() falls back to while the console is hidden or too small
    // to measure cannot be a size the window never had
    mutable QSize mLastMeasuredSize;
    enums::BufferSearchOptions mSearchOptions = enums::BufferSearchOptionNone;
    // Mirrors mpAction_searchCaseSensitive at the search field's trailing edge
    QToolButton* mpBufferSearchMatchCase = nullptr;
    QAction* mpAction_searchGlyph = nullptr;
    // Qt's clear cross at the field's trailing edge, and the button QLineEdit made for it
    QAction* mpAction_searchClear = nullptr;
    QWidget* mpSearchClearCross = nullptr;
    // MainConsole only: the narrowest the field shows its leading glyph at, with room beside it for the Aa switch, the
    // clear cross and four typed characters, and while empty for the Aa switch and the whole placeholder
    int mSearchWidthForGlyph = 0;
    // MainConsole only: the narrowest the field shows its clear cross at, with room beside it for the Aa switch and four
    // typed characters
    int mSearchWidthForClearCross = 0;
    bool& mScrollingEnabled;
    bool mF3SearchEnabled = false;
    QPointer<QShortcut> mpSearchNextShortcut;
    QPointer<QShortcut> mpSearchPrevShortcut;
    // The size of the TConsole in (normal) "character" cells:
    QSize mDimensions;
    int mReportedTimeStampWidth = 0;
    // showEvent() reports only a toggle made while hidden: reporting every show would send a font change's grid
    bool mTimeStampReportPending = false;
    // mpMainFrame's palette cannot hold this - it is rebuilt from scratch on every colour change
    QColor& mBorderColor;
    // latches the 'cover' scale failure so a resize drag does not repeat the warning
    bool mWindowBgCoverScaleFailed = false;
    // In the main console the search box shares commandSplitter, so the seam must span mpFoot
    QWidget* mpFootSeam = nullptr;
    QWidget* mpFoot = nullptr;
    // The main console's consoleSearchGroup in the footer: the search field, then its earlier and later buttons
    QHBoxLayout* mpFootSearchRow = nullptr;
    // What the search field is allowed in the footer row, kept while the find bar caps it
    int mSearchFieldFootMaximumWidth = QWIDGETSIZE_MAX;
};

Q_DECLARE_OPERATORS_FOR_FLAGS(TConsole::ConsoleType)

#if !defined(QT_NO_DEBUG)
inline QDebug& operator<<(QDebug& debug, const TConsole::ConsoleType& type)
{
    QString text;
    const QDebugStateSaver saver(debug);
    // clang-format off
    switch (type) {
    case TConsole::UnknownType:
        text = qsl("Unknown");
        break;
    case TConsole::CentralDebugConsole:
        text = qsl("Central Debug Console");
        break;
    case TConsole::ErrorConsole:
        text = qsl("Profile Error Console");
        break;
    case TConsole::MainConsole:
        text = qsl("Profile Main Console");
        break;
    case TConsole::SubConsole:
        text = qsl("Mini Console");
        break;
    case TConsole::UserWindow:
        text = qsl("User Window");
        break;
    case TConsole::Buffer:
        text = qsl("Buffer");
        break;
    default:
        text = qsl("Non-coded Type");
    }
    // clang-format on
    debug.nospace() << text;
    return debug;
}
#endif // !defined(QT_NO_DEBUG)

#endif // MUDLET_TCONSOLE_H

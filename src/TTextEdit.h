#ifndef MUDLET_TTEXTEDIT_H
#define MUDLET_TTEXTEDIT_H

/***************************************************************************
 *   Copyright (C) 2008-2011 by Heiko Koehn - KoehnHeiko@googlemail.com    *
 *   Copyright (C) 2014 by Ahmed Charles - acharles@outlook.com            *
 *   Copyright (C) 2015, 2018, 2020, 2026 by Stephen Lyons                 *
 *                                                        - slysven1@pm.me *
 *   Copyright (C) 2016-2017 by Ian Adkins - ieadkins@gmail.com            *
 *   Copyright (C) 2017 by Chris Reid - WackyWormer@hotmail.com            *
 *   Copyright (C) 2018 by Huadong Qi - novload@outlook.com                *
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


#include <QColor>
#include <QElapsedTimer>
#include <QPointer>
#include <QImage>
#include <QRect>
#include <QTimer>
#include <QWidget>

#include <chrono>
#include <memory>
#include <string>
#include <vector>


class Host;
class TBuffer;
class TConsole;
class TChar;
class TGlyphCache;

class QScrollBar;
class QString;


class TTextEdit : public QWidget
{
    Q_OBJECT

    friend class TAccessibleTextEdit;

public:
    Q_DISABLE_COPY(TTextEdit)
    TTextEdit(TConsole*, QWidget*, TBuffer* pB, Host* pH, bool isLowerPane);
    ~TTextEdit();
    void paintEvent(QPaintEvent*) override;
    void contextMenuEvent(QContextMenuEvent* event) override;
    // The console's own menu, without anything for a link at that position
    void showContextMenu(const QPoint& globalPosition);
    void drawForeground(QPainter&, const QRect&);
    void showNewLines();
    void forceUpdate();
    void stopDragScroll();
    // Records that the text of these buffer lines changed where it stands,
    // rather than the whole screen being untrustworthy. Unlike forceUpdate()
    // this keeps the scroll shortcut: the rows the lines land on simply join
    // the band that gets redrawn.
    void markLinesDirty(const int firstLine, const int lastLine);
    void needUpdate(int, int);
    void scrollTo(int);
    void scrollH(int);
    void scrollUp(int lines);
    void scrollDown(int lines);
    void wheelEvent(QWheelEvent* e) override;
    void resizeEvent(QResizeEvent* event) override;
    void moveEvent(QMoveEvent* event) override;
    void changeEvent(QEvent* event) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void leaveEvent(QEvent*) override;
    void showEvent(QShowEvent* event) override;
    void updateScreenView();
    void updateScrollBar(int);
    void calculateHMaxRange();
    void updateHorizontalScrollBar();
    void highlightSelection();
    void unHighlight();
    void endDrag() { mMouseTracking = false; }
    void focusInEvent(QFocusEvent* event) override;
    int imageTopLine();
    bool hasSelectedText() const;
    int bufferScrollDown(int lines);
    // Not used:    void setConsoleFgColor(int r, int g, int b) { mFgColor = QColor(r, g, b); }
    void setConsoleBgColor(int r, int g, int b, int a) { mBgColor = QColor(r, g, b, a); }
    void resetHScrollbar()
    {
        mScreenOffset = 0;
        mMaxHRange = 0;
    }
    int getScreenHeight() const { return mScreenHeight; }
    QSize drawableSize() const;
    void searchSelectionOnline();
    int getColumnCount() const;
    int getRowCount() const;
    int drawnColumnCount() const;
    // Upper pane only: its grid is what Host::windowGridSize() answers for the console.
    void reportGridSize();
    void toggleTimeStamps(const bool);

#if defined(DEBUG_CODEPOINT_PROBLEMS)
    void reportCodepointErrors();
#endif

    void initializeCaret();
    // Any move but Up, Down, PageUp and PageDown picks a column, so it drops the one they keep for a longer line
    void setCaretPosition(int line, int column, bool keepBankedColumn = false);
    bool caretShown() const;
    // Onto the first or the last link, where Tab leaving the script buttons lands; nowhere new with no links
    void moveCaretToLink(bool first);
    QString linkAnnouncement(int linkIndex) const;
    void updateCaret();
    void showKeyboardContextMenu();
    void showLinkMenuAt(int linkIndex, const QPoint& globalPosition, bool alreadyActivated = false);
    QPoint caretGlobalPosition();
    void announceLinkFocus(int linkIndex);

    QColor mBgColor;
    // position of cursor, in characters, across the entire buffer. The upper
    // pane's lives in its console's model, where getScroll() reads it.
    int& mCursorY;
    int mCursorX = 0;

    // Position of "caret", the cursor used for accessibility purposes.
    int mCaretLine = 0;
    int mCaretColumn = 0;
    // If the current line is shorter than the previous one, hold here the
    // previous column value so that we can return to it if the next line is
    // long enough again.
    int mOldCaretColumn = 0;
    // Unset until the caret is first placed, so a pane with its own caret starts on the latest line
    bool mCaretPlaced = false;

    friend class AnalyseCharactersTest;
    friend class ConsoleSearchBarTest;
    friend class CopyAsImageTest;
    friend class CommandLineKeyHandlingTest;
    friend class SplitCharacterFormatTest;
    friend class FramePacingTest;
    friend class FrontendRefreshSeamTest;
    friend class MainConsoleSelectionTest;
    friend class TextEditAccessibleInterfaceTest;
    friend class OpaqueConsolePaintTest;
    friend class ScrollLostOnPartialRepaintTest;
    friend class TTextEditBlinkTest;
    friend class BlinkRowRepaintTest;
    friend class PipelineBenchmark;
    friend class NawsWidthReportTest;
    static bool shouldRegisterBlinkClient(bool enableBlinkText, bool hasBlinkingContentInRedrawnRegion, bool isBlinkClientRegistered, bool reusedCachedScreenContent);
    static QSize smallestEnclosingSurfaceSize(int screenWidth, int fontWidth, int pixmapHeight, qreal devicePixelRatio);

    QColor mFgColor;
    bool mIsCommandPopup = false;
    // If true, this TTextEdit is to display the last lines in
    // mpConsole.mpBuffer. This is always true for the lower main window panel
    // but it is RESET when the upper one is scrolled upwards. The name appears
    // to be related to the file monitoring feature in the *nix tail command.
    // See, e.g.: https://en.wikipedia.org/wiki/Tail_(Unix)#File_monitoring
    bool mIsTailMode = true;
    // The link whose menu is showing, 0 for none; its actions carry the item's index plus one
    int mPopupLinkIndex = 0;
    // Its TLinkStore::issueOf() as the menu was built, as a pick must not run a link that has since taken its id
    qint64 mPopupLinkIssue = 0;
    // Activating a local: link with a menu opens the menu, so choosing an item must not change its selection a second time
    bool mPopupLinkAlreadyActivated = false;
    // How many lines the screen scrolled since it was last rendered.
    int mScrollVector;
    QRegion mSelectedRegion;

public slots:
    void slot_copySelectionToClipboard();
    void slot_copySelectionToSearchBar();
    void slot_selectAll();
    void slot_scrollBarMoved(int);
    void slot_hScrollBarMoved(int);
    void slot_popupMenu();
    void slot_copySelectionToClipboardHTML();
    void slot_searchSelectionOnline();
    void slot_analyseSelection();
    void slot_changeIsAmbigousWidthGlyphsToBeWide(bool);
    void slot_changeEnableBlinkText(bool);
    void slot_blinkStateChanged();
    void slot_scrollStoppedTimeout();
#if defined(DEBUG_CODEPOINT_PROBLEMS)
    void slot_changeDebugShowAllProblemCodepoints(const bool);
#endif
    void slot_mouseAction(const QString&);

protected:
    bool focusNextPrevChild(bool next) override;
    bool event(QEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;

private slots:
    void slot_copySelectionToClipboardImage();
    void slot_showSelectionAnalysis();

private:
    bool ownsCaret() const;
    int mainWindowRows() const;
    void applyPendingScrollBarUpdate();
    void followTrimsWithDirtyLines();
    QString getSelectedText(const QChar& newlineChar = QChar::LineFeed, const bool showTimestamps = false);
    inline static QString htmlCenter(const QString&);
    QString selectionAnalysisHtml();
    static QString convertWhitespaceToVisual(const QChar& first, const QChar& second = QChar::Null);
    static QString byteToLuaCodeOrChar(const char*);
    std::pair<bool, int> drawTextForClipboard(QPainter& p, QRect r, int lineOffset) const;
    int convertMouseXToBufferX(const int mouseX, const int lineNumber, bool* isOutOfbounds, bool* isOverTimeStamp = nullptr) const;
    int getGraphemeWidth(uint unicode, QStringView grapheme) const;
    void normaliseSelection();
    // Borrows mScreenBuffer's rows, so it must not outlive a reallocation of it.
    QImage cachedScreen();
    void slideScreenWindow(int deviceRows);
    bool backgroundIsOpaque() const;
    void paintNothing(const QRect&);
    int fallbackScreenWidth() const;
    // Coalescing replacement for update() on the paths that new output drives.
    // Those paints run inside the receive loop, so one per network packet
    // delays the next packet; capping them at one per paintPaceMs() lets a
    // flood put several packets' worth of text into a single frame. An
    // invalid rect means the whole widget.
    void scheduleUpdate(const QRect& rect = QRect());
    void updateTextCursor(const QMouseEvent* event, int lineIndex, int tCharIndex, bool isOutOfbounds);
    bool establishSelectedText();
    std::pair<int, int> visibleLines();
    void expandSelectionToWords();
    void expandSelectionToLine(int);
    inline void replaceControlCharacterWith_Picture(const uint, QStringView, const int, QStringView&, int&) const;
    inline void replaceControlCharacterWith_OEMFont(const uint, QStringView, const int, QStringView&, int&) const;
    int offsetForPosition(int line, int column) const;
    int selectionLinesTrimmed() const;
    int accessibleSelectionLength() const;
    std::pair<int, int> accessibleSelection() const;
    bool hasBufferLine(int lineNumber) const;
    bool lineShowsBlinkingText(int lineNumber) const;
    static bool hasStackedMarks(const QString&);
    static int overflowRowsUsed(const QImage& image, const int fromRow, const QColor& background);
    TChar timeStampCharStyle() const;

    // One grapheme's painted cell (or cells, for a wide glyph): where it goes,
    // the colours resolved for it, and the style they were resolved from.
    struct GraphemeRun
    {
        QRect textRect;
        QColor fgColor;
        QColor bgColor;
        // Points into TBuffer or at a static replacement glyph, so like style
        // below it is only valid for the duration of one paint.
        QStringView grapheme;
        // Borrowed from TBuffer::buffer, or from the caller's timestamp style.
        // Only valid for the duration of one paint, during which the buffer must
        // not be modified. A null pointer marks a background-only run, such as
        // the caret block on an empty line.
        const TChar* style = nullptr;
        // Set on the two runs a double-width glyph with a split rendition
        // (TChar::hasSplitFormat()) is laid out as: each paints only its cell.
        QRect halfRect;
        bool rightHalf = false;
        bool fillsBackground = false;
    };
    using LineLayout = std::vector<GraphemeRun>;

    // Laying a line out without painting it lets the callers put line N's
    // backgrounds down before line N-1's glyphs, so that ink overflowing out of
    // the bottom of a cell cannot be erased by the line below it. Both callers
    // depend on that order, which is why none of this is reachable from outside.
    void layoutLine(int lineNumber, int lineOfScreen, const TChar& timeStampStyle, LineLayout& layout, int* offset = nullptr) const;
    void paintBackgrounds(QPainter&, const LineLayout&, const QRect& cleared = QRect(), const QColor& clearedTo = QColor()) const;
    // Returns the y just below the deepest ink it painted.
    int paintForegrounds(QPainter&, TGlyphCache&, const LineLayout&, const QRect& clip = QRect()) const;
    // drawsPlainLines: also the solid lines Qt draws with a glyph, for cells it drew none for
    void drawCustomDecorations(QPainter&, const QColor&, const QRect&, const TChar&, bool drawsPlainLines) const;
    int layoutGrapheme(LineLayout& layout, const QPoint& cursor, QStringView grapheme, const int column, const int line, const TChar& charStyle) const;
    void resolveRunColors(GraphemeRun&, const TChar&, bool caretIsHere) const;
    int paintGraphemeForeground(QPainter&, TGlyphCache&, const GraphemeRun&, const TChar&) const;

    // Reused between paints to keep their capacity rather than reallocating a
    // line's worth of graphemes on every repaint.
    mutable LineLayout mPreviousLineLayout;
    mutable LineLayout mCurrentLineLayout;
    mutable LineLayout mOverflowLineLayout;
    // Owns the timestamp text the layouts' graphemes view; formatTimeStamp()
    // keeps only its latest result, and the line text itself lives in TBuffer.
    mutable std::vector<QString> mLaidOutTimeStamps;
    int mFontHeight;
    int mFontWidth;
    bool mForceUpdate = false;
    const QColor mCaretColor = QColorConstants::Gray;
    const QColor mSearchHighlightFgColor = QColorConstants::Black;
    const QColor mSearchHighlightBgColor = QColorConstants::Yellow;

    // Each TConsole instance uses two instances of this class, one above the
    // other but they need to behave differently in some ways; this flag is set
    // or reset on creation and is used to adjust the behaviour depending on
    // which one this instance is:
    const bool mIsLowerPane;
    int mLowerPaneCursorY = 0;
    // last line offset rendered
    int mLastRenderedOffset = 0;
    // The buffer's linesTrimmedTotal() as of that render
    qint64 mLinesTrimmedAtRender = 0;
    bool mMouseTracking = false;
    // 1/2/3 for single/double/triple click seen so far
    int mMouseTrackLevel = 0;
    bool mCtrlSelecting{};
    // tracks status of the Shift key for keyboard-based selection
    bool mShiftSelection{};
    int mCtrlDragStartY{};
    QPoint mDragStart, mDragSelectionEnd;
    int mOldScrollPos = 0;
    // The buffer's linesTrimmedTotal() when mOldScrollPos was taken
    qint64 mLinesTrimmedAtOldScrollPos = 0;
    // top-left point of the selection
    QPoint mPA;
    // bottom-right point of the selection
    QPoint mPB;
    // Equal to mPB while the selection includes the newline after mPB's line: an
    // accessibility range ending there leaves mPB where a whole-line selection without
    // the newline does. Meaningful only while it equals mPB; unHighlight() resets it to (-1, -1).
    QPoint mPBTakingNewline{-1, -1};
    TBuffer* mpBuffer;
    // Needs to be a QPointer as is used in a couple of lambda functions:
    QPointer<TConsole> mpConsole;
    QPointer<Host> mpHost;
    // screen height in characters
    int mScreenHeight;
    // The cached screen is a window mScreenTop device rows down a buffer twice
    // its height: a scroll slides the window over the rows that are still valid
    // instead of copying the whole screen up or down, and only once the window
    // reaches an end of the buffer are those rows moved back to the other end.
    QImage mScreenBuffer;
    int mScreenTop = 0;
    // Device size of the frame last left in the window; empty while none is.
    QSize mCachedScreenSize;
    // Cosmetic repaints - hover, selection - draw here, over a copy of the
    // window's damaged rows, as they must leave the cached screen as they
    // found it. The other rows hold stale ink that is never shown.
    QImage mRenderBuffer;
    // What the cached screen was last cleared to, so a change of it can retire
    // the cached ink drawn over the old one.
    QColor mCacheClearColor = Qt::transparent;
    // Buffer lines whose text changed where it stands, so the cached screen
    // cannot be trusted for the rows they land on. -1 for "none pending".
    int mDirtyFirstLine = -1;
    int mDirtyLastLine = -1;
    // The buffer's linesTrimmedTotal() that the dirty lines are numbered against
    qint64 mDirtyLinesTrimmedAt = 0;
    int mScreenWidth = 100;
    int mScreenOffset = 0;
    int mMaxHRange = 0;
    QElapsedTimer mLastClickTimer;
    QPointer<QAction> mpContextMenuAnalyser;
    bool mWideAmbigousWidthGlyphs;
    bool mEnableBlinkText = false;
    mutable bool mHasBlinkingContent = false;
    mutable bool mIsBlinkClientRegistered = false;
    QPointer<QTimer> mpScrollStoppedTimer;
    // Replays a move at mDragScrollPos while a drag selection in the upper pane is held at its top or bottom edge
    QTimer* mpDragScrollTimer = nullptr;
    QPointF mDragScrollPos;
    // Maximum of one repaint per paintPaceMs() is allowed via scheduleUpdate().
    static constexpr int csmPaintPaceMs = 16; // ~60 fps cap
    // The cap instead while more than a screen of lines arrives between frames.
    static constexpr int csmFloodPaintPaceMs = 33;
    int paintPaceMs() const;
    QTimer* mpPaintPacer = nullptr;
    bool mPaintPacerStretched = false;
    bool mPaintPacerMoved = false;
    // Restarted by each paintEvent(), so scheduleUpdate() can tell how much of
    // the current frame's window is left.
    QElapsedTimer mSincePaint;
    qint64 mLinesAddedAtPaint = 0;
    // What the deferred repaint has to cover once the pacer fires.
    QRegion mPendingPaintRegion;
    // The whole pane went to update() since the last paint, so asking again only costs time.
    bool mWholePaneRequested = false;
    // The scrollbar repaints on every range change, so new output moves it
    // with the paced frame rather than with every packet.
    bool mScrollBarUpdatePending = false;
    // Set while updateScrollBar() is moving the bar itself, which
    // slot_scrollBarMoved() must not mistake for the user dragging it.
    bool mUpdatingScrollBar = false;
    std::chrono::high_resolution_clock::time_point mCopyImageStartTime;
    // How many "normal" width "characters" are each tab stop apart, while
    // there is no current mechanism to adjust this, sensible values will
    // probably be 1 (so that a tab is just treated as a space), 2, 4 and 8,
    // in the past it was typically 8 and this is what we'll use at present:
    int mTabStopwidth = 8;

#if defined(DEBUG_CODEPOINT_PROBLEMS)
    bool mShowAllCodepointIssues = false;
    // Marked mutable so that it is permissible to change this in class methods
    // that are otherwise const!
    mutable QHash<uint, std::tuple<uint, std::string>> mProblemCodepoints;
#endif

    // We scroll on the basis that one mouse wheel click is three lines, or
    // three columns when the horizontal scroll bar is on.
    // According to Qt: "Most mouse types work in steps of 15 degrees, in which
    // case the delta value is a multiple of 120;
    // i.e., 120 units * 1/8 = 15 degrees.
    // However, some mice have finer-resolution wheels and send delta values
    // that are less than 120 units (less than 15 degrees). To support this
    // possibility, you can either cumulatively add the delta values from events
    // until the value of 120 is reached, then scroll the widget, or you can
    // partially scroll the widget in response to each wheel event. But to
    // provide a more native feel, you should prefer pixelDelta() on platforms
    // where it's available."
    // Degrees not yet used up by a whole 15 degree step:
    QPointF mMouseWheelRemainder;
    int mTextSizeWheelRemainder = 0;

    // skip over the following characters when searching for a word
    const QStringList mCtrlSelectionIgnores = {" ", ".", ",", ";", ":", "\"", "'", "`", "!", "?", "\\", "/", "|", "~", "*", "(", ")", "[", "]", "{", "}", "<", ">"};
};

#endif // MUDLET_TTEXTEDIT_H

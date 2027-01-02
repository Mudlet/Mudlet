#ifndef MUDLET_TCONSOLEMODEL_H
#define MUDLET_TCONSOLEMODEL_H

/***************************************************************************
 *   Copyright (C) 2026 by Vadim Peretokin - vadim.peretokin@mudlet.org    *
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
#include "TConsoleModelNotifier.h"
#include "THyperlinkCompactManager.h"
#include "THyperlinkSelectionManager.h"
#include "THyperlinkVisibilityManager.h"

#include <QColor>
#include <QFile>
#include <QFont>
#include <QMetaType>
#include <QPair>
#include <QPoint>
#include <QPointer>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QTextStream>

#include <functional>
#include <optional>
#include <tuple>
#include <utility>

class Host;

// This contains the details of a font that we might want to maintain a record
// of, independently of a QFont instance:
struct TFontAttributes
{
    explicit TFontAttributes(const bool isAntiAliased = false)
    : mStyleStrategy(isAntiAliased ? static_cast<QFont::StyleStrategy>(QFont::PreferAntialias | QFont::PreferQuality) : static_cast<QFont::StyleStrategy>(QFont::NoAntialias | QFont::PreferQuality))
    {
    }

    explicit TFontAttributes(const QFont& font)
    {
        mName = font.family();
        mPointSize = font.pointSize();
        mStyleHint = font.styleHint();
        mStyleStrategy = font.styleStrategy();
        mFixedPitch = font.fixedPitch();
        mKerning = font.kerning();
        mWeight = font.weight();
        mUnderline = font.underline();
        mOverline = font.overline();
        mStrikeout = font.strikeOut();
        mItalic = font.italic();
        // Although we had a setter for this we never used it:
        // mLetterSpacing = font.letterSpacing();
        // mSpacingType = font.SpacingType();
    }

    // Since C++20 the comparison operators can also be default coded by the
    // compiler:
    bool operator==(const TFontAttributes& other) const = default;
    bool operator!=(const TFontAttributes& other) const = default;

    TFontAttributes(const TFontAttributes& other) = default;
    TFontAttributes& operator=(const TFontAttributes& other) = default;

    QFont makeFont() const
    {
        QFont font = QFont(mName, mPointSize, mWeight, mItalic);
        font.setFixedPitch(mFixedPitch);
        font.setStyleHint(mStyleHint, mStyleStrategy);
        font.setKerning(mKerning);
        font.setUnderline(mUnderline);
        font.setOverline(mOverline);
        font.setStrikeOut(mStrikeout);

        return font;
    }

    void setAntiAliasOption(const bool isAntiAliased)
    {
        mStyleStrategy =
                isAntiAliased ? static_cast<QFont::StyleStrategy>(QFont::PreferAntialias | QFont::PreferQuality) : static_cast<QFont::StyleStrategy>(QFont::NoAntialias | QFont::PreferQuality);
    }

    // enums to consider:
    // Not used: QFont::Capitalization mCapitalization; // { MixedCase, AllUppercase, AllLowercase, SmallCaps, Capitalize }
    // Not used: QFont::HintingPreference mHintingPreference; // { PreferDefaultHinting, PreferNoHinting, PreferVerticalHinting, PreferFullHinting }
    // Not used: QFont::SpacingType mSpacingType; // { PercentageSpacing, AbsoluteSpacing }
    // Not used: QFont::Stretch mStretch; // { AnyStretch, UltraCondensed, ExtraCondensed, Condensed, SemiCondensed, …, UltraExpanded }
    // Not used: QFont::Style mStyle; // { StyleNormal, StyleItalic, StyleOblique }
    // Combined and used with next: QFont::StyleHint mStyleHint; // { AnyStyle, SansSerif, Helvetica, Serif, Times, …, System }
    // Combined and used with prior: QFont::StyleStrategy mStyleStrategy; // { PreferDefault, PreferBitmap, PreferDevice, PreferOutline, ForceOutline, …, PreferQuality }
    // Used: QFont::Weight mWeight; // { Thin, ExtraLight, Light, Normal, Medium, …, Black }

    QString mName = qsl("Bitstream Vera Sans Mono");
    int mPointSize = 14;
    // Actually this is combined with the next one - but doesn't work on X11
    // anyway - and since we don't specify it in the TConsole case this means
    // the QFont::AnyStyle is used for other Desktop environments:
    QFont::StyleHint mStyleHint = QFont::AnyStyle;
    // We use either: (QFont::NoAntialias | QFont::PreferQuality) for all
    // TConsoles but the main one can be set to (QFont::PreferAntialias |
    // QFont::PreferQuality) instead - see constructor:
    QFont::StyleStrategy mStyleStrategy = static_cast<QFont::StyleStrategy>(QFont::NoAntialias | QFont::PreferQuality);
    // qreal mLetterSpacing = 0.0;
    // QFont::SpacingType mSpacingType = QFont::AbsoluteSpacing;
    // We use but don't set "Line Spacing" - so don't worry about it.
    QFont::Weight mWeight = QFont::Normal;
    bool mFixedPitch = true; // We always set this
    bool mKerning = false;   // We haven't been resetting this but we ought to
    // we don't set these on "base" fonts for TConsole's but we can set them for
    // bits of text:
    bool mUnderline = false;
    bool mOverline = false;
    bool mStrikeout = false;
    bool mItalic = false;
};

enum class ControlCharacterMode { AsIs = 0x0, Picture = 0x1, OEM = 0x2 };

// Needed so it can be handled as a QVariant
Q_DECLARE_METATYPE(ControlCharacterMode)

// The per-console data model: the slice of former TConsole state that the
// telnet -> trigger pipeline drives without needing a widget. That is the text
// buffer, the cursor/prompt state Host::runTriggers() updates on every line,
// the fg/bg colours colour-triggers match against, the log lifecycle the buffer
// writes through, and the OSC 8 hyperlink state the buffer translation
// registers as it goes. Splitting it out of the widget is what lets the
// pipeline run with no view at all, which is the point of the Widgets-free
// core (#8681).
//
// The main console's model is owned by Host (see Host::mainConsoleModel()) so
// the pipeline outlives the view; sub-consoles own their own model. Every
// TConsole reaches its model through TConsole::model(); the widget keeps the
// former members (buffer, mFgColor, ...) as references that alias the model, so
// the existing accesses across the codebase are preserved unchanged.
struct TConsoleModel
{
    // Defined out of line: mpHost is a QPointer, which needs Host complete, and
    // this header is included far too widely to drag Host.h along with it.
    explicit TConsoleModel(Host* pHost);

    // A copy would duplicate the whole scrollback and leave a second model
    // claiming the view the original is bound to. Deleting the copy operations
    // suppresses the implicit move ones too.
    TConsoleModel(const TConsoleModel&) = delete;
    TConsoleModel& operator=(const TConsoleModel&) = delete;

    // Lives here rather than on the main-console widget because a profile with
    // no view still has to be able to *start* a log, not just write into a
    // stream something else opened. The two parts of it that genuinely need a
    // view - announcing the change on the console and re-labelling the log
    // button - are raised as Host signals for the frontend to act on.
    // Everything it touches (the autolog sentinel, the Host's log directory and
    // filename format) is profile-wide, so it only acts on the Host's own main
    // model and returns for any other.
    void toggleLogging(bool isMessageEnabled);
    // Ends the log session in the file and closes it, but leaves the autolog
    // sentinel, so a profile closed while logging resumes it on its next load
    void closeLogFile();
    void reportFailedLogStart(const QString& path, const QString& reason);
    // Each flush is a write() to the OS, so lines logged in one pass of the
    // event loop are flushed together once it returns, rather than one by one.
    void scheduleLogFlush();
    // The cursor scripts read and write through: moveCursor() leaves it where it was for a line
    // outside the buffer, and moveCursorEnd() puts it on the last character of the last line.
    bool moveCursor(int x, int y);
    void moveCursorEnd();
    void deleteLineAtCursor();
    // Leaves the one empty line a cleared buffer holds, with the cursor on it. A selection is kept, now
    // no longer valid, so replace() does not take it for no selection at all.
    void clear();

    // Half-open from `from`: lines(n, n) is empty, lines(2, 0) is lines 2 and 1 in that order.
    // Lines outside the buffer are left out.
    QStringList lines(int from, int to) const;

    // Selecting a run of the cursor's line, painting it and restoring the format, for colorizer triggers
    // and scripts. Needs no view; the painting calls return whether the buffer changed, the view's cue to
    // repaint the selected lines. They write mFormatCurrent and the selected run, not mFgColor/mBgColor
    // below (the profile's colours).
    void deselect();
    bool selectSection(int from, int to);
    bool selectSectionOnLine(int line, int from, int to);
    void selectCurrentLine();
    // Selects the numOfMatch-th match of text on the cursor's line and returns where it starts, or
    // deselects and returns -1 when there is none.
    int selectString(const QString& text, int numOfMatch);
    // Whether the selection is still valid, its text (else why not), its start and its length. The text
    // is read from the cursor's line, not the selection's, at the selection's columns.
    std::tuple<bool, QString, int, int> selection();
    // The selected character's format, or the cursor's when the selection is empty; first is 2 when a non-empty
    // selection starts off the buffer's text, 1 when the selection is empty and no character is under the cursor.
    QPair<quint8, TChar> textAttributes() const;
    // The character the selection starts on, or nullptr when that is off the buffer. With no selection
    // that is the buffer's first character: unlike textAttributes(), this does not fall back to the cursor.
    const TChar* selectionStartChar() const;
    void resetFormat();
    bool setSelectionFgColor(const QColor& newColor);
    bool setSelectionBgColor(const QColor& newColor);
    bool setSelectionDisplayAttributes(TChar::AttributeFlags attributes, bool enabled);
    // Makes the selected run a link, taking over the commands' Lua registry references.
    bool setLink(const QStringList& commands, const QStringList& hints, const QVector<int>& luaReferences);
    // What a click, Enter or a menu pick does to a link, in two halves so a view can do its own part between
    // them. linkMayRun() reveals a spoiler not yet revealed (revealedSpoiler) or marks a disabled link
    // (disabled), and gives ran only where runLink() should follow; unknown for no such link. runLink() updates
    // the link's selection group and runs its command item, as TLinkStore::menuItems() indexes them; fromMenu
    // names the Lua a menu pick runs "echoPopup", as the GUI does, and is the only way a local: link with a menu
    // runs an item. False where there was no such item, its Lua raised an error, or gmcpCannotSend() held, which
    // leaves the link as it was and tells the player why.
    enum class LinkFollowed { ran, revealedSpoiler, disabled, unknown };
    LinkFollowed linkMayRun(int linkIndex);
    bool runLink(int linkIndex, int item, bool fromMenu, bool selectionApplied = false);
    // A game's gmcp: link or menu item that runLink() would send while GMCP is off for the connection, or with no connection
    bool gmcpCannotSend(int linkIndex, int item, bool fromMenu) const;
    // runLink() for a menu's pick, unless its link is no longer the one with the TLinkStore::issueOf() the menu
    // was built for. selectionApplied where activating the link opened the menu and already changed its selection.
    void runMenuPick(int linkIndex, qint64 issue, int item, bool selectionApplied = false);
    // Selects the link in its group, rewriting a single-command link's command for the value chosen
    void applyLinkSelection(int linkIndex, QString& command, const Mudlet::HyperlinkStyling::SelectionSettings& selection);

    // Client output, appended at the end of the buffer and copied to --mirror. The view showing the
    // model brings the new lines into view (TConsole::showNewLines()).
    void print(const QString& msg);
    // timeStampOverride keeps the arrival time for held-back content being replayed; csmNoTimeStamp stamps it now.
    void print(const QString& msg, const QColor& fgColor, const QColor& bgColor, qint64 timeStampOverride = TBuffer::csmNoTimeStamp);
    void printSystemMessage(const QString& msg);

    // What printCommand() did to the buffer, which decides what the view repaints.
    struct CommandEcho
    {
        enum class Kind {
            // Nothing written, or written while triggers run, which is left to the repaint of the
            // text they run on.
            None,
            NewLines,
            // Appended to the prompt it answers, which now wraps over rows [firstLine, lastLine).
            PromptLine
        };
        Kind kind = Kind::None;
        int firstLine = 0;
        int lastLine = 0;
    };
    // Echoes a command the player sent. msg is changed to what was written, line feeds included,
    // which Host::send() then splits and sends.
    CommandEcho printCommand(QString& msg);

    // For --mirror: copies text to stdout prefixed with the profile and console names. Text may be a
    // line fragment, so what follows the last line feed is held until one arrives. Also tells
    // mNotifier's textPrinted, as written in format, or in mFormatCurrent.
    void mirrorToStdOut(const QString& text) { mirrorToStdOut(text, mFormatCurrent); }
    void mirrorToStdOut(const QString& text, const TChar& format);
    // For text copied from another buffer, whose links textPrinted then leaves out
    void mirrorToStdOut(const QString& text, const TLineFormat& format);
    // mirrorToStdOut() without first writing out what triggers wrote and is still held
    void writeMirrorFragments(const QString& text);
    // Where printed text landed: a line already there (the one triggers are running on, one a command was
    // echoed into, or wherever the cursor was moved), the end of such a line, or the end.
    enum class PrintedInto { committedLine, committedLineEnd, end };
    // Tells mNotifier's textPrinted of text, keeping the lines the view shows: a piece left open in one
    // line is ended before text lands anywhere else. format is what text was written in, the last of it for
    // characters it has none for.
    void notifyPrinted(const QString& text, PrintedInto into, const TChar& format, bool startsLine = false);
    void notifyPrinted(const QString& text, PrintedInto into, TLineFormat format, bool startsLine = false);
    PrintedInto triggerLineInto() const;
    // A line was committed or the buffer cleared, so no later text continues the open piece.
    void endPrintedLine() { mPrintedLineEnded = true; }
    // For a view told of a clear, which emptied its copy of the open piece's line too
    void forgetPrintedLine()
    {
        mPrintedMidLine = false;
        mPrintedLineEnded = false;
    }
    // For a complete line: TBuffer::commitLineData() passes it as sent, before triggers can gag or rewrite it.
    void mirrorLineToStdOut(const QString& line);
    // For an empty prompt that stays on screen, which is not copied as it arrives: text left open above it is
    // ended, and held text written onto line (-1 for none) goes out as that line, after text, the prompt's own
    void mirrorKeptEmptyPrompt(int line, const QString& text);
    // For text written while triggers run: it lands in a line already mirrored as sent, so it is held
    // and goes out after that line as lines of its own, ahead of any later output. Take a mark just
    // before the write and hand it to holdTriggerWriteForMirror() after; what the write put into the
    // buffer is read back out of it, so text the console capped or dropped is not copied. Also kept
    // for the notifier's lineShown, when what lands outside the lines the passes run on, which no
    // commit reports, is held in mTriggerWritesForLineShown.
    struct MirrorMark
    {
        QPoint start{-1, -1};
        // The line's length before a write into it, or -1 for a write appended to the buffer
        int lineLength = -1;
        int linesCommitted = 0;
        // How many characters from start a replace took out
        int removed = 0;
        // start is on an empty line the game sent, not one left for the next line to fill
        bool ontoBlankLine = false;
    };
    MirrorMark markTriggerWriteForMirror(const QPoint& at) const;
    MirrorMark markTriggerAppendForMirror() const;
    void holdTriggerWriteForMirror(const MirrorMark& mark);
    // Drops what was held for a line a trigger deleted, which the console no longer shows
    void forgetHeldMirrorTextOnLine(int line);
    struct TriggerWrite
    {
        QString text;
        std::vector<TChar> format;
        int line = -1;
        int from = 0;
        // on lastLine, which is below line once a rewrap has split what was written
        int to = 0;
        // Ordered as held, so what a print's own append held is known from what was held before it
        quint64 serial = 0;
        int lastLine = -1;
        // Set as it is taken: the console shows it on the end of the line that was last before it
        bool continuesLine = false;
        // It began on the end of a line that was already whole, with nothing shown below that line
        bool ontoShownLine = false;
        // An empty line of its own, kept while nothing is written onto it
        bool blankLine = false;
    };
    // In the order the lines show them, each as a line of its own: the line feed it may open the line it
    // was written onto with, or close it with, dropped; read with the formatting the line has now
    QList<TriggerWrite> takeTriggerWritesForLineShown();
    void holdTriggerWriteForLineShown(const QPoint& start, const QPoint& end, bool ontoBlankLine = false);
    // An edit of line y at x, of removed characters taken out and inserted put in, that changed held writes:
    // they are read back as the line now shows them. False if it touched none, so it is held as one of its own.
    bool editHeldWritesForLineShown(int y, int x, int removed, int inserted);
    // print()'s writes during a pass, as TBuffer::append() may trim or rewrap lines as it goes
    struct HeldPrintStart
    {
        bool held = false;
        quint64 firstSerial = 0;
    };
    HeldPrintStart printHeldForLineShownFrom();
    void holdPrintForLineShown(const HeldPrintStart& start);
    // Called by TBuffer as lines go from, or are rewrapped in, the buffer during a pass, so that what is held
    // for lineShown, and where a print started, stay on the text they were on
    bool holdsForLineShown() const { return !mTriggerWritesForLineShown.isEmpty() || !mHeldPrintStarts.isEmpty(); }
    void heldForLineShownLinesRemoved(int from, int to);
    // Characters sourceFrom to sourceTo of sourceLine that a rewrap put on line at x
    struct RewrappedSpan
    {
        int sourceLine = 0;
        int sourceFrom = 0;
        int sourceTo = 0;
        int line = 0;
        int x = 0;
    };
    void heldForLineShownRewrapped(int firstLine, const QList<RewrappedSpan>& spans);
    // Whether lineShown's receiver takes what trigger passes write, which textPrinted then leaves out
    std::function<bool()> mTriggerTextShownElsewhere;
    // Nothing is kept for lineShown unless its receiver takes it
    bool lineShownCapturing() const;
    // At the end of a trigger pass
    void flushMirroredTriggerText();
    // This console's held text and, for a sub-console, the main console's
    void flushHeldMirrorText();
    void writeHeldMirrorRuns();
    // What a write at mUserCursor leaves the view to do: show the lines it
    // appended, or repaint firstLine..lastLine, which it changed in place.
    // linkDropped: insertLink() put its link on no text, so it took no luaReferences.
    struct WriteResult
    {
        bool appended = false;
        int firstLine = -1;
        int lastLine = -1;
        bool linkDropped = false;
    };
    // echoLink() appends; the inserts go in at mUserCursor, text in
    // mFormatCurrent. While triggers run over this console's line, a write
    // there shifts their capture groups to match.
    void echoLink(const QString& text, QStringList& commands, QStringList& hints, bool useCurrentFormat, const QVector<int>& luaReferences);
    WriteResult insertLink(const QString& text, QStringList& commands, QStringList& hints, bool useCurrentFormat, const QVector<int>& luaReferences);
    WriteResult insertText(const QString& text);
    // A script's echo(), marked as echoed text, with its carriage returns dropped from text. While
    // triggers run over this console's line it goes onto that line, which is shown once they are
    // done; otherwise it is appended, and this answers true for the view to show the new lines.
    bool echo(QString& text, bool silent = false);
    // Puts text in place of the selected run, in the colours of its first character when keepColor is set.
    void replace(const QString& text, bool keepColor);
    // The WCAG contrast ratio, which link colours here and TConsole's scroll bar are both chosen by.
    static double contrastRatio(const QColor& first, const QColor& second);

    // No 'm' prefix on purpose: TConsole::buffer aliases this one by reference and has to keep its name for the rest of the codebase, so the two match.
    TBuffer buffer;
    QPointer<Host> mpHost;
    // On the main console model, the profile's colours, kept there by
    // Host::refreshMainConsoleColors(); colour triggers set to "default" match
    // against these. A sub-console model's hold that one window's own colours
    // instead, written by TConsole::setConsoleBgColor() and read back only by
    // that console.
    QColor mBgColor = QColorConstants::Black;
    QColor mFgColor = QColorConstants::LightGray;
    QString mCurrentLine;
    int mEngineCursor = -1;
    QPoint mUserCursor;
    // The run selectSection() marks. No 'm' prefix, like buffer above: the widget's members alias these.
    QPoint P_begin;
    QPoint P_end;
    // The format text is written into the buffer with.
    TChar mFormatCurrent;
    bool mIsPromptLine = false;
    // Set while triggers run on incoming text, so that script writes treat the
    // matched line as still open - see the branches on it here, in TConsole and
    // TBuffer::addLink(). Only ever raised on the main console's model.
    bool mTriggerEngineMode = false;
    // The colours printCommand() and printSystemMessage() write in. On the main console's model
    // the command pair is the profile's, which Host keeps it in step with.
    QColor mCommandFgColor = QColor(213, 195, 0);
    QColor mCommandBgColor = QColorConstants::Black;
    QColor mSystemMessageFgColor = QColorConstants::Red;
    // Transparent so a system message blends into the console's real background
    // instead of an opaque bar; TTextEdit's selection swap and TBuffer's HTML
    // export both resolve alpha-0 against getConsoleBgColor() so the text stays
    // visible when selected and the same colour is kept in copied/exported HTML.
    QColor mSystemMessageBgColor = QColorConstants::Transparent;
    // Last pressed toolbar button's state for getButtonState(): 1 = up, 2 = down (0 invalid); a plain button
    // resets it to 1.
    int mButtonState = 1;
    // Whether the view draws each line's timestamp in a gutter to its left. NAWS
    // leaves the gutter out of the width it reports, so this has to be readable
    // with no view.
    bool mShowTimeStamps = false;
    // How long the last pass of incoming text took to process, in seconds, as the GUI's latency box shows it;
    // only the null view keeps it.
    double mIncomingTextSeconds = 0.0;

    // The width and indents wrapLine() rewraps a line to. The buffer keeps its
    // own copy, which wraps text as it arrives, so always set them through
    // these setters to keep the two the same.
    void setWrapAt(int pos)
    {
        buffer.setWrapAt(pos);
        if (std::exchange(mWrapAt, pos) != pos) {
            emit mNotifier.wrapChanged();
        }
    }
    void setIndentCount(int count)
    {
        buffer.setWrapIndent(count);
        if (std::exchange(mIndentCount, count) != count) {
            emit mNotifier.wrapChanged();
        }
    }
    void setHangingIndentCount(int count)
    {
        buffer.setWrapHangingIndent(count);
        if (std::exchange(mHangingIndentCount, count) != count) {
            emit mNotifier.wrapChanged();
        }
    }
    int mWrapAt = 100;
    int mIndentCount = 0;
    int mHangingIndentCount = 0;
    // The upper pane's columns and rows, kept current by TTextEdit::reportGridSize().
    QSize mGridSize;
    // The upper pane's TTextEdit::mCursorY, which it copies out of the buffer as it repaints.
    int mUpperPaneCursorY = 0;
    // The line the null view has this console scrolled back to, none while it follows new lines; a real
    // view keeps that in its upper pane. clear() follows again, as TConsole::clearSplit() does.
    std::optional<int> mScrolledBackTo;
    // The upper pane's font, which TTextEdit copies out as it changes, a style sheet's included.
    QFont mUpperPaneFont;
    bool mScrollingEnabled = true;
    // What enableScrollBar()/disableScrollBar() last asked for rather than QWidget::isVisible(): a profile
    // that is not the front tab has its whole console hidden, which would make every background profile
    // report its scroll bar as gone.
    bool mScrollBarEnabled = true;
    QColor mBorderColor = QColorConstants::Black;
    void wrapLine(int line)
    {
        buffer.wrapLine(line, mWrapAt, mIndentCount, mHangingIndentCount);
        emit mNotifier.contentEdited();
    }

    // The name scripts know this console by. Only the main console, user
    // windows, miniconsoles and buffers can be addressed by scripts, so only
    // they tell scripts when their line indexes shift.
    QString mConsoleName;
    // Names the console's --mirror records, with mConsoleName.
    QString mProfileName;
    // --mirror text not yet ended by a line feed.
    QString mMirrorPendingLine;
    // --mirror text written while triggers run, not yet flushed: a run for each stretch of it that
    // sits together on screen, in the order written.
    struct MirrorRun
    {
        QString text;
        int firstLine = 0;
        int lastLine = 0;
        // What precedes its first line feed is a line of its own rather than the end of one
        bool startsLine = false;
    };
    QList<MirrorRun> mMirrorTriggerRuns;
    // Where the last held write ended, so that one carrying straight on from it joins its run
    QPoint mMirrorTriggerWriteEnd{-1, -1};
    bool mMirrorTriggerWriteEndedLine = false;
    // Lines committed, so a write that committed some (the OSC 8 documentation) is known
    int mLinesCommitted = 0;
    // The trigger pass under way had lines committed inside it, so the receiver's last line is one of those
    bool mPassCommittedLines = false;
    QList<TriggerWrite> mTriggerWritesForLineShown;
    quint64 mNextTriggerWriteSerial = 0;
    // Where each print under way started, innermost last
    QList<QPoint> mHeldPrintStarts;
    // Where notifyPrinted() last wrote, and whether it left that line open
    PrintedInto mPrintedInto = PrintedInto::end;
    bool mPrintedMidLine = false;
    bool mPrintedLineEnded = false;
    bool mScriptAddressable = false;
    // The line on which the current search result has been found, or the next
    // one is to start (currently only for the main console). An index into the
    // buffer, so it moves with the buffer's lines.
    int mCurrentSearchResult = 0;

    TConsoleModelNotifier mNotifier;

    // The OSC 8 hyperlink managers. Registering, concealing and revealing a
    // link are all model work, so they run with or without a view; repainting
    // afterwards is the view's job.
    //
    // Declared after the buffer so that the manager which writes into it is
    // destroyed first - keep it that way if a field is ever added between them.
    THyperlinkCompactManager mHyperlinkCompactManager;
    THyperlinkSelectionManager mHyperlinkSelectionManager;
    THyperlinkVisibilityManager mHyperlinkVisibilityManager;

    // The log destination. TBuffer writes into mLogStream directly, and
    // TMainConsole keeps references aliasing all four.
    // mLogStream holds a bare pointer to mLogFile, so the declaration order
    // here is load-bearing: the stream has to be destroyed - and flush - before
    // the file it is writing into.
    QFile mLogFile;
    QString mLogFileName;
    QTextStream mLogStream;
    bool mLogToLogFile = false;
    bool mLogFlushPending = false;
    // Path and reason of a failed start, for a caller with no console to read the report off.
    QString mLogStartFailure;
};

#endif // MUDLET_TCONSOLEMODEL_H

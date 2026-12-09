#ifndef MUDLET_TCOMMANDLINE_H
#define MUDLET_TCOMMANDLINE_H

/***************************************************************************
 *   Copyright (C) 2008-2011 by Heiko Koehn - KoehnHeiko@googlemail.com    *
 *   Copyright (C) 2014 by Ahmed Charles - acharles@outlook.com            *
 *   Copyright (C) 2018-2019, 2022-2023, 2026 by Stephen Lyons             *
 *                                               - slysven@virginmedia.com *
 *   Copyright (C) 2023 by Lecker Kebap - Leris@mudlet.org                 *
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


#include "TCommandLineCompletion.h"
#include "enums.h"
#include "utils.h"

#include <QHash>
#include <QPlainTextEdit>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QStringDecoder>

class Host;
class KeyUnit;
class QMimeData;
class QTimer;
class TConsole;

class TCommandLine : public QPlainTextEdit //QLineEdit
{
    Q_OBJECT

    enum MoveDirection { MOVE_UP, MOVE_DOWN };

public:
    Q_DISABLE_COPY(TCommandLine)
    explicit TCommandLine(Host*, const QString&, enums::CommandLineType type = enums::UnknownCommandLine, TConsole* pConsole = nullptr, QWidget* parent = nullptr);
    void focusInEvent(QFocusEvent*) override;
    void focusOutEvent(QFocusEvent*) override;
    void hideEvent(QHideEvent*) override;
    QSize minimumSizeHint() const override;
    void recheckWholeLine();
    void clearMarksOnWholeLine();
    void setAction(const int);
    void resetAction();
    void releaseFunc(const int, const int);
    enums::CommandLineType getType() const { return mType; }
    void addSuggestion(const QString&);
    void removeSuggestion(const QString&);
    void clearSuggestions();
    void addBlacklist(const QString&);
    void removeBlacklist(const QString&);
    void clearBlacklist();
    void adjustHeight();
    // The height that shows that many rows in full, frame and document margins included
    int heightForRows(const int) const;
    TConsole* console() const;
    // Copies the last game window, miniconsole or user window selection while that window is visible, else the
    // one in this line's own console; false when there was nothing to copy
    bool copyConsoleSelection();
    // Whether everything on the line was typed or pasted by the player, starting
    // from an empty or wholly selected line. A recalled, left-selected or
    // script-written command is not.
    bool playerTypedLine() const { return mPlayerTypedLine; }
    // Puts back a line the player typed, still counted as theirs
    void restorePlayerTypedLine(const QString& text);
    // Callers that handle KeyPress themselves still use the exact-binding probe.
    bool claimsShortcutOverride(const QKeyEvent*, bool allowArrowFallback = false) const;
    // Called after claiming a ShortcutOverride: macOS sends no key press for a claimed Ctrl+Tab, so this posts one
    static void pressClaimedControlTab(QObject* receiver, const QKeyEvent* override);
    // Qt leaves a palette's placeholder at the application's, or the text at half its alpha, which is unreadable on
    // the dim pairs a profile can pick, the default grey on black among them
    static void setReadablePlaceholder(QPalette& palette);
    // For a key pressed in another window of the profile's, such as a floating map, that nothing there used
    bool takeKeyPress(QKeyEvent*);

    int mActionFunction = 0;
    QPalette mRegularPalette;
    QString mCommandLineName;

    QMap<QString, QString> contextMenuItems;

    // Set to true (by default) to save the commands in the mHistoryList at the
    // end of the session:
    bool mSaveCommands = true;


signals:
    // Emitted when a command is submitted (Enter pressed)
    void commandSubmitted();
    // Emitted when the command line text changes (for hyperlink visibility triggers)
    void commandLineTextChanged();
    void rowsMoved();

public slots:
    void slot_popupMenu();
    void slot_addWord();
    void slot_removeWord();
    void slot_clearSelection(bool yes);
    void slot_adjustAccessibleNames();
    void slot_saveHistory();

private:
    bool event(QEvent*) override;
    void resizeEvent(QResizeEvent*) override;
    void changeEvent(QEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void handleAutoCompletion(bool forward);
    bool completionTailSelected() const;
    bool walkingHistoryCompletion() const;
    void insertFromMimeData(const QMimeData*) override;
    void slot_contentsChange();
    void spellCheck();
    void keepMarkOffNextCharacter();
    void fillSpellCheckList(QMouseEvent*, QMenu*);
    void handleTabCompletion(bool);
    void historyMove(MoveDirection);
    void enterCommand(QKeyEvent*);
    void processNormalKey(QKeyEvent*);
    void processInputMethod(QEvent*);
    enum class KeyEdit { Other, Typing, Backspace, Delete };
    void editAndSpellCheck(QKeyEvent*, KeyEdit);
    bool keybindingMatched(QKeyEvent*);
    bool keybindingWouldMatchProfileSwitchShortcut(const QKeyEvent*, bool allowArrowFallback) const;
    void spellCheckWord(QTextCursor& c);
    bool handleCtrlTabChange(QKeyEvent* key, int tabNumber);
    bool handleTextSizeKey(QKeyEvent*);
    void restoreHistory();
    void centerRows();
    QMargins frameSides() const;
    void scheduleAliasHighlight();
    void refreshAliasHighlight();
    bool aliasHighlightEnabled() const;
    void offerAliasHighlightCallout();

    QPointer<Host> mpHost;
    enums::CommandLineType mType = enums::UnknownCommandLine;
    KeyUnit* mpKeyUnit = nullptr;
    QPointer<TConsole> mpConsole;
    TCommandLineCompletion mCompletion;
    int mHistoryBuffer = 0;
    QStringList mHistoryList;
    QString mSelectedText;
    int mSelectionStart = 0;
    QPoint mPopupPosition;
    QString mSpellCheckedWord;
    QSet<QString> commandLineSuggestions;
    QSet<QString> tabCompleteBlacklist;
    // The file used to store the command history between sessions:
    QString mBackingFileName;

    // Never raised around anything that can run Lua
    bool mUserEditInProgress = false;
    bool mEditStartedOnBlankLine = false;
    bool mPlayerTypedLine = false;
    QString mLastPlainText;
    KeyEdit mLastKeyEdit = KeyEdit::Other;
    int mLastKeyEditRevision = -1;
    int mLastKeyEditPosition = -1;

    struct AliasHighlight
    {
        int start = 0;
        int end = 0;
        bool operator==(const AliasHighlight&) const = default;
    };
    // Document positions of what the aliases would match if the line were sent now
    QList<AliasHighlight> mAliasHighlights;
    QTextCharFormat mAliasTintFormat;
    bool mAliasHighlightPending = false;
    QTimer* mpAliasRecheckTimer = nullptr;
    bool mAliasTextEdited = false;
    bool mAliasCalloutOffered = false;
    // Per command, offsets relative to it; valid while the alias tree hashes to mAliasPreviewState
    QHash<QString, QList<AliasHighlight>> mAliasPreviewCache;
    size_t mAliasPreviewState = 0;
    qsizetype mAliasPreviewCacheLength = 0;
    inline static constexpr int scmMaxAliasPreviewCommands = 64;
    inline static constexpr qsizetype scmMaxAliasPreviewCacheLength = 65536;

    class UserEditScope
    {
    public:
        explicit UserEditScope(TCommandLine& line);
        ~UserEditScope();
        Q_DISABLE_COPY(UserEditScope)

    private:
        TCommandLine& mLine;
        // A paste runs one inside the scope of the key that pasted
        const bool mOuterEditInProgress;
    };
};

#if !defined(QT_NO_DEBUG)
inline QDebug& operator<<(QDebug& debug, const enums::CommandLineType& type)
{
    QString text;
    QDebugStateSaver saver(debug);
    switch (type) {
    case enums::UnknownCommandLine:
        text = qsl("Unknown");
        break;
    case enums::SubCommandLine:
        text = qsl("SubCommandLine");
        break;
    case enums::ConsoleCommandLine:
        text = qsl("ConsoleCommandLine");
        break;
    case enums::MainCommandLine:
        text = qsl("MainCommandLine");
        break;
    default:
        text = qsl("Non-coded Type");
    }
    debug.nospace() << text;
    return debug;
}
#endif // !defined(QT_NO_DEBUG)

#endif // MUDLET_TCOMMANDLINE_H

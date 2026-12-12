#ifndef MUDLET_THEADLESSSESSION_H
#define MUDLET_THEADLESSSESSION_H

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

#include "TDebug.h"
#include "TMainWindowInfo.h"

#include <QColor>
#include <QDateTime>
#include <QFlags>
#include <QFont>
#include <QHash>
#include <QKeySequence>
#include <QList>
#include <QMap>
#include <QObject>
#include <QPoint>
#include <QPointF>
#include <QPointer>
#include <QRect>
#include <QSet>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QVariant>

#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

struct lua_State;
class Host;
class HostManager;
class QPainter;
class QSize;
class QTimer;
class QUrl;
class TBuffer;
class TConsoleModel;
class TLineFormat;
class TNullMapView;
class TRoom;
class QKeyEvent;
class QMimeData;
class QPoint;

// One profile run with no window, for a frontend of its own (a terminal, a phone app) to feed input and
// show the main console. It touches no terminal or standard stream itself, and like Host it is used on the
// application's thread only.
class THeadlessSession : public QObject
{
    Q_OBJECT

public:
    struct Options
    {
        // Matched as the GUI's --profile is, ignoring case, once trimmed
        QString profile;
        bool connect = true;
        // These four are stored in the profile before the load, as the connection dialog stores them, and used
        // over a predefined game's details; a host makes the profile if there is none. One the dialog would
        // refuse is refused.
        QString host;
        // 0 keeps what is stored; below 0 or above 65535 is refused
        int port = 0;
        // Unset, it is the dialog's box: as a predefined game has it while no port is stored, otherwise as
        // stored, off for a new profile. Given a host or port, it is stored with them for a new profile, or for
        // a predefined game with no port stored.
        std::optional<bool> tls;
        // Trimmed, as the dialog trims it
        QString login;
        // For this run only; nothing stores it
        QString password;
        // The password of the profile's proxy (setProxy()), for this run only too; nothing stores it
        QString proxyPassword;
        // An absolute path, made if need be: the folder that holds the profiles, Mudlet.ini and the passwords
        // stored for them, in place of the GUI's folder and the system's keychain, except in an Android app with
        // a Java VM registered with Qt (docs/headless.md), whose profile passwords go to the KeyStore unless
        // Mudlet.ini keeps them in the folder. Settled once a process, so a later start() may name it again, but
        // no other, nor leave it out for the GUI's. Never the GUI's folder.
        QString configDir;
        // The app makes the connection to the game, for a platform with no sockets such as a browser: the profile
        // asks for it with transportDialRequested, and never uses its own. Only for the session's profile, not
        // ones its scripts open. See "The game connection" in docs/headless.md
        bool supplyTransport = false;
        // The main window's area as setMainWindowSize() gives it in pixels, or else as setScreenSize() gives it in
        // characters, taken once the save has loaded and laid out with its font and borders before the first script
        // runs, which then reads that size and is sent no sysWindowResizeEvent for it. Empty for none. A screen
        // size of more than 65535 either way is refused; a main window that holds no character of the profile's
        // font, or more than 65535, is not taken, and setMainWindowSize() refuses it once the profile has loaded.
        QSize mainWindowSize;
        QSize screenSize;
    };

    // How the game asked for a run of a line to be shown. Reverse is not applied to the colours: the GUI
    // swaps them as it paints.
    enum class TextStyle {
        // With a colour too, whose foreground may then be the bright form the GUI paints in place of bold
        Bold = 0x1,
        Italic = 0x2,
        // Any of the underline styles, OSC 8 links' wavy, dotted and dashed ones included
        Underline = 0x4,
        Overline = 0x8,
        StrikeOut = 0x10,
        Reverse = 0x20,
        Blink = 0x40,
        // Set in place of Blink when the game asks for both
        FastBlink = 0x80,
        Concealed = 0x100,
        // Inline code in a Markdown line; the lines of a fenced block are MarkdownBlock::Kind::code instead
        Code = 0x200
    };
    Q_DECLARE_FLAGS(TextStyles, TextStyle)

    // The characters [start, start + length) of a line, counted as QString counts them, shown alike
    struct TextRun
    {
        int start = 0;
        int length = 0;
        QColor foreground;
        QColor background;
        // The profile's own colours, which the game's text has when it asks for none or resets them; a terminal
        // may show its own in their place. A colour the game asks for that is the same is not told apart.
        bool defaultForeground = false;
        bool defaultBackground = false;
        TextStyles styles;
        // The link the run is part of, 0 for none, among those of the console the line is in; touching links that look
        // alike are runs of their own. An id names its link while that console still holds a line with it, after which
        // it may be reused.
        int link = 0;

        bool operator==(const TextRun&) const = default;
    };

    // The characters [start, start + length) of a table line that are one cell's text, as TextRun counts them
    struct MarkdownCell
    {
        int start = 0;
        int length = 0;

        bool operator==(const MarkdownCell&) const = default;
    };

    // The Markdown block a line of the main console is part of, as getMarkdownBlock() gives it to scripts but for the
    // text and links, which the signal's text and runs carry; kind is none for a line that is not Markdown.
    // docs/headless.md tells what each field holds.
    struct MarkdownBlock
    {
        enum class Kind { none, blank, paragraph, heading, item, continuation, code, tableHeader, tableDelimiter, tableRow, rule, summary };
        enum class Marker { none, bullet, ordered };
        enum class Task { none, open, done };
        enum class Align { none, left, center, right };
        enum class Grid { unset, none, rows, cols, all };
        enum class Stripes { unset, none, rows };

        Kind kind = Kind::none;
        // Where the line's own text starts in the text sent with it, after what the console draws in front of it
        int contentStart = 0;
        quint32 message = 0;
        QString id;
        // Empty for none, else the name the game sent, or six lowercase hex digits for a color
        QString mark;
        int level = 0;
        int quote = 0;
        int list = 0;
        int number = 0;
        int section = 0;
        Marker marker = Marker::none;
        Task task = Task::none;
        // On a summary line, whether the game sent its section open
        bool open = false;
        QString language;
        quint32 table = 0;
        // A table row's place below the header, from 1; 0 on any other line
        int row = 0;
        // The table hints of the line's message: unset or false when the game sent none, or a value the standard does not define
        Grid grid = Grid::unset;
        Stripes stripes = Stripes::unset;
        bool rowHeaders = false;
        // A table's header line only
        QList<Align> align;
        QList<MarkdownCell> cells;

        bool operator==(const MarkdownBlock&) const = default;
    };

    // A line lineShown sent, as the main console now holds it, or deleted
    struct LineUpdate
    {
        // One of the lineIds lineShown sent it with
        qint64 lineId = 0;
        QString text;
        QList<TextRun> runs;
        bool isPrompt = false;
        // Whereupon text and runs are empty, and the id is not used again
        bool deleted = false;
        // As lineShown would send it now; none once an edit reaches a table line, or what the console draws in front of a line's text
        MarkdownBlock markdown;

        bool operator==(const LineUpdate&) const = default;
    };

    // invalidName, invalidConnectionDetails: a profile was to be made under a name, or given a host, port or
    // TLS, that the connection dialog would not take; nothing is stored. poolClosing: the pool is closing,
    // from the last session's shutdown() or, once the last one is deleted, from the event loop.
    // invalidConfigDir: the configDir is not absolute, cannot be made or is not a folder, or is the GUI's, or
    // another folder, the GUI's or one chosen, is in use; nothing is made.
    enum class StartResult { started, noSuchProfile, invalidName, invalidConnectionDetails, notOpened, loadFailed, poolClosing, invalidConfigDir };
    Q_ENUM(StartResult)

    // A Lua C module the app has linked in, for a platform where require() cannot load it from a file (a browser,
    // or Android under Qt's default packaging): require() finds it under that name ahead of any on disk, in a
    // profile opened or reset afterwards. Given again for a name, it replaces the earlier one; with no name or no
    // function it is refused. docs/headless.md lists the modules Mudlet itself requires.
    static void preloadLuaModule(const QByteArray& name, int (*open)(lua_State*));
    // Whether the app draws a phone layout, leaving out the interface of each package whose config.lua does not
    // declare mobile = [[yes]]. Every profile's scripts read it as getConfig("mobileLayout"); false unless set.
    static void setMobileLayout(bool mobile);
    // Starts getting the built-in Lua files ready (docs/headless.md) on a thread of Qt's pool, the work the first
    // profile to load otherwise does: up to a few hundred milliseconds on a phone's first run after an install. For an
    // app with time to spare before a profile opens, once the application's name is set; a profile that loads
    // meanwhile waits for it.
    static void prepareBuiltinLua();
    // A real folder of <name>.aff/.dic Hunspell dictionaries the app carries, searched ahead of the system's and in place
    // of Mudlet's bundled ones by every dictionary opened afterwards. Refused (false) for a :/ or assets:/ path, which
    // Hunspell cannot read; empty forgets it.
    static bool setDictionaryFolder(const QString& folder);
    // The name every session's game is told this client goes by, such as "Mudlet-Android", for an app that is not
    // desktop Mudlet and whose games should tell the two apart; set before a session connects. As desktop's "Mudlet",
    // TTYPE and NEW-ENVIRON send it in capitals and MSDP, GMCP, ATCP and MXP as given. Refused (false) unless, in
    // capitals, it is a terminal name RFC 1010 allows; empty gives desktop's own again. MudletApp::setClientName().
    static bool setClientName(const QString& name);
    // What "use maximum lines possible" gives, and what a bigger buffer size set afterwards is clipped to, in place of
    // the estimate from the machine's memory, for a platform that stops a process long before that is used up
    // (Android). Below 100 it is 100; 0 or less goes back to the estimate.
    static void setMaxConsoleBufferSize(int lines);
    // The device's clipboard as the app reaches it, for a platform where this process may not use the system's (on
    // Android only the app in front may read it): getClipboardText() in every session answers what read returns, and
    // setClipboardText() hands its text to write, each called during the script's call, so neither may call a
    // session or run the event loop. Without both, the clipboard is the system's again, or with no QGuiApplication
    // text the session keeps.
    static void setClipboard(std::function<QString()> read, std::function<void(const QString&)> write);
    // The app's own file picker, for invokeFileDialog() in every session: pick gets whether a folder is wanted, the
    // script's title and the folder the picker would open at, and returns the chosen path, or an empty string for a
    // cancel, as the desktop's dialog does. It is called during the script's call, which waits for it as for the
    // desktop's modal dialog; it may run the event loop while the player chooses. Empty, invokeFileDialog() answers
    // an empty string at once.
    static void setFilePicker(std::function<QString(bool folder, const QString& title, const QString& location)> pick);
    // How the app opens a web page, for a platform where this process cannot start a browser itself (on Android the
    // engine's service may not): openUrl() and openWebPage() in every session return what open returns for a valid
    // URL, false when it did not open it, as the desktop's QDesktopServices::openUrl() does, and the page a game's
    // sign-in asks for. It is called during the script's call or the game's data, so it may not call a session.
    // Empty, QDesktopServices opens it again.
    static void setWebPageOpener(std::function<bool(const QUrl& url)> open);
    // Who says what scripts give ttsSpeak() and ttsQueue() in every session, for a platform whose screen reader
    // should say it in the player's own voice and order rather than over it (Android's TalkBack): speak returns true
    // when it took the text, which then counts as said at once (ttsSpeechStarted and ttsSpeechReady follow from the
    // event loop), or false to have the text to speech engine say it once those of the texts it took are raised. It is
    // called during the script's call, or for a queued line once the engine has finished what it was saying, so it may
    // not call a session. Empty, the engine says everything.
    static void setScriptSpeech(std::function<bool(const QString& text)> speak);

    // Names mudlet_core's own Qt resources (":/" images, translations and fonts), so a program linking it statically
    // keeps them; Qt registers them before main() runs
    explicit THeadlessSession(QObject* parent = nullptr);
    // Closes the profiles unsaved, at once or, while one is busy as for shutdown(), a reset is pending, one is
    // still being let go or one of its signals is being sent, from the event loop once that is over; a
    // frontend that never runs the event loop again then leaks them, and they never get their sysExitEvent. It
    // may be deleted from the frontend's own code, a script, or a handler of the session's signals, even
    // during one of its calls; from a handler of a signal of host() or of what it holds, use deleteLater(), as
    // one sent with no script running would have its profile deleted under it. While another session shares
    // the pool, only this session's profile closes, the same way, and the rest of the pool runs on.
    ~THeadlessSession() override;

    // After the application's organisation and name are set, as it reads Mudlet.ini. The first session to start
    // makes the process's pool of profiles, and each later one opens its profile in that pool, as the GUI opens
    // another tab, so long as its configDir is the one the pool settled; refused while a pool no session made
    // exists, such as the GUI's, and while this session holds one already. A profile loaded for the first time
    // gets its game's default packages, as in the GUI.
    // On loadFailed the profile stays open, its connect called off, for the frontend to close: it takes no
    // commands, Lua or packages, and shutdown() does not save it, so its last good save and map are kept.
    StartResult start(const Options&);
    // start() without waiting: it returns at once, and startFinished() follows from the event loop with what start()
    // would have answered and errorString() then. Only a new profile's stale passwords are waited for, in the
    // credential store; the load itself runs in this call, as in start().
    void startAsync(const Options&);
    // Why the last call that failed did
    QString errorString() const { return mErrorString; }
    // The font the main console is drawn in, a default QFont with no profile open: read it at profileLoaded, then
    // follow consoleFontChanged
    QFont consoleFont() const;
    // For what the session does not cover, such as settings and the map. Null once the profile closes, so
    // hold it in a QPointer. Not from a handler of outputLine, lineShown, mainConsoleCleared, markdownMarkChanged, localText, errorConsoleText,
    // errorConsoleEntry, debugText, hiddenInputWanted or a ...Requested signal but quitRequested and mainWindowResizeRequested: a line it fed would be
    // committed in the middle of a write, which TBuffer does not allow.
    Host* host() const;

    // As typed on the command line: its aliases run, and what is sent while not connected is echoed and dropped
    // with nothing said, as in the GUI, so a frontend that types ahead waits for connected(). These, and
    // installPackage(), are refused while a profile loads or shutdown() runs, and from a handler of outputLine,
    // lineShown, mainConsoleCleared, markdownMarkChanged, localText, errorConsoleText, errorConsoleEntry, debugText, hiddenInputWanted or a
    // ...Requested signal but quitRequested and mainWindowResizeRequested, which run mid-write, and fail once a close of the
    // profile has begun; submit() checks each line of a paste as a call. It is the app's input line being sent: the
    // main command line holds the line while its aliases run, then is emptied or kept as the profile says, unless
    // something wrote to it meanwhile, which is left as written. A command from elsewhere, such as a button, goes
    // through runLua() and expandAlias(), which leave the line alone.
    bool submit(const QString& line);
    // As the GUI's hidden-input box sends what is typed into it while hiddenInputWanted holds: straight to the
    // game, with its carriage returns and line feeds taken out, and no aliases, command separator,
    // sysDataSendRequest, echo or history. submit() still runs aliases on such a line, as it always has. False,
    // with errorString() saying why, while the box would not be open, when the game's encoding cannot carry
    // the line, when it could not be sent as the profile is not connected, and where submit() is refused; the
    // app should then drop the line, as the GUI drops what was typed into a box that closes, and never resend
    // it with submit(), which echoes it, keeps it in the history and hands it to aliases. Its own copy of the
    // line is cleared once sent, as far as Qt allows.
    bool submitHiddenInput(const QString& line);
    // The player's first edit of the app's masked line, as the box's: a saved password still on its way from
    // the keychain is then not sent for them. False while the box would not be open, and where submit() is
    // refused.
    bool hiddenInputEdited();
    // The box's Esc on an empty box: hiddenInputWanted(false) follows, and submit() is the way to the game
    // again. As in the GUI, input is hidden again once the game answers the next line submit() sends, and
    // dismissing it then lasts until the game stops hiding input. False while the box would not be open, and
    // where submit() is refused.
    bool dismissHiddenInput();
    // The automatic login, changed in the running profile: used from the next login, this connection's too if it is
    // still to come. setLogin() trims the name and stores it, as Options::login is (empty clears it); setPassword()
    // is for this run only, as Options::password is (empty goes back to the stored one, if any).
    // False where submit() is refused, and from setLogin() when the name could not be stored.
    bool setLogin(const QString& login);
    bool setPassword(const QString& password);
    // Changed in the running profile and stored, as Options::host, port and tls are; an empty host or a port of 0
    // keeps the profile's. Lua's reconnect(), the retry and the automatic reconnect go there from then on, every
    // later connection takes the TLS choice, and an open one stays as it is. setAutoReconnect() is the connection
    // dialog's "Reconnect automatically", stored too and counted from the next lost or failed connection; turning it
    // off calls off a waiting retry.
    // False where submit() is refused or a detail could not be stored; setAddress() also where start() would refuse it.
    bool setAddress(const QString& host, int port, bool tls);
    bool setAutoReconnect(bool reconnect);
    // The profile preferences' proxy: whether the game is reached through a SOCKS5 proxy, and where that is.
    // Its password is not part of it.
    struct Proxy
    {
        bool use = false;
        QString address;
        // 0 is none
        int port = 0;
        QString username;
    };
    // The proxy as the running profile holds it. False where submit() is refused.
    bool proxy(Proxy& proxy);
    // As the profile preferences change it: written with the profile's next save, and used from the next connection,
    // a download's too, while an open one stays as it is. The address is trimmed. Refused, changing nothing, for a
    // port outside 0 to 65535, an address that is not a host's, or a proxy in use without its address or port,
    // which the preferences would quietly connect around. False where submit() is refused as well.
    bool setProxy(const Proxy& proxy);
    // For this run only, as Options::proxyPassword is (empty goes back to the stored one, if any), and used from
    // the next connection. False where submit() is refused.
    bool setProxyPassword(const QString& password);
    bool runLua(const QString& code);
    // The profile's settings named in keys, as Lua's getConfig() gives them, into values: a bool, a number or a
    // string each, an option of several by its name (showSentText as "never", "always" or "script"). A key
    // getConfig() does not know, or gives a table or nothing for, is left out. Mudlet's own getConfig() is called, not
    // whatever a script has put in its place. False, reading nothing, where runLua() is refused.
    bool settings(const QStringList& keys, QVariantMap& values);
    // Changes them as Lua's setConfig() does, one key at a time, which keeps each change where the preferences
    // dialog would. A key setConfig() refuses, or whose value is not a bool, a number or a string, goes into
    // refused with why. False, changing nothing, where runLua() is refused.
    bool setSettings(const QVariantMap& values, QMap<QString, QString>& refused);
    // As the GUI installs a package given on its command line, but quietly: a refusal is errorString()'s alone
    // to tell. It returns once the install's sysInstall handlers should have run: Qt fires zero timers in the
    // order set, though it does not promise to. installedWithErrors: it stays installed, as in the GUI, but a
    // part of it or its config.lua could not be read, or an item's Lua failed. A file that cannot be read fails.
    // One whose name, or whose config.lua's, is already installed is left as it is; errorString() says so.
    enum class PackageResult { installed, installedWithErrors, alreadyInstalled, failed };
    Q_ENUM(PackageResult)
    PackageResult installPackage(const QString& path);
    // A package the profile has installed, as the GUI's Package Manager lists it, by the details its config.lua gave:
    // empty for one that gave none, such as a plain .xml package
    struct InstalledPackage
    {
        QString name;
        QString title;
        QString author;
        QString version;
        // As the Package Manager shows it: Markdown, with $packagePath standing for the package's folder
        QString description;
        // The icon's file in the package's folder, for an app to read as a label's image; empty when it gave none or
        // the file is not there
        QString icon;
    };
    // In the order they were installed, as getPackages() gives them. Empty with no profile open.
    QList<InstalledPackage> installedPackages() const;
    // As the Package Manager's Remove: its items go, sysUninstall and sysUninstallPackage are raised, and the profile
    // is saved. False for one not installed, while the profile is saving, as the Package Manager refuses it, and
    // where submit() is refused.
    bool uninstallPackage(const QString& name);
    // installPackage() without waiting: it returns at once, and packageInstallFinished() follows from the event loop.
    // A save running now is waited out from the event loop, not in this call. Failed while another install asked
    // for has not answered.
    void installPackageAsync(const QString& path);
    // The main window's size in characters, as a resize of the GUI's main window sets it. As there, the borders a
    // script or MXP sets take their room from it, and what they leave is the main console's grid. If the profile
    // has NAWS on and the game asks for it, the game is told the grid from the event loop once it has not changed
    // for 0.3s, and only if what it is told has changed, or when it next asks; until then it is told 90 by 25.
    // The profile's scripts read the size as the main window's, and a change raises sysWindowResizeEvent with
    // what the borders leave of it, in pixels. As in the GUI, a width below 40 is taken as 40 and the game is told
    // no more than the profile's wrap width. Refused below 1 or above 65535, which NAWS cannot carry, and where
    // submit() is. Once setGameScreenSize() has given what the game is told, this sizes only the main window.
    bool setScreenSize(int columns, int rows);
    // What the game is told (NAWS), for a frontend that draws the main console in a font of its own and so counts its
    // columns and rows itself: from then on in place of the main console's grid, which this leaves as it is, as it
    // does the main window's size scripts read, so a main window given in pixels (setMainWindowSize()) keeps that
    // size. As setScreenSize() tells the game, a width below 40 is taken as 40, the game is told no more than the
    // profile's wrap width, and of a change once it has held for 0.3s. Refused where setScreenSize() is. Holds till
    // the profile closes.
    bool setGameScreenSize(int columns, int rows);
    // Shows or closes the Central Debug Console, as the editor's button does: while it is shown, debugText carries
    // what it prints, what was kept from before first, and the profiles write what they write only in debug mode.
    // There is one for the whole process, owned by the session that showed it last: showing it here takes it from
    // another, whose debugConsoleShown() then answers false and whose false is refused. It closes with the owner's
    // shutdown() or deletion too. Works before start(); refused while a profile loads, during shutdown() and from a
    // handler.
    bool setDebugConsoleShown(bool shown);
    bool debugConsoleShown() const;
    // Which kinds of message the console prints, for the whole process. Until set, TDebug's defaults, which hide
    // GameLine, TriggerDetail, LuaSuccess and Selection; the choice saved by the GUI's console is not read.
    void setDebugCategories(TDebug::Categories categories);
    TDebug::Categories debugCategories() const;
    // Where the main console wraps the game's lines: at wrapAt characters, with indent spaces before a line's
    // first part and hangingIndent before each part after it. As the GUI wraps them, an indent of the wrap width or
    // more is taken as none, and one of more than half of it as half. All 0 with no profile open: read it at
    // profileLoaded, then follow consoleWrapChanged.
    struct ConsoleWrap
    {
        int wrapAt = 0;
        int indent = 0;
        int hangingIndent = 0;

        bool operator==(const ConsoleWrap&) const = default;
    };
    ConsoleWrap consoleWrap() const;
    // The colours the main console is drawn in where the game asks for none, which runs mark as the profile's
    // own, invalid with no profile open: read them at profileLoaded, then follow consoleColorsChanged
    QColor consoleForeground() const;
    QColor consoleBackground() const;
    // An item of a link's menu, as the GUI lists it
    struct LinkItem
    {
        QString label;
        // Off where the GUI greys it out, as it has nothing to run
        bool enabled = true;
        // A line between items, with no label
        bool separator = false;

        bool operator==(const LinkItem&) const = default;
    };
    // What a link of a console offers, as the GUI shows it now
    struct Link
    {
        // Plain text, empty for none
        QString tooltip;
        // A click follows the first item, or on a local: link opens the menu; where menu is set, the GUI's right click lists the items, under menuTitle
        // if that is not empty
        bool menu = false;
        QString menuTitle;
        QList<LinkItem> items;
        // A spoiler, which a click reveals before it follows the link, and whether it has been
        bool spoiler = false;
        bool revealed = false;
        // A click does nothing, save reveal a spoiler
        bool disabled = false;
        // Hidden by the game's OSC 8 visibility settings: the GUI shows blanks in its place, which a click cannot reach
        bool concealed = false;
        bool visited = false;
        // Chosen, in its selection group
        bool selected = false;
        // How the GUI paints the link in its state now; each is empty where the run's own applies. styles turns on or
        // off those of bold, italic, underline, overline and strike-out in stylesGiven, and the run keeps the rest.
        std::optional<QColor> foreground;
        std::optional<QColor> background;
        std::optional<TextStyles> styles;
        TextStyles stylesGiven;
    };
    // The link a run names, while the main console holds it; nullopt for 0, an id it does not hold and with no profile
    // open. A getter, so it may be called from any handler.
    std::optional<Link> link(int id) const;
    // The same for a run of windowLines(): a link of that mini console or user window, each console counting its
    // own ids, or of the main console for "main" or no name; nullopt too for a name windowLines() refuses
    std::optional<Link> windowLink(const QString& window, int id) const;
    // Follows a link as a left click on it does, or given an item, as picking that item from its menu does: a
    // spoiler not yet revealed is only revealed (revealedSpoiler); a disabled link, a local: note and a menu's
    // greyed-out item run nothing (disabled), nor does a link the game's visibility settings have concealed
    // (concealed); and otherwise its selection group is updated and its command or function runs before this
    // returns, so an OSC 8 web link opens through QDesktopServices: ran, or failed where that raised a Lua error,
    // which errorString() gives. A local: link with a menu runs nothing without an item, as the GUI's click only
    // opens the menu, and an item picked straight after leaves the selection that follow changed. A gmcp: link or
    // item while GMCP is off for the connection, or with no connection, sends nothing and leaves the link as it was
    // (gmcpOff). noSuchItem: item does not index link()'s items. unknown: an id the main console does not hold.
    // refused: where submit() is; errorString() says why.
    enum class LinkResult { ran, revealedSpoiler, disabled, concealed, failed, noSuchItem, unknown, refused, gmcpOff };
    LinkResult followLink(int link, std::optional<int> item = std::nullopt);
    // The same for a link of that window, shown or hidden, as only the app knows what its pointer can reach;
    // unknown too for a name windowLines() refuses. What it changes of the link is windowTextChanged's to tell.
    LinkResult followWindowLink(const QString& window, int link, std::optional<int> item = std::nullopt);
    // Follows a link in a label's rich text as a click on it does in the GUI, with TLabel's own handling: the link
    // is marked visited where the label has a visited colour, which restyles labelContent().text, for an anchor
    // TLabelModel::styleLinks() styles, and so names the label in scriptWindowsChanged; then a send: link's text
    // goes to the game through the aliases, a prompt: link's text replaces the main command line's, as
    // commandLineTextRequested tells, an http: or https: link opens through QDesktopServices, a javascript: link, or
    // one of any other scheme that is not a Lua method call, such as mailto:, runs nothing and is noted in the Errors
    // console, and anything else runs as Lua, all before this returns. ran, or failed where the Lua raised an error,
    // the link was not run or nothing opened it, which errorString() gives; failed too, followed and marked not at
    // all, for a prompt: link while the game hides input, whose text the GUI puts in its hidden-input box. unknown,
    // with errorString() saying why, for a name that is not a label's, for an href that is not one of the label's
    // links as its text holds them now, read as QLabel reads them, and for any while the label is click-through.
    // Unlike the GUI's label, it also follows one while TLabelModel::containsAnchorTag() finds no anchor in its text,
    // without marking it visited.
    // refused: where submit() is.
    LinkResult followLabelLink(const QString& label, const QString& href);
    // Whether the main console shows each line's time beside it, as the GUI's timestamp button says; false with
    // no profile open. A getter, so it may be called from any handler.
    bool timeStampsShown() const;
    // As a press of the GUI's timestamp button: saved for the profile's next load as the button saves it, and
    // timeStampsShownChanged follows where it changed. Refused where submit() is, and false where the change was
    // made but could not be saved; errorString() says why.
    bool setTimeStampsShown(bool shown);
    // Answers the game's offer of a secure port, as the GUI's Yes and No do: true stores that port with TLS on,
    // as the connection dialog would, and connects there, so a frontend that passes its own port to a later
    // start() passes tls with it; false reconnects where it was and stops the profile asking again. False, with
    // errorString() saying why, if no offer is waiting, as once its connection has ended, if the game has since
    // taken back its secure port, and where submit() is refused. It may run the event loop, where shutdown() and
    // save() are refused and a session deleted waits for it to return before its profiles close.
    bool answerSecureConnectionOffer(bool accept);
    // A secure connection's certificate that was refused for errors the profile does not let past, as the GUI's
    // preferences show it after the connection ended: the certificate's common names, its expiry and serial
    // number, and the errors. Kept until the next connection is made.
    struct RefusedCertificate
    {
        QString issuedTo;
        QString issuer;
        QDateTime expires;
        QString serial;
        // The errors the GUI's "Accept expired certificates" and "Accept self-signed certificates" let past
        bool expired = false;
        bool selfSigned = false;
        // Any other error, which only "Accept all certificate errors" lets past
        bool others = false;
        // Every error refused, in Qt's words, as the GUI lists them, those two included
        QStringList errors;
    };
    // The certificate the profile's last secure connection was refused for; none when it was not refused for its
    // certificate, as when "Accept all certificate errors" is on, the connection was not secure or it was made.
    // Read from a handler of disconnected, it says why that connection ended.
    std::optional<RefusedCertificate> refusedCertificate() const;
    // As the Cancel of the GUI's progress dialog: packageDownloadFinished follows. False with no download
    // running, and where submit() is refused.
    bool cancelPackageDownload();
    // As the Abort of the GUI's map progress dialog: the export, import or download is asked to stop at its next
    // step, and mapProgressFinished follows. True says the request was made: a JSON import with no areas to read
    // has no step left and completes. False with none running that can still be aborted, after
    // mapProgressCancelDisabled, and where submit() is refused, save that a JSON map that start() loads can be
    // aborted from a handler of its mapProgressStarted.
    bool cancelMapOperation();
    // The map the game offers for download, as GMCP's Client.Map gives its URL, which may hold a user name and
    // password; empty while it offers none, or with no profile open. offeredMapChanged follows each change.
    QString offeredMapUrl() const;
    // Downloads the map the game offers and loads it in place of the profile's, as the GUI's "Download from game"
    // does: mapProgressStarted, mapProgressChanged and mapProgressFinished show it, cancelMapOperation() aborts it,
    // and mapDownloadFinished says how it ended. False, with errorString() saying why, with no map offered, while a
    // map download, import or export runs, and where submit() is refused.
    bool downloadOfferedMap();
    // Loads a map file in place of the profile's map, as the Mapper tab of the GUI's preferences does: a path that ends
    // in .xml, in any case, as Mudlet's XML map, .json as its JSON map, and anything else as its binary map, each
    // checked, said in the main console and shown as there. A JSON or XML map's progress is shown with
    // mapProgressStarted, mapProgressChanged and mapProgressFinished while this runs, and a JSON one's is aborted by
    // cancelMapOperation() from a handler of them, leaving the profile's map as it was, as a file that is not such a map
    // does. False, with errorString() saying why, for a path that is not absolute, a map that did not load, an aborted
    // JSON import, while a map download, import or export runs, and where submit() is refused.
    bool loadMapFile(const QString& fileName);
    // Saves the profile's map to a file, as that tab does: a path that ends in .json, in any case, as Mudlet's JSON map,
    // with its progress as above, and anything else as its binary map in the format the profile saves its maps in.
    // False, with errorString() saying why, as for loadMapFile(), and for a file that could not be written.
    bool saveMapFile(const QString& fileName);
    // Empties the profile's map, as the Mapper tab's "Delete map" does: no rooms or areas but the default one, the
    // default colours, and no custom data, while the map files saved before stay. The map is drawn again as after a
    // load. False, with errorString() saying why, while a map download, import or export runs, and where submit() is
    // refused.
    bool deleteMap();
    // A key pressed as on the GUI's input line, which offers it to the profile's key bindings where that line
    // would: the first that matches runs, or each one when the profile runs them all. The key and modifiers are
    // those of Qt's key event, which a binding must match exactly, so a key on the keypad carries
    // Qt::KeypadModifier. The binding's script runs before this returns, as an alias does for submit(), and what
    // it sends goes then. bindingRan: a binding took it. noBinding: none did, and the app does what the GUI's
    // line does then, as type it. keyKept: the GUI's line keeps the key for itself, as Return, Up or a keypad
    // Enter no binding took, or while hidden input is wanted its box does, typing a printable key into the
    // password; the app handles it. refused: where submit() is. commandRan: the key is the shortcut of a command
    // addonCommands() lists, which the main window's menu runs ahead of the line's bindings, as
    // activateAddonCommand() does. errorString() says which.
    enum class KeyResult { bindingRan, noBinding, keyKept, refused, commandRan };
    // Without the key's text, a printable key with Ctrl+Alt (or Option on macOS) counts as AltGr typing while
    // hidden input is wanted, so no binding is offered it
    KeyResult pressKey(Qt::Key key, Qt::KeyboardModifiers modifiers = Qt::NoModifier);
    // With what the key typed, as QKeyEvent::text(), even if empty, by which the hidden-input box judges it as
    // the GUI's does
    KeyResult pressKey(Qt::Key key, Qt::KeyboardModifiers modifiers, const QString& text);
    // The combinations of key and modifiers that pressKey() offers a binding of the profile now, for a frontend
    // that must tell as the key goes down whether it is for its input line: those of each binding switched on in
    // folders switched on, as KeyUnit matches them, less those the GUI's line, or while hidden input is wanted
    // its box, keeps for itself, as pressKey() judges a key given no text. Each once, in the order of
    // QKeyCombination::toCombined(). The shortcut of a command addonCommands() lists runs the command instead.
    // Empty with no profile open. A getter, so it may be called from any handler.
    QList<QKeyCombination> keyBindings() const;
    // typed: the player typed it. notTyped: the app set it itself, as the GUI's line does for a history recall
    // or Tab completion, or put back text from a script that it set aside while hidden input was wanted.
    enum class CommandLineEdit { typed, notTyped };
    // What the player has typed so far on the app's input line, which a script's getCmdLine() then reads, as it
    // reads the GUI's command line. Set again as the line changes; after a submit() the line is as the profile
    // leaves it, and commandLineTextRequested says when Mudlet empties it. No commandLineTextRequested follows
    // this. While hidden input is wanted only an empty line is taken. A line the player typed ahead of the game's
    // request to hide input leaves Mudlet's copy before a trigger runs on any line that reaches Mudlet after that
    // request, and typedLineMoveRequested ahead of hiddenInputWanted tells the app to move it into its hidden
    // input; a line ended by a go-ahead ahead of the request, even in the same read, has its triggers run on the
    // line as it was, in the GUI too. Refused where submit() is.
    bool setCommandLineText(const QString& text, CommandLineEdit edit = CommandLineEdit::typed);
    // The same for a command line a script made with createCommandLine(), or a mini console's or user window's own
    // from enableCommandLine(), which has its console's name; scriptWindows() lists both as Kind::commandLine.
    // windowCommandLineText() is its text as a script's getCmdLine() reads it, none for a name that is no such
    // line, the main command line's among them. setWindowCommandLineText() is what the player has typed on it so
    // far, taken while hidden input is wanted too, as the GUI's box covers only the main line; no
    // windowCommandLineTextChanged follows it. False for a name that is no such line, for a line that is not shown
    // (hidden, disabled, or in a window that is hidden), which a player could not type on though a script still
    // writes to it, and where submit() is refused.
    std::optional<QString> windowCommandLineText(const QString& commandLine) const;
    bool setWindowCommandLineText(const QString& commandLine, const QString& text);
    // Enter on that line, holding this text, each line of it a command: one goes to the function a script's
    // setCmdLineAction() gave the line, or else through the aliases to the game as submit() sends it, and then a
    // console's own line echoes it in its console unless the profile never echoes commands. The text joins the
    // line's history, and the line is then emptied, which windowCommandLineTextChanged tells, where the profile
    // clears a sent command, unless the line has no such function and something wrote to it meanwhile. Before it
    // returns. False as setWindowCommandLineText() is, and when the profile begins to close part-way; a line a
    // script deletes part-way takes no more commands.
    bool submitWindowCommandLine(const QString& commandLine, const QString& line);
    // The GUI's replay button: plays the replay file at that path, a relative one from the working directory, in the
    // session's profile, saying so in
    // localText as the GUI says it in the main console, with replayStarted following from the event loop. False,
    // with errorString() saying why, if a replay plays already in any profile, if the file cannot be read or is
    // not a replay, and where pauseReplay() is refused but for a replay playing.
    bool playReplay(const QString& path);
    // The GUI's replay toolbar, for a replay of the session's profile: pauseReplay() holds it where it is and
    // resumeReplay() lets it carry on, each false unless it is playing or held as it needs; stopReplay() ends it
    // as the toolbar's Stop does, saying so in localText. False with no replay of this profile playing, though one
    // a script began counts before replayStarted arrives, while a script of the profile runs, as from a nested
    // event loop in the middle of a replayed chunk, and where submit() is refused.
    bool pauseReplay();
    bool resumeReplay();
    bool stopReplay();
    // Whether the replay of the session's profile is held, as the toolbar reads it; one paused before its
    // replayStarted arrives is still held when it does
    bool replayPaused() const;
    // The toolbar's faster and slower buttons: doubles or halves the speed of the profile's replay, within 1 and
    // 1024 times. Even at either end it is true and replaySpeedChanged follows with the speed it stays at, as the
    // toolbar's buttons do. Refused as pauseReplay() is.
    bool changeReplaySpeed(bool faster);
    // How many times its recorded pace the profile's replay plays at; -1 with none of this profile playing
    int replaySpeed() const;
    // The recording's own timestamp of the line the profile's replay is waiting to play, as the toolbar's time
    // shows it: at the end of a gap as soon as the gap begins, so held there, ahead of what has been shown, while
    // paused. -1 with none of this profile playing. Read from anywhere, a handler of outputLine included.
    qint64 replayElapsedMSecs() const;
    // A copy of the main command line's history, newest first, as the GUI's up arrow walks it: each line submit()
    // sent, once, as its aliases left the line, and what the profile's earlier sessions kept, but nothing sent while
    // hidden input was wanted. Empty with no profile open too, which host() tells apart. Read from anywhere.
    QStringList commandHistory() const;
    // The main console's emergency stop button: true turns off the profile's triggers, aliases, timers and key
    // bindings and keeps events from its scripts, which stops scripts that keep setting each other off, such as a
    // trigger that answers its own output; false turns on again what the stop turned off, leaving off what a script
    // had turned off, as the GUI's button does. What a script makes, resetProfile() resets or a package installs
    // while stopped is on, so true again turns that off too; false while not stopped changes nothing. Refused where
    // submit() is.
    bool setScriptsStopped(bool stopped);
    // False with no profile open
    bool scriptsStopped() const;
    // The app coming to the front or leaving it, as the GUI hears it from the system: a change raises
    // sysApplicationFocusChangeEvent with true or false in every profile that loaded and has not begun to close, and
    // the state it is in already raises nothing. It starts true, and before start() it is only kept. Refused while a
    // profile loads, during shutdown(), and from a handler of outputLine, localText, errorConsoleText,
    // hiddenInputWanted or a ...Requested signal but quitRequested and mainWindowResizeRequested. It is the app's,
    // so the sessions sharing a pool share it: a change through one is the others' too and is raised once in each
    // profile, and a session that joins a pool takes the pool's.
    bool setApplicationActive(bool active);
    bool applicationActive() const { return mApplicationActive; }
    // The main console's replay recording button: true records what the game sends into a new file in the
    // profile's log folder, false stops and saves it, each saying so in localText as the GUI says it in the main
    // console. False, with errorString() saying why, if it is recording already, or not, if the file could not be
    // opened, or if it could not be saved, the recording being over either way. The connection ending saves it too.
    // Refused where submit() is.
    bool setReplayRecording(bool record);
    // False with no profile open
    bool replayRecording() const;
    // A drop of files or a link on the main console, as the GUI takes one: each URL that names an existing local
    // file raises sysDropEvent with its path, its suffix, the position and "main", then text that reads as a valid URL
    // raises sysDropUrlEvent with it, its scheme, the position and "main"; QMimeData gives a single URL as the text
    // when there is none of its own, so a file dropped alone raises both, as in the GUI. The position is the point on the main
    // console it was dropped at, in the app's own pixels. False, raising nothing, for data with neither URLs nor text,
    // which the GUI's console does not take. Refused where submit() is.
    bool dropOnMainConsole(const QMimeData& data, const QPoint& position);
    // The main window's mute buttons: sounds that scripts play, and sounds the game sends over GMCP or MSP. Muting
    // is for every profile of the pool, as in the GUI: every session's and those scripts opened, and a change raises
    // sysSettingChanged with muteMediaAPI or muteMediaGame in each. toggleAllSoundsMuted() is the button for
    // both: it unmutes both when both are muted, and otherwise mutes both. Refused where submit() is.
    enum class SoundSource { scripts, game };
    bool setSoundsMuted(SoundSource source, bool muted);
    bool toggleAllSoundsMuted();
    // False with no profile open
    bool soundsMuted(SoundSource source) const;
    // A command a package's addCommand() added, as the main window shows it in its menu, on its toolbar or both
    struct AddonCommand
    {
        // What addCommand() returned, which sysCommandClicked carries
        int id = 0;
        // Empty for one no package's code added
        QString package;
        QString name;
        QString icon;
        QString tooltip;
        // The submenus it sits in, separated by '/', and its shortcut as the script wrote it, for QKeySequence to
        // read; both empty unless it is on the menu
        QString menuPath;
        QString shortcut;
        bool onMenu = false;
        bool onToolbar = false;
        bool enabled = true;
        // checked is ticked while checkable, which a script's setCommandChecked() makes it
        bool checkable = false;
        bool checked = false;
        // Pinned, the GUI keeps it on the menu whichever profile is in front; otherwise only while its own is
        bool pinned = false;
        // Its toolbar button flashing between the two colours, each held that long; the colours and time are
        // the last a script set, and only mean something while it flashes
        bool pulse = false;
        QColor pulseColor1;
        QColor pulseColor2;
        int pulseIntervalMs = 0;

        bool operator==(const AddonCommand&) const = default;
    };
    // The session's profile's commands in the order they were added; none with no profile open. Read from
    // anywhere.
    QList<AddonCommand> addonCommands() const;
    // A click on the command in the main window's menu or on its toolbar: a checkable command is ticked or unticked,
    // then sysCommandClicked is raised with its id, which the emergency stop holds as it holds every event. False,
    // with errorString() saying why, for an id that is not a command of the session's profile and for a disabled
    // command, which the GUI does not let be clicked.
    bool activateAddonCommand(int id);
    // A shortcut the app keeps for itself, and the name a refusal gives for what holds it
    struct ReservedShortcut
    {
        QKeySequence sequence;
        QString holder;

        bool operator==(const ReservedShortcut&) const = default;
    };
    // The shortcuts addCommand() refuses from here on, as the GUI refuses the keys of its own menu: the script
    // gets nil and '<key> is already taken by "<holder>"'. For every session of the app, as one app holds the
    // keys, and it replaces the list given before; an empty sequence is left out. A command added earlier
    // keeps its shortcut. Call it before start() to cover what the profile's packages add as they load.
    static void setReservedShortcuts(const QList<ReservedShortcut>& shortcuts);
    static QList<ReservedShortcut> reservedShortcuts();
    // A button on one of the profile's button bars or toolbars, or an entry of a button's menu, as the GUI draws it
    struct Button
    {
        // The button's action's id, as getButtonState() and the editor know it
        int id = 0;
        QString name;
        // The icon's path; an entry of a menu on a button bar shows the icon of the button whose menu it is in
        QString icon;
        // Its own, which the GUI gives it over its bar's; empty for a menu entry
        QString styleSheet;
        // A push-down button stays down, checked, from one press to the next
        bool pushDown = false;
        bool checked = false;
        // A folder, whose press opens a menu of the entries in children
        bool menu = false;
        QList<Button> children;
    };
    struct ButtonBar
    {
        enum class Place { top, left, right, floating };
        int id = 0;
        QString name;
        QString styleSheet;
        // The strip of the main console it is in, or a toolbar the player docks or floats
        Place place = Place::top;
        Qt::Orientation orientation = Qt::Horizontal;
        // A horizontal bar fills each column top to bottom with this many buttons, then the next to its right; a
        // vertical bar fills each row left to right with this many, then the next below it
        int columns = 1;
        // How many places of that grid, in the order it fills them, the GUI leaves empty before the first button
        int fillerOffset = 0;
        QList<Button> buttons;
    };
    // The profile's bars, in the order of its actions, each with its active buttons; none with no profile open.
    // As the GUI draws them once it last redrew its bars, which it does as a script changes them. Read from
    // anywhere.
    QList<ButtonBar> buttonBars() const;
    // A click on a button or menu entry buttonBars() lists, as the GUI's: it sends the button's command and runs its
    // script, and a push-down button goes down or up. False, with errorString() saying why, for an id it does not
    // list; refused where submit() is.
    bool pressButton(int id);
    // The main window's size in pixels, as a resize of the GUI's main window gives it: the borders a script or MXP
    // sets take their room from it, and the main console's font decides how many characters fit in what is left,
    // so a font change regrids it and the area stays. Raises sysWindowResizeEvent as setScreenSize() does, and the
    // later of the two holds; setGameScreenSize() tells the game a grid of its own without resizing it. Refused
    // where setScreenSize() is, and for a size that holds no character of the font either way, or more than 65535.
    bool setMainWindowSize(const QSize& pixels);
    // The main console's grid in characters, and where its text goes in the main window's area in pixels: the area
    // less the borders. Empty with no profile open: read them at profileLoaded, then follow mainConsoleAreaChanged.
    QSize mainConsoleGrid() const;
    QRect mainConsoleTextRect() const;
    // What the app knows of where it draws the main window, for an app that draws it other than Mudlet measures it,
    // as one that scales it does: getMainWindowInfo() gives it with the main window's size over its pixelScale,
    // Mudlet's pixels per logical pixel (dp, CSS pixel), and a change of it that changes a class raises
    // sysMainWindowClassChanged. Kept for the session's later profiles, each given it before its scripts run.
    // Refused where setApplicationActive() is, and for a ratio or scale that is not a finite number above 0.
    bool setMainWindowDevice(const TMainWindowInfo::Device& device);
    std::optional<TMainWindowInfo::Device> mainWindowDevice() const { return mMainWindowDevice; }
    // Whether the profile's scripts lay out for a main window of any shape, from their setAdaptiveLayout(); false
    // with no profile open. Read it at profileLoaded, then follow adaptiveLayoutChanged.
    bool adaptiveLayout() const;
    // The colour of the border around the main console, the room the borders leave, as setBorderColor() set it:
    // black until a script sets one, as the GUI's. Invalid with no profile open: read it at profileLoaded, then
    // follow mainBorderColorChanged.
    QColor mainBorderColor() const;
    // The words scripts gave the main command line for Tab to complete, with addCmdLineSuggestion(), and those
    // it is never to complete, with addCmdLineBlacklist(), each once and sorted. Empty with no profile open.
    // Read from anywhere.
    QStringList commandLineSuggestions() const;
    QStringList commandLineBlacklist() const;
    // Tab, or Shift+Tab for !forward, on the app's input line, as the GUI's command line completes the word at the end
    // of what setCommandLineText() last set: the whole line it leaves, which is Mudlet's copy of it now, as if set with
    // CommandLineEdit::notTyped, for the app to show with its cursor at the end. Further calls go on through the
    // words, until the line changes, typed or not, by a script or by completeCommandLineFromHistory(), other than to
    // the line handed back, Escape is pressed or a line is submitted. Nullopt, with errorString() saying why, when no word completes it, as on an
    // empty line, while hidden input is wanted, and where submit() is refused.
    std::optional<QString> completeCommandLine(bool forward = true);
    // Up on the app's input line, as the GUI's command line with "Highlight history" on completes what was typed:
    // the newest line of commandHistory() that starts with what setCommandLineText() last set, which it leaves as
    // Mudlet's copy of the line, as if set with CommandLineEdit::notTyped, for the app to show with the part it added
    // selected. Further calls go on to older lines that start with it; once none is older they return what was typed
    // and start again from the newest, though as in the GUI they stay on the oldest line of all if that matched. Any
    // change to the line, other than to the line handed back, or a submit starts again from the newest. Nullopt, with
    // errorString() saying why, when no line starts with it, while hidden input is wanted, where submit() is refused,
    // and where the GUI's up arrow recalls whole lines, which commandHistory() holds: with nothing typed, "Highlight
    // history" off, or the whole line selected, as after Escape, a kept submit or a line set as notTyped, until it is
    // typed into or completed.
    std::optional<QString> completeCommandLineFromHistory();
    // The app's window minimized or hidden, as the GUI's main window is when minimized, or a phone app sent to the
    // background: only then does new game text ask for the player's attention, as attentionRequested says. It starts
    // false, raises no event, as minimizing the GUI raises none, and may be set from anywhere, before start() too.
    void setWindowMinimized(bool minimized);
    bool windowMinimized() const { return mWindowMinimized; }
    // Draws the profile's 2D map onto the painter at that size, as the GUI's mapper shows it: the area of the
    // player's room centred on it at that area's zoom, the player's marker and the map info box. As the GUI's does,
    // a draw that moves to another area raises sysMapAreaChanged. A script opens the map first, as with
    // openMapWidget(). The map info box runs the profile's Lua, so this is refused where submit() is. False, with
    // errorString() saying why, with no map open, a painter that is not active or a size under 10 by 10 pixels.
    // A layoutScale above 1 lays it out at size times that, drawn scaled down to size, for a window shown enlarged, as
    // the outlines, line weights and border fading are in pixels; mapPointer(), moveMapView() and mapView() keep to
    // size's pixels.
    bool renderMap(QPainter& painter, const QSize& size, qreal layoutScale = 1.0);
    // The pointer, at a position in what renderMap() last drew
    struct MapPointerEvent
    {
        enum class Type {
            press,
            // The second press of a double-click, which follows a press as QEvent::MouseButtonDblClick does
            doubleClick,
            wheel
        };
        Type type = Type::press;
        QPointF position;
        Qt::MouseButton button = Qt::LeftButton;
        Qt::KeyboardModifiers modifiers;
        // As QWheelEvent::angleDelta(), in eighths of a degree: 120 is a notch of most wheels
        QPoint angleDelta;
    };
    // What the GUI's mouse does on the 2D map, menus and dragging aside: a left press selects the room under it,
    // with Ctrl and Shift as in the GUI, and any press raises sysMapWindowMousePressEvent; a left double-click
    // speedwalks to the room under it; a wheel turn zooms the area about the pointer. Refused where submit() is.
    // False, with errorString() saying why, with no map open, before the map is drawn, for a double-click with
    // another button, for less than half a notch of the wheel, which the GUI ignores, and for a wheel turn on a
    // map whose last draw showed no area. Once the map is drawn, and while its window is shown, getMousePosition()
    // follows it, the position taken as that point of the "mapper" window, which the GUI's map fills from its top
    // left.
    bool mapPointer(const MapPointerEvent& event);
    // Whether the map is only viewed, not edited, as the item of the GUI map's menu that switches between the two
    // says and the profile saves; true with no profile open. A getter, so it may be called from any handler.
    bool mapViewOnly() const;
    // As picking that item: scripts hear mapModeChangeEvent, with "viewing" or "editing", before this returns, and
    // mapViewOnlyChanged follows. True too where the map is already so, which raises nothing. False, with
    // errorString() saying why, while no map is shown (none opened yet, or closed or hidden, and no secondary map
    // view either), as the GUI's item is on a map, and where submit() is refused. Each map or secondary map view a
    // script opens in a profile saved as editing raises mapModeChangeEvent with "editing" before it is there, as the
    // GUI's does, with no mapViewOnlyChanged.
    bool setMapViewOnly(bool viewOnly);
    // The app's own 2D map, for an app that shows the map whether or not a script opened one, as the GUI's main
    // window always offers its mapper: apart from the script's, with its own centre and selection (the zoom is the
    // area's, so shared), following the player as the GUI's does. Scripts do not hear of it: it raises neither
    // sysMapAreaChanged nor sysMapWindowMousePressEvent, and getMapSelection() does not see its selection; a
    // double-click on it speedwalks as on theirs. It is made on the first call that needs it and goes with the
    // profile, or with closeAppMap(). Once made, scripts see the map as open (Host::mapOpen()), closed or not, as
    // once the player opened the GUI's mapper: centerview() moves the player on it, and getPlayerRoom() answers.
    // mapRepaintRequested is emitted for it as for the script's, and setMapViewOnly() switches it too, also while
    // no script has opened a map.
    // Draws it as renderMap() draws the script's. False, with errorString() saying why, where renderMap() is, and
    // for a map with no rooms, where the GUI would say there are none: an app shows nothing in its place.
    bool renderAppMap(QPainter& painter, const QSize& size);
    // What mapPointer() does, on what renderAppMap() last drew; getMousePosition() does not follow it. False, with
    // errorString() saying why, as mapPointer() is, and before renderAppMap() has drawn it.
    bool appMapPointer(const MapPointerEvent& event);
    // Centres the app's map on the room and selects it, as panning the GUI's map to it and clicking it does, until
    // the player moves or a script centres the map; mapRepaintRequested follows. False, with errorString() saying
    // why, for a room not in the map and where submit() is refused.
    bool showRoomOnAppMap(int roomId);
    // Centres the script's map on the room, as choosing it in the GUI's map search does, until the player moves or a
    // script centres the map: the selection stays, less its rooms in other areas, and no event is raised;
    // mapRepaintRequested follows. False, with errorString() saying why, before renderMap() has drawn a map a script
    // opened, where submit() is refused, and for a room not in the map.
    bool centreMapOnRoom(int roomId);
    // Lets the app's map go, as for an app that no longer shows it; a later call makes it again
    void closeAppMap();
    // Which map a call acts on: the one a script opened (renderMap()), or the app's own (renderAppMap())
    enum class MapTarget { script, app };
    // A drag and a pinch on that map, as on a touch screen: what it last drew moved by pan, in its pixels, then zoomed
    // by zoom (above 0; 2 shows the rooms twice as large) about the point about of it, as the pinch's middle stays
    // under the fingers, from 3 rooms across the narrow side to MapView::maxZoom, as the area's zoom, which the
    // next render draws. A move that leaves the view off the player stops it following the player, until the player
    // moves to another room or followPlayerOnMap(); a zoom about the middle alone does not. mapRepaintRequested
    // follows, also when nothing changed. False, with errorString() saying why, where the pointer calls are, and
    // where the last render showed no area.
    bool moveMapView(MapTarget map, const QPointF& pan, qreal zoom, const QPointF& about);
    // Centres that map on the player's room and has it follow the player again; mapRepaintRequested follows. As the
    // GUI's map does, the map's first room stands in for the player's while the player is in none. False, with
    // errorString() saying why, as moveMapView() is, and for a map with no rooms.
    bool followPlayerOnMap(MapTarget map);
    // Shows that level of the area the map drew last, about the same point, as the GUI's level buttons do, until the
    // player moves to another room or followPlayerOnMap(); mapRepaintRequested follows. False, with errorString()
    // saying why, as moveMapView() is, and for a level the area has no rooms on.
    bool showMapLevel(MapTarget map, int level);
    // Shows that area on the map, as picking it in the GUI's area box does: following the player where they are in
    // it, else about the room nearest the middle of its current level, or of its level with the most rooms where it
    // has none on the current one, the script's map raising sysMapAreaChanged as the GUI's does; mapRepaintRequested
    // follows. False, with errorString() saying why, where moveMapView() is but for a last draw that showed no area,
    // and for an area not in the map or with no rooms.
    bool showMapArea(MapTarget map, int areaId);
    // Walks the player to the room, as a double-click on it on the GUI's map does, with the profile's doSpeedWalk()
    // or else the shortest path by known exits. False, with errorString() saying why, for a room not in the map, with
    // no room the player is in; a walk that finds no path says so in the console, as the double-click does.
    bool walkToRoom(int roomId);
    // A room a map's last render drew, at its middle in the frame's pixels
    struct MapRoom
    {
        int id = 0;
        QPointF position;
        QString name;
    };
    // What a map's last render laid out, for an app to place what it draws over the map and to keep a gesture in
    // step with it: the area and level drawn, the zoom (rooms across the narrow side) and the most moveMapView()
    // zooms out to, whether it follows the player, the player's room as followPlayerOnMap() takes it, a room's cell
    // in pixels, the rooms of that area and level it drew, at most 500, those nearest the middle where there were
    // more, and the area's levels
    struct MapView
    {
        int areaId = 0;
        QString areaName;
        int level = 0;
        qreal zoom = 0.0;
        qreal minZoom = 0.0;
        qreal maxZoom = 0.0;
        bool following = true;
        int playerRoomId = 0;
        qreal roomSize = 0.0;
        QList<MapRoom> rooms;
        // The levels of the area that have rooms, lowest first
        QList<int> levels;
    };
    // None before that map has drawn an area, or with no such map
    std::optional<MapView> mapView(MapTarget map) const;
    // For an app that shows the map info box itself, in its own text: false has renderMap() and renderAppMap() leave
    // the box out of what they draw from then on, and mapInfo() gives what it holds. The contributors run as before,
    // so a script's still runs its Lua at each draw.
    void setMapInfoPainted(bool painted) { mMapInfoPainted = painted; }
    // One contributor's part of the map info box, as registerMapInfo() gives it; the colour is the map's own text
    // colour, black or white against its background, where the contributor gave none
    struct MapInfoLine
    {
        QString text;
        bool bold = false;
        bool italic = false;
        QColor color;
    };
    // The map info box a map's last draw left out: the parts of the contributors the profile has enabled, in the
    // box's order, and the box's background (setConfig("mapInfoColor")). No lines while the box is painted, before
    // that map is drawn, with no such map, and where no contributor is enabled.
    struct MapInfo
    {
        QList<MapInfoLine> lines;
        QColor background;
    };
    MapInfo mapInfo(MapTarget map) const;
    // A room findRooms() found
    struct RoomMatch
    {
        int id = 0;
        QString name;
        int areaId = 0;
        QString areaName;
        // Whether it is in the area of the player's room
        bool inPlayerArea = false;
        // As RoomInfo::steps
        int steps = -1;
    };
    // The rooms of the map whose name holds the text, ignoring case, as searchRoom() finds them, and the room whose
    // id it is, in no order; none with no profile open or for empty text. A getter, so it may be called from any
    // handler.
    QList<RoomMatch> findRooms(const QString& text) const;
    // A way out of a room: one of the twelve directions, as "n" to "out", or a special exit's command
    struct RoomExit
    {
        QString direction;
        int to = 0;
        QString toName;
        bool locked = false;
    };
    struct RoomInfo
    {
        int id = 0;
        QString name;
        int areaId = 0;
        QString areaName;
        int x = 0;
        int y = 0;
        int z = 0;
        // The fewest exits from the player's room to it, by rooms and exits that are not locked, as the GUI's
        // speedwalk goes: 0 for the player's room, -1 with no such way or no room the player is in
        int steps = -1;
        // The directions first, from north to out, then the special exits by command
        QList<RoomExit> exits;
        // As the GUI's room properties edit them: the symbol drawn on it, its environment and the colour that
        // draws, its weight for the speedwalk and whether the speedwalk avoids it
        QString symbol;
        int env = -1;
        QColor color;
        int weight = 1;
        bool locked = false;
    };
    // A room of the map, as the GUI's room properties show it; none for a room not in the map or with no profile
    // open. A getter, so it may be called from any handler.
    std::optional<RoomInfo> roomInfo(int roomId) const;
    struct MapArea
    {
        int id = 0;
        QString name;
    };
    // The areas of the map that have rooms, by name ignoring case, then id; none with no profile open. A getter, so
    // it may be called from any handler.
    QList<MapArea> mapAreas() const;
    // Edits of the map, as the GUI's mapper makes them in its editing mode and its Lua API makes them in any: each
    // marks the map unsaved and draws it again, and each is false, with errorString() saying why, where submit() is
    // refused, for a room or area not in the map and for an edit given nothing it can take, changing nothing.
    // What editRoom() sets of a room: each left empty is kept
    struct RoomEdit
    {
        std::optional<QString> name;
        // Empty clears it
        std::optional<QString> symbol;
        std::optional<int> env;
        // From 1
        std::optional<int> weight;
        std::optional<bool> locked;
        // Its place in its area: x, then y (north is up), then z, as setRoomCoordinates() takes them
        std::optional<std::array<int, 3>> position;
    };
    bool editRoom(int roomId, const RoomEdit& edit);
    // The room's exit that way, one of the twelve directions as RoomExit names them, set to lead to the room toRoomId,
    // or removed for 0, as setExit() does; with bothWays the exit back from that room the other way too (in for
    // out, up for down), and when removing, the exit back that led here. False also for a toRoomId not in the map.
    bool setRoomExit(int roomId, const QString& direction, int toRoomId, bool bothWays);
    // The room's exit that way locked, so the speedwalk avoids it, or unlocked, as lockExit() does. False also for
    // a way the room has no exit.
    bool lockRoomExit(int roomId, const QString& direction, bool locked);
    // A new room, in the room's area one place from it that way, one of the ten directions other than in and out,
    // with exits between the two both ways, as the GUI's room creation with exits drawn to it makes; its id, or 0,
    // with errorString() saying why, as the edits above are and where a room of that area is already in that place.
    int addRoomBeside(int roomId, const QString& direction);
    // The room and its exits gone, as deleteRoom() does. False also while a script's map callback runs.
    bool deleteRoom(int roomId);
    // The player placed in the room, as centerview() does: the maps follow them there. False also while no map
    // is open.
    bool setPlayerRoom(int roomId);
    // The area renamed, as setAreaName() does: false also for a name that is empty once trimmed or another area's.
    bool renameArea(int areaId, const QString& name);
    // An environment a room can be given, with the colour it draws rooms in
    struct MapEnv
    {
        int env = 0;
        QColor color;
    };
    // The environments the map gives a colour of its own, by number, as the GUI's room colour dialog lists them; none with no profile
    // open. A getter, so it may be called from any handler.
    QList<MapEnv> mapEnvs() const;
    // The profile's triggers, aliases, scripts, timers, keys and buttons, as the GUI's script editor shows and edits
    // them. Temporary items, which scripts make and the editor does not show, are left out of each, ids included.
    enum class ScriptItemKind { trigger, alias, script, timer, key, button };
    Q_ENUM(ScriptItemKind)
    struct ScriptItemNode
    {
        int id = 0;
        // 0 for the top level
        int parent = 0;
        QString name;
        bool folder = false;
        // Switched on, as the editor's checkbox shows it, whether or not it can run
        bool enabled = false;
        // Runs: switched on, compiled, and in folders that run; an offset timer, one inside another timer, when that
        // timer does
        bool active = false;
        // The package or module it came with, its own or the nearest folder's above it; empty for the player's own
        QString package;
        // Why it cannot run, as plain text: a pattern or its Lua that did not compile, a timer with no time, a key
        // with none chosen
        QString error;
        // What a list shows under the name, as plain text: a trigger's patterns and a script's event handlers, one a
        // line, an alias's pattern, a timer's time as hh:mm:ss.zzz, a key's name as the editor writes it and the
        // command a button sends; empty for a folder of timers, keys or buttons
        QString summary;
    };
    // Each item of that kind, depth first, a folder before what is in it, in the editor's order; none with no profile
    // open. A getter, so it may be called from any handler.
    QList<ScriptItemNode> scriptItems(ScriptItemKind kind) const;
    // All of an item's fields, by the names editScriptItem() takes, into item: those of ScriptItemNode, of which it
    // takes only name and refuses the rest, its Lua as "script", and those of its kind (see "Embedding it: triggers,
    // aliases and scripts" in docs/headless.md). False, with errorString() saying why, for an id not of that kind or
    // temporary.
    bool scriptItem(ScriptItemKind kind, int id, QVariantMap& item);
    // The writes below are each false, with errorString() saying why and nothing changed, where submit() is refused,
    // while a trigger, alias, timer, key, button or event handler runs (a script that waits on the event loop), for an
    // id not of that kind or temporary, and for a parent that is not a folder.
    // A new item or folder, as the editor's add makes one: named name, switched on but not running until its first
    // editScriptItem() (a timer or a button switched off), at position among the folder parent's items shown (0 first;
    // past the end appends), or at the top level for parent 0. Its id, or 0.
    int addScriptItem(ScriptItemKind kind, int parent, int position, bool folder, const QString& name);
    // Sets the fields given, keeping the rest, then saves the item as the editor's save does: the name trimmed, its
    // patterns and Lua compiled, a new item set running if it compiled, and an item that did not compile stopped
    // with its error kept. True for that too: scriptItem() then gives the error. False also for a field not of that
    // kind, a value of the wrong type, an alias whose replacement matches its own pattern, which would call itself
    // forever, and the folder a package's buttons came in, which Mudlet keeps as the package made it.
    bool editScriptItem(ScriptItemKind kind, int id, const QVariantMap& fields);
    // Switched on or off, as the editor's checkbox does: an item that cannot run is left off, false with its error.
    // One already as asked is left as it is, so a running timer keeps its count, and false for one on with an error.
    bool setScriptItemEnabled(ScriptItemKind kind, int id, bool enabled);
    // Moved into the folder parent, or to the top level for 0, at position among the items shown there, as a drag in
    // the editor moves it. False also for a move into itself or a folder inside it, and for the folder a module's
    // items came in, which the editor keeps where the module put it.
    bool moveScriptItem(ScriptItemKind kind, int id, int parent, int position);
    // The item gone, and all in it for a folder, as the editor's delete does; false for a module's own folder, which
    // goes with the module.
    bool deleteScriptItem(ScriptItemKind kind, int id);
    // Where in an item a search found its text, as the editor's search results name it: a push-down button's command
    // is commandDown, another button's command; css is a button's style sheet
    enum class ScriptSearchField { name, command, commandDown, commandUp, pattern, event, css, lua };
    Q_ENUM(ScriptSearchField)
    struct ScriptSearchMatch
    {
        ScriptItemKind kind = ScriptItemKind::trigger;
        int id = 0;
        QString name;
        ScriptSearchField field = ScriptSearchField::name;
        // Which of a trigger's patterns or a script's event handlers, or which line of the Lua or the style sheet,
        // from 0; 0 for the rest
        int index = 0;
        // The field, or that line of it, as plain text, and where in it the match starts, from 0
        QString text;
        int start = 0;
    };
    // Each place text is found in the items scriptItems() gives, as the editor's search finds it: in their names,
    // commands, patterns, event handlers, style sheets and Lua, every match of a line, the triggers first, then the
    // aliases, scripts, buttons, timers and keys, each kind depth first. Whatever the case unless caseSensitive, and
    // with wholeWord only where it is not part of a longer word. At most limit, with more set when there were others;
    // none for empty text or with no profile open. A getter, so it may be called from any handler.
    QList<ScriptSearchMatch> searchScriptItems(const QString& text, bool caseSensitive, bool wholeWord, int limit, bool& more) const;
    // The Lua types the editor's Variables view tells apart; other is nil, userdata and threads, which it does not list
    enum class VariableType { other, boolean, number, string, table, function };
    Q_ENUM(VariableType)
    // A member of a table, or a global: a table's or a function's key is named by a registry reference that changes
    // with every read, as in the Variables view, so it cannot be asked for again
    struct VariableKey
    {
        QString name;
        VariableType keyType = VariableType::string;
    };
    struct Variable
    {
        VariableKey key;
        VariableType type = VariableType::other;
        // The whole of a string, number or boolean, as the Variables view edits it; empty for the rest
        QString value;
        bool hidden = false;
        // A table's members, the hidden ones among them, and whether every one has a number for its key
        int members = 0;
        bool membersIndexed = false;
    };
    struct VariableListing
    {
        // False when the path names no table, or no profile is open, with errorString() saying why
        bool found = false;
        QList<Variable> variables;
        // How many hidden ones were left out
        int hiddenLeftOut = 0;
    };
    // The members of the table path names, from the globals down, or the globals for an empty path, read afresh and in
    // the order the editor's Variables view lists them, leaving out what it leaves out (functions it holds for
    // triggers, aliases, timers, keys and buttons, the package table, _G, a table already listed under another name,
    // userdata and threads), and the hidden ones unless showHidden. One level, so that a frontend asks only for the
    // tables the player opens.
    VariableListing variables(const QList<VariableKey>& path, bool showHidden);
    // What is wrong with Lua that does not compile: the line Lua names, from 1, or 0 where it names none, and its
    // message without the chunk's name and line before it
    struct LuaProblem
    {
        int line = 0;
        QString message;
    };
    // Compiles code as Lua 5.1 as the save of an item of that kind would, a script's as it is and anything else's as the
    // body of a function, without running it and in a state of its own, so that no profile need be open and none is
    // touched: nothing for code that compiles, else what Lua says is wrong. For an editor to check Lua as it is typed.
    static std::optional<LuaProblem> checkLua(ScriptItemKind kind, const QString& code);
    // An entry of the editor's error console, as errorConsoleEntry sends it: a Lua error, a printError() or, for
    // debug, a debugc(). What the console prints in green is in object and function, as Mudlet named them (an item's
    // name and its Lua function, or what else ran the Lua), or in event for an event handler's error; for a
    // printError(), function is its function info. Where that names one of the editor's items, or the message's chunk
    // ("[string \"Trigger: name\"]:3:") names exactly one with Lua by its name, id is that item and kind its kind, else
    // id is 0; line is then the line of the item's Lua the message names, from 1, or 0 for none or where the chunk's
    // name is another item's too. msecs is when, since the epoch.
    struct ErrorConsoleEntry
    {
        bool debug = false;
        QString object;
        QString function;
        QString event;
        QString message;
        ScriptItemKind kind = ScriptItemKind::trigger;
        int id = 0;
        int line = 0;
        qint64 msecs = 0;
    };
    // A window the profile's scripts made, or the console of an MXP frame the game opened, as the GUI would show
    // it, for the app to draw: Mudlet draws none of them. A Geyser gauge, button or container is the labels and
    // windows it is made of. An MXP frame is a mini console in all but who made it: the same text, links, scroll
    // and pointer. Its tab header, where it has one, is in frameTabs, and selectFrameTab() brings a page forward.
    struct ScriptWindow
    {
        enum class Kind { miniConsole, userWindow, label, commandLine, textBox, scrollBox, mapper, mxpFrame };
        QString name;
        Kind kind = Kind::label;
        // The user window or scroll box it is in, the console whose own command line it is, or the MXP frame an
        // MXP frame was opened inside; empty for the main window's area, for a dock and for an EXTERNAL MXP frame
        QString parent;
        // In its parent's pixels, from its top left corner, and a dock's in the main window's; none for a console's
        // own command line, which the app lays out along the console's bottom. A user window, with no dock layout to
        // go in, is at the main window's top left at the size the main window had as it opened, or, if the app had
        // given no size by then, the one made up from the main console's grid, until setUserWindowGeometry() places it.
        QRect geometry;
        // Its own flag, as hideWindow() and showWindow() set it, which hiding what it is in leaves alone
        bool visible = false;
        // Whether it shows: visible, and so is each window it is in
        bool shown = false;
        // From 0, among the windows of its parent, a higher one drawn over a lower one: one made, raised or moved
        // into the parent later is higher, a lowered one goes below the rest. The docks count only among themselves.
        int stackOrder = 0;
        // A console's background colour, or a label's from setBackgroundColor(); invalid for the other kinds
        QColor background;
        // What a console, label or text box draws its text in; a default QFont for the other kinds
        QFont font;
        // A dock beside the main window's area, docked or floating, rather than a window in it: a user window, or the
        // map openMapWidget() opened. An EXTERNAL MXP frame too, a window of its own that the app places: its
        // geometry is only its size.
        bool inDock = false;
        // A user window's dock, as openUserWindow() and setUserWindowTitle() gave it, and setUserWindowGeometry()
        // floats or docks it
        struct Dock
        {
            // Whether the player may dock it, or only float it
            bool autoDock = true;
            // The area openUserWindow() asked for, which setUserWindowGeometry() leaves as it is
            Qt::DockWidgetArea area = Qt::RightDockWidgetArea;
            bool floating = false;
            QString title;

            bool operator==(const Dock&) const = default;
        };
        std::optional<Dock> dock;
        // These four are a mini console's, user window's or MXP frame's. The row it is scrolled back to, as a script's getScroll()
        // gives it, none while it follows new lines: scrolled back, the GUI splits the console, the upper pane
        // showing the grid's rows of windowLines() that end just above this row, the lower one the last rows.
        std::optional<int> scrolledBackTo;
        // The columns and rows of text its upper pane has room for, which is the whole console while it is not
        // scrolled back
        QSize grid;
        // As enableScrollBar() and disableScrollBar() ask
        bool scrollBar = false;
        // Whether each row's time shows beside it, as enableTimeStamps() and disableTimeStamps() ask
        bool timeStamps = false;
        // The kind of its parent, as a scroll box may share its name with a user window or console; nothing with no
        // parent
        Kind parentKind = Kind::userWindow;
        // The packages whose code made it, Geyser's work for them included, sorted: one, or each package with an
        // item of the name the code ran under; none for the profile's own, code compiled from a string, a mapper and
        // an MXP frame. A console's own command line is its console's.
        QStringList packages;
        // Whether it suits a phone's screen: made by none of the packages, or by one that packageMobile() says does,
        // for an app on a small screen to leave out the others unless the player asks for them
        bool mobile = true;
        // A command line's own Qt style sheet, as a script's setCmdLineStyleSheet() gave it, for the app to draw it
        // with: the GUI's TCommandLine takes it as its QPlainTextEdit's. Empty until a script sets one, and for the
        // other kinds. The main command line's, which is the app's own input line and no window here, is not one.
        QString styleSheet;
        // An MXP frame's tab header, drawn in the 30 pixels above its console: each page by the name of the MXP frame
        // it shows and its tab's title, this frame's own console first, and the index of the one in front. None for
        // an MXP frame without a header (no TITLE, FLOATING or EXTERNAL, laid out under 50 pixels tall unless sized in
        // characters, or a page), for one whose own console a script moved out or deleted, and for the other kinds.
        // A page whose console a script moved out or deleted keeps its tab.
        struct FrameTabs
        {
            struct Page
            {
                QString name;
                QString title;

                bool operator==(const Page&) const = default;
            };
            QList<Page> pages;
            int current = 0;
            // Whether a player can see and click it: not inside a hidden EXTERNAL frame or on a page behind another
            // tab. A script hiding the page in front, this frame's own console included, leaves the header drawn.
            bool shown = false;

            bool operator==(const FrameTabs&) const = default;
        };
        std::optional<FrameTabs> frameTabs;

        bool operator==(const ScriptWindow&) const = default;
    };
    // Every window the profile's scripts made, parents before what they hold and each parent's windows from the
    // lowest up, the main window's area's before the docks, and the game's MXP frames among them; not buffers, which
    // are never shown. Empty with no profile open. Read from anywhere, a handler included.
    QList<ScriptWindow> scriptWindows() const;
    // The first of them with the name, or with the name and kind, as a console's own command line has its name
    std::optional<ScriptWindow> scriptWindow(const QString& name, std::optional<ScriptWindow::Kind> kind = std::nullopt) const;
    // Whether a package's, or else a module's, details declare that its interface suits a phone's screen too: a
    // config.lua's mobile = [[yes]] or mobile = true, or a "mobile" of "yes" or "true" in any case from
    // setPackageInfo() or setModuleInfo(). False for a name that is neither, and with no profile open.
    bool packageMobile(const QString& name) const;
    // What a script sets for the whole profile rather than on a window of its own
    enum class ProfileLook { borderTop, borderRight, borderBottom, borderLeft, backgroundImage, appStyleSheet, profileStyleSheet };
    // The packages whose code set it last, as for ScriptWindow::packages: none for the profile, for what no script
    // has set, and with no profile open. A main window background image counts from setBackgroundImage() and
    // resetBackgroundImage() on the main console.
    QStringList profileLookPackages(ProfileLook look) const;
    // What a label shows, for the app to draw it as the GUI's QLabel would. Its geometry, background and font are
    // its ScriptWindow's.
    struct LabelContent
    {
        // The rich text echo() or setLabelText() gave it, its links styled as setLinkStyle() asks; empty while an
        // image or movie shows in its place
        QString text;
        // The file from setBackgroundImage() while it shows: a raster image, which text or a movie takes down, or an
        // SVG one, drawn under the text in the tint, rotation and shear setLabelSvg*() give it
        QString image;
        bool svg = false;
        QColor svgTint;
        double svgRotation = 0.0;
        double svgShearX = 0.0;
        double svgShearY = 0.0;
        // The file from setMovie() while it plays or is paused in place of the text
        QString movie;
        // Paused by pauseMovie() or played to its end, and then the frame it shows, which setMovieFrame() may have
        // jumped to; -1 while it plays, as its frames come from the file's own timing
        bool moviePaused = false;
        int movieFrame = -1;
        // In percent of the file's own speed, as setMovieSpeed() gave it
        int movieSpeed = 100;
        // The size scaleMovie() gave it, invalid for the file's own
        QSize movieSize;
        QString toolTip;
        // In seconds, as setLabelToolTip() was given it; 0 for the platform's own
        double toolTipDuration = 0.0;
        // Unset for the parent's, a shape from setLabelCursor(), or Qt::BitmapCursor for setLabelCustomCursor()'s
        // file with its hot spot
        std::optional<Qt::CursorShape> cursor;
        QString customCursor;
        QPoint customCursorHotSpot;
        // The pointer passes through it to what is under it
        bool clickThrough = false;
        // What a screen reader reads it as, as a progress bar, as setLabelAccessibleValue() gave it: value, from min
        // to max. Geyser gives a gauge's back label the gauge's value. None for a label without one or read as a
        // button
        struct AccessibleValue
        {
            double value = 0.0;
            double min = 0.0;
            double max = 100.0;

            bool operator==(const AccessibleValue&) const = default;
        };
        std::optional<AccessibleValue> accessibleValue;
        // What a screen reader says for it, and whether it is told it is a button
        QString accessibleName;
        bool accessibleButton = false;
        // How a screen reader is told of a change of its text, as setLabelLiveRegion() gave it and ARIA's aria-live
        enum class LiveRegion { off, polite, assertive };
        LiveRegion liveRegion = LiveRegion::off;
        // As setLabelStyleSheet() gave it, which Mudlet does not interpret: drawing it is the app's to do or not
        QString styleSheet;

        bool operator==(const LabelContent&) const = default;
    };
    // None for a name that is not a label's
    std::optional<LabelContent> labelContent(const QString& name) const;
    // What a text box from createTextEdit() holds, for the app to draw it as the GUI's QPlainTextEdit would. Its
    // geometry and font are its ScriptWindow's.
    struct TextBoxContent
    {
        // What getTextEditText() reads: as setTextEditText() or clearTextEdit() left it, or the player typed it
        QString text;
        // As setTextEditReadOnly() gave it: the player cannot type in it, though a script still sets its text
        bool readOnly = false;
        // As setTextEditPlaceholder() gave it, shown while the box is empty
        QString placeholder;
        // As setTextEditStyleSheet() gave it, which Mudlet does not interpret: drawing it is the app's to do or not
        QString styleSheet;
        // As setTextEditTabMovesFocus() gave it: Tab moves to the next control rather than typing a tab
        bool tabMovesFocus = false;

        bool operator==(const TextBoxContent&) const = default;
    };
    // None for a name that is not a text box's
    std::optional<TextBoxContent> textBoxContent(const QString& name) const;
    // What the player has typed in a text box so far, the whole of its text, which a script's getTextEditText()
    // then reads, as the GUI's box sets it as its text changes; that raises no event there, so none here. No
    // scriptWindowsChanged follows it. False for a name that is no text box, for a box that is read-only or not
    // shown (hidden, or in a window that is hidden), which a player could not type in though a script still sets
    // its text, and where runLua() is refused.
    bool setTextBoxText(const QString& name, const QString& text);
    // A row of a console as the GUI draws it: one line of its buffer, after the console's wrap
    struct WindowLine
    {
        QString text;
        bool isPrompt = false;
        // As outputLine's, the colours a run has by default being the console's own
        QList<TextRun> runs;
        // As outputLine's; a row the wrap split off has the time of the line it came from
        qint64 arrivalMSecs = -1;
        // Carries on from the row above, which the console's wrap split it off
        bool wrapped = false;

        bool operator==(const WindowLine&) const = default;
    };
    struct WindowText
    {
        // How many rows the console holds, the last being the one the next write carries on: one more than a
        // script's getLineCount() gives
        int lineCount = 0;
        // The row lines starts at, from 0 as getLines() counts them
        int first = 0;
        QList<WindowLine> lines;
    };
    // Up to count rows of a mini console, user window or MXP frame among scriptWindows(), shown or hidden, or of the main
    // console for "main" or no name, from row first, cut to the rows there are; a first below 0 counts back from the
    // end, so -count is the last count rows. None with no profile open and for any other name: a label, a buffer.
    // A getter, so it may be called from any handler, but from one of outputLine or
    // lineShown the main console's last row is in the middle of its commit.
    std::optional<WindowText> windowLines(const QString& window, int first, int count) const;
    // Where the app put a user window, in the main window's pixels, docked or floating, as the GUI's dock is placed
    // by its layout or the player. A new size raises sysUserWindowResizeEvent and handleWindowResizeEvent, now while
    // it shows or as it next shows, and is what getUserWindowSize() and getWindowGeometry() read. Refused where
    // runLua() is, and for a name that is not a user window's.
    bool setUserWindowGeometry(const QString& name, const QRect& geometry, bool floating);
    // The dock's close button: hides the user window, as hideWindow() does. Refused as setUserWindowGeometry() is.
    bool closeUserWindow(const QString& name);
    // Brings the MXP frame page forward in the tab header it is a page of, as the player's click on its tab in the GUI
    // does: it comes to the front, and the page that was in front no longer shows (its console stays shown if a script
    // moved it out), nor do the frames opened in it. scriptWindowsChanged names the header's frame and the pages, and
    // frames in them, whose shown changes; that raises no event in the GUI, so none here. False for a name that is no page
    // of a header, for a header whose frameTabs is not shown, whichever page is asked for, for a header that has no
    // frameTabs, its frame's own console being moved out or deleted, and where runLua() is refused; else true, changing
    // nothing for the page already in front.
    bool selectFrameTab(const QString& page);
    // What the app's mouse did over one of the windows, for pointer(); mapPointer() takes a MapPointerEvent
    struct WindowPointerEvent
    {
        enum class Type { press, release, doubleClick, move, enter, leave, wheel };
        Type type = Type::move;
        // In the window's pixels, from its top left corner
        QPointF position;
        // The button that changed, for a press, release or double-click
        Qt::MouseButton button = Qt::NoButton;
        // Those held after it, which for a press or double-click include its own button, given or not
        Qt::MouseButtons buttons;
        Qt::KeyboardModifiers modifiers;
        // A wheel's turn in eighths of a degree, as QWheelEvent::angleDelta() gives it
        QPoint angleDelta;
    };
    // Runs what the GUI's mouse would there: a label's callback for the event, with the event table the GUI gives
    // it, the pointer passing through a click-through label to what is under it in the same parent. A press or
    // release that a label has no callback for, or that lands on a mini console, goes on to the console or user
    // window it is in, as Qt passes it up the widgets, and raises sysWindowMousePressEvent or
    // sysWindowMouseReleaseEvent there, but for a right-button release that opens a console's menu. "main", or no
    // name, is the main console, in the pixels of the main window's area. A wheel scrolls the console it turns
    // over. The pointer is over one label at a time: an event at another is that one's enter, and the last one's
    // leave, first. As Qt's implicit grab, the window that took a press of a button with no other held, under any
    // click-through label it was passed through, has every move with a button held, and the release, wherever they
    // are, until a release leaves no button held, a move has none or such a press comes, and none of them if a label
    // hid, moved or went meanwhile, or another window went; a label keeps them as the window it is in hides or
    // moves, and a mini console, user window or scroll box as it hides or moves itself. An enter or leave meanwhile
    // runs nothing, and a wheel enters nothing. A callback's
    // Lua error goes to the error console, as the GUI's does, and is not this call's failure. Refused where runLua()
    // is, for a name no window has, for another window than the one a held button is on or the click-through label
    // the press went through, and, but for a leave or what that grab takes, for a window that is not shown or a
    // point outside it. On the "mapper" window a press, double-click or wheel is mapPointer()'s at that point, as the
    // GUI's map fills its window from the top left, and what the GUI's map ignores is taken and does nothing: a
    // double-click with any button but the left alone held, less than half a notch of the wheel, a wheel turn on a
    // map showing no area. It is false with no map open, before the map is drawn, while the map was last drawn at
    // another size than its window has, and for a move with the left or middle button held or, while the map is
    // edited, any button, as the map's drags are the GUI's; the button of a press it refused is still held. Any
    // other move, a release, an enter and a leave do nothing there.
    bool pointer(const QString& window, const WindowPointerEvent& event);

    // With Options::supplyTransport, what the app's connection to the game reports: that it was made, each chunk the
    // game sent, in order, and that it ended or could not be made, with why if known. Each names the connection
    // transportDialRequested gave, and is dropped unless that is the profile's current one: a report about a
    // connection the profile has since closed or dialled again in place of does nothing, however late it comes, nor
    // does one about an earlier profile's, as no two dials in a process are given the same id.
    // Callable from anywhere, a handler included, as the profile takes them up from the event loop.
    void transportConnected(quint64 connection);
    void transportReceived(quint64 connection, const QByteArray& data);
    void transportClosed(quint64 connection, const QString& reason = QString());

    // sysExitEvent and, if asked, a save for every profile that loaded, then the pool goes. Meanwhile no profile
    // opens, and none dials the game or logs in, a live connection staying for the exit handlers. While another
    // session shares the pool, only this session's profile closes, as its tab's close button would, and the
    // other sessions' profiles and those scripts opened run on, until the last session's shutdown() closes them
    // as above; a deleted session's profile closes unsaved even then.
    // Refused while a profile of the pool loads, reconnects or runs a script, nested event loop or map
    // operation, and during another shutdown() of this session. It may run the event loop; a session the
    // frontend deletes there returns at once, false if the save asked for was not yet made.
    bool shutdown(bool save);
    // shutdown() without waiting: sysExitEvent runs in this call, and shutdownFinished() follows from the event
    // loop once the saves are written and the pool, or the profile it closed alone, has gone. A session deleted
    // meanwhile tells nothing.
    void shutdownAsync(bool save);
    // The save shutdown(true) makes, with the profiles left running: every profile of the pool that loaded, every
    // session's and ones scripts opened, but not a deleted session's, writes its save, synced modules, map and
    // profile.ini, and the window layout is written, with no sysExitEvent, so a frontend the system may stop without warning, such as a phone app sent to the
    // background, loses nothing. It returns once they are on disk, running the event loop as it waits, and refuses
    // as shutdown() does, though not for a reconnect. A profile whose save could not be loaded is left as it is,
    // keeping its last good save and map. False if a profile was not saved, a close a script began meanwhile
    // included, or the layout was not, errorString() saying which; a session the frontend deletes in the event
    // loop returns at once, false. Every profile of the pool is written, so one asked for while another session
    // of the pool saves waits for that save and then writes them again, as that one may have written a profile
    // before a change made since.
    bool save();
    // save() without waiting: saveFinished() follows from the event loop once the profiles are written. Failed
    // while another save asked for has not answered.
    void saveAsync();
    // The profiles of the pool, the session's own, another session's or ones scripts opened, that a close from a
    // script or shutdown() could not save since this session's start(), in the order it failed to
    QStringList unsavedProfiles() const { return mUnsavedProfiles; }
    bool saveFailed() const { return !mUnsavedProfiles.isEmpty(); }

signals:
    // What the async calls answer; error is errorString() as the call ended, empty when it succeeded
    void startFinished(THeadlessSession::StartResult result, const QString& error);
    void packageInstallFinished(const QString& path, THeadlessSession::PackageResult result, const QString& error);
    void shutdownFinished(bool succeeded, const QString& error);
    void saveFinished(bool succeeded, const QString& error);
    // What Mudlet wrote into Options::configDir is complete: one for an event loop turn's writes, a save or a shutdown;
    // a shutdown's comes before shutdown() returns or shutdownFinished. See "Keeping the profiles" in docs/headless.md
    void configSaved();
    void profileLoaded(const QString& profile);
    // A line committed to the main console as the game's (what the game sends, feedTriggers(), Mudlet's own
    // OSC 8 examples), before triggers run on it; not what echo(), print() and Mudlet's messages add. A
    // handler must not run the event loop, as a modal dialog does: the profile's own timers may commit
    // another line or close the profile there, in the middle of this line's commit. runs covers text from its
    // start to its end, in order, with no empty run, and is empty for an empty line; a handler that takes
    // fewer arguments may be connected. arrivalMSecs is when the line arrived, in ms since
    // the epoch as debugText's is, the time the GUI's timestamps show; -1 where it has none. markdown is the line's
    // Markdown block, whose offsets count in text.
    void outputLine(const QString& profile, const QString& text, bool isPrompt, const QList<THeadlessSession::TextRun>& runs, qint64 arrivalMSecs, const THeadlessSession::MarkdownBlock& markdown);
    // What the GUI shows only on the profile's own screen, in pieces that need not end a line: text
    // written to the main console that the game did not send (echo(), print(), commands, Mudlet's
    // messages), and the error console. While lineShown is connected, it leaves out what that sends, as
    // docs/headless.md tells. Sent as written, so a handler may neither call the session nor run the event loop.
    void localText(const QString& profile, const QString& text);
    // Each piece of localText again, after it, with the colours, styles and links it was written in: runs as
    // outputLine's are, a line feed in the text being in the run of what it was written with. An app connects one
    // of the two. A link in text another console's buffer was copied from (appendBuffer(), an MXP frame's text
    // sent on) is not named. continuesLine is for a piece the console draws on the end of the line last sent
    // whole, by outputLine or lineShown, and not below it: a command typed at a prompt, or what a trigger
    // echoes onto its line while lineShown is not connected.
    void localTextStyled(const QString& profile, const QString& text, const QList<THeadlessSession::TextRun>& runs, bool continuesLine);
    // With the colours the editor's error console prints the piece in; a handler that takes only the first two
    // arguments may be connected
    void errorConsoleText(const QString& profile, const QString& text, const QColor& foreground, const QColor& background);
    // Each Lua error, printError() and debugc() the error console prints, whole, after its errorConsoleText pieces,
    // for a frontend that lists them with the item that raised each; the mapper's own "[MAP ERROR:]" lines, a label's
    // link note and the session's own warnings come only as errorConsoleText. Sent as written, as errorConsoleText is.
    void errorConsoleEntry(const QString& profile, const THeadlessSession::ErrorConsoleEntry& entry);
    // A line of outputLine's as the main console shows it once its triggers have run: with what they replaced,
    // recoloured or wrote into it, which may hold line feeds, and not at all if they deleted it. Lines a trigger
    // feeds follow the line it ran on, as they are shown, and so does what it wrote anywhere else (an echo()
    // after clearWindow() or a feedTriggers(), a send()'s command echo), as lines of their own.
    // Sent whole, before the console wraps it or after a trigger's wrapLine() split it, and not again for a later
    // change to it. Sent mid-write, as outputLine is, with the same arguments; a line a trigger wrote has the time
    // of the console line it went into, which is when it was written for a line of its own. continuesLine is for
    // text the console draws on the end of the line sent before it, not as a line below: an echo() after
    // deleteLine(). lineIds has an id for each line of text, as its line feeds part it, which linesUpdated names
    // the line by, and 0 for one it does not follow. markdown is the line's Markdown block, as outputLine's is, but as
    // the triggers left it: a table line they wrote into, or one written into where the console drew in front of the
    // text, has none, and so does a line a script wrote. A handler that takes fewer arguments may be connected.
    void lineShown(const QString& profile,
                   const QString& text,
                   bool isPrompt,
                   const QList<THeadlessSession::TextRun>& runs,
                   qint64 arrivalMSecs,
                   bool continuesLine,
                   const QList<qint64>& lineIds,
                   const THeadlessSession::MarkdownBlock& markdown);
    // Lines lineShown sent while this was connected that a script has since changed where they stand (replace(),
    // setFgColor(), setLink(), insertText() on a line it moved the cursor to) or deleted, each named by its lineIds entry,
    // with its Markdown block as lineShown would send it now: those deleted first, then the others in the order they
    // stand. From the event loop, once for all a turn changed; not for the line lineShown is still to send, for a line
    // trimmed off the top as the console outgrows its limit, after mainConsoleCleared for the lines before it, nor for
    // those before a line that came while this was not connected. A line a script's wrapLine() or insertText() of a line
    // feed split keeps only the first of its parts, and the change of a link's state, which linksChanged tells of, is not
    // one.
    void linesUpdated(const QString& profile, const QList<THeadlessSession::LineUpdate>& updates);
    // A script emptied the main console, as clearWindow() does; lines from before it that lineShown has yet to
    // send are dropped. Sent mid-write, as outputLine is, so a handler may neither call the session nor run the
    // event loop.
    void mainConsoleCleared(const QString& profile);
    // The game changed the mark of a Markdown message, named as its lines' blocks name it by message (not id, which a
    // later message can take); mark is as MarkdownBlock::mark has it. Sent for a message whose lines the console no
    // longer holds too, not once its id is reused, 256 newer ids push it out, or the connection is renewed. Sent
    // mid-write, as outputLine is.
    void markdownMarkChanged(const QString& profile, quint32 message, const QString& mark);
    // The profile started or stopped logging the game's text to a file, where the GUI's logging button changes:
    // from a script's startLogging(), or as it loads with logging left on. fileName is the log being written,
    // empty once it stops. Also false, with logging still off, when a start fails (the reason is printed, as
    // localText), and once the profile closes, or shutdown() or a later start() lets it go, while it logs, though
    // not for the session being deleted. From the event loop.
    void loggingChanged(const QString& profile, bool logging, const QString& fileName);
    // The main console's font changed, by whatever changed it: a script's setFont() or setFontSize(), the load of
    // the profile's save, the bundled default standing in for a family that is missing, or a package bringing that
    // family or taking it away. The font the GUI would now draw it in, whose character cell setScreenSize() counts
    // in. From the event loop, with the font as it is then, and only when that differs from the one last sent or
    // the one consoleFont() gave at profileLoaded, so what the load did never follows it.
    void consoleFontChanged(const QString& profile, const QFont& font);
    // What the Central Debug Console prints, from any profile, marked with the profile's tag while more than one
    // is open, while setDebugConsoleShown() has it shown. Text to append as given, as the console does: a line ends
    // at its own newline and may come in pieces of different colours, as "ERROR:" and then why. arrivalMSecs is
    // when it was written, in milliseconds since the epoch, so earlier than now for what was kept from before the
    // console was shown. Sent as written, so a handler may neither call the session nor run the event loop.
    void debugText(const QString& text, const QColor& foreground, const QColor& background, qint64 arrivalMSecs);
    // consoleWrap() changed, from a script's setWindowWrap(), setWindowWrapIndent() or setWindowWrapHangingIndent()
    // on the main console. From the event loop, with the wrap as it is then, and only when that differs from the
    // one last sent or the one consoleWrap() gave at profileLoaded.
    void consoleWrapChanged(const QString& profile, int wrapAt, int indent, int hangingIndent);
    // consoleForeground() or consoleBackground() changed, from a script's setBackgroundColor() on the main console,
    // or a package or save loaded into the profile with colours of its own. From the event loop, as
    // consoleWrapChanged, with both colours as they are then.
    void consoleColorsChanged(const QString& profile, const QColor& foreground, const QColor& background);
    // The lag the GUI's latency box shows, paced as it is to once every 16ms, and only when the box's text, to the
    // millisecond, would change: the network's round trip, from the operating system's figure for the connection, or where
    // there is none - through a proxy or an app's transport - from a command sent to the game's reply while the
    // game's prompts end with GA or EOR, otherwise none, where the box shows "<no GA>"; and how long the game's last text
    // took to process, its triggers included. From the event loop.
    void latencyChanged(const QString& profile, std::optional<double> networkSeconds, double processingSeconds);
    // The profile began connecting to the game, as it starts or reconnects, where the GUI marks its tab as
    // connecting; connected or disconnected follows, or the profile closes. From the event loop
    void connecting(const QString& profile);
    // What link() gives for these main console links may have changed, gathered from one pass of the event loop:
    // a click or followLink() leaving one visited, chosen or deselected in its group, a spoiler revealed, the game's
    // OSC 8 visibility settings concealing or revealing one, an MXP <EXPIRE>, a line holding it deleted, as by
    // deleteLine(), clearWindow() or a whole-line concealment, or the console letting go of one no line holds any
    // more after trims; link() gives nullopt once no line holds it.
    // Each id once, in the order they changed. Hover is not sent, the pointer being the app's own. From the event loop.
    // Only the main console's: a link of a mini console or user window changing names the window in windowTextChanged.
    void linksChanged(const QString& profile, const QList<int>& links);
    // timeStampsShown() changed, by setTimeStampsShown() or a script's enableTimeStamps() or disableTimeStamps() on
    // the main console. From the event loop, with the state as it is then, and only when that differs from the
    // one last sent or the one timeStampsShown() gave at profileLoaded.
    void timeStampsShownChanged(const QString& profile, bool shown);
    // What the GUI shows outside the profile's screen: a script's showNotification(), which answers true only
    // when this signal is connected and not blocked, with no milliseconds for the system's own time; and a
    // script's alert() or the game's bell, asking for the player's attention for that long, 0 until they come
    // back to the app; and, with 0, game text that arrives while setWindowMinimized() has the app minimized and the
    // profile asks for a notification when new data arrives while minimized, once each time it is minimized, as the
    // GUI's flash lasts until the player comes back.
    // Sent as asked, but for that last one, which comes from the event loop; for all of them a handler may neither
    // call the session nor run the event loop.
    void notificationRequested(const QString& profile, const QString& title, const QString& text, std::optional<int> milliseconds);
    void attentionRequested(const QString& profile, int milliseconds);
    // What a script's announce(), or Mudlet on its behalf, asks screen readers to say, as plain text; assertive
    // for the "importantall" and "importantmostrecent" styles, as the GUI makes them, polite otherwise. Sent
    // as asked, so a handler may neither call the session nor run the event loop.
    void announcementRequested(const QString& profile, const QString& text, bool assertive);
    // The game hides what the player types, as for a password, or has stopped, where the GUI opens and closes its
    // hidden-input box, for an app to mask its own input line meanwhile. A disconnect ends it too, as does the
    // profile closing or being let go by shutdown() or a later start(), though not the session being deleted.
    // Never while the profile's "Show passwords as you type them" setting is on, as the GUI then opens no box.
    // Sent as the game's data is read, so a handler may neither call the session nor run the event loop.
    void hiddenInputWanted(const QString& profile, bool wanted);
    // The game offers a secure port while the connection is not encrypted, worded as the GUI asks, the port
    // in informativeText, for answerSecureConnectionOffer(). From the event loop, so a handler may answer at
    // once. It lapses when its connection ends; until then, or an answer, the profile offers nothing more.
    void secureConnectionOffered(const QString& profile, const QString& text, const QString& informativeText);
    // A game's GUI package downloading, as the GUI's progress dialog shows it: its title, then bytes got of
    // total, total -1 while unknown, then the end, whether it arrived, failed or was cancelled, or its profile was
    // let go, as for the map's progress below. From the event loop, so a handler may cancel it at once.
    void packageDownloadStarted(const QString& profile, const QString& title);
    void packageDownloadProgress(const QString& profile, qint64 got, qint64 total);
    void packageDownloadFinished(const QString& profile);
    // A map export, import or download, as the GUI's progress dialog shows it: its title, its first label and the
    // rooms it goes through, 0 until known; then its label, rooms done and rooms to go through as they change; then
    // the end, whether it was done, failed or aborted. From the event loop, or, for an export or import, at its
    // progress steps, where only this session's own signals are delivered, so the start and changes can come while
    // the script, or the start() loading a JSON map, still runs; the end comes once that has returned. A download,
    // which only an app can begin, through host(), runs on after its script. One still open when its profile
    // closes, or when shutdown() or a later start() lets the profile go, is ended there; a session being deleted
    // sends no end.
    void mapProgressStarted(const QString& profile, const QString& title, const QString& label, int maximum);
    void mapProgressChanged(const QString& profile, const QString& label, int value, int maximum);
    void mapProgressFinished(const QString& profile);
    // The map operation can no longer be aborted, as the GUI's dialog then drops its Abort: at once for an XML
    // import, and for an export writing its file or a download that has arrived
    void mapProgressCancelDisabled(const QString& profile);
    // offeredMapUrl() changed, as the game offered a map; from the event loop
    void offeredMapChanged(const QString& profile);
    // A map download, whichever began it, ended: loaded, its rooms now the profile's map, or not, with error being
    // the message the console was given, which can be empty and names no more of the map's URL than its scheme and
    // host. From the event loop, after its mapProgressFinished where its progress had started, so long as shutdown()
    // or a later start() has not let the profile go.
    void mapDownloadFinished(const QString& profile, bool loaded, const QString& error);
    // The map opened with no mapping script installed, where the GUI suggests one: the first time it opens
    // once the profile has loaded, as the GUI asks. The profile marks it asked then, whether or not anything
    // listens, and a save keeps that, so it never comes again for that profile. From the event loop, even once
    // shutdown() or a later start() has let the profile go, so long as the session is not deleted before then.
    void mappingScriptMissing(const QString& profile);
    // The 2D map would be drawn again where the GUI asks its mapper to repaint: the player moved or a script centred
    // the map, the map loaded or changed, or its zoom, colours, settings or info box did, and as a script opens the
    // map, shows it again or replaces it with an embedded mapper. While a map is open, and once a turn of the event
    // loop however many were asked for; from the event loop, so a handler may call renderMap().
    void mapRepaintRequested(const QString& profile);
    // setMapViewOnly() switched the map between viewing and editing; from inside that call, once the scripts'
    // handlers of mapModeChangeEvent have run, and not if one of them closed the profile
    void mapViewOnlyChanged(const QString& profile, bool viewOnly);
    // A replay of this profile, as the GUI's replay toolbar follows it: its start, from a script's loadReplay() or
    // through host(), at 1 times its speed, as every replay starts; each change of its speed, from 1 to 1024 times,
    // which may repeat the speed where a change is clamped; and its end, however it ends, the end of the file included,
    // which a script's replay otherwise ends with nothing said, and one cut short as its file changes or becomes
    // unreadable while it plays, with the reason only in localText. A corrupt file, which loadReplay() reads through
    // before it plays anything, sends neither, and an empty one, which loadReplay() accepts, sends its start and then
    // its end. From the event loop, so the start can arrive after the script that began it has returned. One replay
    // plays at a time over every profile, and only this profile's are sent. One still playing when its profile closes,
    // or when shutdown() or a later start() lets the profile go, is ended there, as for the map's progress.
    void replayStarted(const QString& profile);
    void replaySpeedChanged(const QString& profile, int speed);
    void replayFinished(const QString& profile);
    // The whole of the main command line once a script's printCmdLine(), appendCmdLine(), clearCmdLine() or
    // sendCmdLine() sets it, or submit() empties it, for the app's input line to show. What a script sets while
    // hidden input is wanted is lost, as the GUI writes it into its hidden-input box instead. Sent as it is set, so
    // a handler may neither call the session nor run the event loop.
    void commandLineTextRequested(const QString& profile, const QString& text);
    // A script's printCmdLine(), appendCmdLine() or clearCmdLine() set what windowCommandLineText() gives for
    // these command lines, or submitWindowCommandLine() emptied them: sent for a write that left Mudlet's copy as
    // it was too, as the app's line may hold what it has yet to pass on. From the event loop, sorted, each name
    // once however often it was set in a turn, and only those still there.
    void windowCommandLineTextChanged(const QString& profile, const QStringList& commandLines);
    // What the player typed ahead of the game's request to hide input has left Mudlet's copy of the line, as the
    // GUI's hidden-input box takes it from its command line: the app moves its input line's text into its hidden
    // input and empties the line. Just before hiddenInputWanted turns on; a handler may neither call the session
    // nor run the event loop.
    void typedLineMoveRequested(const QString& profile);
    // Either kind of sound was muted or unmuted, by the session or by a script's setConfig() in any of its profiles,
    // for the app's mute buttons to show; sent for a call that left it as it was too, as the GUI's buttons hear it.
    // Not for a profile, as muting is for all of them, but no longer sent once the session's own profile has closed.
    // From the event loop.
    void soundsMutedChanged(THeadlessSession::SoundSource source, bool muted);
    // The session's profile set a sound, music or video going, from a script or from the game, each time it does, as
    // the GUI raises sysMediaStarted, so an app can show its mute button once there is something to mute. Not for
    // a preload, which plays nothing, nor a paused one resumed, which was told as it began. From the event loop.
    void soundStarted(THeadlessSession::SoundSource source);
    // A command of the profile was added, removed or changed in what addonCommands() gives, by a script, a click, a
    // package's removal or the profile's reset, for the app to read them again. One for all the changes made before the event
    // loop runs, from the event loop.
    void addonCommandsChanged(const QString& profile);
    // What buttonBars() gives changed, by a script, a package or the profile's reset, for the app to read the bars
    // again. One for all the changes made before the event loop runs, from the event loop.
    void buttonsChanged(const QString& profile);
    // What packageMobile() or profileLookPackages() gives may differ: a package or module installed, removed or given
    // other details, or a profile look set by other code than before. One for all the changes made before the event
    // loop runs, from the event loop. scriptWindowsChanged tells of the windows whose mobile it changed.
    void packageUiChanged(const QString& profile);
    // A package was installed or removed, by the session, a script or the profile's own default packages, for the app
    // to read installedPackages() again. One for all the changes made before the event loop runs, from the event loop.
    void packagesChanged(const QString& profile);

    // What keyBindings() gives differs from what it gave as profileLoaded was sent, or at the last of these: a
    // binding added, removed, edited or switched on or off, by a script, a package, the editor or the emergency
    // stop, hidden input wanted or no longer, or the caret-mode key changed. From the event loop, which checks
    // each time it is about to wait.
    void keyBindingsChanged(const QString& profile);
    // With Options::supplyTransport, the profile wants a connection to host:port, as it starts, reconnects or a script
    // connects: answer with transportConnected(), or transportClosed() if it cannot be made, passing connection, its
    // id. tlsRequested is the profile's secure connection setting, for the app to honour as it can; the profile calls
    // the connection open either way. Sent mid-write, as outputLine is, so a handler may call none of the session but
    // the transport...() calls
    void transportDialRequested(const QString& profile, quint64 connection, const QString& host, int port, bool tlsRequested);
    // Bytes for the game on the connection last dialled, telnet negotiation and all, to be sent in order. Sent
    // mid-write, as transportDialRequested
    void transportWriteRequested(const QString& profile, const QByteArray& data);
    // End the connection last dialled, or its dial: the profile has reported the end itself, so no transportClosed()
    // is due, and one that comes is dropped. Sent mid-write, as transportDialRequested; not sent once the session has
    // been deleted
    void transportCloseRequested(const QString& profile);
    // The connection was made; from the event loop
    void connected(const QString& profile);
    // The connection ended, or could not be made, or was called off while connecting; from the event loop
    void disconnected(const QString& profile);
    // The session's profile closed; any other profile its scripts opened runs on until the last session's
    // shutdown(). Not sent once shutdown() has been called, even for a close a script made before it
    void quitRequested();
    // mainConsoleGrid() or mainConsoleTextRect() changed, from a border a script or MXP set, a font change,
    // setMainWindowSize() or setScreenSize(). From the event loop, with both as they are then, and only when they
    // differ from what was last sent or what they gave at profileLoaded, so a turn that changes them more than once
    // sends them once.
    void mainConsoleAreaChanged(const QString& profile, const QSize& grid, const QRect& textRect);
    // adaptiveLayout() changed. From the event loop, and only when it differs from what it was at profileLoaded or
    // the last of these.
    void adaptiveLayoutChanged(const QString& profile, bool adaptive);
    // mainBorderColor() changed, by setBorderColor(). From the event loop, with it as it is then, and only when it
    // differs from what was last sent or what it gave at profileLoaded.
    void mainBorderColorChanged(const QString& profile, const QColor& color);
    // What scriptWindows() gives for these names differs from what it gave at profileLoaded or the last of these:
    // a window made, deleted (and so gone from it), moved, resized, shown, hidden, put in another window, raised,
    // lowered or given another background, font or command line sheet, a console scrolled, by a script, pointer()'s
    // wheel, a clear or a trim of its oldest rows, or whose grid, scroll bar or timestamps changed, a label whose
    // labelContent() differs, a text box whose textBoxContent() does, by a script, and those whose place among their
    // parent's windows moved with it.
    // From the event loop, sorted, once however many calls in a turn changed them, and not for calls that changed
    // nothing.
    void scriptWindowsChanged(const QString& profile, const QStringList& names);
    // What windowLines() gives for these mini consoles, user windows and MXP frames may differ: text written,
    // edited, recoloured, deleted or cleared, a link of theirs changed, or the console new, as one made again under
    // the name of one deleted in the same turn is. Never the main console, which outputLine, lineShown
    // and mainConsoleCleared tell of. From the event loop, sorted, once however many writes a turn made, and after
    // the scriptWindowsChanged of a window made in that turn. A handler may call the session.
    void windowTextChanged(const QString& profile, const QStringList& windows);
    // A script's setMainWindowSize() asked for the main window to be this size, for an app that can resize its
    // window to do so. The profile has taken it as setMainWindowSize() would have, so mainConsoleAreaChanged
    // follows if that changed the grid or where the text goes. From the event loop. Its handler may call the
    // session. The app answers by giving the size its window has once it has resized, or would not, from the
    // handler or later: the next size it gives is the session's answer, so a script asking for the same size again
    // changes nothing till the app gives one with nothing asked for, or a script asks for another. A size given from
    // the handler of a request a newer one has replaced is not laid out, and with nothing connected, nothing is
    // waited for.
    void mainWindowResizeRequested(const QString& profile, const QSize& pixels);

private:
    ErrorConsoleEntry errorConsoleEntryOf(const QString& object, const QString& function, const QString& event, const QString& message, bool debug) const;
    void tellLater(std::function<void()> tell);
    void noteConfigWritten();
    void tellConfigSaved();
    void beginStart(const Options&, std::function<void(StartResult)> done);
    std::optional<StartResult> prepareStart(Options&, std::optional<bool>& tls, bool& stalePasswords);
    StartResult finishStart(const Options&, std::optional<bool> tls, const QString& password, const QString& proxyPassword);
    bool profileOpenAlready();
    void beginInstallPackage(const QString& path, std::function<void(PackageResult)> done);
    void finishInstallPackage(const QString& path, std::function<void(PackageResult)> done);
    // saved is set once the closes that save have begun, for a session deleted after that
    void beginShutdown(bool save, const std::shared_ptr<bool>& saved, std::function<void(bool)> done);
    void shutdownOnceResetsEnd(bool save, const std::shared_ptr<bool>& saved, std::function<void(bool)> done);
    void shutdownOnceReleased(const std::shared_ptr<bool>& saved, std::function<void(bool)> done);
    void shutdownOwnProfile(bool save, const std::shared_ptr<bool>& saved, std::function<void(bool)> done);
    void shutdownOnceOwnProfileGone(bool save, const std::shared_ptr<bool>& saved, std::function<void(bool)> done);
    void closeWholePool(bool save, const std::shared_ptr<bool>& saved, std::function<void(bool)> done);
    // False if a handler of configSaved deleted the session
    bool letGoOfPool();
    // This session and every other that holds the same pool
    QList<THeadlessSession*> sessionsSharingPool();
    // Counted by session, as a profile's deletion under way holds the pool too
    bool poolShared();
    // askedAfter: smSavesBegun when the save was first asked for, for one asked again
    void beginSave(std::function<void(bool)> done, std::optional<unsigned int> askedAfter = std::nullopt);
    void saveEach(QList<QPointer<Host>> profiles, qsizetype closesUnsavedBefore, QStringList unsaved, std::function<void(bool)> done);
    bool storeConnectionDetails(const Options&, std::optional<bool> tls);
    bool storeConnectionDetail(const QString& item, const QString& value);
    void detachFromHost();
    void connectInputRelays(unsigned int run);
    void connectCommandRelays(unsigned int run);
    void disconnectCommandRelays();
    // The profile's command whose shortcut the GUI's menu runs on the key; 0 for none
    int addonCommandOnKey(const QKeyEvent& event) const;
    void withdrawSecureConnectionOffer();
    void startMapProgress(const QString& title, const QString& label, int maximum);
    bool finishOpenProgress();
    // Told as they happen and sent from the event loop in that order, or by finishOpenProgress() if it comes
    // first; MudletReplay forgets its host before it says it is over, so whose replay it was is known only then
    enum class ReplaySignal { started, speedChanged, finished };
    void queueReplaySignal(ReplaySignal, int speed = 0);
    bool sendReplaySignals();
    void lineCommitted(int lineIndex);
    // text is null when the app did not give it
    KeyResult offerKey(Qt::Key, Qt::KeyboardModifiers, const QString* text);
    void triggerPassEnded(int lineIndex, int lastSegment);
    bool lineShownWanted() const;
    bool lineShownTaken() const;
    struct ShownLine;
    ShownLine wholeLine(const TBuffer& buffer, int first, int last) const;
    QList<ShownLine> takeTriggerWrites(bool taken);
    // False if a handler deleted the session
    bool sendShownLines(const QList<ShownLine>& lines);
    qint64 shownLineId(const TBuffer& buffer, int line) const;
    bool lineIdHeld(qint64 lineId) const;
    bool lineIdsFollowed() const;
    void keepLineIdsWhileFollowed();
    void noteLinesEdited(int firstLine, int lastLine);
    void noteLinesRemoved(int firstLine, int lastLine, bool trimmed);
    void queueLineUpdates();
    void sendLineUpdates();
    void closeDebugConsole();
    // The relays of how the main console is drawn, in THeadlessSessionOutput.cpp
    void connectOutputRelays(Host*, unsigned int run);
    void noteOutputStateAtLoad();
    void sendLatency();
    // The relays of the main window's area, in THeadlessSessionArea.cpp
    void connectAreaRelays(Host*, unsigned int run);
    void noteAreaAtLoad();
    void connectLinkRelays(Host*, unsigned int run);
    void sendLinksChanged(unsigned int run);
    void connectWindowRelays(Host*, unsigned int run);
    void connectPackageRelays(Host*, unsigned int run);
    void noteWindowsAtLoad();
    void noteKeyBindingsAtLoad();
    void checkKeyBindings();
    struct WindowsTold;
    WindowsTold windowsNow() const;
    // pWindow is null for the main console; pressedOnText is the grab's, where one has the event. False where the
    // map refuses it.
    bool pointWindow(const QList<ScriptWindow>& windows, const ScriptWindow* pWindow, const WindowPointerEvent& event, std::optional<bool> pressedOnText = std::nullopt);
    // Whether that point of a window, null for the main console, is a console's text, which has its own menu
    bool onConsoleText(const ScriptWindow* pWindow, const QPointF& position) const;
    bool pointLabel(const QList<ScriptWindow>& windows, const ScriptWindow& label, const WindowPointerEvent& event);
    // The window a click-through label passes an event at that point to, null for the main console, and the point
    // in it
    std::pair<const ScriptWindow*, QPointF> passedThrough(const QList<ScriptWindow>& windows, const ScriptWindow& label, const QPointF& position) const;
    // A press or release at that point in a container's area, raised on the console it is in
    void pointConsole(const QList<ScriptWindow>& windows, const QString& container, const QPointF& position, const WindowPointerEvent& event);
    // Whether a right-button release on a label with no click or release callback opens the menu of a console's
    // text under it, as TLabel::forwardRightClickToConsole() does, which takes the release
    bool opensConsoleMenu(const QList<ScriptWindow>& windows, const ScriptWindow& label, const QPointF& position) const;
    void scrollConsole(const QString& name, const WindowPointerEvent& event);
    // Which label of the name the null view has, as its record tells one made again under a name apart
    std::optional<qint64> labelMade(const QString& name) const;
    // Whether the window that took the press still has the grab, which Qt drops as a label hides or moves, or as the
    // window goes
    bool grabHolds(const QList<ScriptWindow>& windows) const;
    // The window that has the grab, null for the main console or one gone
    const ScriptWindow* grabbedWindow(const QList<ScriptWindow>& windows) const;
    // The null view's count of the window's last making, or for a label its hiding or move into another window
    std::optional<qint64> deactivated(const ScriptWindow& window) const;
    // Forgets a hovered label deleted or made again, and leaves one that hid, as Qt does under the pointer, which
    // runs Lua and is what it returns
    bool dropHiddenHover(const QList<ScriptWindow>& windows);
    // Runs the leave of the label the pointer is over, if any, and forgets it; may run Lua
    void leaveHoveredLabel();
    // duringLoad takes a call while a profile loads, which only one that cannot reach the pool may do
    bool refused(bool duringLoad = false);
    bool usable(bool duringLoad = false);
    // usable() for loadMapFile() and saveMapFile(), which also refuse a path that is not absolute and a map download,
    // import or export under way: the file's name, for their errors, or none, with mErrorString saying why
    std::optional<QString> mapFileUsable(const QString& fileName);
    // Lua's own message, out of what the GUI's error console shows of it
    static QString luaErrorOf(const QString& consoleText);
    static QList<TextRun> textRuns(const QString& text, const TLineFormat& format, const QColor& consoleForeground, const QColor& consoleBackground);
    static MarkdownBlock markdownBlock(const TBuffer& buffer, int line);
    static qint64 arrivalTime(const TBuffer& buffer, int line);
    // The console windowLines() reads for the name, null for one it refuses
    TConsoleModel* windowTextModel(const QString& window) const;
    // False, with errorString() saying why, while the GUI's hidden-input box would not be open
    bool inputHidden(bool sending);
    void noteAlreadyInstalled(const QString& path, const QString& name);
    void relayMapRepaints(Host*, unsigned int run);
    // What mapPointer() does once it is usable, with the buttons held after the event; pointer() gives the size of
    // the mapper's window, which the map must have been drawn at, having moved getMousePosition() itself, and what
    // T2DMap ignores there is taken
    bool pointMap(const MapPointerEvent& event, Qt::MouseButtons buttons, const std::optional<QSize>& windowSize);
    // pointer() on the mapper's window
    bool pointMapper(const ScriptWindow& mapper, const WindowPointerEvent& event);
    void noteMapPointer(const QPointF& position);
    // What pointMap() does on a map view; scriptMap for the script's, whose getMousePosition() it moves
    bool pointView(TNullMapView& view, const MapPointerEvent& event, Qt::MouseButtons buttons, const std::optional<QSize>& windowSize, bool scriptMap);
    // The app's map, made for the open profile if there is none; null with no profile open
    TNullMapView* appMap();
    // The script's or the app's map that has been drawn, as the pointer calls take it; null, with errorString()
    // saying why, otherwise
    TNullMapView* drawnMap(MapTarget map);
    // The room an edit of the map acts on; null, with errorString() saying why, where the edits are refused for it
    TRoom* editableRoom(int roomId);
    // Whether the script item writes may run now; false, with errorString() saying why, otherwise
    bool scriptItemsWritable();

    QPointer<Host> mpHost;
    QString mProfileName;
    // The app's map, which the profile holds
    QPointer<TNullMapView> mpAppMap;
    bool mMapInfoPainted = true;
    QString mErrorString;
    // A local: link that followWindowLink() last followed without an item, which opened its menu and changed its
    // selection: its console's notifier, as one made again under the name starts with no menu open, and the issue
    // of its id, which another link takes once the store wraps
    struct MenuOpen
    {
        QPointer<const QObject> console;
        int link = 0;
        qint64 issue = 0;
    };
    MenuOpen mLinkWithMenuOpen;
    bool mShuttingDown = false;
    bool mLoadFailed = false;
    bool mRemovingStalePasswords = false;
    bool mInstallingPackage = false;
    // The run a packagesChanged is queued for, so a burst of changes sends one
    unsigned int mPackagesQueuedRun = 0;
    bool mSaving = false;
    bool mConfigSavedPending = false;
    bool mSecureConnectionOffered = false;
    // Bumped by each offer, to drop one still queued for the frontend once a later one is made
    unsigned int mSecureConnectionOffer = 0;
    // What the map's progress last said, as each of its signals carries only one part
    QString mMapProgressLabel;
    int mMapProgressValue = 0;
    int mMapProgressMaximum = 0;
    // The profile hidden input, logging, a map operation, a package download or a replay was reported started for,
    // until its end is
    std::optional<QString> mHiddenInputFor;
    std::optional<QString> mLoggingFor;
    std::optional<QString> mMapProgressFor;
    std::optional<QString> mPackageDownloadFor;
    std::optional<QString> mReplayFor;
    struct QueuedReplaySignal
    {
        ReplaySignal signal;
        QString profile;
        int speed = 0;
    };
    QList<QueuedReplaySignal> mReplaySignals;
    // What consoleFont() gave at profileLoaded, then each consoleFontChanged; none before the load ends
    std::optional<QFont> mDeliveredConsoleFont;
    bool mApplicationActive = true;
    // Counted, as a handler that changed it and changed it back leaves it as it was
    unsigned int mApplicationActiveChanges = 0;
    bool mMapOperationCancelable = false;
    // The run whose mapRepaintRequested is queued, 0 for none
    unsigned int mMapRepaintQueuedRun = 0;
    // The context of the map progress relays, so a map operation can deliver them and nothing else queued here
    QObject mMapProgressRelay;
    QStringList mUnsavedProfiles;
    // Bumped by each start() and shutdown(), to drop a queued quitRequested or other relay owed to the profile
    // before, even one a script closed before shutdown() was called
    unsigned int mRun = 0;
    // The run an addonCommandsChanged is queued for, so the changes of one turn send one; 0 for none
    unsigned int mAddonCommandsQueuedRun = 0;
    // The same for buttonsChanged
    unsigned int mButtonsQueuedRun = 0;
    // The same for packageUiChanged
    unsigned int mPackageUiQueuedRun = 0;
    // The same for linesUpdated
    unsigned int mLineUpdatesQueuedRun = 0;
    // The lineIds lineShown sent while linesUpdated was connected, of lines the main console still holds
    QSet<qint64> mSentLineIds;
    // Those of them a script changed or deleted since linesUpdated was last sent
    QSet<qint64> mEditedLineIds;
    // The run whose keyBindings() checkKeyBindings() compares, from its profileLoaded on; 0 for none
    unsigned int mKeyBindingsRun = 0;
    // What it compares first, as the event loop is about to wait each time: the combined key and modifiers of the
    // bindings that match, by their ids, then the hidden input and caret-mode key, which keyBindings()
    // depends on too; keyBindings() is worked out only when this changes.
    std::vector<int> mKeyBindingsMatched;
    // Each check's, kept so the check at every wait allocates nothing
    std::vector<int> mKeyBindingsMatchedNow;
    QList<QKeyCombination> mKeyBindingsTold;
    // Shared by every session of the process, so the pool goes with the last one to let it go
    std::shared_ptr<HostManager> mpPool;
    // A save() another session of the pool asked for while this one's ran. One asked for after this one began asks
    // again once it ends, as this one may have written a profile before a change made since; one asked for before
    // takes its answer.
    struct SaveJoiner
    {
        QPointer<THeadlessSession> session;
        std::function<void(bool)> done;
        unsigned int askedAfter = 0;
    };
    QList<SaveJoiner> mSaveJoiners;
    static void askSavesAgain(const QList<SaveJoiner>& joiners);
    // Waiting on another session's save rather than running its own
    bool mJoinedSave = false;
    // The saves the process's sessions have begun, numbering each
    inline static unsigned int smSavesBegun = 0;
    // The profiles deleted sessions left in the pool to close unsaved, which closing the whole pool waits for
    // rather than save
    QList<QPointer<Host>> mProfilesLeftUnsaved;
    inline static QList<THeadlessSession*> smSessions;
    struct ShownLine
    {
        QString text;
        bool isPrompt = false;
        QList<TextRun> runs;
        qint64 arrivalMSecs = -1;
        bool continuesLine = false;
        QList<qint64> lineIds;
        MarkdownBlock markdown;
    };
    // For each trigger pass under way, outermost first, the lines that passes nested in it have shown
    QList<QList<ShownLine>> mShownLinesOfPasses;
    // Whether lineShown was connected as the line the passes under way began with was committed
    bool mLineShownLatched = false;
    class DebugSink;
    std::unique_ptr<DebugSink> mpDebugSink;
    class Transport;
    // A child, made by the first start() that supplies the connection
    Transport* mpTransport = nullptr;
    // What consoleWrap() gave at profileLoaded, then each consoleWrapChanged; none before the load ends
    std::optional<ConsoleWrap> mDeliveredConsoleWrap;
    // The same for consoleForeground() and consoleBackground()
    std::optional<std::pair<QColor, QColor>> mDeliveredConsoleColors;
    // Paces latencyChanged, for the run it was started in
    QTimer* mpLatencyPacer = nullptr;
    unsigned int mLatencyPaceRun = 0;
    // The latency box's text as last sent
    QString mDeliveredLatency;
    // What mainConsoleGrid() and mainConsoleTextRect() gave at profileLoaded, then each mainConsoleAreaChanged
    std::optional<std::pair<QSize, QRect>> mDeliveredMainConsoleArea;
    std::optional<bool> mDeliveredAdaptiveLayout;
    std::optional<TMainWindowInfo::Device> mMainWindowDevice;
    // The same for mainBorderColor()
    std::optional<QColor> mDeliveredMainBorderColor;
    // What scriptWindows(), each label's labelContent() and each text box's textBoxContent() gave at profileLoaded,
    // then as each scriptWindowsChanged was sent, and a text box's text as setTextBoxText() set it
    struct WindowsTold
    {
        QList<ScriptWindow> windows;
        QHash<QString, LabelContent> labels;
        QHash<QString, TextBoxContent> textBoxes;
    };
    std::optional<WindowsTold> mDeliveredWindows;
    // The label pointer() last had the pointer enter, until it left, and which label of that name it was
    struct HoveredLabel
    {
        QString name;
        qint64 made = 0;
    };
    std::optional<HoveredLabel> mHoveredLabel;
    // The window that took the press while a button is held, as Qt's qt_button_down; empty and main for the main
    // console. through is the click-through label the app named for the press, if it passed the press to this one.
    struct Grab
    {
        bool main = false;
        // Whether the press landed on a console's text, whose TTextEdit then has the release
        bool text = false;
        QString name;
        ScriptWindow::Kind kind = ScriptWindow::Kind::label;
        QString through;
        std::optional<qint64> deactivated;
        // Where the window was in the main window's area at the press, which getMousePosition() follows the held
        // moves from after it goes, as it does from throughOrigin
        QPointF origin;
        // Where the click-through label was in the main window's area at the press, which the held events naming it
        // follow from after it goes
        QPointF throughOrigin;
    };
    std::optional<Grab> mGrab;
    // As TTextEdit::mMouseWheelRemainder, the part of a turn too small to scroll a line, per console, with the
    // console's notifier, as one made again under the name starts at none
    QHash<QString, std::pair<QPointer<const QObject>, int>> mWheelRemainders;
    // The size a script asked for, and Host's count of that request, while mainWindowResizeRequested's handler runs
    std::optional<std::pair<QSize, quint64>> mAnsweringMainWindowRequest;
    bool mWindowMinimized = false;
    // Counted, so that the new-data alert of one time minimized is neither sent in another nor stops its own
    unsigned int mWindowMinimizedChanges = 0;
    // The run and time minimized the new-data alert was last sent for
    std::optional<std::pair<unsigned int, unsigned int>> mNewDataAlertedFor;
    // The links changed since linksChanged was last sent, for the run they changed in
    QList<int> mChangedLinks;
    // The same, to look up: a sweep or clearWindow() removes thousands at once
    QSet<int> mChangedLinkIds;
    bool mLinksChangedPending = false;
    // What timeStampsShown() gave at profileLoaded, then each timeStampsShownChanged; none before the load ends
    std::optional<bool> mDeliveredTimeStampsShown;
};

Q_DECLARE_OPERATORS_FOR_FLAGS(THeadlessSession::TextStyles)

#endif // MUDLET_THEADLESSSESSION_H

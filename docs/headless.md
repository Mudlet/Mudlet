# Running Mudlet with no window

`mudlet-headless` runs one Mudlet profile with no window: in a terminal, under a script, or on a
server. It is built from the same `mudlet_core` library as the GUI, so a profile behaves the same in
both: its triggers, aliases, timers, packages and map are the ones the GUI would load, and it is
saved to the same files. `THeadlessSession`, the class it is built on, is what an app of its own,
such as a phone app, uses to run a profile in the same way (#9011).

## Building it

It is on by default (`USE_HEADLESS`), so any build tree that builds the GUI can build it too:

```bash
cmake --build build --target mudlet_headless_executable
```

The executable is `build/src/mudlet-headless`. The `linux-core-minimal` preset builds only it, with
what a mobile build has to leave out turned off and Qt Widgets out of reach, so that CI fails if
`mudlet_core` needs either again; see "Leaving out what a mobile build cannot use" in
`platform-builds.md`.

With `-DUSE_GUI=OFF` (or `WITH_GUI=NO` in the environment) a build tree has no desktop GUI at all:
Qt Widgets need not be installed, and neither the `edbee-lib` nor the `qt-tags-widget` submodule
needs checking out. Only `mudlet_core`, `mudlet_headless` and `mudlet-headless` are built, with no
tests, as every test binary links the GUI; `WITH_SENTRY` needs the GUI too.

It needs no display. With `QT_QPA_PLATFORM` unset it uses Qt's `offscreen` platform, and does not
pass that on to the programs a script starts. Set `QT_QPA_PLATFORM` yourself to use another one.

## Running it

```bash
# Connect with a profile made in the GUI, as its connection dialog would
mudlet-headless -p "My MUD"

# Make a profile, or update one, from the command line
mudlet-headless -p "My MUD" --host mud.example.com --port 4000 --tls --login hero --password-env MUD_PASSWORD

# Run some Lua against a profile without connecting, and exit
mudlet-headless -p "My MUD" --offline --no-stdin -e 'display(getMudletVersion())' -e 'closeMudlet()'
```

`mudlet-headless --help` lists every option. It shares the GUI's config folder and keychain
entries, so a profile it saves opens in the GUI, and the other way round; do not run both on one
profile at once, as each saves over what the other saved. `Mudlet.ini` is shared by every profile,
so its save also writes the application-wide settings below as this run has them, over a change the
GUI made meanwhile.

`--config-dir <folder>` keeps the profiles, `Mudlet.ini` and the passwords stored for them in that
folder instead, made if need be, so a run there shares no profiles, settings or passwords with the
GUI, and takes its interface language from that `Mudlet.ini`; a relative path is taken from where the
runner is started. A folder that cannot be used is a command line error.

### Input and output

- **Standard output** gets each line the game sends, and each a script feeds with `feedTriggers()`,
  as it reaches the main console and before the profile's triggers run on it. On a terminal, other
  than on Windows, it is in the colours and styles the game asked for, unless `NO_COLOR` is set or
  `TERM` is `dumb`; `--color always` or `--color never` says otherwise, and pipes and files get
  plain text by default. The profile's own colours are left to the terminal's theme, and 24-bit
  colour is used when `COLORTERM` is `truecolor` or `24bit`, else the nearest of 256.
- **Standard error** gets what the GUI shows only on the profile's own screen: `echo()`, `print()`,
  the commands sent, Mudlet's own messages, and the error console.
- **Standard input** is read one line at a time, each as if typed on the command line, so the
  profile's aliases run on it. It is read once the connection is made, so nothing goes before the
  game can take it; with `--offline`, at once. Use `--no-stdin` for a background run.

Packages given with `--package` and Lua given with `-e` run once the profile has loaded, usually
before the connection is made, so what they send the game may be lost. Send it from a
`sysConnectionEvent` handler instead.

### The terminal's size

When standard output is a terminal, the runner gives its size to the profile as the main console's
size, as the GUI gives the main window's: the game is told it if the profile has NAWS on and the
game asks, no wider than the profile's wrap width, and scripts see it as the main window's size.
A resize (`SIGWINCH`) is passed on as a resize of the main window is, with a
`sysWindowResizeEvent`. A script's `setMainWindowSize()` answers `true` but cannot resize the
terminal, so the runner then gives the terminal's size again, with another `sysWindowResizeEvent`,
and the game is told no other. A script that asks again from that event, to keep to its size, is
answered `true` and nothing changes, as in the GUI when the window manager holds the window, until
the terminal is resized or a script asks for another size. Output to a file or a pipe has no size
to give, so it starts at the default of 90 by 25 and a script's `setMainWindowSize()` sets the size,
which the game is told, as in the GUI. Every run on Windows is like that.

### Stopping it and what is saved

The profile closes, and is saved, when:

- a script calls `closeMudlet()` or `closeProfile()`;
- standard input ends, or standard output's reader goes away (as `| head` does);
- the connection ends, with `--exit-on-disconnect`;
- the runner gets `SIGINT`, `SIGTERM` or `SIGHUP`. A second `SIGINT` or `SIGTERM` ends the run at
  once, without the save.

The save is the GUI's end of session save: the profile, its synced modules, its map, `profile.ini`,
the command line histories, and the application-wide settings in `Mudlet.ini` that a profile with
no window can change, such as the media mutes and `showTabConnectionIndicators`. Settings only the
GUI has, such as its window position or toolbar, are left as the GUI last saved them. As in the
GUI, a command line history or `Mudlet.ini` that cannot be written is only reported on standard
error, and does not change the exit status; a history file that cannot be read is not written over.

`closeProfile()` saves a profile whose "Auto save on exit" setting is off too: the GUI asks the player
whether to save it, nobody can answer that here, and the answer taken is the GUI's Yes. A save, map or
`profile.ini` that cannot be written is named on standard error, and the profile is reported as one
that could not be saved.

A `closeProfile()` from a `sysLoadEvent` handler, which runs once the profile's map has loaded but
before its load has ended, closes it once the load has ended, as `closeMudlet()` does, and saves it
then, with the map it loaded and what the handler changed.

What is not saved, and is not reported as a failed save, is a profile whose save did not load, or one
closed before its map has loaded, as by a `closeProfile()` at the top level of its own script, which
closes it at once, as in the GUI: its scripts run before its map is loaded, so its last good save and
map are kept rather than written over. For an app that embeds Mudlet, nor is a profile let go by
`shutdown(false)` or by deleting the session.

A command typed on standard input goes into the main command line's history file, just as the GUI
keeps it: one entry for each line or paste, not for one typed while the game hides input (a
password prompt, which an app embedding the session hears of through `hiddenInputWanted`, below), so
the GUI's up arrow finds it next time.

### Exit status

| Status | Meaning |
| --- | --- |
| 0 | The profile closed, standard input ended, or standard output's reader went away. |
| 1 | The profile could not be opened or saved, a package or `-e` Lua failed, standard input could not be read, or a line of it, or a package or `-e` Lua without `--offline`, sent the game something while there was no connection. |
| 2 | The command line was wrong. |
| 3 | Standard output was closed when the run began, or could not be written. |
| 4 | The connection ended or could not be made, with `--exit-on-disconnect`. |
| 128+n | Signal n ended the run. |

Where more than one applies, `--help` says which is given.

## Embedding it: `THeadlessSession`

`src/headless/THeadlessSession.h` is the API an app of its own uses to run a profile. It touches no
terminal or standard stream, and, like everything in `mudlet_core`, it is used on the
application's thread only. Its header documents each call; in outline:

```cpp
#include "THeadlessSession.h"

// After the QGuiApplication exists (on the offscreen platform where there is no display), with the
// organisation and application names the GUI uses, as the session reads Mudlet.ini and the keychain
// under them
QCoreApplication::setOrganizationName(qsl("Mudlet"));
QCoreApplication::setApplicationName(qsl("Mudlet"));

auto session = std::make_unique<THeadlessSession>();
QObject::connect(session.get(), &THeadlessSession::outputLine,
                 [](const QString& profile, const QString& text, bool isPrompt, const QList<THeadlessSession::TextRun>& runs) {
    // A line from the game, to show; runs give its colours, bold, underline and so on, piece by piece
});
QObject::connect(session.get(), &THeadlessSession::localText, [](const QString& profile, const QString& text) {
    // echo(), print(), the commands sent and Mudlet's messages; does not always end a line
    // (localTextStyled gives the same pieces with their colours)
});
QObject::connect(session.get(), &THeadlessSession::quitRequested, [] {
    // A script closed the profile
});

THeadlessSession::Options options;
options.profile = qsl("My MUD");
if (session->start(options) != THeadlessSession::StartResult::started) {
    qWarning() << session->errorString();
}

// Later, from the app's own input and events
session->submit(qsl("look"));        // as typed on the command line
session->runLua(qsl("echo('hi')"));  // as a script
session->setScreenSize(80, 24);      // in characters, as a resize of the main window
session->setMainWindowSize(QSize(800, 600)); // or in pixels, for an app that draws the main console
session->save();                     // before the system may stop the app, as a phone does
session->shutdown(true);             // sysExitEvent, then the save
```

`options.configDir` names the folder to keep the profiles and `Mudlet.ini` in, in place of the GUI's
config folder, such as an app's own data folder; it is made if need be. The passwords stored for its
profiles are kept in it too, under `credentials/`, not in the system's keychain or the GUI's own
password files, so a profile there shares none with a GUI profile of the same name. It is the folder
until the process ends, so a later `start()` may name it again, but no other, nor leave it out for the
GUI's. Nor may it be any folder the GUI could keep its profiles in, whose passwords are kept elsewhere:
`$XDG_CONFIG_HOME/mudlet`, `~/.config/mudlet`, the Flatpak's `~/.var/app/org.mudlet.mudlet/config/mudlet`
and the folder a `portable.txt` beside the app's executable or in `~/.config/mudlet` names, by any
path that leads to one, even before it is made. Not caught: a portable install whose `portable.txt` is
beside another executable, and a GUI run under another HOME. Naming one of their folders shares its
profiles and `Mudlet.ini` with that GUI (not its passwords), so `start()` warns when a folder it accepts already holds profiles.

In an Android app the profiles' passwords are kept by QtKeychain instead, as they are without a
`configDir`: encrypted with a key in the app's own KeyStore, unless its `Mudlet.ini` sets
`storePasswordsSecurely` to false, which keeps them in the folder. The KeyStore is the app's own, so there
is no GUI to share it with, and each folder's entries are named for that folder, with symbolic links
resolved, so a profile of the same name in another one keeps its own; name it by the same path on every
run. Moving the folder leaves those passwords behind, as only the files under `credentials/` go with it,
and restoring the app's data without its KeyStore keys leaves them unreadable: Mudlet says so in the
profile's console when it would have sent one, and the player types it again. A proxy password stays under
`credentials/`, as the GUI keeps its own in a file. While a password is under `credentials/`, that copy is
the one read and the KeyStore is not: a save the KeyStore takes and gives back on a read removes it, and
one it refuses or does not give back is kept there instead, with a warning in the log. A save it does not
answer in time is reported as failed, and leaves any copy already there as the one read. A save or a forget
that cannot remove that copy, or cannot look for it, is reported as failed.
With no Java VM registered with Qt - `mudlet-headless` run as a bare executable, or an app that does not
load Qt Core through `System.loadLibrary` - the KeyStore cannot be reached, so the folder keeps them all
under `credentials/`, and the log says so.

`setLogin()` and `setPassword()` change the automatic login's name and password in the profile that is
running: the next connection logs in with them, with no close and load of the profile, and so does the
one that is open if its login is still to come. The name is trimmed and
stored with the profile, as `options.login` is, and an empty one clears it. The password is for this run
only, as `options.password` is, and nothing stores it; an empty one withdraws the one given, and the
password stored for the profile, if any, is read again. Both are false, with `errorString()` saying why,
where `submit()` is refused, and `setLogin()` also when the name could not be stored.

`setAddress()` and `setAutoReconnect()` change the running profile's server and automatic reconnect.
`setAddress()` takes the server, its port and whether it is
reached securely, and stores them as `options.host`, `options.port` and `options.tls` are stored, so an empty
host or a port of 0 leaves the profile's. Lua's `reconnect()`, the retry after a failed connection and the
automatic reconnect go to the new address from then on, where they would have gone to the one last connected
to, and every later connection takes the TLS choice, `connectToServer()`'s included. A connection that is open
stays as it is, and one still looking its server up takes the TLS choice as it is when the lookup ends, as it
does a change made in the profile preferences. `setAutoReconnect()` is the dialog's "Reconnect automatically",
stored with the profile: it counts from the next time the connection is lost or fails, and turning it off
also calls off a retry that is waiting. Both are false where `submit()` is refused
and when a detail could not be stored, and `setAddress()` also for details `start()` would refuse.

`proxy()` and `setProxy()` read and change the proxy of the profile preferences, which the connection dialog
does not hold: whether the game is reached through a SOCKS5 proxy, and the proxy's address, port and user
name (`THeadlessSession::Proxy`). A change is kept with the profile and written with its next save, as the
preferences' is, and used from the next connection and the next download; a connection that is open stays as
it is. The address is trimmed. `setProxy()` refuses a port outside 0 to 65535, an address that is not a
host's, and a proxy to use that has no address or no port, which the preferences take and then connect
without a proxy, saying nothing. The proxy's password is `options.proxyPassword` at the start and
`setProxyPassword()` in the running profile: for this run only, as `options.password` is, so the profile's
save neither stores it nor writes it to the profile's file; an empty one withdraws the one given, and the one
stored for the profile, if any, is read again. A proxy that refuses the connection, or the user name and
password, fails the connection as in the GUI, with its message in the profile's console. All three are false,
with `errorString()` saying why, where `submit()` is refused. No Lua function reads or changes the proxy, as
none does in the GUI.

Each of `outputLine`'s runs covers part of the line, in order, with the colours and styles the game
asked for (`THeadlessSession::TextStyle`: bold, italic, underline, overline, strike-out, reverse, blink,
fast blink, concealed, and code in a Markdown line), and says whether each colour is the profile's own, which a frontend may swap
for its own theme's. A run also names the link it is part of, as "links in the main console and in
windows" below tells.
What `echo()` and the like print comes as plain text in `localText`, and with runs of the same kind in
`localTextStyled`.

`outputLine` carries each line as the game sent it, before the profile's triggers run on it, so a line a
trigger gags still arrives, and one it rewrites arrives unchanged. `lineShown` carries the same lines as
the main console shows them once their triggers have run, with the same arguments: with the text a
trigger replaced, the colours it changed and what it `echo()`ed into the line, which may hold line feeds,
and not at all for a line a trigger deleted. Lines a trigger feeds with `feedTriggers()` come after the
line it ran on, in the order the console shows them, and so does what it writes anywhere else, each piece
as a line of its own: an `echo()` after `clearWindow()` or a `feedTriggers()`, and the command echo of a
`send()`; an `echo()` after `deleteLine()` comes with `continuesLine`, as below. An app that draws the console as the GUI does draws `lineShown`, wrapping each
line itself, as for `outputLine`; a line a trigger split with `wrapLine()` comes whole, with the line feeds
it held, and if a trigger then deletes its first part, what is left of it comes as the line. A change a later
trigger makes to a line already sent, as by moving the cursor up to it, is not sent again by `lineShown`,
though what it inserts is sent as a line of its own; `linesUpdated` tells of it, as below.

Their fifth argument, `arrivalMSecs`, is when the line arrived, in milliseconds since the epoch: the
time the GUI's timestamps show beside it. A line a trigger wrote has the time of the console line it went
into, its own when it is a line of its own. It is -1 for a line with none. A handler that takes only the
first three, four, five or six arguments may still be connected. `localText` carries no time of its own: it is sent as
it is written, so the time its handler runs is when that text was written.

`lineShown`'s seventh argument, `lineIds`, has an id for each line of its text, as its line feeds part it,
which no other line of the main console has while that one lasts, and 0 for a line it does not follow, as it
follows none while `linesUpdated` is not connected. Nor does it follow a line that a trigger's `echo()` or
`replace()` began with a line feed: the console makes it a line of its own only after it was sent.
While `linesUpdated` is connected, a script that later changes one of those lines where it stands
(`replace()`, `setFgColor()`, `setLink()` or `insertText()` on a line it moved the cursor up to) or
deletes it with `deleteLine()` has the line sent again in `linesUpdated`, as a `LineUpdate`: its id, and
its text, runs, prompt flag and Markdown block as `lineShown` would send them now, or `deleted`. An edit
to a table line, or to what the console draws in front of a line's text, leaves its block `none`, as its
offsets no longer hold. It comes from the event loop, once for all the lines a turn changed, those
deleted first and then the rest in the order they stand. Lines trimmed off the top as the console
outgrows its limit, and those before a `clearWindow()`, are dropped without one. A line split by
`wrapLine()` or an `insertText()` of a line feed keeps its id on its first part only, which a later
change updates, and the change of a link's state is told by `linksChanged`, not here.

`timeStampsShown()` says whether the main console shows those times beside its lines, as the GUI's
timestamp button does, and `setTimeStampsShown()` presses that button: the choice is saved for the
profile's next load as the button saves it, and refused where `submit()` is. Where it was made but could
not be saved, it gives false and `errorString()` says so. `timeStampsShownChanged`
follows a change made either way or by a script's `enableTimeStamps()` and `disableTimeStamps()`, from the
event loop and only when the state differs from the one last sent or the one at `profileLoaded`.

`localText` carries the text written to the main console that the game did not send, as it is written,
in pieces that need not end a line: the `echo()`s of aliases, timers, key bindings and `runLua()`, the
commands the player sends, and Mudlet's own messages. While `lineShown` is connected, `localText` leaves
out what `lineShown` sends: all that is written while triggers run on a line, a Lua error the console
echoes and Mudlet's own messages among it. So an app draws both streams in the order they come, and each
piece once: a line of `lineShown` goes below a line `localText` left open, and the next piece of
`localText` then starts with the line feed that ends that open line, which the app drops. While
`lineShown` is not connected, `localText` carries what triggers write too. Connected or let go in a
handler, `lineShown` takes effect from the next line the game sends, so the line under way and all its
triggers write go to one stream or the other, never both.

`localTextStyled` follows each piece of `localText` with the same text and the runs it was written in, as
`outputLine`'s are: the colours of `cecho()`, `decho()`, `hecho()` and `setFgColor()`, the styles, the command
echo's colours and the link of an `echoLink()`, which `link()` and `followLink()` take. The runs cover the whole
piece, a line feed being part of the run of what it was written with. An app that draws colours connects
it in place of `localText`, as every piece comes in both. A link in text copied from another console's
buffer (`appendBuffer()`, or text an MXP frame sends on to the main console) is not named.

`lineShown` and `localTextStyled` end with `continuesLine`, which is true for text the console draws on
the end of the line that was last sent whole, where an app would otherwise start a line below it:

- An `echo()` that follows `deleteLine()` lands on the end of the line above the deleted one, so
  `lineShown` sends it with `continuesLine`. One that starts with a line feed, or that follows the lines
  a `feedTriggers()` added, is drawn below and comes without.
- A command typed at a prompt is drawn on the end of that prompt, as `HP 10> look`: `lineShown` sends the
  prompt and `localTextStyled` then sends `look` with `continuesLine`. An alias's `echo()` after a prompt,
  which the console draws below it, comes without, and so does a command typed while other text is
  still open below the prompt.
- While `lineShown` is not connected, the first thing a trigger echoes onto its line, which
  `outputLine` has already sent, comes in `localTextStyled` with `continuesLine`. In that mode
  `outputLine` also sends the lines a trigger deletes, so after `deleteLine()` the last line the app has
  is the deleted one, while the console draws the trigger's `echo()` on the line above it. Such an echo
  comes with `continuesLine` all the same; an app that must match the console there connects
  `lineShown`, which leaves deleted lines out.

Text drawn on a line of its own comes without it, also where the console's last line is empty: what a
trigger writes below a command it sent, or below lines it fed, and what follows `clearWindow()`. An
`echo()` that follows `deleteLine()` and is put into the middle of the line above, as `insertText()` can
put it, comes without it too, as only text that reaches that line's end is drawn after it. One that
lands on a blank line above the deleted one comes with it in `lineShown`, and without it in
`localTextStyled`.

Such a piece is put on the end of the last line the app drew, after the line feed that ends an open
line is dropped from it as from any other piece. Drawn that way, the console matches the GUI's line for
line. An app that leaves `continuesLine` out, or connects the plain `localText`, misses no text and
doubles none: it draws those pieces on lines of their own.

A blank line among what a trigger writes below its line, as the empty command echo of a trigger's
`send("")` makes, is a line of `lineShown` with no text, as a blank line from the game is.

`mainConsoleCleared` says a script emptied the main console with `clearWindow()` or
`clearWindow("main")`, so an app empties its own copy of it; a mini console's clear names it in
`windowTextChanged` instead (see "Reading a console's text").
While it is connected, a clear also ends any line `localText` left open, so the next piece has no line
feed to drop; without it, as for the CLI, that piece starts with the line feed that ends the open line.
It is sent between the lines from before and after, so, like `outputLine`, its handler must not call the
session back.

`loggingChanged` says when the profile starts or stops logging the game's text to a file, where the GUI's
logging button changes: from a script's `startLogging()`, or as the profile loads with logging left on,
with the log file's path while it logs. A start that fails sends `false`, and the reason is printed on the
main console, so it arrives as `localText`. A profile that closes while it logs, or that `shutdown()` or a
later `start()` lets go of, sends `false` too, so each `true` is followed by one `false`, unless the
session is deleted first: a session being deleted sends none. It comes from the event loop.

`consoleFont()` is the font the GUI would draw the main console in, for an app that draws in the profile's
font: read it at `profileLoaded`, then follow `consoleFontChanged`, which carries each change, whatever
made it - a script's `setFont()` or `setFontSize()`, the profile's save, the bundled default standing in for
a font that is not installed, or a package bringing that font or taking it away. The size `setScreenSize()`
gives is in that font's characters, counted again in each new one. It comes from the event loop, with the font as it is then, and only
when that differs from the one the app last had, so none follows `profileLoaded` for what the load did.

`setDebugConsoleShown(true)` shows the Central Debug Console, as the editor's button does, before
`start()` too, to see a profile load: `debugText` then carries what it prints, with its colours and when
it was written, what was kept from before it was shown first, and the profiles write what they write only
in debug mode, such as each trigger that matches. Append the text as given, as the console does: a line
ends at its own newline, and one line can come in several pieces of different colours, as `ERROR:` and
then why. `setDebugCategories()` picks which kinds of message it prints, for the whole process; until then
it hides `GameLine` (each line from the game), `TriggerDetail` (capture groups and multiline match state),
`LuaSuccess` and `Selection`, as the GUI's console does before a player changes it, and the GUI's saved
choice is not read. There is one console for the whole process, as in the GUI, owned by the session that
showed it last: showing it takes it from any other, whose `debugConsoleShown()` then answers false and
whose `setDebugConsoleShown(false)` is refused. It closes with the owner's `setDebugConsoleShown(false)`,
`shutdown()` or deletion. Its text is sent as written, from inside whatever wrote it, so the handler must
not call the session back.

The signals' handlers are called while a line is being written, so they must not call the session
back or run the event loop; queue the work for later instead. `host()` reaches what the session
does not cover, such as settings and the map, and goes null once the profile closes, so hold it in a
`QPointer`.

A web page a script opens with `openWebPage()` or `openUrl()`, and a game's sign-in page, go to
`QDesktopServices::openUrl()` as in the GUI, so the system's browser opens them unless the app takes
their scheme first with `QDesktopServices::setUrlHandler()`, as a phone app might to show them itself.

`notificationRequested` carries a script's `showNotification()`, which answers `true` only while
something is connected to it, so an app that connects it and drops what it gets tells scripts their
notifications were shown. `attentionRequested` carries a script's `alert()` and the game's bell, with
how long to ask for the player's attention: 0 until they come back, and 3 seconds for a bell, as the
GUI asks. That is the GUI's flash of its window, not its beep, which it leaves out for a bell while the
game's sounds are muted. The session shows, flashes and beeps nothing itself. `announcementRequested`
carries what a script's `announce()`, Mudlet when it opens a sign-in page, or a game's OSC 8 link being
hidden or revealed asks screen readers to say, and whether the GUI would make it assertive, for an app to
hand to the platform's own accessibility service.

`attentionRequested` with 0 also carries the GUI's flash for new game text: while `setWindowMinimized()`
has the app's window minimized or hidden, as the GUI's main window is when minimized, or a phone app sent
to the background, game text that adds to or changes the main console asks for the player's attention
until they come back, if the profile's setting to be notified of new data while minimized is on, as it is
unless the player turned it off. As in the GUI, an app that is only behind another window, which
`setApplicationActive(false)` reports, is not alerted, nor is one in front. The GUI's flash lasts until the
player comes back, however much more text arrives, so the signal is sent once each time the window is
minimized, at the first such text, from the event loop: the other prompts of a read that ends several with a
go-ahead, and later reads, bring none until `setWindowMinimized(false)` and back. A script's `echo()` and the
bare carriage return that finishes a line the game left open bring no alert, as in the GUI. As with
`alert()`, only the session's own profile is relayed, not one its scripts opened with `loadProfile()`.

`secureConnectionOffered` carries a game's offer of its secure port, worded as the GUI's question, for
the player to answer with `answerSecureConnectionOffer()`. The offer lapses when its connection ends;
until then, or an answer, the profile offers nothing more. A yes stores the secure port with TLS on, as
the GUI does, so an app that passes its own port to a later `start()` passes `tls` with it.

`refusedCertificate()` says why a secure connection that `disconnected` reports ended, when it was the
game's certificate: its common name and its issuer's, its expiry and serial number, whether it had
expired or was self-signed or had any other error, and every error refused, as the GUI's preferences show them after the
console's "[ ALERT ]" lines. Only errors the profile does not let past count, so it is empty with
"Accept all certificate errors" on, and it is kept until the next connection is dialled. A frontend shows it so the player
can choose, as in the GUI's preferences, to accept that kind of certificate for the profile; Mudlet
never accepts one by itself.

`packageDownloadStarted`, `packageDownloadProgress` and `packageDownloadFinished` follow a GUI package
the game sends, as the GUI's progress dialog does, and `cancelPackageDownload()` is its Cancel.

`mapProgressStarted`, `mapProgressChanged` and `mapProgressFinished` follow a map export, import or
download, as the GUI's progress dialog does, each change carrying the whole label, the rooms done and the
rooms to go through. They are sent from the event loop, or, for an export or import, at its progress
steps, where only the session's own signals are delivered, so its start and changes can arrive while the script that began it, or
the `start()` that loads a JSON map, still runs, but its end arrives only once that has returned. A map download, which only an app can begin,
through `host()`, carries on after its script returns.

`loadMapFile()` and `saveMapFile()` are the Mapper tab's Load and Save buttons of the GUI's preferences, for an
app that has no such tab: the file's ending picks Mudlet's XML, JSON or binary map, as the GUI's file dialog does,
a binary map is saved in the format the profile saves its maps in, and the main console says how it went, as in
the GUI. They run within their call, as a script's `loadMap()` does, so a JSON or XML map's progress arrives as
for a script's import, and `cancelMapOperation()` from a handler of it aborts a JSON one, leaving the profile's map
as it was. They take only a whole path, and refuse while a map download, import or export runs.
`deleteMap()` is that tab's "Delete map": the map is emptied, and the files saved before stay, as in the GUI.

A map operation or package download still open when its profile closes, or when `shutdown()` or a later
`start()` lets the profile go, gets its end there, so every start an app is sent is followed by one end.
A session that is deleted sends none.

`cancelMapOperation()` is the dialog's Abort: a JSON export or import then gives its script `nil` and
"aborted by user", and a download stops. It works on the JSON map `start()` loads too, called from a
handler of its `mapProgressStarted`, and the profile then starts with no map, as in the GUI. `true` means
the request was made, not that the operation stopped: a JSON import with no areas has no step left at
which to stop, and completes. `mapProgressCancelDisabled` says when the dialog would drop its Abort: at
once for an XML import, and for an export writing its file or a download that has arrived. After it,
or with nothing running, the call answers `false`.

`mappingScriptMissing` says the map opened with no mapping script installed, where the GUI suggests the
player finds one, for an app that offers its own. As in the GUI, it comes only the first time the map
opens once the profile has loaded, so an app that connects it later may have missed it. The profile
marks it asked at that moment, whether or not anything listens, the reference runner included, and a
save keeps that, so it never comes again for that profile, in the GUI either. When `shutdown()` or a
later `start()` follows the map opening at once, it is still delivered once the event loop runs, as
long as the session has not been deleted by then.

`hiddenInputWanted` says when the game starts hiding what the player types, as for a password, and when
it stops, where the GUI opens and closes its hidden-input box, so an app can mask its own input line
meanwhile. A disconnect ends it too, as does the profile closing or being let go by `shutdown()` or a
later `start()`, though not the session being deleted. It never comes while the profile's "Show passwords as you type them"
setting is on, as the GUI then opens no box. It is sent while the game's data is read, so, like
`outputLine`, its handler must not call the session back. Meanwhile `submitHiddenInput()` sends a line
as the box does, straight to the game with no aliases, `sysDataSendRequest`, echo or history, while
`submit()` still runs aliases on it as it always has; `hiddenInputEdited()` is the player's first edit of
the masked line, which stops a saved password that arrives late from the keychain being sent for them, as
typing in the box does, so an app that moves text the player had typed ahead into its masked line calls
it then, as the GUI does when it moves such text into its box; and `dismissHiddenInput()` is the box's Esc,
which hands input back to `submit()`.
When `submitHiddenInput()` refuses a line, as the box has closed, the profile is not connected or the
game's encoding cannot carry it, an app drops that line, as the GUI drops what was typed into a box that
closes; resending it with `submit()` would echo it, keep it in the history and hand it to aliases.

`replayStarted`, `replaySpeedChanged` and `replayFinished` follow a replay of the session's profile, as
the GUI's replay toolbar does, whether a script's `loadReplay()` began it or the app did through
`host()`. A script's replay says nothing when it reaches the end of its file, so `replayFinished` is how
an app knows its output is over. A replay cut short, as by its file changing or becoming unreadable while
it plays, gets the same end, with the reason only in `localText`. A corrupt file, which `loadReplay()`
reads through before it plays anything, sends neither, and an empty one, which `loadReplay()` accepts,
sends its start and then its end. Every
replay starts at 1 times its speed, and a change clamped at 1 or 1024 times sends the same speed again.
They come from the event loop, so the start can arrive after the
script that began it has returned. One replay plays at a time over all profiles, and only those of the
session's own profile are sent. As for the map's progress, one still playing when its profile closes, or
when `shutdown()` or a later `start()` lets the profile go, gets its end there.

`pressKey()` is a key pressed on the GUI's input line: it offers the key to the profile's key bindings
where that line would, and its `KeyResult` says what came of it. The binding's script runs before the
call returns, as an alias does for `submit()`, so the session's signals may be sent meanwhile.

- `bindingRan`: a binding took the key, and the app does nothing more with it.
- `noBinding`: no binding took it, so the app does what the GUI's line does then. That is to type the
  character, a keypad digit included. Ctrl+1 to Ctrl+9 and Ctrl+0 switch to that profile tab, which
  the app can do with `setActiveProfile()`, and Ctrl+F opens the search of the main console.
- `keyKept`: the GUI's line acts on the key itself, so the app handles the key. A binding on it does
  not fire in the GUI either, save for a key on the keypad, which is offered to the bindings first and
  kept only once none takes it. On the command line these keys are:
  - Return, alone or with Ctrl or Shift;
  - Enter, alone; a real Enter is on the keypad, so it is kept when no binding on Keypad+Enter takes it;
  - Tab, and Shift+Tab (Qt's `Key_Backtab`, with or without Shift);
  - Space, alone or with Shift;
  - Backspace, alone or with Ctrl, Shift or both;
  - Delete, Escape, Page Up and Page Down;
  - Up and Down, alone or with Ctrl (on macOS these carry the keypad flag, so they too are offered to
    the bindings first);
  - the key the accessibility settings set to toggle caret mode.

  While hidden input is wanted, the GUI's hidden-input box takes the place of the line. It keeps
  Return, Enter, Escape, Tab, Up, Down, Page Up and Page Down, each alone, as well as Shift+Tab, copy,
  cut, undo and redo. It also keeps every key that types a printable character, alone or with Shift or
  AltGr (Option, too, on macOS), and types it into the password, so a keypad digit bound to a direction
  still goes into the password. The app types those into its own hidden input. The box judges a key by
  the text it typed, which the app gives as `pressKey()`'s third argument, as Qt's `QKeyEvent::text()`
  has it, empty when the key typed nothing. Without it, any key with a character's code counts as
  printable, and Ctrl+Alt with one as AltGr, so a binding on Ctrl+Alt+S, say, is not offered the key
  while hidden input is wanted, though the GUI offers it on a layout where that types nothing.
- `refused`: the call was refused, as `submit()` is. Use `errorString()` to see why; the app should not
  type the key.
- `commandRan`: the key is the shortcut of a command a script added to the menu, which ran as
  `activateAddonCommand()` runs it, ahead of the line and its bindings; see "Embedding it: commands and
  buttons that scripts add". It was added after the others, so an app's `switch` over every
  `KeyResult` needs a case for it.

A binding matches its key and modifiers exactly, as Qt's key event gives them, which a frontend that is
not built on Qt has to copy:

- A key on the keypad carries `Qt::KeypadModifier`, as a binding that walks the map with the number pad
  expects. On macOS the arrow keys carry it too.
- A shifted symbol is its own key with `Qt::ShiftModifier`: on a US layout, Shift+1 is `Qt::Key_Exclam`
  with Shift, not `Qt::Key_1`.
- A letter is its capital key code whether or not Shift is held, so a capital A is `Qt::Key_A` with
  `Qt::ShiftModifier`.
- AltGr arrives as Ctrl+Alt on Windows, and on X11 it can carry `Qt::GroupSwitchModifier`.

A frontend has to tell as a key goes down whether it is for its own input line, and waiting for
`pressKey()` to answer would hold up the typing. `keyBindings()` gives the combinations `pressKey()`
offers a binding now: those of the bindings that match, switched on in folders that are switched on,
less the keys the line or the hidden-input box keeps for itself, as listed above. A frontend sends
`pressKey()` only those, and handles every other key as its line does. `keyBindingsChanged` follows,
from the event loop, each change to that list: a binding added, removed, edited or switched by a
script, a package, the editor or the emergency stop, hidden input wanted or no longer, or the
caret-mode key changed. As nothing in Mudlet tells of all of those, the session compares the bindings
that match each time the event loop is about to wait, which costs a walk over the profile's keys, and
works out the list again only when they differ.

`commandLineTextRequested` carries the whole of the main command line each time a script's
`printCmdLine()`, `appendCmdLine()`, `clearCmdLine()` or `sendCmdLine()` sets it, for the app's input
line to show as the GUI's command line does; `clearCmdLine()` sends an empty line. As the GUI's line does,
the main line holds what `submit()` sends while its aliases run, so `getCmdLine()` there reads it, and
if the profile clears the line after a send, an empty line follows the send. If the game asked to hide
input while the send's aliases ran, that empty line comes just after `hiddenInputWanted` turns off
instead, as the GUI's line was emptied behind its hidden-input box. It is sent as it is set, so
it keeps its place among the game's lines and `hiddenInputWanted`, and a handler may neither call the
session nor run the event loop. Only the main command line is sent: a line from
`createCommandLine()` or `enableCommandLine()` is told by `windowCommandLineTextChanged` (see below). Mudlet does not know what the app's user has typed until the
app says with `setCommandLineText()`; until then `getCmdLine()` reads what a script or `submit()` last
set. Nothing is sent:

- while hidden input is wanted: the GUI writes such text into its hidden-input box instead, so it is
  lost, neither kept for `getCmdLine()` nor sent;
- for the select-all of `sendCmdLine()` or `selectCmdLineText()`, which the app may leave out;
- once `shutdown()` starts or the profile closes, when the line is the app's to clear.

When `hiddenInputWanted` turns on, the app sets aside the text its input line holds from a script, as
`commandLineTextRequested` last gave it, keeps it out of its masked line, and shows it again when hidden
input ends, as the GUI's command line stays behind its hidden-input box; only what the player typed
ahead moves into the masked line, when Mudlet says so (see `setCommandLineText()` below). An empty
`commandLineTextRequested` may follow `hiddenInputWanted` turning off, for a send whose aliases ran as
the game hid input, and empties the line the app has just put back.

`submit()` stands for the app's input line being sent, so it holds the line and then empties or keeps it
as the profile says, as the GUI's line does. A command sent from anywhere else, such as a button or a
menu, goes through `runLua()` calling `expandAlias()` with the command as a quoted Lua string: that runs
its aliases and sends it as a script would, and leaves the line and the command history alone.

`setCommandLineText()` is the other way: what the player has typed so far on the app's input line,
which a script's `getCmdLine()` then reads, as it reads the GUI's command line, so a key binding or
package that acts on the line being typed sees it. It is stored as plain text, as the GUI's line gives
it back. The app calls it as the line changes. It need not empty the line after `submit()`: the line is
then as the profile leaves it, and `commandLineTextRequested` says so when Mudlet empties it. It sends
no `commandLineTextRequested`, so an app that hands that signal's text back, once the signal is over,
starts no loop. Text the app sets on the line itself, rather than the player typing it, goes with
`CommandLineEdit::notTyped`: a history recall, a Tab completion, and text from a script it set aside
while hidden input was wanted and puts back. For that last, it hands back what its line holds once the
signals that end hidden input have been handled, not the text it set aside, as an empty
`commandLineTextRequested` may have emptied the line meanwhile. The GUI's line does not count such text
as typed either, though it does count what it puts back from its hidden-input box, which the app hands
back as typed.

A command line a script made with `createCommandLine()`, and the one `enableCommandLine()` gives a mini
console or user window, are in `scriptWindows()` as `Kind::commandLine`, the console's own under the
console's name with no geometry, for the app to draw as an input line of its own. Each is named in three
calls, which refuse the main command line's names:

- `windowCommandLineText()` is its text, as a script's `getCmdLine()` reads it.
- `setWindowCommandLineText()` is what the player has typed on it so far, as `setCommandLineText()` is
  for the main line. It is taken while hidden input is wanted too, as the GUI's hidden-input box covers
  only the main line. It is false for a line that is not `shown` in `scriptWindows()`: one a script hid
  or disabled, or whose window is hidden, which a player could not type on. A script still writes to
  such a line.
- `submitWindowCommandLine()` is Enter on it. Each line of the text is a command: it is handed to the
  Lua function `setCmdLineAction()` gave the line, or, with none, goes through the aliases to the game
  as `submit()` sends it, and a console's own line then echoes it in its console unless the profile
  never echoes commands. The text joins that line's own history, which is saved with the profile, and
  the line is emptied if the profile clears the line after a send. A line that a script deletes
  part-way takes no more of the commands. It is false, and sends nothing, where
  `setWindowCommandLineText()` is: Enter cannot reach a line that is not shown.

`windowCommandLineTextChanged` names the lines whose text a script's `printCmdLine()`,
`appendCmdLine()` or `clearCmdLine()` set, or a submit emptied, once a turn of the event loop; the
app reads each with `windowCommandLineText()`. A write that leaves Mudlet's copy as it was is told too,
as the main line's is, since the app's line may hold what it has yet to pass on. What the app sets itself is not told back. The history
of such a line is not offered for the app to walk, nor is Tab completion from its suggestions.

What it guarantees about hidden input is narrow:

- While `hiddenInputWanted` is true, only an empty line is taken; other text is refused.
- When the game asks to hide input and the line holds what the player typed, not what a script set,
  Mudlet overwrites and empties its copy before a trigger runs on any line that reaches Mudlet after
  that request, as the GUI's hidden-input box takes such text from its command line. A line ended by a
  go-ahead ahead of the request, even in the same read, has its triggers run on the line as it was, in
  the GUI too.
- A line counts as the player's when it was typed on an empty line, or typed into a line the GUI would
  have selected: one a `submit()` kept as the profile does not clear it, one a script set with
  `sendCmdLine()` or selected with `selectCmdLineText()`, one Escape selected (`pressKey()` says
  `keyKept`), or one set as `notTyped`. Mudlet does not see the app's caret or selection, so any change
  to such a line counts as typed, and so does any change that leaves a line no longer starting with what
  it held, as when the player selects it in the app and types over it, or deletes some of it. A change
  that still starts with a script's line keeps it the script's: typing on at its end, as in the GUI, but
  also a whole-line replace in one step that happens to start with it, such as pasting `bobby123` over a
  selected `bob`, unless Mudlet marked the line selected. Both rules err towards moving the line into
  hidden input.
- Mudlet then sends `typedLineMoveRequested`, just before `hiddenInputWanted`; only then does the app
  move its line's text into its hidden-input field and empty its line. An empty
  `commandLineTextRequested` is a script's `clearCmdLine()` or a send, never this. If the game ends
  hidden input before the player has edited or sent that text, and the app's line is still empty, the
  app puts the text back in its line and hands it back with `setCommandLineText()`, as the GUI puts it
  back in its command line. A disconnect does not put it back, in the GUI either.
- Nothing else is guarded. While the player has dismissed the hidden-input box, an auto-login is still
  pending, or the profile has masking turned off, the game may hide what is typed with
  `hiddenInputWanted` false; text set then is taken, and scripts can read it, as they can read the
  GUI's command line then.

`playReplay()` is the GUI's replay button: it plays the replay file at a path, a relative one read from the
app's working directory, in the session's profile as the player's replay, not a script's, so `localText` says it is loading and when it is over as
the main console does, and `replayStarted` follows from the event loop. It is false, with the reason in
`errorString()`, while a replay plays in any profile, for a file that cannot be read or is not a replay,
and where `pauseReplay()` is refused for anything but a replay playing.

`pauseReplay()`, `resumeReplay()` and `stopReplay()` are the GUI's replay toolbar for a replay of the
session's profile. A paused replay plays nothing more until it is resumed, and then carries on with what
was left of the wait it was paused in. `replayPaused()` says whether it is held, as the toolbar reads it;
a replay paused before its `replayStarted` arrives is still held when it does. Pausing one already
paused, or resuming one that is not, is false with the reason in `errorString()`. `stopReplay()` ends it
as the toolbar's Stop does, and `localText` says so. Each is false when no replay of the session's
profile plays, though one a script has just begun counts before its `replayStarted` arrives. Each is
also false while a script of the profile runs, as an app's timer can fire in a nested event loop in the
middle of a replayed chunk, which the replay reads on from where it was once the script is done.
`changeReplaySpeed()` is the toolbar's faster or slower button, which doubles or halves the speed within
1 and 1024 times; `replaySpeedChanged` follows. As the toolbar's button does, it is true at either end
too, where the speed stays as it is and `replaySpeedChanged` sends it again, so `replaySpeed()` is the
way to tell whether there is further to go. It is allowed while paused, and the rest of the wait plays at
the new speed once resumed. `replaySpeed()` is the speed, or -1 when no replay of the session's profile
plays.

`replayElapsedMSecs()` is the time the toolbar shows, by the recording's own timestamps, or -1 when no
replay of the session's profile plays. It is the time of the line the replay is waiting to play, not of
the last one shown: it moves to the end of a gap as soon as that gap begins, so a paused replay reads the
time of a line it has not shown yet, and holds it until resumed. Unlike the toolbar's clock it counts on
past a day. A speed change leaves it alone.

`replayStarted` and `replayFinished` come in pairs, in that order, however the replay ends: at the end
of its file, by `stopReplay()`, or when the profile closes or `shutdown()` runs. A replay stopped before
its `replayStarted` arrives says so in `localText` first, and both signals still follow; if `shutdown()`
comes before the event loop runs, it sends both.

`commandHistory()` is the main command line's history, newest first, for the app's input line to walk
with its up arrow as the GUI's does: each command `submit()` sent, once, at its latest place, and those
kept from the profile's earlier sessions, whether in the GUI or with no window. What was sent while hidden
input was wanted is not in it, as the GUI keeps none of what it typed in its hidden-input box. As in the
GUI, what is kept is the line as its aliases left it: one that clears the line with `clearCmdLine()` keeps
nothing, and one that writes to it with `printCmdLine()` keeps what it wrote. A paste is one entry, with
its lines joined by a line feed, until the profile is saved; the history file holds a line each, so after
the profile is loaded again each of its lines is an entry of its own. The list is a copy, which the next
`submit()` leaves as it is. It is empty both for a profile with no history and when no profile is open;
`host()` tells the two apart. A history file that cannot be read is left as it is: none of it is offered,
this session's commands are not saved to it, and `errorConsoleText` says so as the profile starts.

`src/headless/main.cpp`, the terminal runner, is the reference frontend: it shows how to handle
signals, a reader that goes away, and input typed before the connection is made.

A script's `loadProfile()` opens more profiles in the same run. With no window, none of them is in
front, as a tab is in the GUI, until a script names one with `setActiveProfile()`. As a tab change
does, that raises `sysProfileFocusChangeEvent` with `false` in the profile it leaves and `true` in the
one it brings forward, and shows that profile's Discord presence. A profile whose close has started is
refused with `false` and a message, and the front stays where it was.

## Embedding it: the game connection

Where there are no sockets, as in a browser, the app makes the connection to the game and Mudlet does
the rest over it, as over a socket: telnet negotiation, MCCP, GMCP, MSDP, MXP, character sets,
triggers, logging, reconnecting and the connection events. The app opts in with
`options.supplyTransport = true` before `start()`; without it the profile uses its own sockets, as
the GUI always does.

```cpp
QObject::connect(session.get(), &THeadlessSession::transportDialRequested,
                 [](const QString& profile, quint64 connection, const QString& host, int port, bool tlsRequested) {
    // Dial, then report how it went, naming connection
});
QObject::connect(session.get(), &THeadlessSession::transportWriteRequested, [](const QString& profile, const QByteArray& data) {
    // Bytes for the game, telnet negotiation included, to send in order on the connection last dialled
});
QObject::connect(session.get(), &THeadlessSession::transportCloseRequested, [](const QString& profile) {
    // The profile ended the connection last dialled, or its dial; no report is due
});

// What the app's connection reports, from anywhere, each naming the connection its dial was given
session->transportConnected(connection);
session->transportReceived(connection, bytes); // each chunk as it came, which may end anywhere, even mid-negotiation
session->transportClosed(connection, reason);  // the game hung up, it was lost, or the dial failed; reason may be empty
```

`start()`, a reconnect or a script's `connectToServer()` sends `transportDialRequested`, with an id
for the connection. Once the app answers `transportConnected()`, the profile announces the connection
(`connected`, `sysConnectionEvent`, the login) and writes to the game through
`transportWriteRequested`, and the app hands each chunk the game sends to `transportReceived()`. The
game ending it is the app's `transportClosed()`; the profile ending it (`disconnect()`, a reconnect,
closing the profile) is `transportCloseRequested`, after which no report about it is due. A dial
answered with `transportClosed()` fails as an unreachable game does, with the reason in Mudlet's
message, and a connection that ends with a reason gives it in the disconnection message.

A report is dropped unless it names the profile's current connection: the one last dialled, and not
closed since. A reconnect closes one connection and dials the next in the same breath, so an app whose
old socket reports its end late, after `transportCloseRequested`, cannot have that taken for news of
the new one. Ids are unique within the process, so a late report about a closed profile's connection
cannot be taken for the next profile's either.

The reports are taken up from the event loop, so they may be made from a handler of the three
signals, which are sent mid-write and may call nothing else of the session. Only the profile
`start()` opens uses the app's connection; one a script opens uses its own sockets. The profile's
proxy is not used, and a session deleted while connected sends no `transportCloseRequested`.

A secure connection is the app's to make, not Mudlet's, and Mudlet cannot tell whether the app's
connection is encrypted, so it never calls it secure: `currentlySecure()` is false, GMCP sign-in keeps
back what it sends only over an encrypted connection, and a game's offer of a secure port is not
passed on. A profile set to connect securely still connects: `tlsRequested` tells the app, which may
honour it, such as through a `wss://` proxy that dials the game with TLS, and Mudlet says in the
console that it treats the connection as not secure.

In a browser, `mudlet-headless` makes the page's connection the profile's when the object given to
`qtLoad()` has a `mudletTransport`:

```js
mudletTransport: {
  // connection: { connected(), received(bytes), closed(reason) }, to call as the connection goes
  dial(host, port, tlsRequested, connection) {},
  write(bytes) {},   // a Uint8Array
  close() {},        // after which connection's calls do nothing
}
```

Each dial gets a connection of its own, so a late event of an old socket cannot reach a new one, and
the page's `close()` is called at most once for it, never after its `closed()`. `received()` takes an
`ArrayBuffer` or any view of one, such as a `Uint8Array` or a `DataView`. It refuses anything else,
strings included: telnet is a byte stream, and a string has no one way back to bytes (as UTF-8, the
byte 255 that starts every telnet command would become two), so the page converts as it knows its
source sends. A `Blob`, which a WebSocket delivers unless its `binaryType` is `"arraybuffer"`, is
refused too. When `received()` refuses, or `dial()` or `write()` throws, Mudlet logs the error to the
console, calls the page's `close()`, since the profile asks for none of a connection it is told has
ended, and ends the connection with the error as the reason. A `dial()` or `write()` that returns a
promise which rejects is treated as one that throws. `CI/wasm-headless-smoke.js --game-connection`
connects through a WebSocket relay this way.

## Embedding it: keeping the profiles

An app that keeps `options.configDir` somewhere Mudlet does not write to itself, such as a browser
page whose files are in memory until it copies them into IndexedDB, copies the folder each time
`configSaved` comes:

```cpp
QObject::connect(session.get(), &THeadlessSession::configSaved, []() {
    // What Mudlet wrote into configDir since the last one is complete on disk
});
```

It comes once the files are written:

- a profile save: a script's `saveProfile()`, `save()`, the save that follows installing or removing a
  package or module, or a profile's close, with the profile, its synced modules, its packages' files,
  `profile.ini` and the command line histories;
- a map save, by `saveMap()` or a profile save, and the map's autosave, which is written on Qt's
  thread pool; in a single-threaded browser build that write runs in the call, and its end, and so the
  signal, still comes from the event loop;
- a `Mudlet.ini` save, a script's `saveWindowLayout()`, the connection details a profile stores or
  forgets (its game, port, login and the like) and a password stored or removed under `credentials/`;
- a package's details set by `setPackageInfo()`, the profile's icon, and whether its next load shows
  the main console's timestamps or logs it.

Not followed by it: files a script writes itself (`io`, `lfs`, `table.save()`), logs, replays, the
media cache, map exports to JSON or an image, downloads, maps included, the spell-check dictionary, a
profile deleted, and anything written by a session deleted with its profiles open instead of shut down.

Writes in one turn of the event loop send one, and so do writes while a profile save or `save()` is
still running: the signal comes from the event loop once none is, so a save that writes the profile, its
modules, `Mudlet.ini` and the map over several turns sends one, after the last. Writes in separate turns
with no save running send one each. A shutdown that wrote sends just one, once its profiles have closed
and their saves are written, before `shutdown()` returns or `shutdownFinished` comes, so an app that
copies the folder then has all the run wrote.

In a browser, `mudlet-headless` calls `mudletConfigSaved()` on the object given to `qtLoad()` for each
`configSaved`, and a page keeps the folder in IndexedDB with Emscripten's IDBFS, which the build links:

```js
const dir = "/mudlet";
let program;
let syncing = false;
let syncAgain = false;
let retry;
let settle;
let synced = Promise.resolve();  // settles once all Mudlet wrote is in IndexedDB
function sync() {
  clearTimeout(retry);
  if (syncing) {
    syncAgain = true;
    return;
  }
  syncing = true;
  syncAgain = false;
  if (!settle) {
    synced = new Promise((resolve) => (settle = resolve));
  }
  program.FS.syncfs(false, (error) => {
    syncing = false;
    if (error) {
      console.error("Could not keep the profiles, trying again:", error);
      retry = setTimeout(sync, 2000);
    } else if (syncAgain) {
      sync();
    } else {
      settle();
      settle = undefined;
    }
  });
}
addEventListener("beforeunload", (event) => {
  if (settle) {
    event.preventDefault();  // the browser asks the player to stay
  }
});
await qtLoad({
  arguments: ["-p", "My MUD", "--config-dir", dir],
  mudletConfigSaved: sync,
  preRun: [(m) => {
    program = m;
    m.FS.mkdirTree(dir);
    m.FS.mount(m.FS.filesystems.IDBFS, {}, dir);
    m.addRunDependency("config folder");  // main() waits for this
    m.FS.syncfs(true, (error) => {
      if (error) {
        document.body.textContent = `The saved profiles could not be read: ${error}`;
        return;
      }
      m.removeRunDependency("config folder");
    });
  }],
  qt: { /* entryFunction, containerElements and the rest, as for any Qt program */ },
});
```

1. Mount IDBFS on the folder in `preRun` and fill it from IndexedDB with `FS.syncfs(true)`. That
   answers later, so a run dependency holds `main()` back until it has; one that fails here leaves
   Mudlet unstarted, and says so, rather than starting it on an empty folder whose first save writes
   over the player's.
2. Name the folder with `--config-dir`. The GUI's own config folder is refused, as everywhere.
3. On each `mudletConfigSaved()`, copy the folder back with `FS.syncfs(false)`, one at a time: IDBFS
   runs overlapping syncs side by side, so one asked for while another runs waits for it. One that
   fails is tried again after a while, as the run's last write may have no signal after it.
4. When the run ends, as by `closeMudlet()`, the last `mudletConfigSaved()` comes before Qt's
   `onExit`, and its sync ends after it: wait for `synced` before closing or leaving the page. Until
   it settles, `beforeunload` has the browser ask the player to stay.

A reload or a closed tab loses what was written since the last sync ended, as a page cannot wait for
IndexedDB as it unloads. WasmFS's OPFS backend is not an option: it needs threads or JSPI, which this
build has neither of, and cannot be linked beside IDBFS. `CI/wasm-headless-smoke.js --persistence`
keeps profiles across reloads this way, and checks a reload without the sync loses them.

## Embedding it: when the signals come and what a handler may do

Each signal's own rules are with the signal, above and below; this is all of them in one place. Mudlet
runs on one thread, and the session's signals are emitted on it. Which of three ways a signal comes
decides what its handler may do.

**Sent mid-write.** `outputLine`, `lineShown`, `mainConsoleCleared`, `markdownMarkChanged`, `localText`, `localTextStyled`,
`errorConsoleText`, `errorConsoleEntry`, `debugText`, `hiddenInputWanted`, `typedLineMoveRequested`,
`commandLineTextRequested`, `notificationRequested`, `attentionRequested`, `announcementRequested` and
the three `transport…Requested` are sent from inside whatever wrote the text or asked: the read of the
game's data, a script, or the session call that ran it. That is what keeps them in order with one
another. One of them is queued all the same: the `attentionRequested` for game text that arrives while
the app is minimized is sent once the event loop runs, yet its handler is held to these same rules.
Their handlers must not run the event loop, as a modal dialog does, and must not call the session
back: every call that is refused where `submit()` is fails there with its documented refusal result,
with `errorString()` saying to queue the call instead.
The calls described as getters still answer, and the `transport…()` reports may be made. A handler may
delete the session.

**Sent from the event loop.** Every other signal but the two below is queued, and sent once the event
loop runs, after the script or call that caused it has returned: `connecting`, `connected`,
`disconnected`, `quitRequested`, `loggingChanged`, `latencyChanged`, `secureConnectionOffered`,
`soundsMutedChanged`, `soundStarted`, `mappingScriptMissing`, `mainWindowResizeRequested`, `configSaved`, the package
download's, map progress's and replay's signals, and the ones that follow a state. Their handlers may
call the session, except while `shutdown()` sends them from inside itself, as the order below has it:
the session refuses their calls then as it does any made during the shutdown, a `start()` with
`poolClosing`. Of those that follow a state, some are sent once a turn however many changes it held,
naming what changed, for the app to read again: `scriptWindowsChanged`, `windowTextChanged`,
`windowCommandLineTextChanged`, `linksChanged`, `addonCommandsChanged`, `buttonsChanged` and
`mapRepaintRequested`; and `keyBindingsChanged`, only when `keyBindings()` differs from what it gave
at `profileLoaded` or the last one sent. The others carry the value as it is when they are sent, and only when it differs
from the one last sent or the one read at `profileLoaded`: `consoleFontChanged`, `consoleWrapChanged`,
`consoleColorsChanged`, `timeStampsShownChanged`, `mainConsoleAreaChanged` and `mainBorderColorChanged`. So a change made and
undone within a turn sends nothing, and nothing follows `profileLoaded` for what the load did. A map
export or import runs the event loop as it goes, so these can arrive while the script that began it
still runs.

**Sent from inside a call.** `profileLoaded` is the last thing `start()` does before it returns
`started`, and `mapViewOnlyChanged` comes from inside `setMapViewOnly()`. Their handlers may call the
session, and delete it.

The order that holds between signals:

- What the load writes is sent from inside `start()`, before `profileLoaded`, so an app that wants it
  connects before it calls `start()`.
- For a line from the game, `outputLine` comes before its triggers run and `lineShown` once they have;
  the lines a trigger feeds come after the line it ran on, in both.
- Each piece of `localText` is followed at once by its `localTextStyled`.
- `typedLineMoveRequested` comes just before the `hiddenInputWanted` that turns hiding on.
- A signal sent mid-write comes before any queued signal for the same script, which waits for the event
  loop.
- `connecting` comes before the `connected` or `disconnected` that ends it.
- `packageDownloadStarted`, `mapProgressStarted` and `replayStarted` each come before their changes, and
  each has its `…Finished` after them however it ends, unless the session is deleted first.
- The `scriptWindowsChanged` that lists a window made in a turn comes before the `windowTextChanged`
  for what that turn wrote in it.
- Once `shutdown()` is called, a queued signal still waiting is not sent, `quitRequested` included, save
  `mappingScriptMissing` and a replay's: those still waiting, `replayStarted` among them, are sent from
  inside `shutdown()` ahead of its `replayFinished`. What was open (hidden input, logging, a download, a map
  operation, a replay) has its end from inside `shutdown()`. A session that is deleted instead sends none
  of those ends. A `configSaved` still waiting, or due for what the shutdown wrote, comes once from
  inside `shutdown()`, at its end, before it returns or `shutdownFinished` comes.

## Embedding it: drawing the main console as the GUI does

`lineShown` sends each line whole, so an app that draws the main console as the GUI does wraps it
itself, and needs what the GUI draws it with besides the font. Each of these is read at
`profileLoaded` and then followed by a signal that comes from the event loop, with the value as it is
then, and only when that differs from the one the app last had. So none follows `profileLoaded` for
what the load did, and a change a script makes and undoes before the event loop runs sends nothing.

`consoleWrap()` is where the main console wraps the game's lines: at `wrapAt` characters, with `indent`
spaces before the first part of a line and `hangingIndent` before each part after it, as a script's
`setWindowWrap()`, `setWindowWrapIndent()` and `setWindowWrapHangingIndent()` on the main console, or
the profile's save, set them. As in the GUI, an indent of the wrap width or more is none, and one of
more than half of it is half. `consoleWrapChanged` carries each change; a mini console's wrap does not
send it.

`consoleForeground()` and `consoleBackground()` are the profile's own colours, which the main console
is drawn in where the game asks for none, and which `TextRun` marks as the profile's own.
`consoleColorsChanged` carries both when either changes: from a script's `setBackgroundColor()` on the
main console, or a package or save loaded into the profile with colours of its own. A mini console's
background does not send it, nor does the game redefining its palette, which leaves both as they were.

`mainConsoleGrid()` and `mainConsoleTextRect()` are the main console's grid and where its text goes,
which `mainConsoleAreaChanged` follows; "Embedding it: the main window's size" below says what decides
them.

`errorConsoleText` carries what the editor's error console prints, in pieces with the colours it prints
them in: a Lua error comes as `[ERROR:]` in blue, where it was in green and the message in red, all on
black. It is sent as written, as `localText` is, so its handler must not call the session back. A
handler that takes only the profile and the text may still be connected.

`errorConsoleEntry` follows each Lua entry's pieces with the entry whole, for a frontend that lists
the errors rather than prints them: a Lua error with the object and function the console names (an item's
name and its Lua function), or the event whose handler raised it; a `printError()` with its function
info; a `debugc()`, `debug` true, with its text. Where the function is one of the editor's items
(`Trigger12`), or the message's chunk (`[string "Script: my script"]:3:`) names exactly one item or
folder of its kind with Lua by its name, `kind` and `id` say which, as `scriptItems()` gives them, and
`line` the line of its Lua the message names, which is 0 where another item's chunk has that name
too, as its Lua may have called a function the other's defined; an error in Lua that no item of the
editor holds, such as a temporary trigger's, has `id` 0. The mapper's own `[MAP ERROR:]` lines, a
label's link note and the session's own warnings, such as an unreadable command history, come only
as `errorConsoleText`. It is sent as written, as `errorConsoleText` is.

`latencyChanged` carries what the GUI's latency box shows: the network's lag, from a command sent to the
game's reply, while the game marks its prompts with GA or EOR, and none otherwise, where the box shows
`<no GA>`; and how long the game's last text took to process, its triggers included, in seconds. As the
box, it is paced to once every 16ms, and sent only when its text, to the millisecond, would change. It
comes from the event loop, and none comes for a profile that `shutdown()` has let go.

`connecting` says the profile has begun connecting to the game, as it starts or reconnects, where the
GUI marks its tab as connecting, so an app can show that through a slow address lookup or connect.
`connected` or `disconnected` follows, or the profile closes; `disconnected` comes too when a script's
`disconnect()` calls the connect off during the address lookup, or `start()` does for a profile whose
save did not load. It comes from the event loop.

## Embedding it: the main window's size

What an app gives the session is the main window, as a resize of the GUI's main window gives it: the
area a profile's scripts read with `getMainWindowSize()`. The rest is laid out inside it as the GUI lays
it out:

- The borders a script's `setBorderTop()`, `setBorderLeft()` and the like set, the edges an
  `Adjustable.Container` keeps for itself and an MXP internal frame each take their room from the edges
  of the area. Borders the profile's save holds are laid out once it has loaded, before any script runs.
- What they leave is where the main console's text goes, `mainConsoleTextRect()`, in pixels from the
  area's top left corner.
- The main console's grid, `mainConsoleGrid()`, is as many characters of its font as fit there, never
  fewer than 40 columns. The game is told it, if the profile has NAWS on and the game asks, unless the
  app gave `setGameScreenSize()` (below), and a script's `getColumnCount()` and `getRowCount()` read it. With no border set, the grid fills the area.
- Borders wider than the area leave the text no room, as in the GUI: `mainConsoleTextRect()` and
  `sysWindowResizeEvent` give a width or height of 0, never a negative one, and the grid stays at its
  40 columns, or 1 row.

There are two ways to give the area, and the later of the two holds:

- `setScreenSize(columns, rows)` gives it in characters of the main console's font, as a terminal does,
  and is what the runner gives from its terminal. A font change counts it again in the new font's
  characters, so the grid stays the terminal's.
- `setMainWindowSize(QSize(width, height))` gives it in pixels, for an app that draws the main console
  itself. A font change keeps the area and fits the new font's characters into it, so the grid changes.

An app that knows the size before it opens the profile gives it to `start()` as well, in
`options.mainWindowSize` (pixels) or else `options.screenSize` (characters): the area is laid out with
the font and borders the save left before the first script runs, so a script that fits its windows to
the main window as it loads reads the size the app shows, and is sent no `sysWindowResizeEvent` for it.
Given again once the profile has loaded, the same size changes nothing. A screen size of more than 65535
either way is refused; a main window that holds no character of the profile's font, or more than 65535,
is not taken, and `setMainWindowSize()` refuses it once the profile has loaded.

Either raises `sysWindowResizeEvent` with the text's width and height in pixels, as a resize of the main
window does in the GUI, and nothing when the size is the one already given; a border change raises it
too. Both are refused where `submit()` is, and for a size of no character, or more than 65535, either
way.

An app that draws the main console in a font of its own counts its columns and rows itself:
`setGameScreenSize(columns, rows)` tells the game (NAWS) that size from then on, in place of the grid,
with the same 40-column floor, wrap-width cap and 0.3 s settling as `setScreenSize()`. It changes
neither the area nor the grid, so a main window given with `setMainWindowSize()` keeps its size and
scripts read it; a later `setScreenSize()` still resizes the area. It is refused where `setScreenSize()`
is, and holds until the profile closes.

`mainConsoleAreaChanged` carries the grid and where the text goes when either changes: from a border, a
font change, either call, or a script's own `setMainWindowSize()`. Read both at `profileLoaded`; the
signal comes from the event loop, with both as they are then, and only when they differ from what the
app last had, so a script that sets a border twice in one turn sends one, and one that sets it and takes
it back sends none.

`mainBorderColor()` is the colour a script's `setBorderColor()` gives the room the borders leave around
the main console, which the GUI paints there and `getBorderColor()` reads: black until a script sets one.
Read it at `profileLoaded`; `mainBorderColorChanged` carries it when it changes, from the event loop and only when
it differs from what the app last had, as `mainConsoleAreaChanged` does.

A script's `setMainWindowSize(width, height)` sets its own profile's area in pixels, as the app's call
would, and answers `true`, or `nil` and a message for a size the app's call refuses.
`mainWindowResizeRequested` tells the app the size it asked for, from the event loop: an app that can
resize its window does so, and one that cannot gives its own size again, as the runner does for its
terminal. The app answers each request by giving the size its window has once it has resized, or would
not, even when that is the size asked for, from the signal's handler or later, once its window system has
answered. The session takes the next size the app gives after a request as its answer: a script that asks
again for the same size, as a `sysWindowResizeEvent` handler that keeps to a size does, is answered `true`
and nothing changes, as in the GUI when the window manager holds the window, until the app gives a size
with nothing asked for, or a script asks for another. A size given from the handler of a request that a
newer one has replaced is not laid out: the newer request's answer decides. An app that connects nothing
to `mainWindowResizeRequested` is not waited for, so a script's size holds until the app gives another,
as in the GUI. An app that is connected but does not answer a request has the next size it gives, such
as the player's resize, taken as the answer: until the app gives another size after that, a script
asking again for the size of that request is answered `true`, the app is not asked, and the area keeps
the size the app gave. Every other profile in the run keeps its own area.

The app's own chrome stays outside the area. Where the GUI's main window has a command line, button bars
from `tempButtonToolbar()`, a toolbar and docked user windows around the main console, an app that shows
its own gives the area without them, and gives a smaller one as they grow; the session does not take
their room from it, so what a script reads of the main window's size changes with them only when the app
gives a new one.

### What kind of main window it is

A script reads with `getMainWindowInfo()` what kind of main window it has: the size `getMainWindowSize()`
gives, in logical pixels (dp, CSS pixels), its size classes and orientation from that, whether the pointer
is a finger or a mouse and can hover, the screen's pixel ratio, and `pixelScale`, Mudlet's pixels per
logical pixel, by which the size is divided. `sysMainWindowClassChanged` tells it when any of those but
the exact size changes, after the `sysWindowResizeEvent` of a resize that changes a class. With nothing
given, the session reports a fine pointer that hovers and a ratio and a scale of 1. An app that draws the
main window other than at Mudlet's own size, as one that scales it to fit a phone does, says how:

```cpp
TMainWindowInfo::Device device;
device.pointer = TMainWindowInfo::Pointer::coarse;
device.hover = false;
device.devicePixelRatio = 2.625;  // the screen's density
device.pixelScale = 1.6;          // Mudlet's pixels per dp, as the app scales the main window
session->setMainWindowDevice(device);
```

`setMainWindowDevice()` may be called before `start()`: the session keeps it and gives it to each profile
it starts before its scripts run, so they read it from their first line; given later, a change of class
raises `sysMainWindowClassChanged` at once. It is refused where `setApplicationActive()` is, and for a
ratio or scale that is not a finite number above 0. A profile a script opens with `loadProfile()` is not
the session's, and measures its own.

A script's `setAdaptiveLayout(owner, true)` says it lays out for any shape of main window, as a web page's
viewport tag does: an app that otherwise gives scripts made for desktop windows a main window of another
shape than it shows, as Mudlet for Android gives a phone held upright a landscape one, gives an adaptive
profile its real shape with `setMainWindowSize()`. `adaptiveLayout()` is true while any owner has it on;
read it at `profileLoaded`, then follow `adaptiveLayoutChanged`, sent from the event loop and only when it
differs from what the app last had. A reset of the profile clears it, and its scripts declare it again as
they run.

## Embedding it: links in the main console and in windows

Each `TextRun` of `outputLine` and `lineShown` has a `link`: the id of the main console's link the run is
part of, or 0 for none. A line is split into runs where its link changes as well as where its look does,
so two links that touch and look alike are two runs. Links come from the game (OSC 8 and MXP `<SEND>`)
and from scripts (`echoLink()`, `echoPopup()` and the like, a trigger's included). An id names its link
while the main console still holds a line with it: the console reuses the ids of links whose lines it
has let go, so an app that keeps older lines than the console does should not rely on theirs.

`link(id)` says what a link offers, as the GUI shows it: its `tooltip`, as plain text; its `items`,
one for each thing it can run, each with the label the GUI gives it, and marked as greyed out where it
has nothing to run or as a separator where it has no label either; and `menu`, where the GUI's right
click lists the items, under `menuTitle` if that is set. A click follows the first item, or on a `local:`
link with a `menu` opens the menu. It also gives
the link's state (a `spoiler` and whether it is `revealed`, `disabled`, `concealed` by the game's OSC 8
visibility settings, which leave blanks in its place in the GUI, `visited`, and `selected` in its group),
and how the GUI paints the link in that state, which may differ from its runs as they were sent: a
`foreground`, `background` and `styles` that are empty where the run's own apply, the styles standing in
for the run's bold, italic, underline, overline and strike-out only. It is `nullopt` for 0, for an id the
main console no longer holds, as once an MXP `<EXPIRE>` has removed the link or its line has been
deleted, and with no profile open. It is a getter, so it may be called from any handler, `outputLine`'s included.

`followLink(id)` does what a left click on the link does, which runs its first item whatever that holds,
and `followLink(id, item)` what picking that item from its `menu` does; `item` indexes `items`. A spoiler
not yet revealed is only revealed (`revealedSpoiler`), and the next follow runs it; the revealed text is
not sent, so an app's copy of the line keeps the blanks it was sent with. A `disabled` link, or a menu's
greyed-out item, runs nothing (`disabled`), nor does a `concealed` one (`concealed`), which the GUI leaves
no way to click. A game's OSC 8 `local:` note is `disabled` too, as the GUI takes no click on it. A
`gmcp:` link or item while GMCP is off for the connection, or with no connection, sends nothing and
leaves the link as it was (`gmcpOff`). Otherwise the link is chosen in its selection group, deselecting the rest of an exclusive
group, and its command or function runs before `followLink()` returns (`ran`); a `send:` link sends, a
`gmcp:` link sends its GMCP message, and a web link opens through `QDesktopServices::openUrl()`, which an
app can route with `QDesktopServices::setUrlHandler()`. A `local:` link with a `menu` runs nothing without
an item, as the GUI's click only opens the menu, so the app shows `items`; an item picked straight after
leaves the selection that follow changed. Where a command raises a Lua error the result is `failed`, and
`errorString()` gives Lua's message. The link is `visited` after either. `noSuchItem` is for an item the
link does not have, `unknown` for an id the main console does not hold, as once a game's OSC 8 visibility
settings have deleted its line, and `refused` for where `submit()` is, a handler included.

`linksChanged(profile, links)` names the links whose `link()` may have changed, once per pass of the
event loop, each id once: one followed (by `followLink()` or a script) and now `visited`, chosen or
deselected in its group, a spoiler revealed, one a game's OSC 8 visibility settings concealed or revealed,
one a game's MXP `<EXPIRE>` removed, and every link on a line that went. A line goes by a script's
`deleteLine()` or `clearWindow()`, or by an OSC 8 concealment that deletes the whole line, which names the
line's other links as well as the one followed. `link()` gives `nullopt` once no line holds the link, so
one that runs on over a line still held is named and still given. The app reads `link()` again for
each; an id may be one it was never sent, as where a trigger deletes the line the link arrived on. Hover
is not sent, the pointer being the app's own.

The trimming of the main console's oldest lines, as its buffer fills, is not told: no signal names the
lines it lets go, and the app has each of them, with its links, from `outputLine` and `lineShown`, to
keep for as long as it likes. Nor does it name their links. The console lets go of the links that no
line holds any more each time a quarter of its buffer has been trimmed, and `linksChanged` names those
then, after which `link()` gives `nullopt` for each at once. Until then, `link()` of a link that only
trimmed lines held gives `nullopt` too, but reads the whole buffer to find that out.

A mini console or user window has links of its own, from `echoLink("name", …)` and the like, which the
runs of `windowLines()` name (see "Reading a console's text"). Each console counts its own ids, so an id
means a link only together with its window: `windowLink(window, id)` and `followWindowLink(window, id)`
or `followWindowLink(window, id, item)` are the calls above for a link of that window, and with `"main"`
or no name they are the calls above. They answer `nullopt` and `unknown` for a name `windowLines()`
refuses. A hidden window's link is still followed, as only the app knows what its pointer can reach.
There is no `linksChanged` for a window: a link of it followed, revealed or chosen names the window in
`windowTextChanged`, and the app reads `windowLink(window, id)` again for the runs it shows. A game's MXP
`<EXPIRE>` expires only the main console's links, in the GUI too, so a window's links stay as they are.

`pointer()` opens no menu: a right-button release over a console's text raises nothing and shows nothing,
so the menu the GUI opens there is the app's to show, and these calls are all it needs. The app knows which
run its pointer is over, as it drew them, and so the link. Over a link whose `menu` is set it lists the
`items` of `windowLink(window, id)`, under `menuTitle`, and a pick is `followWindowLink(window, id, item)`.
Over a spoiler not yet revealed the GUI's right click only reveals it, which `followWindowLink(window, id)`
does; over a `disabled` link, or one whose `menu` is not set, it opens nothing. Anywhere else on the text
the GUI opens the console's own menu, to copy, select and search, which is the app's to offer over the text
it drew; the entries a script adds to that menu with `addMouseEvent()` are not listed for the app.

## Embedding it: Markdown from the game

A game that follows the [Markdown Text for MUDs](https://wiki.mudlet.org/w/Standards:Markdown_Text_for_MUDs)
standard can send headings, lists, quotes, code, tables and collapsible sections. The main console shows them in
its grid, with markers taken out and bullets, bars and padding drawn in, and `outputLine` ends, and `lineShown` ends
after its `lineIds`, with the line's `THeadlessSession::MarkdownBlock`, the fields `getMarkdownBlock()` gives scripts but for the text
and links, which the signal's text and runs carry. An app that lays Markdown out itself reads it there:

- `kind` is `none` for every line that is not Markdown: a prompt, a line shown before the rest of it arrived, and
  any line a script or trigger wrote. On `lineShown` a table line a trigger wrote into has `none` too, as does a
  line it wrote into where the console drew in front of the text; other lines keep their block.
- `contentStart` and each cell's `start` count in the `text` sent with it, as a run's `start` does, so
  `text.mid(contentStart)` is the line without what the console drew in front of it.
- `level` is a heading's, 1 to 6. `quote` and `list` are how deep the line is in quotes and lists, and `section`
  in collapsible sections. An item has a `marker`, bullet or ordered, its `number` if ordered, and a `task` if it
  is a task. A summary line opens a section, and `open` says the game sent it open. A code line has the
  `language` its block named.
- A table's lines share `table`, its header line holds `align`, and a row's `cells` index its text. Rows come
  once the table is complete, or the game has been quiet a moment, after which later rows come one by one. A
  row's `row` is its place below the header, from 1, counting every row the game sent, so a band drawn on even
  rows stays put when lines are trimmed or gagged.
- `grid`, `stripes` and `rowHeaders` are the [table hints](https://wiki.mudlet.org/w/Standards:Markdown_Text_for_MUDs#Table_Hints)
  of the line's message: `unset` or false when the game sent none or a value the standard does not define.
  `getMarkdownBlock()` gives scripts the same as the strings `grid` and `stripes` and the number `rowheaders`.
- `message` names the message the line is part of, with its `id` and its `mark` as the line is sent.
  `markdownMarkChanged(profile, message, mark)` tells of a later change to that mark, for a message whose lines
  the console no longer holds too. Key messages by `message`: a later message can take an `id`, and a change no
  longer arrives once that happens, once 256 newer ids push it out, or once the connection is renewed.
- Inline code is a run with `TextStyle::Code`; the lines of a fenced block are `kind` `code`. Links are runs, as
  for any line, under "links in the main console and in windows" above; one Mudlet refuses, as with OSC 8 links
  turned off, arrives as plain text.

## Embedding it: the 2D map

`renderMap()` draws the profile's 2D map onto a `QPainter` at the size given, as the GUI's mapper
shows it: the area of the player's room, centred on that room (or, with `mapCenterSmallAreas` on in
`Mudlet.ini`, on an area that fits), at that area's zoom, with the player's marker, the profile's
mapper settings and the map info box. A script opens the map first, as with `openMapWidget()`;
until then it is false with the reason in `errorString()`, as it is for a painter that is not active
and for a size under 10 by 10 pixels, which the GUI draws nothing in.
As the GUI's does, a draw that moves to another area raises `sysMapAreaChanged`. The map info box runs
the profile's Lua, so the call is refused where `submit()` is, from a handler of `outputLine` and the
other signals sent in the middle of a write.

The map's outlines, line weights and the room size below which a room's border fades and then goes are
in pixels, so a small window an app shows enlarged would have its rooms drawn as tiny rooms magnified:
filled dots for the levels above and below, rooms without borders, thinner exits. Such an app passes
`renderMap()` a `layoutScale`, how many of the units it lays its own maps out in make one of the
window's pixels, from 1 to 16: the map is laid out at the size times that and drawn scaled down to the
size, so its rooms look as on a map laid out at that larger size. The zoom, the rooms across the narrow
side, is the area's as before, and `mapPointer()`, `moveMapView()` and `mapView()` keep to the size's
pixels.

`mapRepaintRequested` says when the GUI would draw the map again: a script opened the map, showed it
again or replaced it with an embedded mapper, the player moved or a script centred the map, the map
loaded or changed, or its zoom, colours, settings or info box did. It comes once a turn
of the event loop however many changes there were, while a script has opened a map, even one it has
since closed, and from the event loop, so a handler may call `renderMap()` at once. Only the 2D map is drawn; there is no
3D view.

`mapPointer()` is the GUI's mouse on the map, at a position in what `renderMap()` last drew, so the map
is drawn before it is clicked. A move or `centerview()` the app has not drawn yet does not change what
the pointer lands on, as the GUI's mapper moves its view only as it draws. A left press selects the
room under it, Ctrl and Shift adding to the selection as in the GUI, and a press away from the rooms
clears it; `getMapSelection()` reads it. Any press raises `sysMapWindowMousePressEvent`. A left
`doubleClick`, sent after the press that began it as Qt sends a `MouseButtonDblClick`, speedwalks to
the room under it as the GUI's does, with the profile's `doSpeedWalk()`. A `wheel` turn zooms the shown
area about the pointer, with Ctrl five times as fast and `invertMapZoom` in `Mudlet.ini` read as the
GUI's preference sets it. What the GUI does with a right press, a drag or a release, its menus, moving
rooms and labels and sizing a selection, stays the GUI's. It is false, with the reason in
`errorString()`, before the map is drawn, for a double-click of another button, for less than half a
notch of the wheel and for a wheel turn on a map whose last draw showed no area, as one with no rooms
does, and it is refused where `renderMap()` is. Once the map is drawn, and while its window is `shown`,
`getMousePosition()` follows each `mapPointer()` call, even one the map does nothing for: the `position`
is taken as that point of the `mapper` window among `scriptWindows()`, which the GUI's map fills from its
top left, so the app draws the map at that window's size for the two to agree. `getMapMousePosition()` reads
the map coordinates at the last such point, and at the last `move` over the `mapper` window with no button
held; a `leave` of that window, hiding the map and a map cleared or loaded make it nil until the next.

`moveMapView()` is a drag and a pinch on a touch screen, which the GUI's mouse has no way to give: it moves
what the script's map (`MapTarget::script`) or the app's own (`MapTarget::app`) last drew by a distance in
its pixels, then zooms it by a factor about a point, which stays under the fingers, from 3 rooms across the
narrow side to `mapView()`'s `maxZoom` (half as much again as the area's widest side, at least 30 rooms), as
the area's zoom, as the wheel sets it. The next draw lays it out, as for the wheel, and `mapRepaintRequested`
follows each call. A move that leaves the view off the player, as a pan or a zoom about a point other than the
middle does, stops the map following the player until the player moves to another room, as the GUI's pan
does, or until `followPlayerOnMap()` centres it on the player again. `mapView()` says what the last draw laid
out, for an app to keep what it draws over the map, and a gesture still under way, in step with it: the area
and level, the zoom and its limits, whether it follows the player, the player's room (the map's first room while
the player is in none, as the GUI's map takes it), a room's cell in pixels
and the rooms of that area and level it drew, each at its middle, at most 500, those nearest the middle where
there were more, and the levels of that area that have rooms. Both calls are false, with the reason in `errorString()`, where `mapPointer()` and
`appMapPointer()` are, and for a map whose last draw showed no area; `followPlayerOnMap()` also for a map with no
rooms.

An app that shows the map info box itself, in its own text, calls `setMapInfoPainted(false)`: `renderMap()` and
`renderAppMap()` then leave the box out, and `mapInfo()` gives what a map's last draw would have painted, the
part of each contributor the profile has enabled (the built-in ones and those of `registerMapInfo()`) with its
text, bold, italic and colour, in the box's order, and the box's background. The contributors run at each draw
as before, a script's in Lua, so `mapInfo()` changes only with a draw, and `mapRepaintRequested` says when.

`showMapLevel()` and `showMapArea()` are the GUI's level buttons and area box for those maps. A level is one of
the area's that has rooms, shown about the same point; an area is shown following the player where they are in
it, else about the room nearest the middle of the level shown, or of its level with the most rooms where it has
none on that one. Either leaves the map off the player as a pan does, and an area shown on the script's map raises
`sysMapAreaChanged` as the area box does. They are false, with the reason in
`errorString()`, where `moveMapView()` is (`showMapArea()` also when the last draw showed no area), and for a level
or an area with no rooms. `centreMapOnRoom()` centres the script's map on a room as choosing it in the GUI's map
search does, leaving the map off the player and the selection as it was in the room's area; it is false before
`renderMap()` has drawn a map a script opened, where `submit()` is refused, and for a room not in the map.
`walkToRoom()` walks to a room as a double-click on it does, with no map drawn: it is false for a room not in the
map and with no room for the player. `roomInfo()` gives a room's name, area,
coordinates and exits (the twelve directions, then the special exits, each with the room it leads to and whether it
is locked), and `steps`, the fewest exits from the player's room by rooms and exits that are not locked, as the
speedwalk goes, or -1 for none; `findRooms()` gives each room found its `steps` too, and whether it is in the
player's area. `mapAreas()` lists the areas that have rooms, by name.

The map can be edited with no T2DMap, as the GUI's mapper edits it in its editing mode and the Lua API in any:
`roomInfo()` also gives a room's symbol, environment and the colour that draws it, weight and lock, and `editRoom()`
sets any of those, its name and its place; `setRoomExit()` leads one of a room's twelve exits to another room, or
removes it, both ways if asked, and `lockRoomExit()` locks it; `addRoomBeside()` makes a room one place from
another, in its area, with exits both ways; `deleteRoom()`, `setPlayerRoom()` and `renameArea()` do as
`deleteRoom()`, `centerview()` and `setAreaName()` do. `mapEnvs()` lists the environments a room can be given, with
their colours, as the GUI's room colour dialog lists them: the profile's sixteen colours as 257 to 272, and those a
script or the player added. Each edit marks the map unsaved and draws it again, and is false, with the reason in
`errorString()`, for a room or area not in the map or an edit it cannot take, changing nothing.

`setMapViewOnly()` switches the map between viewing and editing, as the item of the GUI map's menu does, and
`mapViewOnly()` reads which it is; a new profile's map is view-only, and the profile saves it. Scripts hear
`mapModeChangeEvent` with `"viewing"` or `"editing"` before the call returns, then the session emits
`mapViewOnlyChanged` and asks for a repaint, as the room's name in the map's info box is trimmed of trailing
punctuation only while viewing. Editing itself, moving rooms and labels with the mouse, stays the GUI's:
what the switch changes here is which held-button moves `pointer()` refuses on the `mapper` window (see
"The windows scripts make"). It is false while no map is shown, none opened yet or the one there closed
or hidden and no secondary map view (`createMapView()`) open either, as the GUI's item is on each map,
and refused where `renderMap()` is; asking for the mode the map is already in is true and raises
nothing. Each map and each secondary map view a script opens in a profile that was saved as editing
raises `mapModeChangeEvent` with `"editing"` as the GUI's does: before the map is there, so its handler
finds no mapper yet (`getMapZoom()` gives nil), and before `mapOpenEvent`. No `mapViewOnlyChanged` comes
for that, so read `mapViewOnly()` at `profileLoaded`.

A `mapModeChangeEvent` handler that itself opens or makes a map while one is being made ends differently
here, as the GUI orphans a mapper or crashes there. One that calls `createMapper()` during
`createMapper()` leaves its own mapper, where the GUI keeps the outer call's; one that calls
`openMapWidget()` or `loadMap()` during `createMapper()` makes that call refuse, where the GUI ends
with both a map widget and a mapper; one that calls `createMapper()` during `openMapWidget()` leaves
that mapper, with `mapOpenEvent` raised once for it and once more as `openMapWidget()` ends, and a later
`openMapWidget()` refuses; and one that deletes the user window the mapper is for makes `createMapper()`
refuse at once.

## Embedding it: the windows scripts make

An app has a UI of its own, so it draws the windows a profile's scripts make as well as the main
console: mini consoles, user windows, labels, command lines, text edits, scroll boxes and the mapper's
place. Mudlet draws none of them. The session gives the app what it needs to draw them as the GUI would,
and the app draws what that says, as it draws the main console from `lineShown`.

`scriptWindows()` lists them as `ScriptWindow`s, each with:

- its `name` and `kind`;
- its `parent`: the user window or scroll box it is in, or, for a console's own command line from
  `enableCommandLine()`, that console, whose name it shares; empty for the main window's area, which is
  what an app gives with `setMainWindowSize()` (see "Embedding it: the main window's size"), and for a
  dock. Its `parentKind` says which kind of window that is, as a scroll box may share its name with a
  user window or console;
- `inDock`, set for a dock: a user window, or the map `openMapWidget()` opened. In the GUI these are
  docks beside the main window's area, docked or floating, not windows in it, so nothing in the area is
  under or over them;
- its `geometry` in its parent's pixels, and a dock's in the main window's. With no dock layout to put
  it in, a user window is at the main window's top left, at the size the main window had as the user
  window opened, or, if the app had given no size by then, at the one made up from the main console's
  grid, and it stays so as the main window changes size, until the app places it with
  `setUserWindowGeometry()`. A console's own command line has none, as the console lays it out along its
  bottom;
- `visible`, its own flag, as `hideWindow()` and `showWindow()` set it, and `shown`, whether it shows:
  visible, and so is each window it is in. Hiding a user window leaves the labels in it visible, but not
  shown;
- `stackOrder`, from 0 among the windows of one parent, a higher one drawn over a lower one. One made
  later, raised with `raiseWindow()` or moved into the parent with `setWindow()` is higher; one lowered
  with `lowerWindow()` goes below the rest. The docks count from 0 among themselves, apart from the
  windows of the main window's area;
- the `background` colour of a console, or of a label from `setBackgroundColor()`, and the `font` a
  console, label or text edit draws its text in. The other kinds have an invalid colour and a default
  font.
- for a user window, its `dock`: whether the player may dock it (`autoDock`), the `area`
  `openUserWindow()` asked for, whether it is `floating`, and its `title`, as `openUserWindow()` and
  `setUserWindowTitle()` gave them. Where the app docks it is the app's: `setUserWindowGeometry()` takes
  no area, so `area` stays what the script asked for. The other kinds have none.
- for a mini console or user window, how it is scrolled: `scrolledBackTo`, the row a script's
  `scrollTo()` or the app's wheel through `pointer()` left it at, as `getScroll()` gives it, and none
  while it follows new lines. Scrolled back, the GUI splits the console in two: the upper pane shows the
  rows of `windowLines()` that end just above that row, and the lower one the last rows, as they arrive.
  `grid` is the columns and rows of text the upper pane has room for, as `getColumnCount()` and
  `getRowCount()` give them, so the whole console while it is not scrolled back and about three quarters
  of its height while it is. `scrollBar` is whether `enableScrollBar()` asked for one, and `timeStamps`
  whether `enableTimeStamps()` has each row's time shown beside it. The other kinds have none of these.
- for a command line, its `styleSheet`, as a script's `setCmdLineStyleSheet()` gave it (Geyser's
  `CommandLine` calls it from `setStyleSheet()`, and `MiniConsole` from `setCmdLineStyleSheet()`),
  which the GUI's command line takes as its widget's sheet; empty until a script sets one, and for the
  other kinds. The main command line's sheet, `setCmdLineStyleSheet()` with no name or `"main"`, is not
  here: that line is the app's own input line.

The list has parents before the windows they hold, and each parent's windows from the lowest up, the
main window's area's before the docks, so an app that draws it in order draws each window over what it
should cover. `scriptWindow(name)` reads one,
the first of that name, and `scriptWindow(name, kind)` the one of that kind, as a console's own command
line has its console's name. Neither lists buffers, which are never shown. Both are empty with no profile open, and may be read from anywhere, a handler of the session's
signals included.

When a script deletes a user window, the windows it held go on as in the GUI, where the dock is only
destroyed once control is back in the event loop: until then they keep their names, scripts can still use
them, and the sheet and font the window gave them, but they are not shown and the list leaves them out, as
they are in no window an app can show. One a script moves out with `setWindow()` before then stays, and
is listed again where it went; the rest go when the session's event loop next runs.

The frames a game opens with MXP's `<FRAME>` are in the list too, as kind `mxpFrame`. A frame is a mini
console in all but who made it: `windowLines()` reads the text a `<DEST>` sent it, `windowTextChanged`
names it, its links are read and followed and the wheel scrolls it, the same way. Its `geometry` is its
console's, under the frame's tab header where it has one, in the main window's area or, for a frame
opened inside another, in that frame, which is its `parent`. An `EXTERNAL` frame is a window of its
own, so it has `inDock` set, no place and only a size, like a user window the app has not placed; a
press on it goes on to the main console as the GUI's does, and it and `getMousePosition()` take the
frame as sitting at the main area's top left corner. An internal frame given a `TITLE`, not `FLOATING`,
and laid out at least 50 pixels tall (or sized in characters) has a tab header, which the GUI draws along
the frame's top, in the 30 pixels above its console: its `frameTabs` lists the pages, the frame's own
console first, each by the name of the frame it shows and the `title` on its tab (a `DOCK` frame's
`TITLE`, or its name), with `current` the index of the one in front. Each page is an `mxpFrame` of its
own, and of those still under the header only the one in front is `shown`, at the place and size of the
console under the header; a page behind keeps the size it last had until it comes forward. The header is
drawn whatever its own frame's `shown` says, as a script hiding the page in front with `hideWindow()`
leaves it: `frameTabs.shown` says whether a player can see and click it, which they cannot inside a
hidden `EXTERNAL` frame or on a page behind another tab. A page whose console a script moved out or
deleted keeps its tab, which the GUI leaves empty. A page, and a frame with no header, has no
`frameTabs`, nor has a frame whose own console a script moved out with `setWindow()` or deleted, though
the GUI goes on drawing its header. `selectFrameTab(page)` is the player's click on a tab: it brings that
page forward, and `scriptWindowsChanged` names the header's frame and the pages, and frames in them,
whose `shown` changes. As in the GUI no event is raised. It is false for a name that is no page of a
header, for a header whose `frameTabs` is not `shown`, whichever page is asked for, for a header that has
no `frameTabs`, its frame's own console being moved out or deleted, and where `runLua()` is refused; else
it is true, changing nothing for the page already in front. A frame's `<DEST … EOF>` empties it and
`<DEST … EOL>` drops its last line before the text that follows, so however much one packet brought,
`windowTextChanged` names the frame once and `windowLines()` then has only what is left.
`setMainWindowSize()` does not lay the frames out again: they move as the game opens and closes them.

A Geyser gauge, button, or container is not a window of its own: it is the labels and windows it is made
of, so a gauge is its `_back`, `_front` and `_text` labels, which the list has as any other.

`scriptWindowsChanged(profile, names)` says when to read them again: the names, sorted, of the windows
whose `ScriptWindow` differs from what the list gave at `profileLoaded` or at the last of these. A window
deleted is gone from the list. Those whose `stackOrder` moved as another was made, deleted, raised or
lowered are among the names. It comes from the event loop once a turn, however many calls in it changed
the windows, so a script that makes a gauge and places it is one signal, and a call that changed nothing,
such as a `moveWindow()` to where the window is, sends none. A console is named as it is scrolled too, by a
script, the wheel, a `clearWindow()`, which has it follow new lines again, or its oldest rows being
trimmed under the row it is scrolled back to.

`labelContent(name)` is what a label shows, beside the place, colour and font its `ScriptWindow` has:

- `text`, the rich text `echo()` or `setLabelText()` gave it as Qt's rich text, with its links styled as
  `setLinkStyle()` asks. A Geyser label's alignment and text colour are in this markup;
- `image`, the file `setBackgroundImage()` gave it while it shows, with `svg` set for an SVG one, which
  is drawn under the text in `svgTint`, `svgRotation`, `svgShearX` and `svgShearY`. A raster image takes
  the text down, as it does in the GUI;
- `movie`, the file `setMovie()` gave it, while that shows in place of the text, with `moviePaused` as
  `pauseMovie()` and `startMovie()` leave it, and set too once the movie has played to its end, `movieFrame`,
  the frame a paused movie shows, which
  `setMovieFrame()` may have jumped to, and -1 while it plays, `movieSpeed` in percent, as
  `setMovieSpeed()` gave it, and `movieSize`, the size `scaleMovie()` gave it, invalid for the file's own;
- `toolTip` and `toolTipDuration`, in seconds, 0 for the platform's own;
- `cursor`, unset for the parent's, or the shape `setLabelCursor()` gave it, or `Qt::BitmapCursor` with
  `customCursor` and `customCursorHotSpot` from `setLabelCustomCursor()`;
- `accessibleValue`, as `setLabelAccessibleValue()` gave it: `value`, from `min` to `max`, which a screen
  reader reads as a progress bar's, and none for a label without one or that `accessibleButton` says is a button. `Geyser.Gauge:setValue()` and `setGauge()`
  give it to the gauge's back label, so an app that draws the gauge has its value without reading the front label's
  width;
- `clickThrough`, as `enableClickthrough()` sets it;
- `accessibleName` and `accessibleButton`, what a screen reader says for it and whether it is told it is
  a button;
- `liveRegion`, as `setLabelLiveRegion()` gave it: `off`, or `polite` or `assertive` for a label whose
  new text a screen reader is to announce as ARIA's `aria-live` does. The GUI announces it itself, and only
  while the profile's `accessibleLabels` setting (`getConfig()`) is on; with no widget, announcing is the
  app's to do;
- `styleSheet`, as `setLabelStyleSheet()` gave it. Mudlet does not interpret it for the app: drawing what
  it says is the app's to do, or not.

A sheet a script sets on the whole profile (`setProfileStyleSheet()`) or on a user window
(`setUserWindowStyleSheet()`) reaches the labels and mini consoles inside it as it does on the desktop, for
what scripts read back: a label's text and `getLabelSizeHint()`, a mini console's font, columns and rows.
The label's own sheet wins where both speak. Rules are matched as Qt matches them: on the widget's class, name
and state, on what it is inside (`QDockWidget QLabel { … }`, `#MainFrame > QLabel { … }`), and on its properties
(`QLabel[text="…"] { … }`). The properties known are `objectName`, `class`, a label's `text`, the main console's
`HostName` and a user window's `floating`; a rule that names any other reaches nothing. The same matching gives a
command line or text box its size limits from its own sheet, and a user window's title from a
`qproperty-windowTitle`.

The profile's sheet gives the main console's text a font as it gives a mini console's: `getFontSize("main")`,
and the columns and rows the main area holds when the app has given its size in pixels, follow it. The
profile's display font (`getFont("main")`, the main console's `sysFontChangeEvent`) stays the one scripts set,
where on the desktop a rule that styles the main console itself changes it too. A rule that reaches a console
itself (`TConsole { … }`, and `QWidget { … }` or bare declarations, which reach its text too) lies over each
font a script then sets on that console, and its text keeps that font once the sheet is cleared, until a
script sets another, as on the desktop.

A change to any of these names the label in `scriptWindowsChanged`. It is empty for a name that is not a
label's.

`textBoxContent(name)` is what a text box from `createTextEdit()` holds, beside the place and font its
`ScriptWindow` has, for the app to draw as an editable box of its own:

- `text`, what `getTextEditText()` reads: as `setTextEditText()` or `clearTextEdit()` left it, or as the
  player typed it;
- `readOnly`, as `setTextEditReadOnly()` gave it;
- `placeholder`, as `setTextEditPlaceholder()` gave it, shown while the box is empty;
- `styleSheet`, as `setTextEditStyleSheet()` gave it, which Mudlet does not interpret for the app, as a
  label's;
- `tabMovesFocus`, as `setTextEditTabMovesFocus()` gave it: Tab moves on to the next control rather than
  typing a tab.

A script's change to any of these names the box in `scriptWindowsChanged`. It is empty for a name that is
not a text box's.

`setTextBoxText(name, text)` is what the player has typed in it so far, the whole of the box's text, which
a script's `getTextEditText()` then reads. The GUI's box gives Mudlet its text as it changes and raises no
event for that, so neither does this; nor is it told back in `scriptWindowsChanged`. It is false for a name
that is not a text box's, for a box that is read-only or not `shown` in `scriptWindows()`, which a player
could not type in, though a script still sets its text, and where `runLua()` is refused.

### Reading a console's text

`windowLines(window, first, count)` gives the text of a mini console or user window, for the app to draw
in the place its `ScriptWindow` has: up to `count` rows from row `first`, as a `WindowText` with the
`lineCount` of rows the console holds, the row its `lines` start at as `first`, and the `lines`. A row is
a line of the console's buffer after its wrap, which is what the GUI paints on one screen row and what a
script's `getLines()` counts, from 0. The last row is the one the next write carries on, empty after a
line feed, so `lineCount` is one more than a script's `getLineCount()`, and a cleared console has that one
empty row. Each `WindowLine` has:

- its `text`, `isPrompt`, `runs` and `arrivalMSecs`, as `outputLine` gives them for the main console. A
  run's `defaultForeground` and `defaultBackground` are the console's own colours, the background being
  its `ScriptWindow`'s, and its `link` is a link of that console;
- `wrapped`, set where the row carries on from the one above, which the console's wrap split it off; such
  a row has the time of the line it came from.

The range is cut to the rows there are, and a `first` below 0 counts back from the end, so
`windowLines(name, -40, 40)` is the last 40 rows. A hidden console keeps its text and is read all the
same. `"main"`, or no name, reads the main console, for an app that redraws its scrollback; what it shows
as it arrives is still `lineShown`'s to tell. It is empty with no profile open and for any other name: a
label, a scroll box, a text edit, the mapper and a buffer from `createBuffer()`, which is never shown. It
may be called from anywhere, but from a handler of
`outputLine` or `lineShown` the main console's last row is in the middle of its commit.

`windowTextChanged(profile, windows)` says when to read them again: the names, sorted, of the mini
consoles and user windows whose rows may differ, hidden ones included. A script edits such a console in
place, with `moveCursor()` and `insertText()`, `replace()`, `deleteLine()` or `clearWindow()`, so there
is no stream of its lines as the main console has: the app reads the rows it shows again. A link of the
console changing, as when it is followed, names it too. It comes from the event loop once a turn, however
many writes the turn made, so its handler may call the session, and a clear and what was written after it
are one signal, read as they ended up. For a window made and written to in one turn it follows the
`scriptWindowsChanged` that lists the window. A new console is named even with nothing written to it,
as one a script deleted and made again in the same turn, in the same place, is not named in
`scriptWindowsChanged`, yet its rows and its links' ids are gone. A window written to and deleted in the
same turn is not named, and the main console never is: `outputLine`, `lineShown`, `localText` and `mainConsoleCleared`
tell of it. A console's `setBackgroundColor()` is `scriptWindowsChanged`'s to tell, after which
`defaultBackground` is against the new colour.

The app places user windows, as the GUI's dock layout and the player do. `setUserWindowGeometry(name,
geometry, floating)` says where it put one, in the main window's pixels, and whether it floats. A new
size raises `sysUserWindowResizeEvent` and `handleWindowResizeEvent`, as the GUI's dock does, at once
while the window shows or as it next shows, and is what `getUserWindowSize()` and `getWindowGeometry()`
then give; a move alone raises nothing. If a handler of that event takes the window away, or opens
another of its name in its place, which the app has not placed, it returns false. `closeUserWindow(name)`
is the dock's close button: the window is hidden, as `hideWindow()` does, until a script shows it again.
Both are refused where `runLua()` is, and for a name that is not a user window's.

The app's mouse reaches the windows through `pointer(window, event)`, with a `WindowPointerEvent` (the 2D
map takes its own `MapPointerEvent` through `mapPointer()`, as "Embedding it: the 2D map" says) in that
window's pixels: its `type` (`press`, `release`, `doubleClick`, `move`, `enter`, `leave` or `wheel`),
`position`, the `button` that changed, the `buttons` held after it, which for a press or double-click
include its own `button` whether or not the app gives it, the `modifiers` and, for a wheel, the
`angleDelta` in eighths of a degree. `"main"`, or no name, is the main console, as the Lua window
functions take it, and its `position` is in the pixels of the main window's area, where its labels are
placed, not of `mainConsoleTextRect()`. On a label it runs the callback `setLabelClickCallback()` and its
siblings gave for that type, with the event table the GUI's gives, and a double-click with no callback of
its own runs the click one. As the GUI's mouse does, an event at a label the pointer was not over first
leaves the one it was over and enters this one, a `leave` goes only to the label the pointer is over, and
a label `enableClickthrough()` set passes the event to what is under it in the same parent, or to the
console or user window that parent is; a dock is never under a window of the main window's area. A label
deleted and made again under its name is a new one, which the pointer has not entered. A press or release
raises `sysWindowMousePressEvent` or `sysWindowMouseReleaseEvent`, with the button's number, the point
and the window's name, where the GUI's does: on a user window or the main console itself, and from a mini
console, or a label with no callback for it, on the console or user window it is in, at the point in that
one. A right-button release raises nothing where the press was on a console's text, a mini console, a
user window or the main console inside its borders, or with no press before it is over that, as the GUI
opens that console's menu instead; one on a scroll box's own area or the main console's borders is
raised. A right-button release on a label with neither a click nor a release callback raises nothing where
it is over a console's text either. A double-click raises a press,
and a wheel scrolls the console it turns over, three lines a notch, one with Shift and half the console
with Control, and does nothing over a scroll box's own area. As Qt's implicit grab, a press of a button
with no other held gives the window that took it, which for a click-through label is what is under it,
every move with a button held and the release, wherever the pointer is, until a release leaves no button
held, a move comes with none held or another such press comes: the `position` may be outside the window,
and the app may name the click-through label the press went through instead, even once it has gone, for
a `position` from where it was at the press. Meanwhile an `enter` or a
`leave` is taken and runs nothing, and a `wheel` goes to the window it turns over without entering or
leaving a label, as Qt sends them. A release that ends the grab away from a label leaves it, as Qt does.
If a label hid, even to show again, or moved into another window, or the window went or was made again
meanwhile, as a label's own click callback may do, Qt has dropped the grab, so the moves and the release
the button held are taken and run nothing, whichever window the app names. A label keeps the grab as the
window it is in hides or moves, as Qt's grab is on the label itself, and its leave comes with
the release or with the next `pointer()` call. A
mini console, user window or scroll box keeps it as it hides or moves too, as Qt's grab is on a widget
inside it, and the release goes to the window it is in by then. A release with no grab held is still
taken, where Qt sends it nowhere, so an app that missed a press is not refused for it. A label that hides
under the pointer has its leave with the next `pointer()` call, even one that is refused, where Qt sends
it as the label hides, and what was under it is entered as the app next names it. A `leave` at a
click-through label leaves the label the pointer was over through it, whatever its `position`. Three
things differ from the GUI: a press of a button other than the left or middle one on a console's text is
raised once, where the GUI's raises it a second time, on the same main console or user window or, for a
mini console, on the mini console too; a point in a scroll box is taken as if the box were not scrolled and had no frame; and a
right-button release over a mini console's or user window's own command line, or over the main console's
scroll bar, is taken as over its text, where the GUI's opens no menu and raises the release. A callback's
Lua error goes to the error console, as the GUI's does, and `pointer()` still returns true. It is refused
where `runLua()` is, for a name no window has, for another window than the one a held button is on or the
click-through label its press went through, and, but for a `leave` or what that grab takes, for a window
that is not `shown` or a `position` outside it, which the GUI's mouse could not reach; a `leave` is taken
for a hidden window, as Qt sends one to a widget that hides under the pointer. Once the click-through label
a held button's press went through has gone, a press, move or release while the button is held, or an
`enter` or a `leave`, naming it is still taken until the grab ends, and any other event naming it is
refused. On the `mapper` window a `press`, `doubleClick` or `wheel` is `mapPointer()`'s at that
`position`, as the GUI's map fills its window from the top left, reached through a click-through label
over it too. What the GUI's map ignores is taken and does nothing, where `mapPointer()` is false: a
`doubleClick` with any button but the left alone held (`mapPointer()`, which has no `buttons`, takes its
`button` as the only one held), less than half a notch of the `wheel` and a `wheel`
turn on a map showing no area. It is false, with the reason in `errorString()`, with no map open, before
the map is drawn, and while the map was last drawn at another size than its window has, as after a script
resized the mapper and before the app drew it again, when the `position` would land on other rooms; the
button of a press the map refused is still held, and `getMousePosition()` has followed it. A `move` with
the left or middle button held is false too, and with any button held while the map is being edited: in the
GUI it pans the map, drags out a selection or moves rooms or a label, and the map's drags stay the GUI's.
Any other `move`, a `release`, an `enter` or a `leave` there is taken and does nothing.
`getMousePosition()`
answers with the last point a `pointer()` or `mapPointer()` call took, in the main window's area, other
than a `leave`'s, whether or not a window ran anything for it, as for the moves of a grab Qt has dropped, from where the
window was at the press if it has gone since, and with nil and
"the profile has no main window" until the first.

`pointer()` runs a label's callbacks, not the links in its text: Mudlet lays out no rich text for a label, so
the app finds the link the player tapped and passes it to `followLabelLink(label, href)`, which follows it as
the GUI's label follows a click on it. The link is marked visited where `setLinkStyle()` gave the label a
visited colour, which restyles its `text` and so names it in `scriptWindowsChanged`, for an anchor the link
style reaches: `<a href="...">` or `<a href='...'>`, with no entity in a double-quoted `href`, as the visited
links are compared with the `href` as written, in a label where `containsAnchorTag()` finds a link. Then a
`send:` link's text goes to the game through the aliases, a `prompt:` link's text replaces the main command
line's, which `commandLineTextRequested` tells, an `http:` or `https:` link opens through `QDesktopServices`, a
`javascript:` link, or one of any other scheme that is not a Lua method call, such as `mailto:` or `ftp://`,
runs nothing and is noted in the error console, and anything else runs as Lua, all before it returns. The scheme is
read as a browser reads it, in any case and without the whitespace around the `href`, and a `send:` or
`prompt:` link's text keeps a trailing space. It returns `ran`, or `failed`, with `errorString()` saying why,
for a Lua error, a link not run, a web link nothing opened and a `prompt:` link while the game hides input
(`hiddenInputWanted`): the GUI then puts the text in its hidden-input box, which a frontend with no window
does not have, so the link is not followed or marked visited. It is `unknown`, with `errorString()` saying
why, for a name that is not a label's, for an `href` that is not one of the label's links as its `text`
holds them now, read as Qt reads them, and for any while the label is `clickThrough`. Unlike the GUI's label,
it also follows a link while `containsAnchorTag()` finds no anchor in its `text`, as a raw `<` in a quoted
`href` or a space after a tag's `<` hides one, so an app that draws every link Qt reads lets each be tapped.
It is `refused` where `runLua()` is. An app
that opens web links its own way, as one whose engine runs where it cannot start a browser, may keep them from
it; they are then not marked visited.

## Embedding it: a phone layout

An app that draws a phone layout, and leaves out the interface of each package whose `config.lua`
does not declare `mobile = [[yes]]`, says so before a session loads a profile:

```cpp
THeadlessSession::setMobileLayout(true);
```

Every profile's scripts then read `getConfig("mobileLayout")` as `true`, `false` unless the app set it,
and `setConfig()` refuses it. The starter UI reads it so that it does not stand aside for a game's own
interface the app leaves out, which would leave the player with none.
A new profile for a game that brings its own interface, which the desktop does not give the starter
UI, gets it too.

## Embedding it: calls that do not wait

`start()`, `installPackage()`, `save()` and `shutdown()` return only once they are done, and run the
event loop while they wait: for the credential store when a new profile is made, for a profile save
under way, and for the saves a shutdown writes. A nested event loop runs the app's timers, the game's
data and the profiles' scripts while the call is still on the stack, and an app that cannot block at
all, such as one in a browser, has no way to wait. Each has a form that returns at once and answers
by signal, from the event loop, never during the call, with what the blocking form would have
returned and `errorString()` as the call ended (empty when it succeeded):

| Call | Answers with |
| --- | --- |
| `startAsync(options)` | `startFinished(StartResult, error)` |
| `installPackageAsync(path)` | `packageInstallFinished(path, PackageResult, error)` |
| `saveAsync()` | `saveFinished(bool, error)` |
| `shutdownAsync(save)` | `shutdownFinished(bool, error)` |

```cpp
QObject::connect(session.get(), &THeadlessSession::startFinished,
                 [](THeadlessSession::StartResult result, const QString& error) {
    if (result != THeadlessSession::StartResult::started) {
        qWarning() << error;
    }
});
session->startAsync(options);
// Later. A save under way refuses a shutdown, so shut down once it has answered
QObject::connect(session.get(), &THeadlessSession::saveFinished,
                 [s = session.get()](bool, const QString&) {
    s->shutdownAsync(true);          // sysExitEvent runs now; shutdownFinished once the saves are written
}, Qt::SingleShotConnection);
session->saveAsync();                // saveFinished once the profiles are on disk
```

What a call refuses it refuses as the blocking form does, answered the same way. While an install
waits for a save, another install, a `save()` and a `shutdown()` are refused, and while a save is
under way another save and a `shutdown()` are, as they are while the blocking forms wait. The
profile's load still runs inside `startAsync()`, as its scripts run then; only the credential store
is waited for from the event loop. A session deleted meanwhile answers nothing.

The blocking forms are thin wrappers over these, so `mudlet-headless` and an app that is happy to
wait see no change.

A save is written on Qt's thread pool and its end reaches the application's thread by signal; a
close with no main window, as from a script's `closeProfile()`, `closeMudlet()` or `shutdown()`,
runs `sysExitEvent`, starts its save and takes the profile apart in the call, and the profile is
deleted once the save is written. `HostManager::closeAllProfiles()` takes a callback for that
moment. Where there are no threads, as in a single-threaded browser build, or with
`TBackgroundTask::setRunInline(true)`, the writes, and `unzipAsync()`'s extraction, run in the call
that asks for them, and their ends still arrive by signal.

`TAppFrontend` has `getOpenFileNameAsync()`, `getExistingDirectoryAsync()` and
`clipboardTextAsync()`, which answer a callback from the event loop, and `setClipboardText()`,
beside the blocking file pickers. The answer is a `std::optional<QString>`: an empty string is a
cancel, and none means no picker could be shown, or the clipboard could not be read, as when a
browser refuses. Nothing in Mudlet calls them yet, and no Lua function changes: `invokeFileDialog()`
and `getClipboardText()` still answer at once. With no window the pickers answer none, and the
clipboard is the system's while there is a `QGuiApplication`, else text the frontend keeps, unless the
app hands it its own, as below.

`getClipboardText()` and `setClipboardText()` go through the frontend's `clipboardText()` and
`setClipboardText()`. An app whose engine runs where it may not use the system's clipboard, as an
Android service, which only the app in front may read from, hands the session its own with
`THeadlessSession::setClipboard()`: a function that answers a read, during the script's call, and
one that takes a script's write, for every session of the process.

`invokeFileDialog()` asks the frontend's `getOpenFileName()` or `getExistingDirectory()`, which with
no window answer an empty string, as a cancel. An app that shows its own picker hands the sessions a
function with `THeadlessSession::setFilePicker()`: it is told whether a folder is wanted, the
script's title and the folder the dialog would open at, and returns the path chosen, or an empty
string for a cancel. The script waits in its call, as for the desktop's modal dialog; the function
may run the event loop meanwhile, as that dialog does, so game text, timers and other scripts go on,
and one of them may call `invokeFileDialog()` again before the first has its answer. The session
refuses `shutdown()` meanwhile, as while any script runs.

`openUrl()` and `openWebPage()` ask the frontend's `openWebPage()`, which opens a valid URL with
`QDesktopServices::openUrl()`, as the desktop does. A process that may not start a browser itself, as
an Android service, hands the sessions a function with `THeadlessSession::setWebPageOpener()`: it is
given the URL, during the script's call or the game's data when a game's sign-in asks for a page, and
returns whether it was opened, which the script gets.

`ttsSpeak()` and `ttsQueue()` speak through Qt's text to speech engine, as on the desktop. An app on a
platform whose screen reader should say what scripts say, in the player's own voice and after their
own touches, as Android's TalkBack, hands the sessions a function with
`THeadlessSession::setScriptSpeech()`: it is given each text a script speaks, during the script's call,
and each queued line as the queue reaches it, and returns whether it took it. A text it took counts as
said at once: `ttsGetState()` answers `ttsSpeechReady`, and `ttsSpeechStarted` and `ttsSpeechReady`
follow from the event loop. A text it refused is spoken by the engine, once the events of the texts it
took before have been raised, so a script hears of each line in the order it asked for them.

### Waits that remain

These still block the application's thread or run a nested event loop:

- the desktop GUI's own close: `TMainConsole`'s close and quit wait for the save with
  `Host::saveForClose()` and `Host::waitForProfileSave()`, which run the event loop, so the profile is
  still saved before Mudlet quits; so do the Package Manager, Module Manager and editor while they
  wait for a save. All of these are the desktop app's, not `mudlet_core`'s callers;
- Lua's `installPackage()` and `uninstallPackage()`, and `Host::uninstallPackage()` once its
  `sysUninstall` handlers have started a save, wait out a save so the script gets the real answer. They
  deliver only that save's own ends, so no timer, game data or other script runs meanwhile, and with
  the writes run inline they never wait at all;
- the blocking `THeadlessSession` calls above, which run the event loop until their async form
  answers;
- a `THeadlessSession::setFilePicker()` function that runs the event loop while the player chooses,
  with the script that called `invokeFileDialog()` still waiting for it;
- `waitForEvent()`, `pumpEvents()` and `EventLoopPump`, which only the test profile's Lua uses.

As a profile with no window disconnects, `ctelnet.cpp` blocks for up to a second waiting for the game to
close its end, running no event loop. A reconnect runs none either: the old connection's end is reported
from within the call, and the new attempt replaces any dial a handler of that report made.

A map's long operations (loading, importing, exporting and auditing a map) run no event loop of their
own: they emit `TMap::signal_mapProgressRepaintWanted()` where a progress display could repaint, and only
the desktop GUI pumps the event loop from it, for its progress dialog and its Abort. There
`THeadlessSession` delivers only its own map progress signals, so a handler of them can still call
`cancelMapOperation()` while the operation runs, and anything else posted meanwhile, such as a profile
close, runs once the operation has returned.

## Embedding it: several profiles at once

Each `THeadlessSession` runs one profile, and the sessions of a process share one pool of profiles, as
the GUI's tabs do. The first session's `start()` makes the pool, and a later session's `start()` opens
its profile in it. That needs the `configDir` the pool settled, and naming another is
`invalidConfigDir`; a profile already open in the pool, such as one a script opened, is `notOpened`.
The profiles share `Mudlet.ini`, the media mutes, the replay player, `raiseGlobalEvent()` and synced
modules, as tabs do, and each session's calls and signals are for its own profile.

- `shutdown()` of a session while another holds the pool closes that session's profile alone, with its
  `sysExitEvent` and, if asked, its save, as its tab's close button would. The other profiles run on.
  The last session's `shutdown()` closes what is left, the profiles scripts opened included, and the
  pool goes; a `start()` is refused with `poolClosing` only while that close runs.
- Deleting a session while another holds the pool closes its profile, unsaved, in the same way, and
  another session's `save()` or `shutdown(true)` does not write it meanwhile.
- `save()` writes every profile of the pool, so one asked for while another session's save runs waits
  for that save and then writes them again, as that one may have written a profile before a change
  made since.
- `setApplicationActive()` is the app's state, so the sessions of a pool share it: a change through any
  of them raises `sysApplicationFocusChangeEvent` once in each profile, and a session that joins takes the
  pool's. `setWindowMinimized()` stays each session's own, as it decides only its profile's
  `attentionRequested`.
- `unsavedProfiles()` names any profile of the pool that a close could not save.
- A load or a script runs the event loop for every profile, so, as with one session, any session's calls
  are refused while a profile of the pool loads, and its `shutdown()` while one runs a script.

## Embedding it: Mudlet's own resources

`mudlet_core` is a static library, and the linker keeps a Qt resource from one only if something
names it. `THeadlessSession` names Mudlet's own (its `:/` images, translations and fonts), so a
program that uses it has them, registered before `main()` runs, and has nothing to call for them.

## Embedding it: Mudlet's own Lua files

Much of the scripting API is itself Lua (Geyser, `db:`, the string and table functions and more), in
`src/mudlet-lua/lua`. Mudlet reads those files from a folder beside the program, or from where
`make install` puts them, and an app that embeds Mudlet has no such folder. Built with
`-DUSE_BUILTIN_MUDLET_LUA=ON`, which is the default for Android and for a browser, `mudlet_core`
carries the files and their translations (`translations/lua`) itself, and loads them ahead of any
copy on disk, which may be another version of Mudlet's.

Lua's own file functions cannot read from inside the library, and `loadTranslations()` and scripts
that use `luaGlobalPath` read with them. So the files are unpacked to a folder `mudlet-lua-<hash>` in
the app's cache folder (`QStandardPaths::CacheLocation`) and loaded from there, and `luaGlobalPath`
names that folder. The hash is of the files, so a new version of the app unpacks its own, and removes
the old one's once no Mudlet has loaded it for an hour. A profile that opens to find one of the files gone or of the wrong size, as after the
system's cache cleaner or a power cut, unpacks them again. Where the cache folder cannot be written,
the files are loaded straight from the library: `luaGlobalPath` is then `:/builtin/mudlet-lua/lua`,
which only Qt can read, so Mudlet's own Lua messages stay in English unless the translations are found
on disk.

The first profile to load in a run reads every file for the hash, and on the first run after an
install unpacks them too, which can take a few hundred milliseconds on a phone. An app with time to
spare before a profile opens, as while the player picks one, can have that done then, on a thread of
Qt's pool, with `THeadlessSession::prepareBuiltinLua()`. A profile that starts to load meanwhile
waits for it. Where Qt has no threads, as in the browser, it does nothing and the profile's load
unpacks them as before.

With the option on, a change to a file in `src/mudlet-lua/lua` takes a rebuild to reach a profile,
which is why a desktop build leaves it off.

### The Lua C modules

Mudlet's Lua is built on seven C modules, which a desktop Mudlet loads from files as `require()` asks
for them: `lfs`, `brimworks.zip`, `rex_pcre2`, `luasql.sqlite3`, `lua-utf8`, `yajl` and `lpeg`. Under
Qt 6's default packaging Android keeps an app's libraries inside the APK, where `require()` cannot read
them, and a browser lets no program load code from files. Built with `-DUSE_BUNDLED_LUA_MODULES=ON`,
which is the default for both, `mudlet_core` carries the seven itself and every profile finds them
there with nothing for the app to do. They need SQLite3 to link against, besides what `mudlet_core`
links anyway.

Configure fetches their sources with git, each pinned to the commit of the release Mudlet's own builds
install, as `cmake/BundledLuaModules.cmake` lists them; all are under the MIT licence. To build one from
a copy on disk instead, as where configure has no network, point `FETCHCONTENT_SOURCE_DIR_<NAME>` at
it, `<NAME>` being the first argument of its `mudlet_bundled_lua_module()` call in capitals, as in
`-DFETCHCONTENT_SOURCE_DIR_LFS=/src/luafilesystem`.

An app that builds the modules itself leaves that option off, as two copies of a module cannot be
linked into one program, links its own in and names each before it starts a session:

```cpp
extern "C" int luaopen_lfs(lua_State*);

THeadlessSession::preloadLuaModule("lfs", luaopen_lfs);
```

`require()` then finds the module under that name ahead of any on disk, in every profile opened or
reset afterwards. A module that is missing takes with it what is built on it: without `yajl` none of
Mudlet's own Lua loads, and without `luasql.sqlite3` `db:create()` raises an error. A C module of the
app's own, for its scripts to require, is given the same way. An app built with
`QT_ANDROID_LEGACY_PACKAGING`, whose libraries Android unpacks to a folder, can instead ship one as
`libfoo.so` for `require("foo")`, as `package.cpath` then names that folder. It is built with plain
`add_library()`, since `qt_add_library()` adds the ABI to the file name. This has not yet been tried
on a device.

## Embedding it: spell-check dictionaries

A profile spell-checks against a Hunspell dictionary, a `<name>.aff` and a `<name>.dic`, which a
desktop Mudlet finds among the system's or beside the program. A phone has neither, so an app that
carries dictionaries names their folder before it starts a session:

```cpp
THeadlessSession::setDictionaryFolder(appDataFolder + qsl("/dictionaries"));
```

Every dictionary a profile opens afterwards is looked for there first, where both its files must be,
then among the system's, and never beside the program: one in neither folder is not available.
Hunspell reads the files with plain file calls, so the folder must be a real one, such as one the
app copies its dictionaries into from its package; a `:/` or `assets:/` path is refused, and
`setDictionaryFolder()` returns `false`.

## Embedding it: the most lines a console keeps

The profile preferences' "Use maximum lines possible" gives the main console as many lines as
`TBuffer::getMaxBufferSize()` estimates the machine's memory can hold, and a bigger buffer size, the profile's or one `setConsoleBufferSize()` asks for, is clipped to that. A phone
stops a process long before its memory is used up, so an app there names its own most before it
starts a session:

```cpp
THeadlessSession::setMaxConsoleBufferSize(40000);
```

Every buffer size set afterwards, in any session, takes it in place of the estimate; below 100 it is
100, and 0 or less goes back to the estimate. A profile keeps the size it saved, as on a desktop with less
memory than the one it was saved on.

## What still needs a window

Some of what a profile can do has nothing to stand in for the GUI's widgets yet, and does nothing,
or answers as the GUI would with no window open. `CI/headless-lua-known-failures.txt` lists the
Lua specs that fail with no window, so it is the up-to-date list; the main gaps are:

- the 3D mapper's view, the 2D map but for an app that calls `renderMap()`, and map symbols
  drawn with a font's Private Use Area;
- the main window's own command line, button bars and docks, which an app draws outside the area
  it gives (see "Embedding it: the main window's size");
- the tab header of an MXP frame whose own console a script moved out of it or deleted.

`.github/workflows/headless-lua-tests.yml` runs the Lua specs in `mudlet-headless`, and
"The Lua specs with no main window" in `platform-builds.md` explains how to reproduce it.

## Embedding it: the name the game is told

A game is told what the client is called in TTYPE (the first answer of MTTS's cycle), NEW-ENVIRON's
`CLIENT_NAME`, MSDP's `CLIENT_NAME`, GMCP's `Core.Hello`, ATCP's `hello` and MXP's `<VERSION>`
reply: `MUDLET` in the first two and `Mudlet` in the rest. Games read it to tell clients apart, so an
app that is not desktop Mudlet, and does not do all that it does, names itself before a session
connects:

```cpp
THeadlessSession::setClientName(qsl("Mudlet-Android"));
```

Every session then sends that name as desktop sends its own: `MUDLET-ANDROID` in TTYPE and
NEW-ENVIRON, and `Mudlet-Android` in the rest. The version beside it stays Mudlet's. In capitals TTYPE
carries it, so it must make a terminal name RFC 1010 allows: ASCII letters, digits, `-` and `/`, at most 40,
starting with a letter and ending with a letter or digit. Anything else is refused with `false`, and
an empty name gives every protocol Mudlet's own again. Scripts see no difference, as no Lua function
reads it.

## Embedding it: the GUI's buttons and the app's state

Some of what the player does in the GUI is a button on its main window or console toolbar, which Lua
cannot do in the same way. `THeadlessSession` gives an app these too.

`setScriptsStopped(true)` is the main console's emergency stop: it turns off the profile's triggers,
aliases, timers and key bindings, and no event reaches its scripts until `setScriptsStopped(false)`,
which is how an app stops scripts that keep setting each other off, such as a trigger that answers its
own output. As the GUI's button does, `false` turns on again what the stop turned off; anything a script
had turned off before the stop, with `disableTrigger()` and the like, stays off. The stop does not hold
back what comes on while it lasts: a script's new `tempTrigger()`, what `resetProfile()` turns back on
and a package installed with `installPackage()` all run, as in the GUI. Call `setScriptsStopped(true)`
again to turn those off too, as each call turns off everything that is on. `false` when nothing is
stopped changes nothing, and `scriptsStopped()` reads the state. Like `submit()`, it is refused with no
profile open, while a profile loads or closes, and from a handler of `outputLine` and the other
signals sent mid-write.

`setApplicationActive()` tells the profiles the app has come to the front or left it, as the GUI hears
it from the system: a change raises `sysApplicationFocusChangeEvent` with `true` or `false` in every
profile that loaded and has not begun to close, the session's own and those its scripts opened, so a
package can quiet its sounds or notifications while the player is away. The state it is in already
raises nothing, as the GUI tells scripts only of a change. It starts as active, and before `start()` it
is only kept, for the next change to be told against; a profile opened later hears nothing until the
next change, as in the GUI. `applicationActive()` reads it. It is refused while a profile loads, during
`shutdown()`, and from a handler of `outputLine` and the other signals sent mid-write. The sessions
sharing a pool share it, as "several profiles at once" above tells.

`setWindowMinimized()` tells the session the app's window is minimized or hidden, or a phone app has
gone to the background, as the GUI's main window is minimized: only then does new game text bring
`attentionRequested`, as said above, so an app that is merely behind another window reports that with
`setApplicationActive()` alone. It raises no event, as minimizing the GUI raises none, starts as `false`,
may be set at any time, before `start()` too, and `windowMinimized()` reads it.

`setReplayRecording(true)` is the main console's replay recording button: what the game sends from then
on is recorded into a new file in the profile's `log` folder, named for the second it started, which a
script's `loadReplay()` plays back. `setReplayRecording(false)` stops and saves it, as the connection
ending does on its own. Each says how it went in `localText`, with the file's path or the reason, as the
GUI says it in the main console. It is false, with `errorString()` saying why, when it is recording
already or is not, when the file cannot be opened, and when it cannot be saved, the recording being over
then. A recording started in the same second as an earlier one gets a `-2`, `-3` and so on after the
time, rather than replace it. One still running at `shutdown()` or as its profile closes is saved with
nothing said, so an app that wants to know how that went stops it with `setReplayRecording(false)`
first. `replayRecording()` reads whether one is under way. It is refused where `submit()` is.

`dropOnMainConsole()` is a drop on the main console, as the GUI takes one dragged there from a file
manager or a browser: each URL in the `QMimeData` that names a local file that exists raises
`sysDropEvent` with the file's path, its suffix, the position and `"main"`, and then text that reads as a
valid URL raises `sysDropUrlEvent` with the URL, its scheme, the position and `"main"`, in the GUI's
order. Where the data has no text of its own, `QMimeData` gives its URLs as the text, so a single file
dropped alone raises both events, the second with the `file` scheme, as in the GUI. Mudlet's own
handlers install a package dropped as a file, and one from an `http` or `https` link, as they do in the
GUI. The GUI installs a dropped file as a module instead while Ctrl is held, which its handler reads
from the keyboard itself, not from the drop; on the offscreen platform no key is ever held, so there a
dropped file is always installed as a package, never as a module. The position is the point on the
app's view of the main console the drop landed at, in its own pixels, which scripts get as `x` and `y`.
Data with neither URLs nor text is false and raises nothing, as the GUI's console does not take it. It
is refused where `submit()` is, and while the scripts are stopped its events reach none of them.

`setSoundsMuted()` is the main window's mute buttons, for `SoundSource::scripts`, the sounds scripts
play, or `SoundSource::game`, those the game sends over GMCP or MSP, and `toggleAllSoundsMuted()` is
the button for both, which unmutes both when both are muted and otherwise mutes both. As in the GUI,
muting is for every profile: it reaches every profile of the pool, those of the other sessions sharing it
and those scripts opened included. A change raises
`sysSettingChanged` with `muteMediaAPI` or `muteMediaGame` in each profile, as a script's `setConfig()`
does. `soundsMuted()` reads it, and is false with no profile open. `soundsMutedChanged` follows every
change from the event loop, whoever made it, a script's `setConfig()` in any of the profiles included,
and also a call that left it as it was, so an app's mute buttons can follow it as the GUI's do. It stops
once the session's own profile has closed, as the session's other signals do, even while profiles its
scripts opened live on. They are refused where `submit()` is.

`soundStarted` is sent each time the session's own profile sets a sound, music or video going, from a
script (`SoundSource::scripts`) or from the game over GMCP or MSP (`SoundSource::game`), where the GUI
raises `sysMediaStarted`, but as `play()` starts it rather than once it is heard, not for a paused one
resumed, which was sent as it began, and not for a preload, which plays nothing: an app can keep its
mute button out of sight until there is something to mute.

## Embedding it: the profile's settings

An app with its own settings screen reads and changes a profile's settings with `settings()` and
`setSettings()`, by the keys Lua's `getConfig()` and `setConfig()` take, rather than building Lua for
`runLua()` that cannot answer with what it read.
The game's text encoding is the key `serverEncoding`, by the names `getServerEncodingsList()` gives.
The input line's are `commandSeparator`, `highlightHistory`, `disablePasswordMasking` and `runAllKeyMatches`, as the
preferences' Input line tab has them.
The console's colours are text in `#rrggbb` form: the sixteen ANSI ones by the names `color_table` gives them
(`ansiBlack` to `ansiLightWhite`), then `foregroundColor`, `backgroundColor`, `commandForegroundColor` and
`commandBackgroundColor`, with `serverMayRedefineColors` beside them; a change keeps the colour's alpha and
reaches text decoded after it.
`enableOSC8Hyperlinks` and `alertOnNewData` turn OSC 8 links and the new text alert on and off.

`settings()` fills a `QVariantMap` with the value of each key it is given, as `getConfig()` gives it
with `true` for its second argument: a `bool`, a `double` or a `QString`, an option of several by its
name, as `showSentText` gives `"never"`, `"always"` or `"script"`. A key `getConfig()` does not know, or
that gives a table or nothing, is left out. `setSettings()` changes each key as `setConfig()` does,
events included, and fills a `QMap` with each one it did not take and why: the message `setConfig()`
gave, its Lua error for a value of the wrong type, or that the value was not a `bool`, a number or a
string. What it took is kept as a script's change to that key is: most with the profile at its next save,
and a few, such as the app-wide `showTabConnectionIndicators`, elsewhere. Both call Mudlet's own functions, so a script that has put its own `getConfig` or `setConfig` in
the globals changes nothing. They are false, reading or changing nothing, where `runLua()` is refused.

## Embedding it: triggers, aliases and scripts

An app with its own script editor reads and changes a profile's triggers, aliases, scripts, timers,
keys and buttons as the GUI's editor does, by `ScriptItemKind`, with no `dlgTriggerEditor`. Items are
known by their ids, which a profile keeps while it runs; the temporary items scripts make, which the
editor does not show, are left out of everything here.

`scriptItems()` lists a kind's items depth first, each folder before what is in it, in the editor's
order: each item's id, its folder's id (0 at the top level), name, whether it is a folder, `enabled`
(switched on, as the editor's checkbox shows it), `active` (switched on, compiled and in folders that
run), the package or module it came with, `error`, why it cannot run, as plain text, and `summary`,
what a list shows under the name: a trigger's patterns and a script's event handlers, one a line, an
alias's pattern, a timer's time as `hh:mm:ss.zzz`, a key's name as the editor writes it and the
command a button sends. It is a getter, so it may be called from any handler. `scriptItem()` gives
all of one item's fields in a `QVariantMap`, by the names `editScriptItem()` takes: those above,
of which it takes only `name` and refuses the rest, its Lua as `script`, and those of its kind:

- a trigger's `patterns`, each a map of `text` and `type`, one of `substring`, `regex`, `startOfLine`,
  `exact`, `lua`, `spacer` (its text the number of lines), `color` (its text as the profile keeps it,
  as `ANSI_COLORS_F{1}_B{IGNORE}`) and `prompt`; `command`; `lineDelta`, the lines a multi-line
  trigger's patterns may be spread over, -1 for a trigger of one line, as the editor shows it;
  `matchAll`, `filter`, `fireLength` (the lines it stays open for), `sound`, `soundFile`,
  `highlight`, and `highlightFg` and `highlightBg` as `#rrggbb`, or empty to keep the text's colour;
- an alias's `pattern` and `command`;
- a script's `eventHandlers`, a list of event names;
- a timer's `command` and `time`, in milliseconds, under a day; and `offset`, which is only read:
  whether it is an offset timer, one inside another timer, which runs its time after that timer fires;
- a key's `command`, `key`, a `Qt::Key` as a number, or 0 for none, and `modifiers`, the
  `Qt::KeyboardModifiers` held with it, as a number; and `keyName`, which is only read: the two as the
  editor writes them, as "control + F1", or empty with no key;
- a button's `commandDown`, which it sends when pressed, `commandUp`, which a push-down button sends
  when released, and `pushDown`; and what the editor asks for a toolbar, a folder at the top level or
  in the folder a package's buttons came in: `location`, one of `top`, `left`, `right` and `floating`,
  `orientation`, `horizontal` or `vertical`, `columns`, from 1, and `css`, its style sheet, which a
  button has too.

`addScriptItem()` makes an item or a folder as the editor's add does: switched on, but not running
until its first `editScriptItem()`, or switched off for a timer or a button, at a place among the
items the editor shows in that folder. A new toolbar is at the top and `vertical`, as the GUI's editor leaves one.
`editScriptItem()` sets the fields it is given and keeps the rest, then saves the item as the editor's
save does: the name trimmed, its patterns and Lua compiled, a new item set running if that worked
(but not during the emergency stop, which starts it as it ends) and a trigger that did not compile
stopped and switched off, with its error kept for `scriptItem()` to give, which the call is still
true for. Saving a script runs it, as in the GUI. An alias given no name takes its pattern, and one
whose replacement matches its own pattern is refused, as it would call itself forever. A timer
that is switched on carries on counting at its save, or starts if it was not, and counts afresh from
a changed time; one with no time has that for its error, as has a key with
none chosen, and a key given no name takes its key's, or keeps the one it had. The folder a package or
module's buttons came in is refused, as the GUI's editor leaves it as the package made it.
`setScriptItemEnabled()` switches an item on or off as the editor's checkbox does, leaving off one
that cannot run and running the Lua of a script that was switched off as the profile loaded,
and, as the checkbox only flips one, leaves one already as asked as it is, so a running timer keeps
its count, though asking for one switched on that cannot run, as one that does not compile, is
false with its error;
`moveScriptItem()` moves one into a folder or to the top level, as a drag in the editor does, and
refuses a folder into itself; `deleteScriptItem()` deletes one, and all in it. Neither takes the
folder a module's items came in, which the editor keeps where the module put it until the module is
uninstalled, though what is in it can be moved and deleted.
A change to a button redraws the toolbars, so `buttonsChanged()` follows it.
Each write is false, with the reason in `errorString()` and nothing changed, where `submit()` is
refused, while a trigger, alias, timer, key, button or event handler runs (as one does that waits on
the event loop), for an id not of that kind, a parent that is not a folder (so neither a trigger
chain, a trigger put inside another, nor an offset timer can be made or rearranged here, though those
a profile has are read, changed and moved out as any other), a field not of that kind
or a value of the wrong type. What they change is written with the profile's next save, as the GUI's
editor's is.

`checkLua()` compiles Lua without running it, for an editor to say what is wrong as it is typed:
nothing for code that compiles, else the line Lua names (0 where it names none) and its message. It
compiles in a Lua state of its own, so it needs no profile and touches none, and finds what the save
of an item of the kind it is given would: Lua 5.1's syntax errors, in a script's Lua as it is and in
anything else's as the body of a function, as Mudlet runs those, where `...` is not allowed.

`searchScriptItems()` finds text in the items `scriptItems()` gives, as the editor's search box does:
in each item's name and command, a trigger's patterns, an alias's pattern, a script's event handlers,
a button's commands and style sheet, and the Lua of all of them, the triggers first, then the aliases,
scripts, buttons, timers and keys, as the editor lists its results. A name, a command and an alias's
pattern give one match however often the text is in them; a pattern, an event handler and each line
of a style sheet or of Lua give one for each place it is. Each match has its item's kind, id and name,
the field it is in (`ScriptSearchField`), which pattern, event handler or line that is, from 0, the
field or line itself and where the match starts in it. The text is found whatever its case unless
asked otherwise, and with whole words only where it is not part of a longer word, as the editor's
option does, so a text that starts or ends with punctuation, such as `^You`, is found beside anything
at that end.
A frontend gives the most it will take, and is told when there were more.

`variables()` lists the profile's Lua variables as the editor's Variables view does, one table at a time:
the globals for an empty path, else the members of the table the path names, each step a name and its
key's type. They are read afresh at each call and come in the view's order (number keys first, by
value, then the rest whatever their case), each with its key, its type (`VariableType`), the whole
value of a string, number or boolean, whether it is hidden, and for a table how many members it has
and whether every key is a number. What the view leaves out is left out, and the hidden variables too
unless asked for, with how many those were. A table or a function used as a key is named, as in the
view, by a reference that changes at each read, so a table under such a key cannot be asked for.

## Embedding it: commands and buttons that scripts add

`addonCommands()` lists the commands the session's profile's scripts added with `addCommand()`, which
the GUI shows in the main window's menu, on its toolbar or on both, in the order they were added, for
an app to draw them where its own menus and toolbars are. Each carries the `id` that `addCommand()`
returned and `sysCommandClicked` names, the package whose code added it (empty when no package's did),
its name, icon path and tooltip, the `menuPath` of submenus it sits in and its `shortcut` as the script
wrote them, `onMenu` and `onToolbar` for where it shows, and what the script set since: whether it is
enabled, checkable and checked, pinned to the menu whichever profile is in front, and flashing on the
toolbar between `pulseColor1` and `pulseColor2`, each held for `pulseIntervalMs`. Commands the session's
scripts added in a profile they opened with `loadProfile()` are that profile's, not the session's, so
they are left out. It reads the commands as they are at the call, from anywhere, and is empty with no
profile open, so after `shutdown()` too, as removing a package, resetting the profile and closing it
removes its commands.

`addonCommandsChanged` says one or more of them changed, for the app to read them again: a command
added or removed, or a change a script made to one that `addonCommands()` gives, and the commands a
removed package added, or all of the profile's when it is reset. A call that leaves a command as it was,
such as setting the tooltip it has, sends nothing, and nor does a change to another profile's commands.
It is sent from the event loop, once for all the changes made before it runs, so a script that adds a
dozen commands sends it once.

`activateAddonCommand()` is a click on one of them, in the menu or on the toolbar: a checkable command
is ticked or unticked, which `addonCommandsChanged` follows, and then `sysCommandClicked` is raised with
its id, as the GUI does. The emergency stop holds the event, as it holds every event, but not the tick,
which the GUI's menu makes before the event is raised. It is false, with `errorString()` saying why,
for an id that is not a command of the session's profile, and for a disabled command, which the GUI does
not let be clicked. It is refused where `submit()` is.

`pressKey()` runs a command whose shortcut is the key ahead of the line and its bindings, giving
`commandRan`, as Qt hands the main window's menu a key before the focused widget has it. The line may
claim the key first, as the GUI's does, and then the command does not run: the command line, a
`QPlainTextEdit`, claims the key that toggles caret mode and, alone or with Shift or on the keypad,
printable keys, Return, Enter, Delete, Backspace, Home, End, Tab and the arrows, and with other
modifiers copy, paste, cut, undo, redo, select all and the moves and selections by word, line and
document. While hidden input is wanted the hidden-input box, a `QLineEdit`, claims fewer: not Return,
Enter, Tab, Up or Down, so a command on one of those runs while the game hides what is typed. Only an
enabled command of the session's profile that is on the menu runs. A command that a profile opened with
`loadProfile()` pinned is left out, even though the GUI's menu keeps it whichever profile is in front,
because `addonCommands()` does not list it and `activateAddonCommand()` does not click it. A keypad key
matches a shortcut written without the keypad, as in Qt, and a shortcut of more than one key never runs
from `pressKey()`, which takes one key at a time.

`THeadlessSession::setReservedShortcuts()` tells Mudlet which shortcuts the app keeps for its own menus,
each a `QKeySequence` with the name of what holds it. The GUI refuses a package the keys of its own
menu, and with this the app's are refused the same way: `addCommand()` returns `nil` and
`<key> is already taken by "<holder>"`, so a package picks another key instead of getting one the app
never passes on. The call is static because the keys are the app's, not one profile's: the list holds
for every session, each call replaces the one before, and an entry with an empty sequence is left out.
It is checked as a command is added, so make the call before `start()` to cover what packages add as
the profile loads; a command added earlier keeps its shortcut. `reservedShortcuts()` gives the list
back. `mudlet-headless` has no menus and reserves none.

`buttonBars()` lists the profile's button bars and toolbars, the buttons a script makes with
`tempButtonToolbar()` and `tempButton()` and those a package or the editor adds, as the GUI draws
them: in the order of the profile's actions, each bar with its place (`top`, `left`, `right` or
`floating`), orientation, grid and style sheet, and each active button with its icon, style sheet,
whether it is a push-down button and is down, and, for a folder, the menu it opens. A horizontal bar
fills each column top to bottom with `columns` buttons, then the next column to its right. A vertical
bar fills each row left to right with `columns` buttons, then the next row down. Either leaves its
first `fillerOffset` places empty. As in the GUI, an
inactive bar or button is left out, and so is a bar placed where the GUI shows none; a package's
folder lends its place to the bars in it, and a button bar's menu shows only active entries, each with
the icon of the button it hangs from, while a floating toolbar's menu has an entry for the folder that
holds every entry, active or not, with its own icon. The list is empty with no profile open.

`buttonsChanged` says the bars have changed, for the app to read `buttonBars()` again: a script's
`tempButtonToolbar()`, `tempButton()`, `setButtonStyleSheet()` or `showToolBar()`, a package installed or
removed, and `setButtonState()` when it moves a button up or down, but not when it leaves it as it
was. As with `addonCommandsChanged`, the changes made before the event loop runs send one, from the
event loop.

`pressButton()` is a click on a button, or on an entry of its menu, that `buttonBars()` lists: as in
the GUI it sends the button's command, through the profile's aliases, and runs its script. A push-down
button goes down, sending its down command, or up, sending its up command, and `getButtonState()` in
what that sets off reads the state it went to; `buttonsChanged` follows. That holds for an entry of a
menu too, where in the GUI an alias the entry's command sets off still reads what the last button to
run left, as its menu sets the state for the entry's script only, after the command has gone. A folder's button runs
its script as well. In the GUI a click on it opens its menu, which the app shows from the button's
`children`, and the folder's script runs once the menu has closed, after the entry picked in it has
run, so an app that presses the entry picked and then the folder does as the GUI does. It is false,
with `errorString()` saying why, for an id `buttonBars()` does not list, such as an inactive button or a
bar itself, and refused where `submit()` is.

## Embedding it: completing the command line

The GUI's command line completes the word being typed when the player presses Tab, from the main
console's recent text and from words scripts give it. `THeadlessSession` gives an app the same.

`commandLineSuggestions()` is the words scripts gave the main command line with
`addCmdLineSuggestion()`, and `commandLineBlacklist()` those they gave with `addCmdLineBlacklist()`,
which Tab is never to complete to. Each word is there once, however often it was added, and the lists
are sorted. As in the GUI, `removeCmdLineSuggestion()` and `removeCmdLineBlacklist()` take one word out,
and `clearCmdLineSuggestions()` and `clearCmdLineBlacklist()` empty them. Words a script gives a line
from `createCommandLine()` or a mini console's own command line are that line's, not the main line's.
Both lists are empty with no profile open, and may be read from anywhere, a handler included. No signal
says they changed: an app reads them when it needs them, as when the player presses Tab.

`completeCommandLine()` is the Tab key itself, and `completeCommandLine(false)` Shift+Tab. It completes
the word at the end of the line `setCommandLineText()` last set, from the same words the GUI would offer,
the most recently seen first: words of the last 500 lines of the main console, then the suggestions, none
that is blacklisted, matched without regard to case. It returns the whole line it leaves, which scripts'
`getCmdLine()` reads from then on, for the app to show with its cursor at the end. Each further call takes
the next word, or with `false` the one before, stopping at either end as the GUI does rather than wrapping.
The cycle ends when the line changes, when the player presses Escape (sent with `pressKey()`) and when
they submit it; the next call then reads the line afresh. Mudlet sees each new line rather than the key
that made it, so any change ends the cycle, as Backspace does in the GUI: what the player types, a line the
app sets itself, such as one it recalls from the history, the line `completeCommandLineFromHistory()`
leaves, and a script's `printCmdLine()`. Only the line it was given, handed straight back to
`setCommandLineText()`, keeps the cycle going. The GUI's line ends the cycle on a key alone, so there a
recall, the up arrow or a script's `printCmdLine()` between two presses of Tab has the second complete the
old word over the new line; the session completes the new line instead. On an empty
line nothing is completed, as in the GUI once it has sent a line. When no word completes the line it
returns nothing, and `errorString()` says so; it does the same while the game hides what is typed, as the
GUI completes no password, and wherever `submit()` is refused, as from a handler of the session's signals.

`completeCommandLineFromHistory()` is the up arrow on a line the player has typed into, as the GUI's command
line does with "Highlight history" on in the profile's settings: it completes the line to the newest line of
`commandHistory()` that starts with what was typed, and returns the whole line for the app to show with the
part it added selected. Each further call goes on to the next older line that starts with it. Once no older
one does, it returns just what was typed, and the call after that starts again from the newest, though, as in
the GUI, calls stay on the oldest line of all if that one matched. Any change to the line starts the walk
again from the newest line, as it ends Tab's cycle, and so does a submit; handing the returned line straight
back to `setCommandLineText()` does not. The GUI's up arrow recalls each line of the history whole instead,
which an app does by walking `commandHistory()` itself, with nothing typed, with "Highlight history" off, and
while the whole line is selected: after Escape, a script's `selectCmdLineText()` or `sendCmdLine()`, a submit
that leaves the line in place, and a line the app set itself (`CommandLineEdit::notTyped`), as a recall is,
until the line is typed into or completed. The call returns nothing for each of these, with `errorString()`
saying which, as it does when no line sent before starts with what was typed, while the game hides what is
typed, and wherever `submit()` is refused.

## Embedding it: the installed packages

An app with its own package manager lists and removes a profile's packages as the GUI's Package Manager does,
with no `dlgPackageManager`, and installs them with `installPackage()` or `installPackageAsync()` above.

`installedPackages()` gives each package in the order it was installed, as `getPackages()` does, with the title,
author, version and description its `config.lua` gave, all empty for a package that gave none, such as a plain
`.xml` one. The description is the Package Manager's Markdown, with `$packagePath` already standing for the
package's folder, and `icon` is the icon's file, for the app to read as it reads a label's image, or empty when
the package gave none or the file is missing.

`uninstallPackage()` is the Package Manager's Remove: the package's items go, `sysUninstall` and
`sysUninstallPackage` are raised, and the profile is saved. As there, it is refused while the profile is being
saved, and `errorString()` says to try again in a moment; it is also refused for a package that is not installed,
and where `submit()` is refused.

`packagesChanged` follows any install or removal, by the app, a script or the profile's own default packages, for
the app to read `installedPackages()` again: one for all the changes made before the event loop runs.

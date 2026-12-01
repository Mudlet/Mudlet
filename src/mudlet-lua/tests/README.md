# Setting up for tests

## Ubuntu

Have Mudlet and [Busted](https://lunarmodules.github.io/busted/) installed:

```sh
  sudo apt-get install luarocks
  sudo luarocks --lua-version 5.1 install busted
```

## macOS

```sh
  brew install luarocks
  luarocks --lua-version 5.1 install busted
```

## Windows

### Download and unzip [LuaRocks](https://luarocks.org/releases/luarocks-3.8.0-windows-32.zip)

- Install Visual Studio (the [free community edition](https://visualstudio.microsoft.com/vs/community/) works)
- Open the x86 Native Tools Command Prompt that comes with Visual Studio in administrator mode (regular command prompt may work but is untested; the x64 Native Tools Command Prompt will *not* work)
  - Navigate to the folder containing the unzipped files
  - `install /P <install_path> /SELFCONTAINED /L` (omit angular brackets)
    - You may need to include the `/F` option if you have previously installed LuaRocks
  - Set the `LUA_PATH` or `LUA_CPATH` system environment variables as suggested by the installer output, ensuring that it ends in two `;;` characters. This causes Lua to insert additional paths needed by Mudlet and without them Mudlet won't be able to load its included lua libraries properly. For example:
  - LUA_PATH for me is set to `C:\Qt\Tools\mingw730_32\lib\luarocks\rocks-5.1\?.lua;C:\Qt\Tools\mingw730_32\lib\luarocks\rocks-5.1\?\init.lua;C:\Qt\Tools\mingw730_32\share\lua\5.1\?.lua;C:\Qt\Tools\mingw730_32\share\lua\5.1\?\init.lua;;`
  - LUA_CPATH for me is set to `C:\Qt\Tools\mingw730_32\lib\luarocks\rocks-5.1\?.dll;;`
    - Setting `Path` and `PATHEXT` is fine

### Install Busted

- Open a command prompt and enter `luarocks --lua-version 5.1 install busted`
- If you get a `'luarocks' is not recognized...` message:
  - You may need to add the LuaRocks directory to your `Path` system environment variable and restart
  - Alternatively, navigate the command prompt to the LuaRocks directory to run LuaRocks commands

You're now ready to run the tests.

## Running tests

1. Open the `Mudlet self-test` profile by typing the name in the connection dialog ([example](https://wiki.mudlet.org/images/4/4d/Opening_Mudlet_self-test_profile.webm
)).

2. Use the `runTests` either with the location of the folder with all tests, or a specific test:

```txt
-- run all tests in the folder:
runTests <full path>/src/mudlet-lua/tests

-- run a specific test
runTests <full path>/src/mudlet-lua/tests/StringUtils_spec.lua
```

## Running tests headlessly (and in parallel)

`.agents/skills/verify-mudlet/scripts/verify-mudlet.sh specs` does all of the below, with CI's
fixtures, on Linux, macOS and Windows. By hand, the suite can be run without touching the GUI,
which is how the macOS and Windows CI jobs run it (Linux runs each spec file alone, below):

```sh
AUTORUN_BUSTED_TESTS=true \
MUDLET_TEST_MODE=1 \
QUIT_MUDLET_AFTER_TESTS=true \
TESTS_DIRECTORY=<full path>/src/mudlet-lua/tests \
xvfb-run -a ./build/src/mudlet --profile "Mudlet self-test" --mirror --offline
```

A failure writes a marker file (`/tmp/busted-tests-failed` on Linux/macOS) so the
caller can detect it.

On a **Wayland** desktop, prefix that with `QT_QPA_PLATFORM=xcb GDK_BACKEND=x11`.
Xvfb is an X server and neither toolkit targets it by itself there: Qt takes the
wayland plugin over `xvfb-run`'s `DISPLAY`, and the GTK3 platform theme Qt loads
under GNOME calls `gtk_init()`, which exits the process when it cannot open a
display - so the run dies before Mudlet starts, with exit code 1, nothing on
stdout and no marker file.

`--offline` opens the profile without connecting to its game server, which is
what lets a spec use `feedTelnet()` - that function only injects while the telnet
socket is unconnected. Specs that rely on it fail without the flag, so keep it on
every invocation; when opening the profile through the GUI instead, use the
connection dialog's **Offline** button.

By default Mudlet reads and writes `~/.config/mudlet`, so two runs started at the
same time (for example from different checkouts) share one `Mudlet self-test`
profile and collide on its sqlite databases, and leftover state from a previous
run is not cleaned up. To give a run its own pristine, isolated config root:

- `XDG_CONFIG_HOME` - Mudlet uses `$XDG_CONFIG_HOME/mudlet` as its config root
  (profiles, sqlite databases, settings, and password storage). Because an
  existing `~/.config/mudlet` holding profiles otherwise wins (so a system-wide
  `XDG_CONFIG_HOME` export never strands real profiles), a test harness must
  **pre-create** `$XDG_CONFIG_HOME/mudlet/profiles` to opt in. The `mudlet`
  directory on its own is not enough - other tooling creates that by accident,
  and treating it as an opt-in would hide the user's real profiles.
- `MUDLET_TEST_FAILURE_MARKER` - absolute path for the failure marker, so it is
  not shared either.

```sh
CONFIG_DIR=$(mktemp -d)
mkdir -p "$CONFIG_DIR/mudlet/profiles"   # pre-create to opt into the isolated config root
AUTORUN_BUSTED_TESTS=true \
MUDLET_TEST_MODE=1 \
QUIT_MUDLET_AFTER_TESTS=true \
TESTS_DIRECTORY=<full path>/src/mudlet-lua/tests \
XDG_CONFIG_HOME="$CONFIG_DIR" \
MUDLET_TEST_FAILURE_MARKER="$CONFIG_DIR/busted-tests-failed" \
xvfb-run -a ./build/src/mudlet --profile "Mudlet self-test" --mirror --offline
```

### Running every spec file in a process of its own

`CI/run-lua-specs.py` runs each spec file in a fresh Mudlet process of its own,
several at a time, which is how the Linux, macOS and Windows CI jobs run them.
Each process gets a config root of its own (with `mudlet/profiles` created up
front) and a failure marker of its own, and is handed its spec file as
`TESTS_DIRECTORY`. The run passes only when every spec file passes on its own.

The Linux, macOS and Windows CI jobs run each spec file alone, so a spec file
must pass without any other having run before it.

```sh
# Linux: every job slot gets an X server of its own
python3 -I CI/run-lua-specs.py --jobs 3 --xvfb \
  -- ./build/src/mudlet --profile "Mudlet self-test" --mirror --offline

# macOS; QT_QPA_PLATFORM=offscreen is optional and keeps the windows off the screen
QT_QPA_PLATFORM=offscreen python3 -I CI/run-lua-specs.py --jobs 4 \
  -- ./build/src/mudlet.app/Contents/MacOS/mudlet --profile "Mudlet self-test" --mirror --offline

# Windows, from an MSYS2 CLANG64 shell, with the build the ci-windows preset makes
python3 -I CI/run-lua-specs.py --jobs 3 \
  -- ./build-CLANG64/release/mudlet.exe --profile "Mudlet self-test" --offline
```

On Windows and macOS all the processes share one desktop, where `--xvfb` on Linux
gives each job slot an X server of its own.

The HTTP server, telnet fixture, MMCP peer and fake Discord that CI starts each
serve one client, so the spec files that talk to one run one at a time, ahead of
the others. The runner recognises them by a fixture's variable in their text
(`MUDLET_TEST_HTTP_PORT`, `MUDLET_TEST_TELNET_DIR`, `MUDLET_TEST_MMCP_DIR`,
`MUDLET_TEST_DISCORD_*`), so a new spec file that reads one is handled the same
way. `--fixture-env K=V` sets a variable for those spec files alone.

The runner stops before it starts anything when a `portable.txt` is in place
beside the Mudlet executable or in `~/.config/mudlet`: Mudlet then keeps every
profile in the folder that file names, so the processes would share one profile.

`--logs` picks whose output is printed, each spec file's as soon as it has
finished: `all`, `failed` or `none` (default: `all` on GitHub Actions, `failed`
elsewhere). The slowest spec files, the failures with their reasons and the totals
follow at the end. Each config root is deleted once its spec file has finished,
unless `--keep` is given. The temporary work directory the runner makes is
deleted at the end, also unless `--keep` is given; a work directory named with
`--work-dir` is never deleted. `--list` prints the spec files, fixture specs
marked, without starting anything. The runner's self-test needs no Mudlet; it runs
on Linux and macOS and skips itself on Windows:

```sh
python3 -I CI/test-run-lua-specs.py
```

## Running the fuzzers

`TelnetTriggerFuzz_spec.lua` drives random bytes through the telnet parser and
random patterns through the trigger engine; `BufferManipFuzz_spec.lua` drives the
console text and selection API with deliberately out-of-range line and column
indices; `ApiArgFuzz_spec.lua` calls the API functions written in C++ with
wrong-typed, missing and out-of-range arguments, retrying each call with the
argument type its rejection asks for. All three are diagnostic specs rather than
pass/fail tests: they are meant to be run against a sanitizer build, where a memory error or undefined behaviour
aborts the run instead of corrupting silently.

Because busted recurses into this whole directory, they bail out before
registering anything unless `MUDLET_FUZZ` is set, so a normal run - CI included -
skips them. Set it to opt in:

```sh
MUDLET_FUZZ=1 MUDLET_FUZZ_SEED=1 \
AUTORUN_BUSTED_TESTS=true MUDLET_TEST_MODE=1 QUIT_MUDLET_AFTER_TESTS=true \
TESTS_DIRECTORY=<full path>/src/mudlet-lua/tests \
xvfb-run -a ./build/src/mudlet --profile "Mudlet self-test" --mirror --offline
```

Build the binary with `cmake --preset linux-debug` (AddressSanitizer) or
`--preset linux-debug-ubsan` (UndefinedBehaviorSanitizer) to get that coverage.
The telnet fuzzer needs `--offline`, which is what makes `feedTelnet()` run the
real socket-data state machine.

Every random choice comes from a seeded, self-contained PRNG, so a seed replays
byte-for-byte. Each fuzzer takes a seed and iteration counts, and a dump path
that records the last input before it is fed, so the tail of that file is the
crashing input after an abort - see the header comment in each spec for the full
list of variables.

Some seeds abort today: the fuzzers reach bugs that are still open, so treat an
abort as a finding to reduce and report rather than as a broken harness.

`IngestSgrFuzz_spec.lua` is a differential fuzzer rather than a crash hunter: it
feeds batches of random lines dense in SGR sequences one read per line, all in one
read and in one read cut at a random byte, and requires the same text and formats
from each, so the ingest worker's parse is checked against the main thread's. A
second run with `MUDLET_INGEST_THREAD=verify` checks differently: the main thread
then keeps its own parse of every line, so the rounds cannot fail on the worker
and any line it made differently shows only as a logged
`TBuffer ingest worker MISMATCH`.

`LegacyEncodingFuzz_spec.lua` sets each multibyte server encoding Mudlet decodes
itself (GBK, GB18030, BIG5, BIG5-HKSCS, SHIFT_JIS, EUC-JP, EUC-KR, and UTF-8 for
comparison) and feeds random lines of valid, truncated and invalid characters as
one read and again in reads of one to seven bytes, requiring the same text and
formats from both, so a character split across reads is checked. Like the telnet
fuzzer it needs `--offline`, as it feeds through `feedTelnet()`.

`MapFileFuzz_spec.lua` and `XmlImportFuzz_spec.lua` aim at the file loaders
instead. The first saves a map in each binary format version the save side
offers and as JSON, then loads mutated copies of those files; the second imports
mutated copies of the map and package fixtures through `loadMap(".xml")` and
`installPackage()`. Both put the profile's map back when they finish, and, given a
dump path, copy each file to `<dump path>.input` before loading it, as the runner deletes the
profile on exit. The map file fuzzer's base files hold the labels' rendered
images, which depend on the fonts installed, so keep that copy: its seed only
replays on the machine that ran it. To run one
fuzzer on its own, point `TESTS_DIRECTORY` at a directory holding only that spec;
`XmlImportFuzz_spec.lua` reads its corpus from the `fixtures` directory beside it,
so link that in too.

## Creating tests

See [Busted manual](https://lunarmodules.github.io/busted/) and currently existing tests for examples on how to write tests.

### Test structure

Each file in `tests/` should mimic its companion in `lua/` - i.e., ``tests/DB.lua`` tests all the functionality that is present in ``lua/DB.lua``.

Tests for a specific function should be grouped within a describe block as follows:

```lua
describe("Tests the functionality of myFunctionName", function() 
  it("should handle situation 1", function()
    -- test
  end)

  it ("should handle situation 2", function()
    -- another test
  end)
end)
```

If you have tests which it makes sense to have but would not logically fall into a describe block like this specific one, that is fine, but we use the format of the describe message as part of our method for gathering some code coverage metrics so we would like to try and include one describe for each function tested, in addition to any other logical groups of tests necessary. See existing test files for examples and ask on Discord is you still need help.

### Cleaning up

Around 4000 tests run in one process, so anything a test creates - a trigger, an alias, a
window, a room, a global - has to be undone even when an assertion fails partway through.
`finally()` is the tool for that, but busted keeps only **one** callback per `it()`: a
second `finally()` silently replaces the first, and the cleanup it was holding never runs.
Do all of a test's cleanup in a single `finally()`.

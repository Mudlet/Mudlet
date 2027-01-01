-- Everything here drives the real API: no mocking, and each function gets both
-- what it answers (including when it is misused) and, where it can be reached
-- offline, what it actually did - the file it wrote, the event it raised, the
-- line it put on screen.
--
-- Console readback goes through textFrom()/wrapped(): the main console wraps
-- long lines, and a wrap swallows the space it broke at, so the text is
-- compared with all whitespace removed rather than line by line.

local function contains(haystack, needle)
  return type(haystack) == "string" and haystack:find(needle, 1, true) ~= nil
end

-- Asserts that calling fn raises a Lua error whose message contains needle.
-- Matching a message substring (rather than merely "did it error?") ensures the
-- function is actually registered and reached its own argument validation: an
-- unregistered/nil function would raise a different "attempt to call" error.
local function assertArgError(fn, needle)
  local ok, err = pcall(fn)
  assert.is_false(ok)
  assert.is_true(contains(err, needle), tostring(err))
end

-- Everything the main console gained since it was at line `mark`, joined up.
local function textFrom(mark)
  return table.concat(getLines("main", mark, getLastLineNumber("main") + 1), "")
end

local function wrapped(text)
  return (tostring(text):gsub("%s+", ""))
end

local function containsWrapped(haystack, needle)
  return contains(wrapped(haystack), wrapped(needle))
end

local function fileExists(path)
  return lfs.attributes(path, "mode") ~= nil
end

local function readFile(path)
  local handle = io.open(path, "rb")
  if not handle then
    return nil
  end
  local contents = handle:read("*a")
  handle:close()
  return contents
end

local function writeFile(path, contents)
  local handle = io.open(path, "wb")
  assert.is_not_nil(handle, "could not write to " .. path)
  handle:write(contents)
  handle:close()
end

-- Takes a copy of the encoding in use, to be put back once a spec has changed
-- it. setServerEncoding() also writes the profile's "encoding" file, and a
-- profile that never had one must not be left with one.
local function restoreServerEncoding()
  local encodingFile = getMudletHomeDir() .. "/encoding"
  local hadFile = fileExists(encodingFile)
  local original = getServerEncoding()
  return function()
    setServerEncoding(original)
    if not hadFile then
      os.remove(encodingFile)
    end
  end
end

local specDirectory = debug.getinfo(1, "S").source:match("^@(.*)[/\\]")
assert(specDirectory, "Miscallaneous_spec.lua has to be run from a file so that it can find its fixtures")
local fixtureDirectory = specDirectory .. "/fixtures/packages"

-- waitForEvent() and pumpEvents() answer nil and a message outside test mode,
-- so the specs that need an event to arrive say so instead of failing on a
-- developer's interactive run.
local testMode = os.getenv("MUDLET_TEST_MODE")

-- A save another spec started can still be running, and saveProfile() then
-- answers nil and a message rather than a path. That is the only refusal
-- waiting clears, and only test mode can pump the event loop to wait for it;
-- outside test mode, and for every other refusal, the answer goes straight back
-- to the caller as it is rather than costing five seconds of pumping first. A
-- refusal puts its message where the path goes, so callers have to look at the
-- first value before treating the second as one.
local function saveWaitingOutAnyOtherSave(folder, name)
  local saved, pathOrRefusal
  for _ = 1, 100 do
    saved, pathOrRefusal = saveProfile(folder, name)
    if saved or not testMode or not contains(tostring(pathOrRefusal), "a save is already in progress") then
      break
    end
    pumpEvents(50)
  end
  return saved, pathOrRefusal
end

describe("Tests C++ functions in the Miscallaneous category", function()
    describe("Tests the functionality of sendMSDP", function()
      it("should return nil and an error message when MSDP cannot be sent", function()
        local ok, err = sendMSDP("CLIENT_NAME", "Mudlet")
        if ok ~= nil then
          -- connected to a server which negotiated MSDP, so the send succeeded
          assert.is_true(ok)
          return
        end
        assert.is_nil(ok)
        assert.is_string(err)
        assert.is_true(err:find("MSDP") ~= nil)
      end)
    end)

    describe("Tests the functionality of getOS", function()
      it("should return the correct number of values for the current OS", function()
        local results = {getOS()}
        -- Linux returns 4 values, all others return 3
        if results[1] == "linux" then
          assert.equals(4, #results)
        else
          assert.equals(3, #results)
        end
      end)

      it("should return string values", function()
        local osName, osVersion, osType = getOS()
        assert.is_string(osName)
        assert.is_string(osVersion)
        if osType then
          assert.is_string(osType)
        end
      end)

      it("should return a valid OS name as first value", function()
        local validOSNames = {
          "windows", "mac", "linux", "android", "cygwin", "hurd",
          "freebsd", "kfreebsd", "openbsd", "netbsd",
          "bsd4", "unix", "unknown"
        }
        local osName = getOS()
        assert.is_true(table.contains(validOSNames, osName))
      end)

      it("should report the processor the build runs on", function()
        local results = {getOS()}
        local osName, processor = results[1], results[#results]
        -- byte 9 of a Lua 5.1 bytecode header is sizeof(size_t)
        local header = string.dump(function() end)
        assert.equals("\27Lua\81", header:sub(1, 5))
        local processorBytes = {
          ["x86 (64-bit)"] = 8, ["ppc (64-bit)"] = 8, ["arm (64-bit)"] = 8, ia64 = 8,
          ["x86 (32-bit)"] = 4, ["ppc (32-bit)"] = 4, arm7 = 4, arm6 = 4, arm5 = 4,
          ["wasm (64-bit)"] = 8, ["wasm (32-bit)"] = 4,
        }
        local sizeTBytes = string.byte(header, 9)
        assert.equals(sizeTBytes, processorBytes[processor], tostring(processor))

        local machine
        -- 64-bit builds only: uname -m names the kernel's machine, which a 32-bit build on a 64-bit kernel doesn't match
        if sizeTBytes == 8 then
          if osName == "windows" then
            machine = os.getenv("PROCESSOR_ARCHITECTURE")
          elseif (osName == "mac" or osName == "linux") and io.popen then
            local pipe = io.popen("uname -m")
            if pipe then
              machine = pipe:read("*l")
              pipe:close()
            end
          end
        end
        local machineProcessor = {
          x86_64 = "x86 (64-bit)", AMD64 = "x86 (64-bit)",
          aarch64 = "arm (64-bit)", arm64 = "arm (64-bit)", ARM64 = "arm (64-bit)",
        }
        local expectedProcessor = machineProcessor[machine]
        if expectedProcessor then
          assert.equals(expectedProcessor, processor)
        end
      end)

      it("should not return empty strings", function()
        local osName, osVersion, osType = getOS()
        assert.is_true(osName ~= "")
        assert.is_true(osVersion ~= "")
        if osType then
          assert.is_true(osType ~= "")
        end
      end)
    end)

    describe("Tests the functionality of getTimestamp", function()
      it("should return a string for a valid line number", function()
        echo("getTimestamp test line\n")
        assert.is_string(getTimestamp(1))
      end)

      it("should read the main console by an empty name or main", function()
        local timestamp = getTimestamp(1)
        assert.is_string(timestamp)
        assert.are.equal(timestamp, getTimestamp("main", 1))
        assert.are.equal(timestamp, getTimestamp("", 1))
      end)

      it("should read the first line of a console as line 0", function()
        local win = "getTimestampFirstLineConsole"
        createMiniConsole(win, 0, 0, 100, 100)
        finally(function() deleteMiniConsole(win) end)
        clearWindow(win)
        echo(win, "only line")
        assert.are.equal(0, getLineNumber(win))
        assert.is_string(getTimestamp(win, getLineNumber(win)))
        assert.is_nil(getTimestamp(win, 1))
      end)

      it("gives a line the local time it arrived at, as hh:mm:ss.zzz and a space", function()
        -- before the echo: the line may keep the time the echo read, a fraction of a millisecond earlier
        local before = os.date("%H:%M:%S")
        echo("\n")
        local line = getLastLineNumber("main")
        feedTriggers("getTimestamp arrival line\n")
        local after = os.time()
        local timestamp = getTimestamp(line)
        assert.matches("^%d%d:%d%d:%d%d%.%d%d%d $", timestamp)
        -- os.time() reads a coarser clock that can still be on the last second
        -- for a few milliseconds after the line's timestamp has moved on
        local second = timestamp:sub(1, 8)
        local latest = os.date("%H:%M:%S", after + 1)
        local inTime = second == before or second == os.date("%H:%M:%S", after) or second == latest
        assert.is_true(inTime, string.format("%s is not between %s and %s", timestamp, before, latest))
      end)

      it("gives the line the game has not written to yet no timestamp", function()
        echo("\n")
        feedTriggers("getTimestamp line before the open one\n")
        assert.are.equal("", getTimestamp(getLastLineNumber("main")))
      end)

      -- a timestamp becomes text when it is read, so reading one line must not answer for another
      it("gives each of two lines read in turn its own time", function()
        echo("\n")
        local first = getLastLineNumber("main")
        feedTriggers("getTimestamp first of two\n")
        local start = getEpoch()
        repeat until getEpoch() - start >= 0.005
        feedTriggers("getTimestamp second of two\n")
        local a, b = getTimestamp(first), getTimestamp(first + 1)
        assert.are_not.equal(a, b)
        assert.are.equal(a, getTimestamp(first))
      end)

      it("gives a line that arrived with another the time it was stored, after the other's trigger ran", function()
        -- a stored line's time is only ever reused once the TSC rate has been measured, over 100 ms
        echo("\n")
        local calibrationStart = getEpoch()
        repeat until getEpoch() - calibrationStart >= 0.12
        echo("\n")
        local first = getLastLineNumber("main")
        local triggerId = tempExactMatchTrigger("getTimestamp slow trigger line", function()
          local start = getEpoch()
          repeat until getEpoch() - start >= 0.005
        end)
        finally(function() killTrigger(triggerId) end)
        feedTriggers("getTimestamp slow trigger line\ngetTimestamp line after it\n")
        assert.are.equal("getTimestamp line after it", getLines(first + 1, first + 2)[1])
        assert.are_not.equal(getTimestamp(first), getTimestamp(first + 1))
      end)

      it("should return nil+msg for a negative line number", function()
        local timestamp, err = getTimestamp(-1)
        assert.is_nil(timestamp)
        assert.is_true(err:find("should not be negative", 1, true) ~= nil, err)
      end)

      it("should return nil+msg for an out-of-range line number", function()
        local timestamp, err = getTimestamp(getLineCount() + 1000)
        assert.is_nil(timestamp)
        assert.is_string(err)
        assert.is_true(err:find("beyond the last line", 1, true) ~= nil)
      end)

      it("should return nil+msg for an out-of-range line number in a miniconsole", function()
        createMiniConsole("getTimestampTestConsole", 0, 0, 100, 100)
        local timestamp, err = getTimestamp("getTimestampTestConsole", 1000000)
        assert.is_nil(timestamp)
        assert.is_string(err)
        assert.is_true(err:find("beyond the last line", 1, true) ~= nil)
        deleteMiniConsole("getTimestampTestConsole")
      end)
    end)

    describe("Tests the functionality of getSubsystemMemoryStats", function()
      it("counts the main console's buffer lines", function()
        if not getSubsystemMemoryStats then
          pending("only a USE_MEMORY_TRACKING build registers getSubsystemMemoryStats")
        end
        local before = getSubsystemMemoryStats().console_buffer_lines
        -- the buffer keeps an empty line ready after the last line feed, which
        -- getLineCount() leaves out
        assert.equals(getLineCount() + 1, before)

        echo("getSubsystemMemoryStats test line\n")

        assert.equals(before + 1, getSubsystemMemoryStats().console_buffer_lines)
      end)
    end)

    describe("Tests the functionality of getModulePath", function()
      it("should return nil+msg for a module that does not exist", function()
        local path, err = getModulePath("busted-nonexistent-module")
        assert.is_nil(path)
        assert.is_string(err)
        assert.is_true(err:find("module doesn't exist", 1, true) ~= nil)
      end)
    end)

    describe("Tests the functionality of getModulePriority", function()
      it("should return nil+msg for a module that does not exist", function()
        local priority, err = getModulePriority("busted-nonexistent-module")
        assert.is_nil(priority)
        assert.is_string(err)
        assert.is_true(err:find("module doesn't exist", 1, true) ~= nil)
      end)
    end)

    describe("Tests the functionality of getCommandSeparator", function()
      it("returns the separator the profile splits commands on", function()
        assert.equals(";;", getCommandSeparator())
      end)

      it("returns the separator that actually splits a command", function()
        local fired = {}
        local first = tempAlias("^mudletSpecSeparatorA$", function() fired[#fired + 1] = "A" end)
        local second = tempAlias("^mudletSpecSeparatorB$", function() fired[#fired + 1] = "B" end)
        finally(function()
          killAlias(tostring(first))
          killAlias(tostring(second))
        end)

        expandAlias("mudletSpecSeparatorA" .. getCommandSeparator() .. "mudletSpecSeparatorB", false)

        assert.same({"A", "B"}, fired)
      end)
    end)

    describe("Tests the functionality of getEpoch", function()
      it("gives the seconds since the epoch, whatever the local time zone", function()
        local before = os.time()
        local epoch = getEpoch()
        local after = os.time()
        -- os.time() reads a coarser clock that can still be on the last second
        -- for a few milliseconds after getEpoch()'s has moved on
        assert.is_true(epoch >= before and epoch < after + 2, string.format("%f is not between %d and %d", epoch, before, after + 2))
      end)
    end)

    describe("Tests the functionality of getTime", function()
      it("raises a Lua error when the first argument is not a boolean", function()
        assertArgError(function() getTime("yes") end, "getTime: bad argument #1 type")
      end)

      it("raises a Lua error when the format is not a string", function()
        assertArgError(function() getTime(true, {}) end, "getTime: bad argument #2 type")
      end)

      it("returns the time as a string in the documented default format", function()
        local time = getTime(true)
        assert.is_string(time)
        assert.is_truthy(time:match("^%d%d%d%d%.%d%d%.%d%d %d%d:%d%d:%d%d%.%d%d%d$"), time)
      end)

      it("honours a custom format", function()
        assert.equals(getTime(true, "yyyy"), tostring(getTime().year))
        assert.is_truthy(getTime(true, "hh:mm"):match("^%d%d:%d%d$"))
      end)

      it("returns a table of the parts when not asked for a string", function()
        local time = getTime()
        assert.is_table(time)
        for _, field in ipairs({"year", "month", "day", "hour", "min", "sec", "msec"}) do
          assert.is_number(time[field], field .. " is missing")
        end
        assert.is_true(time.month >= 1 and time.month <= 12)
        assert.is_true(time.day >= 1 and time.day <= 31)
        assert.is_true(time.hour >= 0 and time.hour <= 23)
        assert.is_true(time.min >= 0 and time.min <= 59)
        assert.is_true(time.sec >= 0 and time.sec <= 60)
        assert.is_true(time.msec >= 0 and time.msec <= 999)
      end)

      it("returns the same date in both forms", function()
        -- each call reads the clock afresh, so a run that steps over midnight
        -- between the two would see different dates: the table form is read
        -- between two string forms and has to match one of them
        local before = getTime(true, "yyyy-MM-dd")
        local asTable = getTime()
        local after = getTime(true, "yyyy-MM-dd")

        local asDate = string.format("%04d-%02d-%02d", asTable.year, asTable.month, asTable.day)
        assert.is_true(asDate == before or asDate == after, asDate .. " is neither " .. before .. " nor " .. after)
      end)
    end)

    describe("Tests the functionality of getProcessID", function()
      it("returns this process's own id", function()
        local pid = getProcessID()
        assert.is_number(pid)
        assert.equals(math.floor(pid), pid)
        assert.equals(pid, getProcessID())
        if getOS() == "linux" then
          -- the number is only worth anything if the operating system agrees
          -- that it is this process
          assert.equals("directory", lfs.attributes("/proc/" .. pid, "mode"))
        else
          assert.is_true(pid > 0)
        end
      end)
    end)

    describe("Tests the functionality of getServerEncodingsList", function()
      it("lists ASCII first and then every encoding Mudlet can be switched to", function()
        local encodings = getServerEncodingsList()
        assert.is_table(encodings)
        assert.equals("ASCII", encodings[1])
        assert.is_true(#encodings > 1)

        local seen = {}
        for _, encoding in ipairs(encodings) do
          assert.is_string(encoding)
          -- the "M_" prefix marks Mudlet's own codecs and is not part of the
          -- name the rest of the API uses
          assert.is_nil(encoding:find("^M_"), encoding .. " leaked its internal prefix")
          assert.is_nil(seen[encoding], encoding .. " is listed twice")
          seen[encoding] = true
        end
        assert.is_true(seen[getServerEncoding()], "the encoding in use is not in the list")
      end)

      it("names every encoding in the form setServerEncoding accepts", function()
        finally(restoreServerEncoding())

        for _, encoding in ipairs(getServerEncodingsList()) do
          assert.is_true(setServerEncoding(encoding), "the list offered " .. encoding .. " but setServerEncoding refused it")
          assert.equals(encoding, getServerEncoding())
        end
      end)
    end)

    describe("Tests the functionality of getMudletInfo", function()
      it("returns nothing and reports the encodings on the main console", function()
        local mark = getLastLineNumber("main")

        assert.equals(0, select('#', getMudletInfo()))

        local text = textFrom(mark)
        -- a profile that has not been switched to a real encoding reports the
        -- ASCII it falls back to in quotes
        local encoding = getServerEncoding()
        local reported = containsWrapped(text, "Current encoding: " .. encoding) or containsWrapped(text, 'Current encoding: "' .. encoding .. '"')
        assert.is_true(reported, text)
        assert.is_true(containsWrapped(text, "Available encodings:"), text)
        for _, encoding in ipairs(getServerEncodingsList()) do
          assert.is_true(containsWrapped(text, encoding), encoding .. " was not reported")
        end
      end)
    end)

    describe("Tests the functionality of getWindowsCodepage", function()
      it("only answers on Windows", function()
        local codepage, err = getWindowsCodepage()
        if getOS() == "windows" then
          assert.is_string(codepage)
          assert.is_nil(err)
          return
        end
        assert.is_nil(codepage)
        assert.is_true(contains(err, "only needed on Windows"), tostring(err))
      end)
    end)

    describe("Tests the functionality of getCharacterName", function()
      it("returns nil+msg while no character name is set", function()
        local name, err = getCharacterName()
        if name ~= nil then
          -- a profile that has a login set answers with it instead
          assert.is_string(name)
          assert.is_true(#name > 0)
          return
        end
        assert.equals("no character name set", err)
      end)
    end)

    describe("Tests the profile description accessors", function()
      -- The description is profile data on disk, so every spec here puts back
      -- what it found: the self-test profile is reused between runs.
      local descriptionFile = getMudletHomeDir() .. "/description"

      -- A game Mudlet lists in the connection dialog that has no folder here, or
      -- nil if they all have one. Such a name resolves for a profile lookup
      -- without being a profile, which is the case worth testing. getProfiles()
      -- lists folders, so a bundled game missing from it has none; several are
      -- offered so that a run against a config where some have been opened still
      -- finds one.
      local function unopenedBundledGame()
        local profiles = getProfiles()
        for _, game in ipairs({"Achaea", "Aetolia", "Lusternia", "Imperian", "StickMUD", "Materia Magica"}) do
          if not profiles[game] then
            return game
          end
        end
      end

      local function restoreDescription()
        local original = getProfileInformation()
        -- a profile that has never had a description has no file for one, and
        -- writing the empty string back would leave one behind
        local hadFile = fileExists(descriptionFile)
        return function()
          setProfileInformation(original)
          if not hadFile then
            os.remove(descriptionFile)
          end
        end
      end

      describe("Tests the functionality of getProfileInformation", function()
        it("raises a Lua error when the profile name is not a string", function()
          assertArgError(function() getProfileInformation({}) end, "getProfileInformation: bad argument #1 type")
        end)

        it("returns nil+msg for an empty profile name", function()
          local info, err = getProfileInformation("")
          assert.is_nil(info)
          assert.equals("getProfileInformation: profile name cannot be empty", err)
        end)

        it("returns nil+msg for a profile that does not exist", function()
          local info, err = getProfileInformation("mudlet-spec-never-a-profile")
          assert.is_nil(info)
          assert.is_true(contains(err, "does not exist"), tostring(err))
        end)

        it("returns a string for this profile", function()
          assert.is_string(getProfileInformation())
          assert.equals(getProfileInformation(), getProfileInformation(getProfileName()))
        end)

        -- the connection dialog shows a bundled game's blurb without saving it, so
        -- its folder has no description file until the player sets one
        it("gives the description a bundled game ships with when none is saved", function()
          finally(restoreDescription())
          os.remove(descriptionFile)

          local shipped = getProfileInformation()
          assert.is_true(contains(shipped, "Busted"), shipped)
          assert.equals(shipped, getProfileInformation(getProfileName()))
          assert.equals(shipped, getProfiles()[getProfileName()].description)
        end)
      end)

      describe("Tests the functionality of setProfileInformation", function()
        it("raises a Lua error when called with no arguments", function()
          assertArgError(function() setProfileInformation() end, "setProfileInformation: bad argument #1 type")
        end)

        it("raises a Lua error when the two argument form has no text", function()
          assertArgError(function() setProfileInformation(getProfileName(), {}) end, "setProfileInformation: bad argument #2 type")
        end)

        it("round-trips a description through getProfileInformation", function()
          finally(restoreDescription())

          assert.is_true(setProfileInformation("set by the Miscallaneous specs"))
          assert.equals("set by the Miscallaneous specs", getProfileInformation())
          assert.equals("set by the Miscallaneous specs", getProfileInformation(getProfileName()))
        end)

        it("round-trips a description named by profile", function()
          finally(restoreDescription())

          assert.is_true(setProfileInformation(getProfileName(), "named form"))
          assert.equals("named form", getProfileInformation())
        end)

        it("matches the profile whatever case it is named in", function()
          finally(restoreDescription())

          assert.is_true(setProfileInformation(getProfileName():upper(), "shouted form"))
          assert.equals("shouted form", getProfileInformation())
          -- naming the profile in the wrong case must find the folder it has,
          -- not make a second one beside it
          assert.is_nil(getProfiles()[getProfileName():upper()])
        end)

        it("is what getProfiles reports as the description", function()
          finally(restoreDescription())
          setProfileInformation("as seen by getProfiles")

          assert.equals("as seen by getProfiles", getProfiles()[getProfileName()].description)
        end)

        it("refuses a profile that does not exist", function()
          local ok, err = setProfileInformation("mudlet-spec-never-a-profile", "text")
          assert.is_nil(ok)
          assert.equals("profile 'mudlet-spec-never-a-profile' does not exist", err)
          -- refusing is not enough on its own: the write goes through
          -- writeProfileData(), which creates whatever folder it is handed, and
          -- a folder here is a profile to getProfiles() and the connection dialog
          local profiles = getProfiles()
          assert.is_table(profiles[getProfileName()], "getProfiles() answered nothing at all")
          assert.is_nil(profiles["mudlet-spec-never-a-profile"])
        end)

        it("refuses a game Mudlet ships with that has no profile of its own", function()
          local game = unopenedBundledGame()
          if not game then
            pending("every bundled game this spec knows of has a profile here")
            return
          end

          -- the getter answers for this name, which is what makes it the
          -- bundled-game case rather than a second unknown-name spec
          assert.is_string(getProfileInformation(game))

          local ok, err = setProfileInformation(game, "text")
          assert.is_nil(ok)
          assert.equals(("profile '%s' does not exist"):format(game), err)
          assert.is_nil(getProfiles()[game])
        end)
      end)

      describe("Tests the functionality of clearProfileInformation", function()
        it("raises a Lua error when the profile name is not a string", function()
          assertArgError(function() clearProfileInformation({}) end, "clearProfileInformation: bad argument #1 type")
        end)

        it("refuses a profile that does not exist", function()
          local ok, err = clearProfileInformation("mudlet-spec-never-a-profile")
          assert.is_nil(ok)
          assert.equals("profile 'mudlet-spec-never-a-profile' does not exist", err)
          assert.is_nil(getProfiles()["mudlet-spec-never-a-profile"])
        end)

        it("refuses a game Mudlet ships with that has no profile of its own", function()
          local game = unopenedBundledGame()
          if not game then
            pending("every bundled game this spec knows of has a profile here")
            return
          end

          assert.is_string(getProfileInformation(game))

          local ok, err = clearProfileInformation(game)
          assert.is_nil(ok)
          assert.equals(("profile '%s' does not exist"):format(game), err)
          -- clearing writes the description the game ships with, so a folder
          -- made here would not merely exist, it would read as a set up profile
          assert.is_nil(getProfiles()[game])
        end)

        it("puts back the description a bundled game ships with", function()
          finally(restoreDescription())
          setProfileInformation("something else entirely")

          -- both forms have to restore the blurb, so the named one clears first
          -- and the description is dirtied again for the no-argument one
          assert.is_true(clearProfileInformation(getProfileName()))
          setProfileInformation("something else entirely")
          assert.is_true(clearProfileInformation())

          -- the self-test profile is one of Mudlet's own games, so clearing
          -- restores its built-in blurb rather than emptying the description
          local restored = getProfileInformation()
          assert.is_string(restored)
          assert.are_not.equals("something else entirely", restored)
          assert.is_true(contains(restored, "Busted"), restored)
        end)
      end)
    end)

    describe("Tests the command history saving accessors", function()
      describe("Tests the functionality of getSaveCommandHistory", function()
        it("returns nil+msg for a command line that does not exist", function()
          local saving, err = getSaveCommandHistory("mudlet-spec-no-such-command-line")
          assert.is_nil(saving)
          assert.is_true(contains(err, "not found"), tostring(err))
        end)

        it("answers for the main command line when not told which one", function()
          local saving, message = getSaveCommandHistory()
          assert.is_boolean(saving)
          assert.is_string(message)
          -- the name it defaults to is what makes the two forms the same call,
          -- so the state is set through the named form and read back through both
          finally(function() setSaveCommandHistory("main", saving) end)
          assert.is_true(setSaveCommandHistory("main", not saving))
          assert.equals(not saving, (getSaveCommandHistory()))
          assert.equals(not saving, (getSaveCommandHistory("main")))
        end)
      end)

      describe("Tests the functionality of setSaveCommandHistory", function()
        it("raises a Lua error when the argument is neither a name nor a boolean", function()
          assertArgError(function() setSaveCommandHistory(5) end, "setSaveCommandHistory: bad argument #1 type")
        end)

        it("turns saving on when told which command line, or none at all, but not whether to", function()
          local original = getSaveCommandHistory()
          finally(function() setSaveCommandHistory(original) end)
          -- turning it off first is what makes turning it on observable, so the
          -- off state is asserted rather than assumed
          assert.is_true(setSaveCommandHistory(false))
          assert.is_false((getSaveCommandHistory()))

          assert.is_true(setSaveCommandHistory())
          assert.is_true((getSaveCommandHistory()))

          assert.is_true(setSaveCommandHistory(false))
          assert.is_false((getSaveCommandHistory()))
          assert.is_true(setSaveCommandHistory("main"))
          assert.is_true((getSaveCommandHistory()))
        end)

        it("turns saving on for the command line it is named, and no other", function()
          -- "main" is also the name the no-argument form falls back to, so only
          -- a second command line can tell "the name was read" from "the name
          -- was dropped and main was used"
          local commandLine = "mudlet-spec-save-history"
          createCommandLine(commandLine, 10, 10, 120, 30)
          local original = getSaveCommandHistory()
          finally(function()
            setSaveCommandHistory("main", original)
            deleteCommandLine(commandLine)
          end)

          assert.is_true(setSaveCommandHistory(commandLine, false))
          assert.is_true(setSaveCommandHistory("main", false))

          assert.is_true(setSaveCommandHistory(commandLine))

          assert.is_true((getSaveCommandHistory(commandLine)))
          assert.is_false((getSaveCommandHistory("main")))
        end)

        it("returns nil+msg for a command line that does not exist", function()
          local ok, err = setSaveCommandHistory("mudlet-spec-no-such-command-line")
          assert.is_nil(ok)
          assert.is_true(contains(err, "not found"), tostring(err))
        end)

        it("round-trips through getSaveCommandHistory", function()
          local original = getSaveCommandHistory()
          finally(function() setSaveCommandHistory(original) end)

          assert.is_true(setSaveCommandHistory(false))
          assert.is_false((getSaveCommandHistory()))
          assert.equals("disabled", (select(2, getSaveCommandHistory())))

          assert.is_true(setSaveCommandHistory("main", true))
          local saving, message = getSaveCommandHistory("main")
          assert.is_true(saving)
          assert.equals("enabled (" .. getConfig("commandLineHistorySaveSize") .. " lines will be saved)", message)
        end)

        it("is refused, and the getter reports off, while the profile has history saving turned off", function()
          local savedLines = getConfig("commandLineHistorySaveSize")
          finally(function() setConfig("commandLineHistorySaveSize", savedLines) end)

          setConfig("commandLineHistorySaveSize", 0)

          local saving, getterMessage = getSaveCommandHistory()
          assert.is_false(saving)
          assert.equals("disabled by profile global preference", getterMessage)

          local ok, setterMessage = setSaveCommandHistory(true)
          assert.is_nil(ok)
          assert.equals("disabled by profile global preference", setterMessage)
        end)
      end)

      -- Host keeps profile.ini open and lets QSettings write it out on the next
      -- pass through the event loop instead of syncing every write, so what a
      -- command line stores has to reach the disk without anyone asking for a
      -- save, and two command lines created in the same pass must not be handed
      -- the same history file.
      describe("Tests that the command line settings reach the profile's profile.ini", function()
        local function iniValue(key)
          local file = io.open(getMudletHomeDir() .. "/profile.ini", "r")
          if not file then
            return nil
          end
          local ini = file:read("*a")
          file:close()
          -- QSettings stores CommandLines/Group/name as "Group\name=" under a
          -- [CommandLines] header; the name can hold pattern characters, so
          -- find it as plain text
          local start = ini:find(key .. "=", 1, true)
          if not start then
            return nil
          end
          return ini:match("=([^\r\n]*)", start)
        end

        it("gives each command line its own history file and writes the mapping out within one pass of the event loop", function()
          if not testMode then
            pending("only test mode can pump the event loop")
            return
          end
          local first, second = "mudlet-spec-ini-first", "mudlet-spec-ini-second"
          finally(function()
            deleteCommandLine(first)
            deleteCommandLine(second)
          end)
          createCommandLine(first, 10, 10, 120, 30)
          createCommandLine(second, 10, 50, 120, 30)
          pumpEvents(50)

          local firstFile = iniValue("NameMapping\\" .. first)
          local secondFile = iniValue("NameMapping\\" .. second)
          assert.is_string(firstFile, "the first command line's history file mapping never reached profile.ini")
          assert.is_string(secondFile, "the second command line's history file mapping never reached profile.ini")
          assert.are_not.equals(firstFile, secondFile)
        end)

        it("writes a changed history saving setting out with the end of session save", function()
          if not testMode then
            pending("only test mode can pump the event loop")
            return
          end
          local commandLine = "mudlet-spec-ini-save-history"
          -- setSaveCommandHistory() refuses while the profile-wide history size is zero
          local savedLines = getConfig("commandLineHistorySaveSize")
          finally(function()
            setConfig("commandLineHistorySaveSize", savedLines)
            deleteCommandLine(commandLine)
          end)
          setConfig("commandLineHistorySaveSize", 10)
          createCommandLine(commandLine, 10, 10, 120, 30)
          -- a new command line starts from whatever the last run left in the
          -- file, so flipping that is what makes this a fresh write every time
          local flipped = not getSaveCommandHistory(commandLine)
          assert.is_true(setSaveCommandHistory(commandLine, flipped))

          -- The setting only leaves the command line on
          -- Host::signal_saveCommandLinesHistory, which saveProfile() emits when
          -- given no arguments. A save another spec started can still be running,
          -- and saveProfile() answers nil until it finishes.
          local saved, message
          for _ = 1, 100 do
            saved, message = saveProfile()
            if saved then
              break
            end
            pumpEvents(50)
          end
          assert.is_true(saved, tostring(message))
          pumpEvents(50)
          assert.equals(tostring(flipped), iniValue("SaveHistory\\" .. commandLine))
        end)
      end)

      -- The command lines only hear that the session is ending through
      -- Host::signal_saveCommandLinesHistory, which Host::saveProfile() emits
      -- only when given neither a folder nor a name, and nothing else writes
      -- these files. Taking the file away and asking for that save back is
      -- therefore a yes/no answer on whether the signal still reaches
      -- TCommandLine::slot_saveHistory: cut the wire and every command line's
      -- history is silently never written again, which the user only discovers
      -- on the next launch.
      describe("Tests that an end of session save writes the command line histories", function()
        it("writes the main command line's history file out again", function()
          -- slot_saveHistory() returns without writing anything unless both of
          -- these are on, so they are what makes a missing file mean the signal
          -- and not the settings. Putting the per-command-line one back first:
          -- it is refused outright while the profile-wide size is zero.
          local savedLines = getConfig("commandLineHistorySaveSize")
          local savedSaving = getSaveCommandHistory("main")
          finally(function()
            setSaveCommandHistory("main", savedSaving)
            setConfig("commandLineHistorySaveSize", savedLines)
          end)

          setConfig("commandLineHistorySaveSize", 10)
          assert.is_true(setSaveCommandHistory("main", true))

          local historyFile = getMudletHomeDir() .. "/command_history_main"
          os.remove(historyFile)
          assert.is_false(fileExists(historyFile), "the previous history file could not be cleared")

          local saved, message = saveWaitingOutAnyOtherSave()
          if not saved and not testMode then
            pending("the profile save was refused and only test mode can wait one out: " .. tostring(message))
            return
          end
          assert.is_true(saved, tostring(message))

          -- slot_saveHistory() writes from inside the emit, so the file is
          -- there by the time saveProfile() has returned
          assert.is_true(fileExists(historyFile), "the end of session save never wrote the command line history out")
        end)

        it("writes nothing for a command line whose history saving is turned off", function()
          local savedLines = getConfig("commandLineHistorySaveSize")
          local savedSaving = getSaveCommandHistory("main")
          finally(function()
            setSaveCommandHistory("main", savedSaving)
            setConfig("commandLineHistorySaveSize", savedLines)
          end)

          -- the profile-wide size stays on, so only the per-command-line
          -- setting is left to answer for the file not coming back
          setConfig("commandLineHistorySaveSize", 10)
          assert.is_true(setSaveCommandHistory("main", false))
          assert.is_false((getSaveCommandHistory("main")))

          local historyFile = getMudletHomeDir() .. "/command_history_main"
          os.remove(historyFile)
          assert.is_false(fileExists(historyFile), "the previous history file could not be cleared")

          local saved, message = saveWaitingOutAnyOtherSave()
          if not saved and not testMode then
            pending("the profile save was refused and only test mode can wait one out: " .. tostring(message))
            return
          end
          assert.is_true(saved, tostring(message))

          assert.is_false(fileExists(historyFile), "the history was written out despite saving being turned off for that command line")
        end)
      end)
    end)

    -- saveProfile() hands the file it wrote back to the script, so the path it
    -- reports has to be a tidy one. Two joins can double a separator: the one in
    -- Host::saveProfile(), where the profile's own save directory already ends
    -- in a separator, and the Lua binding's "save as" join, which is the one a
    -- call with a file name as well as a folder takes.
    describe("Tests the functionality of saveProfile", function()
      -- The write runs on a pool thread, so the file only turns up some time
      -- after saveProfile() has answered, and only test mode can pump the event
      -- loop to wait for it. This is a smoke check that a save happened at all:
      -- fileExists() asks the OS, which collapses "//", so it cannot tell a
      -- doubled separator from a single one - the assertions on the string can.
      local function assertSaveTurnedUp(path)
        if not testMode then
          return
        end
        for _ = 1, 200 do
          if fileExists(path) then
            return
          end
          pumpEvents(50)
        end
        assert.is_true(fileExists(path), "no profile save turned up at " .. tostring(path))
      end

      -- A directory of its own for the saves that go outside the profile's own
      -- save directory, taken away again with whatever landed in it. The saves
      -- below have all been waited for by the time this runs, so nothing is
      -- taken out from under a write still on its way.
      local function scratchFolder(name)
        local folder = getMudletHomeDir() .. "/" .. name
        lfs.mkdir(folder)
        finally(function()
          for entry in lfs.dir(folder) do
            if entry ~= "." and entry ~= ".." then
              os.remove(folder .. "/" .. entry)
            end
          end
          lfs.rmdir(folder)
        end)
        return folder
      end

      it("reports the default save in the profile's own save directory with a single separator", function()
        local saved, path = saveWaitingOutAnyOtherSave()
        assert.is_true(saved, "saveProfile() refused the save: " .. tostring(path))
        assert.is_false(contains(path, "//"), "saveProfile() reported " .. tostring(path))
        assert.equals(getMudletHomeDir() .. "/current", path:match("^(.*)/[^/]+$"))
        assertSaveTurnedUp(path)
      end)

      it("reports a single separator for a save into a folder that ends in one", function()
        local folder = scratchFolder("mudlet-spec-save-folder")

        local saved, path = saveWaitingOutAnyOtherSave(folder .. "/")
        assert.is_true(saved, "saveProfile() refused the save: " .. tostring(path))
        assert.is_false(contains(path, "//"), "saveProfile() reported " .. tostring(path))
        assert.equals(folder, path:match("^(.*)/[^/]+$"))
        assertSaveTurnedUp(path)
      end)

      it("reports a single separator for a named save into a folder that ends in one", function()
        local folder = scratchFolder("mudlet-spec-save-as-folder")

        local saved, path = saveWaitingOutAnyOtherSave(folder .. "/", "mudlet-spec-saved")
        assert.is_true(saved, "saveProfile() refused the save: " .. tostring(path))
        assert.equals(folder .. "/mudlet-spec-saved.xml", path)
        assertSaveTurnedUp(path)
      end)

      it("leaves a name that already ends in .xml with the one suffix", function()
        local folder = scratchFolder("mudlet-spec-suffix-folder")

        local saved, path = saveWaitingOutAnyOtherSave(folder, "mudlet-spec-saved.xml")
        assert.is_true(saved, "saveProfile() refused the save: " .. tostring(path))
        assert.equals(folder .. "/mudlet-spec-saved.xml", path)
        assertSaveTurnedUp(path)
      end)

      -- Where a ".." is resolved is the filesystem's business - a symbolic link
      -- in front of one makes collapsing it here point somewhere else - so this
      -- pins only what the fix is about: one separator, and a save really at the
      -- path that came back. The way back in leaves the file in the scratch
      -- folder, which is swept up either way.
      it("reports a single separator for a folder with a .. in it", function()
        local name = "mudlet-spec-dotdot-folder"
        local folder = scratchFolder(name)

        local saved, path = saveWaitingOutAnyOtherSave(folder .. "/../" .. name .. "/", "mudlet-spec-dotdot")
        assert.is_true(saved, "saveProfile() refused the save: " .. tostring(path))
        assert.is_false(contains(path, "//"), "saveProfile() reported " .. tostring(path))
        assertSaveTurnedUp(path)
      end)

      -- A file name that names a place of its own wins the join outright: the
      -- folder is dropped and the save lands at the root of the filesystem. It
      -- is refused instead, with the nil and the message the binding answers any
      -- other unusable argument with. Which names count is the platform's rule.
      it("refuses a file name that is an absolute path instead of saving outside the folder it was given", function()
        local absoluteName = getOS() == "windows" and "C:/mudlet-spec-absolute" or "/mudlet-spec-absolute"
        local escapee = absoluteName .. ".xml"
        finally(function()
          os.remove(escapee)
        end)

        local saved, message = saveProfile(getMudletHomeDir(), absoluteName)
        assert.is_nil(saved, "saveProfile() took the save and reported " .. tostring(message))
        assert.is_true(contains(tostring(message), "absolute path"), "saveProfile() answered " .. tostring(message))
        assert.is_false(fileExists(escapee), "the save landed at " .. escapee)
      end)

      -- changing most application-wide settings does not write Mudlet.ini, so a
      -- save has to, or a crash after it loses the change
      it("writes the application-wide settings to Mudlet.ini as well", function()
        if not testMode then
          pending("only test mode can wait out this test's save, so the save putting Mudlet.ini back would be refused")
          return
        end
        local iniFile = getMudletHomeDir():match("^(.*)/profiles/[^/]+$") .. "/Mudlet.ini"
        local function onDisk()
          local file = io.open(iniFile, "r")
          if not file then
            return nil
          end
          local value
          for line in file:lines() do
            value = line:match("^showTabConnectionIndicators=(.*)$") or value
          end
          file:close()
          return value
        end
        local original = getConfig("showTabConnectionIndicators")
        -- the opposite of what the file holds, so only this save can put it there
        local wanted = onDisk() ~= "true"
        finally(function()
          setConfig("showTabConnectionIndicators", original)
          local restored, why = saveWaitingOutAnyOtherSave()
          assert.is_true(restored, "Mudlet.ini keeps the test's value: " .. tostring(why))
        end)
        assert.is_true(setConfig("showTabConnectionIndicators", wanted))

        local saved, message = saveWaitingOutAnyOtherSave()
        assert.is_true(saved, tostring(message))

        assert.are.equal(tostring(wanted), onDisk(), "Mudlet.ini at " .. iniFile .. " did not get the new value")
      end)

      -- Only nil stands for no folder: any other folder that is not a string
      -- raises, as a file name that is not a string does
      it("raises for a folder that is not a string", function()
        local folder = scratchFolder("mudlet-spec-save-folder-type")
        local name = folder .. "/mudlet-spec-saved"

        for _, notAFolder in ipairs({ {}, true, false }) do
          local calls = {
            function() return saveProfile(notAFolder) end,
            function() return saveProfile(notAFolder, name) end,
          }
          for _, call in ipairs(calls) do
            local ok, err, path = pcall(call)
            -- A save taken anyway is waited out, so the cleanup cannot race it
            if ok and err then
              assertSaveTurnedUp(path)
            end
            assert.is_false(ok, "saveProfile() took a " .. type(notAFolder) .. " as its folder")
            local expected = "saveProfile: bad argument #1 type (folder as string is optional, got " .. type(notAFolder) .. "!)"
            assert.is_true(contains(tostring(err), expected), "saveProfile() raised " .. tostring(err))
          end
        end
        assert.is_false(fileExists(name .. ".xml"), "the save landed at " .. name .. ".xml")
      end)

      it("reports a folder that is not a string ahead of a file name that is not one either", function()
        local ok, err = pcall(saveProfile, {}, {})
        assert.is_false(ok, "saveProfile() took two tables")
        assert.is_true(contains(tostring(err), "saveProfile: bad argument #1 type"), "saveProfile() raised " .. tostring(err))
      end)
    end)

    describe("Tests the logging functions", function()
      describe("Tests the functionality of startLogging", function()
        it("raises a Lua error when called with no arguments", function()
          assertArgError(function() startLogging() end, "startLogging: bad argument #1 type")
        end)

        it("starts and stops logging, reporting the file it uses", function()
          local logPath
          finally(function()
            startLogging(false)
            if logPath then
              os.remove(logPath)
            end
          end)

          local started, startMessage, startPath, startState = startLogging(true)
          logPath = startPath
          assert.is_true(started)
          assert.is_string(startPath)
          assert.equals(1, startState)
          assert.is_true(contains(startMessage, startPath), startMessage)
          assert.is_true(fileExists(startPath), "no log file was created")

          echo("mudlet-spec-logged-line\n")

          local stopped, stopMessage, stopPath, stopState = startLogging(false)
          assert.is_true(stopped)
          assert.equals(startPath, stopPath)
          assert.equals(0, stopState)
          assert.is_true(contains(stopMessage, "stopped being logged"), stopMessage)
          -- the line logged most recently is held back for duplicate detection
          -- and only written out when logging stops, so read the file after
          assert.is_true(contains(readFile(startPath), "mudlet-spec-logged-line"), "the console output did not reach the log")
        end)

        it("reports, rather than repeats, a state it is already in", function()
          local logPath
          finally(function()
            startLogging(false)
            if logPath then
              os.remove(logPath)
            end
          end)

          local alreadyOff, offMessage, offPath, offState = startLogging(false)
          assert.is_nil(alreadyOff)
          assert.equals("Main console output was already not being logged to a file.", offMessage)
          assert.is_nil(offPath)
          assert.equals(-2, offState)

          logPath = select(3, startLogging(true))
          local alreadyOn, onMessage, onPath, onState = startLogging(true)
          assert.is_nil(alreadyOn)
          assert.equals(logPath, onPath)
          assert.equals(-1, onState)
          assert.is_true(contains(onMessage, "already being logged"), onMessage)
        end)
      end)

      describe("Tests the functionality of logging in plain text", function()
        it("writes each received line on a line of its own", function()
          local logPath
          local htmlLogging = getConfig("logInHTML")
          finally(function()
            if logPath then
              startLogging(false)
              os.remove(logPath)
            end
            setConfig("logInHTML", htmlLogging)
          end)
          setConfig("logInHTML", false)

          local started, _, startPath = startLogging(true)
          assert.is_true(started, "logging was already on, so the log file is not this spec's to delete")
          logPath = startPath
          feedTelnet("\27[0m\27[31mSpecTextLogA\27[0m\nSpecTextLogB\n")
          -- a received line is only written once the next one commits
          feedTelnet("SpecTextLogFlush\n")
          startLogging(false)

          local contents = readFile(logPath)
          assert.is_string(contents, "the text log file that was closed is not readable")
          assert.is_true(contains(contents, "SpecTextLogA\nSpecTextLogB\n"), "the received lines were not logged one per line")
        end)

        -- svof's "(wake up)" is echoed like this after a prompt
        it("logs an echo left open below a prompt as the console shows it", function()
          local logPath
          local htmlLogging = getConfig("logInHTML")
          finally(function()
            if logPath then
              startLogging(false)
              os.remove(logPath)
            end
            setConfig("logInHTML", htmlLogging)
          end)
          setConfig("logInHTML", false)

          local started, _, startPath = startLogging(true)
          assert.is_true(started, "logging was already on, so the log file is not this spec's to delete")
          logPath = startPath
          local mark = getLastLineNumber("main")
          feedTelnet("SpecOpenEchoBefore\nSpecOpenEchoPrompt>\255\249")
          echo("\nSpecOpenEcho")
          feedTelnet("SpecOpenEchoAfter\nSpecOpenEchoFlush\n")
          local shown = getLines("main", mark, getLastLineNumber("main") + 1)
          startLogging(false)

          local first, last
          for i, text in ipairs(shown) do
            if text == "SpecOpenEchoBefore" then
              first = i
            elseif text == "SpecOpenEchoAfter" then
              last = i
            end
          end
          local shownText = table.concat(shown, "\n")
          assert.is_truthy(first and last, "the console does not show the received lines:\n" .. shownText)
          assert.is_true(table.contains(shown, "SpecOpenEcho"), "the console does not show the echo:\n" .. shownText)
          local expected = table.concat(shown, "\n", first, last) .. "\n"
          local contents = readFile(logPath)
          assert.is_string(contents, "the text log file that was closed is not readable")
          assert.is_true(contains(contents, expected), "the log differs from the console, which shows:\n" .. expected .. "\nbut the log has:\n" .. contents)
        end)

        it("logs a line once when its own trigger feeds another line below it", function()
          local logPath
          local triggerId
          local htmlLogging = getConfig("logInHTML")
          finally(function()
            if triggerId then
              killTrigger(triggerId)
            end
            if logPath then
              startLogging(false)
              os.remove(logPath)
            end
            setConfig("logInHTML", htmlLogging)
          end)
          setConfig("logInHTML", false)
          triggerId = tempExactMatchTrigger("SpecNestedFeedOuter", function()
            feedTriggers("SpecNestedFeedInner\n")
          end)

          local started, _, startPath = startLogging(true)
          assert.is_true(started, "logging was already on, so the log file is not this spec's to delete")
          logPath = startPath
          feedTelnet("SpecNestedFeedOuter\nSpecNestedFeedAfter\nSpecNestedFeedFlush\n")
          startLogging(false)

          local contents = readFile(logPath)
          assert.is_string(contents, "the text log file that was closed is not readable")
          local _, outers = contents:gsub("SpecNestedFeedOuter\n", "")
          assert.equals(1, outers, "the line whose trigger fed another is not logged exactly once:\n" .. contents)
          assert.is_true(contains(contents, "\nSpecNestedFeedOuter\nSpecNestedFeedInner\nSpecNestedFeedAfter\n"), "the lines are not logged in order:\n" .. contents)
        end)
      end)

      describe("Tests the functionality of appendLog", function()
        it("raises a Lua error when called with no arguments", function()
          assertArgError(function() appendLog() end, "appendLog: bad argument #1 type")
        end)

        it("writes the text into the log file", function()
          local logPath
          finally(function()
            startLogging(false)
            if logPath then
              os.remove(logPath)
            end
          end)
          logPath = select(3, startLogging(true))

          appendLog("mudlet-spec-appended-line")

          -- read only once logging has stopped: the log stream is buffered
          startLogging(false)
          local contents = readFile(logPath)
          assert.is_string(contents)
          assert.is_true(contains(contents, "mudlet-spec-appended-line"), "the appended text is not in the log")
        end)

        it("keeps a gagged line appended by its trigger in arrival order", function()
          local logPath
          local triggerId
          finally(function()
            startLogging(false)
            if triggerId then
              killTrigger(triggerId)
            end
            if logPath then
              os.remove(logPath)
            end
          end)
          triggerId = tempExactMatchTrigger("SpecAppendOrderGagged", function()
            deleteLine()
            appendLog("SpecAppendOrderGagged\n")
          end)
          logPath = select(3, startLogging(true))

          feedTelnet("SpecAppendOrderBefore\nSpecAppendOrderGagged\nSpecAppendOrderAfter\n")
          -- a received line is only written once the next one commits
          feedTelnet("SpecAppendOrderFlush\n")
          startLogging(false)

          local contents = readFile(logPath)
          assert.is_string(contents, "the text log file that was closed is not readable")
          assert.is_true(contains(contents, "SpecAppendOrderBefore\nSpecAppendOrderGagged\nSpecAppendOrderAfter\n"), "the appended line is out of arrival order:\n" .. contents)
        end)

        it("writes text appended by gagged lines without waiting for a line that is not gagged", function()
          local logPath
          local triggerId
          finally(function()
            startLogging(false)
            if triggerId then
              killTrigger(triggerId)
            end
            if logPath then
              os.remove(logPath)
            end
          end)
          triggerId = tempRegexTrigger("^SpecAppendHeld\\d$", function()
            deleteLine()
            appendLog(line .. "\n")
          end)
          logPath = select(3, startLogging(true))

          feedTelnet("SpecAppendHeldBefore\nSpecAppendHeld1\nSpecAppendHeld2\n")
          pumpEvents(50)

          local contents = readFile(logPath)
          assert.is_string(contents, "the open text log file is not readable")
          assert.is_true(contains(contents, "SpecAppendHeldBefore\nSpecAppendHeld1\nSpecAppendHeld2\n"), "the appended lines were held back:\n" .. contents)
        end)

        it("logs a prompt once when a gagged line appends to the log before a command is echoed onto it", function()
          local logPath
          local triggerId
          local htmlLogging = getConfig("logInHTML")
          finally(function()
            startLogging(false)
            if triggerId then
              killTrigger(triggerId)
            end
            if logPath then
              os.remove(logPath)
            end
            setConfig("logInHTML", htmlLogging)
          end)
          setConfig("logInHTML", false)
          triggerId = tempExactMatchTrigger("SpecAppendPromptGagged", function()
            deleteLine()
            appendLog("SpecAppendPromptGagged\n")
          end)
          logPath = select(3, startLogging(true))

          feedTelnet("SpecAppendPromptBefore\nSpecAppendPrompt>\255\249")
          feedTelnet("SpecAppendPromptGagged\n")
          send("spec-append-prompt-command", true)
          feedTelnet("SpecAppendPromptAfter\nSpecAppendPromptFlush\n")
          startLogging(false)

          local contents = readFile(logPath)
          assert.is_string(contents, "the text log file that was closed is not readable")
          assert.is_true(contains(contents, "SpecAppendPrompt>spec-append-prompt-command\n"), "the prompt with its command echo is not in the log:\n" .. contents)
          assert.is_false(contains(contents, "SpecAppendPrompt>\n"), "the prompt was logged again without its command echo:\n" .. contents)
          assert.is_true(contains(contents, "SpecAppendPromptGagged\n"), "the appended text is not in the log:\n" .. contents)
        end)

        it("writes nothing while logging is off", function()
          local logPath
          finally(function()
            startLogging(false)
            if logPath then
              os.remove(logPath)
            end
          end)
          logPath = select(3, startLogging(true))
          startLogging(false)

          assert.equals(0, select('#', appendLog("mudlet-spec-never-logged")))

          local contents = readFile(logPath)
          assert.is_string(contents, "the log file that was closed is not readable")
          assert.is_false(contains(contents, "mudlet-spec-never-logged"), "the text was appended to a log that was closed")
        end)
      end)

      -- The HTML log is a whole second document format: its own file
      -- extension, a CSS header naming the console's own font, a title, and a
      -- closing tag pair only the stop path writes.
      describe("Tests the functionality of logging in HTML", function()
        it("wraps the session in a document naming the console font", function()
          local logPath
          local htmlLogging = getConfig("logInHTML")
          finally(function()
            startLogging(false)
            setConfig("logInHTML", htmlLogging)
            if logPath then
              os.remove(logPath)
            end
          end)
          setConfig("logInHTML", true)

          logPath = select(3, startLogging(true))
          assert.is_string(logPath)
          assert.is_truthy(logPath:match("%.html$"), "an HTML log did not get an .html file name: " .. tostring(logPath))

          echo("mudlet-spec-html-logged-line\n")
          startLogging(false)

          local contents = readFile(logPath)
          assert.is_string(contents, "the HTML log file that was closed is not readable")
          assert.is_true(contains(contents, "<html>"), "the HTML log has no opening document tag")
          assert.is_true(contains(contents, "</div></body>"), "the HTML log was never closed off when logging stopped")
          -- getFont() reports the same resolved family the log header is built
          -- from, so this holds whatever font the profile ended up with
          assert.is_true(contains(contents, "font-family: '" .. getFont() .. "'"),
            "the HTML log header does not name the console font")
          assert.is_true(contains(contents, getProfileName()), "the HTML log title does not name the profile")
          assert.is_true(contains(contents, "mudlet-spec-html-logged-line"), "the console output did not reach the HTML log")
        end)

        -- The default file name format is to the second, so the files are
        -- written for that second and the next few, ahead of whichever one
        -- startLogging() ends up taking
        local function writeLogFilesAhead(contents)
          local folder = getConfig("logDirectory")
          lfs.mkdir(folder)
          local now = os.time()
          local paths = {}
          for offset = 0, 3 do
            local path = folder .. "/" .. os.date("%Y-%m-%d#%H-%M-%S", now + offset) .. ".html"
            assert.is_false(fileExists(path), "a log file this spec would overwrite already exists: " .. path)
            paths[#paths + 1] = path
          end
          for _, path in ipairs(paths) do
            writeFile(path, contents)
          end
          return paths
        end

        it("refuses to log over a file that is not a Mudlet HTML log", function()
          local paths = {}
          local htmlLogging = getConfig("logInHTML")
          finally(function()
            startLogging(false)
            setConfig("logInHTML", htmlLogging)
            for _, path in ipairs(paths) do
              os.remove(path)
            end
          end)
          setConfig("logInHTML", true)
          local notes = "<p>A player's own notes</p>\nsecond line\n"
          paths = writeLogFilesAhead(notes)

          local started, message = startLogging(true)
          assert.is_nil(started)
          assert.is_true(contains(message, "not a Mudlet HTML log"), message)
          assert.is_false(fileExists(getMudletHomeDir() .. "/autolog"), "a refused log would be retried on the next profile load")
          for _, path in ipairs(paths) do
            assert.equals(notes, readFile(path), "the existing file was changed: " .. path)
          end
          assert.equals(-2, select(4, startLogging(false)), "logging was left on after it was refused")
        end)

        it("starts a new log in a file an editor emptied to a newline or byte order mark", function()
          local paths = {}
          local htmlLogging = getConfig("logInHTML")
          finally(function()
            startLogging(false)
            setConfig("logInHTML", htmlLogging)
            for _, path in ipairs(paths) do
              os.remove(path)
            end
          end)
          setConfig("logInHTML", true)

          for _, blank in ipairs({"\n", "\239\187\191", "\239\187\191\r\n"}) do
            for _, path in ipairs(paths) do
              os.remove(path)
            end
            paths = writeLogFilesAhead(blank)
            local started, message, path = startLogging(true)
            assert.is_true(started, message)
            assert.is_true(table.contains(paths, path), "logging did not open a prepared file: " .. tostring(path))
            echo("mudlet-spec-html-blank-file-session\n")
            startLogging(false)
            local contents = readFile(path)
            assert.is_true(contains(contents, "mudlet-spec-html-blank-file-session"), "the session did not reach the log")
            assert.is_false(contains(contents, "<hr>"), "an empty file was treated as an earlier session")
          end
        end)

        it("keeps the earlier sessions when a new one is appended to an HTML log", function()
          local paths = {}
          local htmlLogging = getConfig("logInHTML")
          finally(function()
            startLogging(false)
            setConfig("logInHTML", htmlLogging)
            for _, path in ipairs(paths) do
              os.remove(path)
            end
          end)
          setConfig("logInHTML", true)

          local firstPath = select(3, startLogging(true))
          echo("mudlet-spec-html-first-session\n")
          startLogging(false)
          local firstSession = readFile(firstPath)
          os.remove(firstPath)
          paths = writeLogFilesAhead(firstSession)

          local started, _, path = startLogging(true)
          assert.is_true(started)
          echo("mudlet-spec-html-second-session\n")
          startLogging(false)

          local contents = readFile(path)
          assert.is_true(contains(contents, "mudlet-spec-html-first-session"), "the earlier session was lost")
          assert.is_true(contains(contents, "mudlet-spec-html-second-session"), "the new session was not logged")
          assert.is_true(contains(contents, "</div><hr><div>"), "the sessions are not separated")
          local _, documents = contents:gsub("<html>", "")
          assert.equals(1, documents, "the appended log is not a single document")
        end)

        it("marks the text up with the colours and attributes it carries", function()
          local logPath
          local htmlLogging = getConfig("logInHTML")
          finally(function()
            startLogging(false)
            setConfig("logInHTML", htmlLogging)
            if logPath then
              os.remove(logPath)
            end
          end)
          setConfig("logInHTML", true)

          logPath = select(3, startLogging(true))

          feedTelnet("\27[0m\27[30;47mSpecHtmlPlain\27[0m\n")
          feedTelnet("\27[0m\27[7;30;47mSpecHtmlReverse\27[0m\n")
          feedTelnet("\27[0m\27[1;3mSpecHtmlBoldItalic\27[0m\n")
          feedTelnet("\27[0m\27[4;9;53mSpecHtmlDecorated\27[0m\n")
          echo("SpecHtmlAngles a<b>c\n")
          feedTelnet("\27[0m\27[31mSpecHtmlRunA<\27[32m>SpecHtmlRunB\27[0m\n")
          -- a received line is only written once the next one commits
          feedTelnet("SpecHtmlFlush\n")
          startLogging(false)

          local contents = readFile(logPath)
          assert.is_string(contents, "the HTML log file that was closed is not readable")

          -- the style of the span that the marker's own text sits in
          local function styleOf(marker)
            local at = contents:find(marker, 1, true)
            assert.is_truthy(at, marker .. " never reached the HTML log")
            return contents:sub(1, at - 1):match(".*<span([^>]*)>")
          end

          local function coloursOf(style)
            local fr, fg, fb, br, bg, bb = style:match("color: rgb%((%d+),(%d+),(%d+)%); background: rgb%((%d+),(%d+),(%d+)%)")
            assert.is_truthy(fr, "no foreground and background pair in " .. tostring(style))
            return table.concat({fr, fg, fb}, ","), table.concat({br, bg, bb}, ",")
          end

          local plainFg, plainBg = coloursOf(styleOf("SpecHtmlPlain"))
          local reverseFg, reverseBg = coloursOf(styleOf("SpecHtmlReverse"))
          assert.are_not.equal(plainFg, plainBg, "the precondition failed - this needs two different colours to tell a swap from a no-op")
          assert.equal(plainBg, reverseFg, "the reverse attribute did not put the background colour in front")
          assert.equal(plainFg, reverseBg, "the reverse attribute did not put the foreground colour behind")

          local boldItalic = styleOf("SpecHtmlBoldItalic")
          assert.is_true(contains(boldItalic, "font-weight: bold;"), boldItalic)
          assert.is_true(contains(boldItalic, "font-style: italic;"), boldItalic)

          local decorated = styleOf("SpecHtmlDecorated")
          assert.is_true(contains(decorated, "text-decoration: underline line-through overline;"), decorated)

          assert.is_true(contains(contents, "SpecHtmlAngles a&lt;b&gt;c"), "the angle brackets in the logged text were not escaped")
          assert.is_true(contains(contents, "SpecHtmlRunA&lt;</span><span"), "the text before a colour change did not end its own span")
          assert.is_true(contains(contents, "\">&gt;SpecHtmlRunB</span><br>"), "the text after a colour change did not start the next span")
        end)

        it("logs an echo left open below a prompt once, between the lines around it", function()
          local logPath
          local htmlLogging = getConfig("logInHTML")
          finally(function()
            startLogging(false)
            setConfig("logInHTML", htmlLogging)
            if logPath then
              os.remove(logPath)
            end
          end)
          setConfig("logInHTML", true)

          local started, _, startPath = startLogging(true)
          assert.is_true(started, "logging was already on, so the log file is not this spec's to delete")
          logPath = startPath
          feedTelnet("SpecHtmlOpenEchoPrompt>\255\249")
          echo("\nSpecHtmlOpenEcho")
          feedTelnet("SpecHtmlOpenEchoAfter\nSpecHtmlOpenEchoFlush\n")
          startLogging(false)

          local contents = readFile(logPath)
          assert.is_string(contents, "the HTML log file that was closed is not readable")
          local _, echoes = contents:gsub(">SpecHtmlOpenEcho<", "")
          assert.equals(1, echoes, "the echo is not in the HTML log exactly once:\n" .. contents)
          local prompt = contents:find("SpecHtmlOpenEchoPrompt&gt;", 1, true)
          local echoed = contents:find(">SpecHtmlOpenEcho<", 1, true)
          local after = contents:find("SpecHtmlOpenEchoAfter", 1, true)
          assert.is_truthy(prompt and after, "the received lines are not in the HTML log:\n" .. contents)
          assert.is_true(prompt < echoed and echoed < after, "the echo is out of order in the HTML log:\n" .. contents)
        end)

        it("gives text with a transparent background the console's colour (#10592)", function()
          local logPath, triggerId, selectedAt
          local htmlLogging = getConfig("logInHTML")
          local red, green, blue, alpha = getBackgroundColor()
          finally(function()
            startLogging(false)
            if triggerId then
              killTrigger(triggerId)
            end
            setConfig("logInHTML", htmlLogging)
            setBackgroundColor(red, green, blue, alpha)
            resetFormat()
            if logPath then
              os.remove(logPath)
            end
          end)
          setConfig("logInHTML", true)
          setBackgroundColor(12, 34, 56)

          local started, _, path = startLogging(true)
          assert.is_true(started, "the test did not open a log of its own")
          logPath = path

          -- the line's markup is rendered the moment the line commits, so only a
          -- trigger on the line itself can recolour it in time
          triggerId = tempTrigger("SpecHtmlTransparent", function()
            selectedAt = selectString("SpecHtmlTransparent", 1)
            setBgColor(0, 0, 0, 0)
            deselect()
          end)
          feedTriggers("SpecHtmlTransparent\n")
          -- ordinary text carries the console's background colour anyway, so
          -- without the recolouring the assertions below prove nothing
          assert.is_true((selectedAt or -1) >= 0, "the trigger did not select the text it had to make transparent")
          startLogging(false)

          local contents = readFile(logPath)
          assert.is_string(contents, "the HTML log file that was closed is not readable")
          assert.is_true(contains(contents, "background: rgb(12,34,56)"), "the transparent text did not take the console's background colour in the log")
          assert.is_false(contains(contents, "background: rgb(0,0,0)"), "the transparent text was logged as black")
          assert.is_true(contains(contents, ">SpecHtmlTransparent</span>"), "the transparent text was split into a span per character")
        end)
      end)

      -- A received line is held back from the log until the next one commits.
      -- That deferral is what duplicate detection needs, and it is also the
      -- window in which a trigger can still gag the line with deleteLine().
      -- These pin down what it must, and must not, swallow.
      describe("Tests what the deferred logging of received lines writes out", function()
        local htmlLogging

        setup(function()
          -- plain text, so the assertions read the lines rather than the markup
          -- an HTML log would wrap them in
          htmlLogging = getConfig("logInHTML")
          setConfig("logInHTML", false)
        end)

        teardown(function()
          setConfig("logInHTML", htmlLogging)
        end)

        -- counts plain-text occurrences, so a needle carrying a Lua pattern
        -- character still counts what it looks like
        local function occurrences(haystack, needle)
          local seen, from = 0, 1
          while true do
            local start, stop = haystack:find(needle, from, true)
            if not start then
              return seen
            end
            seen, from = seen + 1, stop + 1
          end
        end

        it("keeps a line the window was cleared after", function()
          local logPath
          finally(function()
            startLogging(false)
            if logPath then
              os.remove(logPath)
            end
          end)
          logPath = select(3, startLogging(true))

          local mark = getLastLineNumber("main")
          feedTelnet("You are dead.\n")
          assert.is_true(contains(textFrom(mark), "You are dead."), "the fed line did not reach the console buffer - start the suite with --offline, see the tests README")

          -- the main console is shared with every other spec file, so this is
          -- the one place in the suite that empties it; nothing else reads
          -- console content it did not put there itself
          clearWindow()
          feedTelnet("You emerge unscathed.\n")
          startLogging(false)

          local log = readFile(logPath)
          assert.is_string(log, "the log file that was closed is not readable")
          assert.is_true(contains(log, "You are dead."), "clearing the window dropped the line that was pending for logging")
          assert.is_true(contains(log, "You emerge unscathed."), "the line received after the window was cleared is missing from the log")
        end)

        it("keeps a line whose own trigger cleared the window", function()
          local logPath, triggerId
          finally(function()
            startLogging(false)
            if triggerId then
              killTrigger(triggerId)
            end
            if logPath then
              os.remove(logPath)
            end
          end)
          logPath = select(3, startLogging(true))
          triggerId = tempRegexTrigger("^You perish$", [[clearWindow()]])

          feedTelnet("You perish\n")
          feedTelnet("A new dawn\n")
          startLogging(false)

          local log = readFile(logPath)
          assert.is_string(log, "the log file that was closed is not readable")
          assert.is_true(contains(log, "You perish"), "a line whose own trigger cleared the window was dropped from the log")
          assert.is_true(contains(log, "A new dawn"), "the line received after the window was cleared is missing from the log")
        end)

        it("leaves out a line its trigger gagged with deleteLine", function()
          local logPath, triggerId
          finally(function()
            startLogging(false)
            if triggerId then
              killTrigger(triggerId)
            end
            if logPath then
              os.remove(logPath)
            end
          end)
          logPath = select(3, startLogging(true))
          triggerId = tempRegexTrigger("^Top secret plans$", [[deleteLine()]])

          feedTelnet("Before the gag.\n")
          feedTelnet("Top secret plans\n")
          feedTelnet("After the gag.\n")
          startLogging(false)

          local log = readFile(logPath)
          assert.is_string(log, "the log file that was closed is not readable")
          assert.is_true(contains(log, "Before the gag."), "the line before the gagged one is missing from the log")
          assert.is_false(contains(log, "Top secret plans"), "the gagged line leaked into the log")
          assert.is_true(contains(log, "After the gag."), "the line after the gagged one is missing from the log")
        end)

        it("keeps the pending line when a trigger deletes an older one (#9429)", function()
          local logPath, triggerId, deletedLine
          finally(function()
            startLogging(false)
            if triggerId then
              killTrigger(triggerId)
            end
            moveCursorEnd()
            if logPath then
              os.remove(logPath)
            end
          end)
          local started, _, path = startLogging(true)
          assert.is_true(started, "the test did not open a log of its own")
          logPath = path

          feedTriggers("First of three.\n")
          feedTriggers("Second of three.\n")
          triggerId = tempTrigger("Third of three.", function()
            moveCursor(0, getLineNumber() - 2)
            deletedLine = getCurrentLine()
            deleteLine()
          end)
          feedTriggers("Third of three.\n")
          assert.are.equal("First of three.", deletedLine, "the trigger deleted a line other than the one two above it")

          startLogging(false)
          local log = readFile(logPath)
          assert.is_string(log, "the log file that was closed is not readable")
          assert.equals(1, occurrences(log, "First of three."), "the line that was written before it was deleted is not in the log exactly once")
          assert.equals(1, occurrences(log, "Second of three."), "deleting an older line dropped the line that was still pending for logging")
          assert.equals(1, occurrences(log, "Third of three."), "the line the deleting trigger fired on is missing from the log")
        end)

        it("does not replay the last line of one session into the next", function()
          local firstPath, secondPath
          finally(function()
            startLogging(false)
            if firstPath then
              os.remove(firstPath)
            end
            if secondPath and secondPath ~= firstPath then
              os.remove(secondPath)
            end
          end)

          firstPath = select(3, startLogging(true))
          local mark = getLastLineNumber("main")
          feedTelnet("Session one final line.\n")
          assert.is_true(contains(textFrom(mark), "Session one final line."), "the fed line did not reach the console buffer - start the suite with --offline, see the tests README")

          -- stopping flushes the line that was still pending
          local stoppedState = select(4, startLogging(false))
          assert.equals(0, stoppedState)
          local restartedPath, restartedState = select(3, startLogging(true))
          secondPath = restartedPath
          assert.equals(1, restartedState)

          feedTelnet("Session two line.\n")
          startLogging(false)

          local log = readFile(secondPath)
          assert.is_string(log, "the log file that was closed is not readable")
          -- the log file is named after the second it was opened in and there is
          -- no Lua setter for that name, so the restart either appends to the
          -- same file or opens a new one. Either way the first session's last
          -- line is written exactly once, and only into the log that was open
          -- when it arrived.
          if secondPath == firstPath then
            assert.equals(1, occurrences(log, "Session one final line."))
          else
            assert.equals(0, occurrences(log, "Session one final line."))
            local firstLog = readFile(firstPath)
            assert.is_string(firstLog, "the first session's log file is not readable")
            assert.equals(1, occurrences(firstLog, "Session one final line."))
          end
          assert.is_true(contains(log, "Session two line."), "the second session's own line is missing from its log")
        end)
      end)
    end)

    describe("Tests the file watching functions", function()
      local watchedFile = getMudletHomeDir() .. "/mudlet-spec-watched.txt"

      describe("Tests the functionality of addFileWatch", function()
        it("raises a Lua error when called with no arguments", function()
          assertArgError(function() addFileWatch() end, "addFileWatch: bad argument #1 type")
        end)

        it("returns nil+msg for a path that is not there", function()
          local ok, err = addFileWatch(getMudletHomeDir() .. "/mudlet-spec-no-such-path")
          assert.is_nil(ok)
          assert.is_true(contains(err, "does not exist"), tostring(err))
        end)
      end)

      describe("Tests the functionality of removeFileWatch", function()
        it("raises a Lua error when called with no arguments", function()
          assertArgError(function() removeFileWatch() end, "removeFileWatch: bad argument #1 type")
        end)

        it("returns false for a path nobody is watching", function()
          assert.is_false(removeFileWatch(getMudletHomeDir() .. "/mudlet-spec-no-such-path"))
        end)
      end)

      describe("Tests watching a file for changes", function()
        it("watches a file that is there, and stops when told to", function()
          -- adding and removing a watch needs no events, so unlike the spec
          -- below this one runs outside test mode too
          finally(function() os.remove(watchedFile) end)
          writeFile(watchedFile, "first\n")

          assert.is_true(addFileWatch(watchedFile))

          assert.is_true(removeFileWatch(watchedFile))
          assert.is_false(removeFileWatch(watchedFile), "the watch was removed twice")
        end)

        it("raises sysPathChanged until the watch is removed", function()
          if not testMode then
            pending("waiting for sysPathChanged needs MUDLET_TEST_MODE")
            return
          end
          finally(function()
            removeFileWatch(watchedFile)
            os.remove(watchedFile)
          end)
          writeFile(watchedFile, "first\n")

          assert.is_true(addFileWatch(watchedFile))
          -- Windows works out that a file changed by comparing its modification
          -- time against the one noted when the watch was added - the contents
          -- and the size are not looked at - and that stamp only moves as fast
          -- as the system clock ticks, about every 16ms. Rewriting the file in
          -- the same tick would be invisible there, so leave the stamp room to
          -- move before writing again.
          pumpEvents(250)
          writeFile(watchedFile, "second\n")
          local event, path = waitForEvent("sysPathChanged", 5000)
          assert.equals("sysPathChanged", event)
          -- the watcher can report the path with the platform's own separators
          assert.equals(watchedFile, (tostring(path):gsub("\\", "/")))

          -- one write can produce more than one notification, so let the rest of
          -- them arrive before the watch goes away: a straggler would otherwise
          -- look like the removed watch still reporting
          pumpEvents(250)
          assert.is_true(removeFileWatch(watchedFile))
          writeFile(watchedFile, "third\n")
          -- a watch that has been taken away must not report anything further,
          -- so this one is meant to time out
          assert.is_nil((waitForEvent("sysPathChanged", 750)))
        end)
      end)
    end)

    describe("Tests the dictionary functions", function()
      -- The words stay in the profile's word list for the rest of the run, and
      -- go into the profile's dictionary file when it closes - which outlives
      -- the run whenever the specs are pointed at a real profile tree rather
      -- than the throwaway HOME run-lua-tests.sh makes. So every spec takes
      -- back out what it put in, on the way out of a failure as well.
      local function withWords(...)
        local words = {...}
        finally(function()
          for _, word in ipairs(words) do
            removeWordFromDictionary(word)
          end
        end)
        for _, word in ipairs(words) do
          assert.is_true(addWordToDictionary(word), "could not add " .. word)
        end
      end

      local function indexOf(list, word)
        for index, entry in ipairs(list) do
          if entry == word then
            return index
          end
        end
      end

      describe("Tests the functionality of addWordToDictionary", function()
        it("raises a Lua error when called with no arguments", function()
          assertArgError(function() addWordToDictionary() end, "addWordToDictionary: bad argument #1 type")
        end)

        it("adds a word that getDictionaryWordList then lists", function()
          withWords("mudletspecwibble")

          assert.is_not_nil(indexOf(getDictionaryWordList(), "mudletspecwibble"))
        end)

        it("returns nil+msg for a word that is already there", function()
          withWords("mudletspecwibble")

          local ok, err = addWordToDictionary("mudletspecwibble")
          assert.is_nil(ok)
          assert.is_true(contains(err, "already seems to be in the user dictionary"), tostring(err))
        end)

        -- The dictionary file is one word per line below a count of how many
        -- lines follow, and hunspell reads a "/" as the start of the affix
        -- flags and a tab as the start of the morphological description. Each
        -- of these comes back from the file as a different word, or as no word
        -- at all, so the list a script reads and what the spell checker knows
        -- part company at the next start. A word of nothing but spaces, and one
        -- with a trailing space, do survive the file intact - those two are
        -- refused for not being words.
        it("returns nil+msg for a word the dictionary file cannot carry", function()
          local unstorable = {"", "   ", "qa\nword", "qa\rword", "qa\r\nword",
                              " qapadded", "qapadded ", "qapadded\t",
                              "qatab\tword", "qaslash/word"}
          -- a regression leaves them stored, and every other dictionary spec
          -- then runs against a word list this one dirtied
          finally(function()
            for _, word in ipairs(unstorable) do
              removeWordFromDictionary(word)
            end
          end)

          for _, word in ipairs(unstorable) do
            local ok, err = addWordToDictionary(word)
            assert.is_nil(ok, ("addWordToDictionary accepted %q"):format(word))
            assert.is_true(contains(err, "cannot be stored in the user dictionary"), tostring(err))
            assert.is_nil(indexOf(getDictionaryWordList(), word), ("%q reached the word list"):format(word))
          end
        end)

        -- The refusals above must not take the words a user dictionary exists
        -- for with them: all of these do survive the file and hunspell.
        it("still takes the everyday words a dictionary is for", function()
          local storable = {"mudletspecdon't", "mudletspec-hyphen", "mudletspecnaïve",
                            "mudletspec two words", "mudletspec日本語"}
          withWords(unpack(storable))

          local words = getDictionaryWordList()
          for _, word in ipairs(storable) do
            assert.is_not_nil(indexOf(words, word), ("%q did not reach the word list"):format(word))
          end
        end)
      end)

      describe("Tests the functionality of removeWordFromDictionary", function()
        it("raises a Lua error when called with no arguments", function()
          assertArgError(function() removeWordFromDictionary() end, "removeWordFromDictionary: bad argument #1 type")
        end)

        it("takes the word back out of the list", function()
          withWords("mudletspecwibble")
          assert.is_not_nil(indexOf(getDictionaryWordList(), "mudletspecwibble"))

          assert.is_true(removeWordFromDictionary("mudletspecwibble"))

          assert.is_nil(indexOf(getDictionaryWordList(), "mudletspecwibble"))
        end)

        it("returns nil+msg for a word that was never added", function()
          local ok, err = removeWordFromDictionary("mudletspecnosuchword")
          assert.is_nil(ok)
          assert.is_true(contains(err, "does not seem to be in the user dictionary"), tostring(err))
        end)

        it("says why a word that cannot be stored is not there", function()
          local ok, err = removeWordFromDictionary("qa\nword")
          assert.is_nil(ok)
          assert.is_true(contains(err, "cannot be stored in the user dictionary"), tostring(err))
        end)
      end)

      describe("Tests the functionality of getDictionaryWordList", function()
        it("returns the words sorted", function()
          withWords("mudletspeczebra", "mudletspecapple")

          local words = getDictionaryWordList()
          assert.is_table(words)
          local apple = indexOf(words, "mudletspecapple")
          local zebra = indexOf(words, "mudletspeczebra")
          assert.is_not_nil(apple)
          assert.is_not_nil(zebra)
          assert.is_true(apple < zebra, "the word list came back unsorted")
        end)
      end)

      describe("Tests the functionality of spellCheckWord", function()
        it("raises a Lua error when called with no arguments", function()
          assertArgError(function() spellCheckWord() end, "spellCheckWord: bad argument #1 type")
        end)

        it("raises a Lua error when the dictionary choice is not a boolean", function()
          assertArgError(function() spellCheckWord("word", "user") end, "spellCheckWord: bad argument #2 type")
        end)

        it("knows a word that was added to the profile dictionary, and not one that was not", function()
          withWords("mudletspecwibble")

          assert.is_true(spellCheckWord("mudletspecwibble", true))
          assert.is_false(spellCheckWord("mudletspecwobble", true))
        end)

        it("answers from the system dictionary, or says it has none", function()
          local known, err = spellCheckWord("hello")
          if known == nil then
            assert.is_true(contains(err, "no main dictionaries found") or contains(err, "dictionary this profile uses is not available"), tostring(err))
            return
          end
          assert.is_boolean(known)
          -- which words a system dictionary knows depends on the language it is
          -- for, so the only answer worth asserting is for something no language
          -- spells that way
          assert.is_false(spellCheckWord("mudletspecqqzzxxvv"))
        end)
      end)

      describe("Tests the functionality of spellSuggestWord", function()
        it("raises a Lua error when called with no arguments", function()
          assertArgError(function() spellSuggestWord() end, "spellSuggestWord: bad argument #1 type")
        end)

        it("raises a Lua error when the dictionary choice is not a boolean", function()
          assertArgError(function() spellSuggestWord("word", "user") end, "spellSuggestWord: bad argument #2 type")
        end)

        it("suggests a word the profile dictionary knows", function()
          withWords("mudletspecwibble")

          local suggestions = spellSuggestWord("mudletspecwobble", true)
          assert.is_table(suggestions)
          assert.is_not_nil(indexOf(suggestions, "mudletspecwibble"), "the added word was not suggested")
        end)

        it("returns a table from the system dictionary, or says it has none", function()
          local suggestions, err = spellSuggestWord("helo")
          if suggestions == nil then
            assert.is_true(contains(err, "no main dictionaries found") or contains(err, "dictionary this profile uses is not available"), tostring(err))
            return
          end
          assert.is_table(suggestions)
          for index, suggestion in ipairs(suggestions) do
            assert.is_string(suggestion, "suggestion " .. index .. " is not a word")
            assert.is_true(#suggestion > 0, "suggestion " .. index .. " is empty")
          end
        end)
      end)
    end)

    describe("Tests the functionality of unzipAsync", function()
      local extractDirectory = getMudletHomeDir() .. "/mudlet-spec-unzipped"

      local function removeExtractDirectory()
        if fileExists(extractDirectory .. "/readme.txt") then
          os.remove(extractDirectory .. "/readme.txt")
        end
        lfs.rmdir(extractDirectory)
      end

      it("raises a Lua error when called with no arguments", function()
        assertArgError(function() unzipAsync() end, "unzipAsync: bad argument #1 type")
      end)

      it("raises a Lua error when given no place to extract to", function()
        assertArgError(function() unzipAsync("archive.zip") end, "unzipAsync: bad argument #2 type")
      end)

      it("extracts the archive and raises sysUnzipDone", function()
        if not testMode then
          pending("waiting for sysUnzipDone needs MUDLET_TEST_MODE")
          return
        end
        finally(removeExtractDirectory)
        local archive = fixtureDirectory .. "/mudlet-spec-emptyarchive.mpackage"

        assert.is_true(unzipAsync(archive, extractDirectory))

        local event, zipLocation, extractLocation = waitForEvent("sysUnzipDone", 10000)
        assert.equals("sysUnzipDone", event)
        assert.equals(archive, zipLocation)
        -- the extract location comes back with the trailing separator the
        -- function adds, whether or not the caller gave one
        assert.equals(extractDirectory .. "/", extractLocation)
        assert.is_true(fileExists(extractDirectory .. "/readme.txt"), "the archive was not unpacked")
      end)

      it("raises sysUnzipError for a file that is not an archive", function()
        if not testMode then
          pending("waiting for sysUnzipError needs MUDLET_TEST_MODE")
          return
        end
        finally(removeExtractDirectory)
        local notAnArchive = fixtureDirectory .. "/mudlet-spec-notazip.mpackage"

        -- the call itself cannot tell: unzipping happens on another thread, so
        -- it answers true and reports the failure through the event
        assert.is_true(unzipAsync(notAnArchive, extractDirectory))

        local event, zipLocation = waitForEvent("sysUnzipError", 10000)
        assert.equals("sysUnzipError", event)
        assert.equals(notAnArchive, zipLocation)
        assert.is_false(fileExists(extractDirectory .. "/readme.txt"))
      end)

      -- Stored, empty entries all have a CRC-32 of 0, so the archive can be written here with each
      -- name exactly as given, including ones that climb out of the folder it is unpacked into.
      local function writeArchiveOfEmptyFiles(path, entries)
        local function le(value, bytes)
          local out = {}
          for i = 1, bytes do
            out[i] = string.char(value % 256)
            value = math.floor(value / 256)
          end
          return table.concat(out)
        end
        local localHeaders, centralDirectory, offset = {}, {}, 0
        for i, entry in ipairs(entries) do
          local common = le(20, 2) .. le(0, 2) .. le(0, 2) .. le(0, 2) .. le(0x21, 2) .. le(0, 4) .. le(0, 4) .. le(0, 4) .. le(#entry, 2) .. le(0, 2)
          local header = le(0x04034b50, 4) .. common .. entry
          localHeaders[i] = header
          centralDirectory[i] = le(0x02014b50, 4) .. le(20, 2) .. common .. le(0, 2) .. le(0, 2) .. le(0, 2) .. le(0, 4) .. le(offset, 4) .. entry
          offset = offset + #header
        end
        local directory = table.concat(centralDirectory)
        writeFile(path, table.concat(localHeaders) .. directory .. le(0x06054b50, 4) .. le(0, 2) .. le(0, 2) .. le(#entries, 2) .. le(#entries, 2) .. le(#directory, 4) .. le(offset, 4) .. le(0, 2))
      end

      -- safe.txt goes first, so finding it unpacked means entries were written before the refusal
      local function assertRefusesEscapingArchive(escapingEntries, outsideNames)
        local base = getMudletHomeDir() .. "/mudlet-spec-unzipslip"
        local inside = base .. "/inside"
        local archive = base .. "/slip.zip"
        local entries = {"safe.txt", unpack(escapingEntries)}
        local outside = {}
        for i, name in ipairs(outsideNames) do
          outside[i] = base .. "/" .. name
        end
        finally(function()
          for _, path in ipairs(outside) do
            os.remove(path)
            lfs.rmdir(path)
          end
          os.remove(inside .. "/safe.txt")
          for _, entry in ipairs(entries) do
            os.remove(inside .. "/" .. entry)
          end
          lfs.rmdir(inside .. "/sub")
          lfs.rmdir(inside)
          os.remove(archive)
          lfs.rmdir(base)
        end)
        lfs.mkdir(base)
        writeArchiveOfEmptyFiles(archive, entries)

        assert.is_true(unzipAsync(archive, inside))

        local event, zipLocation = waitForEvent("sysUnzipError", 10000)
        assert.equals("sysUnzipError", event)
        assert.equals(archive, zipLocation)
        for _, path in ipairs(outside) do
          assert.is_false(fileExists(path), path .. " was written outside the extract location")
        end
        assert.is_false(fileExists(inside .. "/safe.txt"), "part of the refused archive was unpacked before it was refused")
      end

      it("refuses an archive whose entries would be written outside the extract location", function()
        if not testMode then
          pending("waiting for sysUnzipError needs MUDLET_TEST_MODE")
          return
        end
        assertRefusesEscapingArchive({"../mudlet-spec-escaped.txt", "sub/../../mudlet-spec-escaped-too.txt"},
                                     {"mudlet-spec-escaped.txt", "mudlet-spec-escaped-too.txt"})
      end)

      it("refuses an archive with a folder entry outside the extract location", function()
        if not testMode then
          pending("waiting for sysUnzipError needs MUDLET_TEST_MODE")
          return
        end
        assertRefusesEscapingArchive({"../mudlet-spec-escaped-folder/"}, {"mudlet-spec-escaped-folder"})
      end)

      it("refuses an archive that climbs out of the extract location with a backslash", function()
        if not testMode then
          pending("waiting for sysUnzipError needs MUDLET_TEST_MODE")
          return
        end
        -- Windows takes a backslash as a separator, so this escapes there; elsewhere it is still refused
        assertRefusesEscapingArchive({"..\\mudlet-spec-escaped-back.txt"}, {"mudlet-spec-escaped-back.txt"})
      end)

      it("unpacks a name mixing both separators where it was checked to go", function()
        if not testMode then
          pending("waiting for sysUnzipDone needs MUDLET_TEST_MODE")
          return
        end
        -- Read with backslashes as separators this stays inside, but outside Windows "a\b" is
        -- one folder, so the ".." pair would climb out of the extract location from there
        local base = getMudletHomeDir() .. "/mudlet-spec-unzipmixed"
        local inside = base .. "/inside"
        local archive = base .. "/mixed.zip"
        local outside = base .. "/mudlet-spec-escaped-mixed.txt"
        finally(function()
          os.remove(outside)
          os.remove(inside .. "/mudlet-spec-escaped-mixed.txt")
          lfs.rmdir(inside .. "/a/b")
          lfs.rmdir(inside .. "/a")
          lfs.rmdir(inside .. "/a\\b")
          lfs.rmdir(inside)
          os.remove(archive)
          lfs.rmdir(base)
        end)
        lfs.mkdir(base)
        writeArchiveOfEmptyFiles(archive, {"a\\b/", "a\\b/../../mudlet-spec-escaped-mixed.txt"})

        assert.is_true(unzipAsync(archive, inside))

        local event, zipLocation = waitForEvent("sysUnzipDone", 10000)
        assert.equals("sysUnzipDone", event)
        assert.equals(archive, zipLocation)
        assert.is_false(fileExists(outside), outside .. " was written outside the extract location")
        assert.is_true(fileExists(inside .. "/mudlet-spec-escaped-mixed.txt"), "the entry was not unpacked where its name, read with backslashes as separators, puts it")
      end)

      it("refuses an archive that a symbolic link in the extract location would carry outside it", function()
        if not testMode then
          pending("waiting for sysUnzipError needs MUDLET_TEST_MODE")
          return
        end
        local base = getMudletHomeDir() .. "/mudlet-spec-unziplink"
        local inside = base .. "/inside"
        local elsewhere = base .. "/elsewhere"
        local archive = base .. "/link.zip"
        finally(function()
          os.remove(elsewhere .. "/mudlet-spec-through-link.txt")
          -- a link to a folder is a file to remove on Linux and macOS, a folder on Windows
          os.remove(inside .. "/link")
          lfs.rmdir(inside .. "/link")
          os.remove(inside .. "/safe.txt")
          lfs.rmdir(inside)
          lfs.rmdir(elsewhere)
          os.remove(archive)
          lfs.rmdir(base)
        end)
        lfs.mkdir(base)
        lfs.mkdir(inside)
        lfs.mkdir(elsewhere)
        if not lfs.link(elsewhere, inside .. "/link", true) then
          pending("this system would not make a symbolic link here")
          return
        end
        writeArchiveOfEmptyFiles(archive, {"safe.txt", "link/mudlet-spec-through-link.txt"})

        assert.is_true(unzipAsync(archive, inside))

        local event, zipLocation = waitForEvent("sysUnzipError", 10000)
        assert.equals("sysUnzipError", event)
        assert.equals(archive, zipLocation)
        assert.is_false(fileExists(elsewhere .. "/mudlet-spec-through-link.txt"), "the archive was written through the link, outside the extract location")
        assert.is_false(fileExists(inside .. "/safe.txt"), "part of the refused archive was unpacked before it was refused")
      end)

      it("refuses an archive that would overwrite a file outside the extract location through a link", function()
        if not testMode then
          pending("waiting for sysUnzipError needs MUDLET_TEST_MODE")
          return
        end
        local base = getMudletHomeDir() .. "/mudlet-spec-unzipfilelink"
        local inside = base .. "/inside"
        local kept = base .. "/kept.txt"
        local nowhere = base .. "/nowhere.txt"
        local archive = base .. "/filelink.zip"
        finally(function()
          os.remove(inside .. "/settings.lua")
          os.remove(inside .. "/dangling.lua")
          lfs.rmdir(inside)
          os.remove(kept)
          os.remove(nowhere)
          os.remove(archive)
          lfs.rmdir(base)
        end)
        lfs.mkdir(base)
        lfs.mkdir(inside)
        writeFile(kept, "keep")
        if not lfs.link(kept, inside .. "/settings.lua", true) or not lfs.link(nowhere, inside .. "/dangling.lua", true) then
          pending("this system would not make a symbolic link here")
          return
        end

        for _, entry in ipairs({"settings.lua", "dangling.lua"}) do
          writeArchiveOfEmptyFiles(archive, {entry})
          assert.is_true(unzipAsync(archive, inside))
          local event, zipLocation = waitForEvent("sysUnzipError", 10000)
          assert.equals("sysUnzipError", event, entry)
          assert.equals(archive, zipLocation)
        end
        assert.equals(4, lfs.attributes(kept, "size"), "the archive emptied a file outside the extract location through a link")
        assert.is_false(fileExists(nowhere), "the archive made a file outside the extract location through a link")
      end)

      it("unpacks a nested file whose folders have no entries of their own", function()
        if not testMode then
          pending("waiting for sysUnzipDone needs MUDLET_TEST_MODE")
          return
        end
        local base = getMudletHomeDir() .. "/mudlet-spec-unzipnested"
        local archive = base .. "/nested.zip"
        local unpacked = base .. "/inside/dir/sub/file.txt"
        finally(function()
          os.remove(unpacked)
          lfs.rmdir(base .. "/inside/dir/sub")
          lfs.rmdir(base .. "/inside/dir")
          lfs.rmdir(base .. "/inside")
          os.remove(archive)
          lfs.rmdir(base)
        end)
        lfs.mkdir(base)
        writeArchiveOfEmptyFiles(archive, {"dir/sub/file.txt"})

        assert.is_true(unzipAsync(archive, base .. "/inside"))

        local event, zipLocation = waitForEvent("sysUnzipDone", 10000)
        assert.equals("sysUnzipDone", event)
        assert.equals(archive, zipLocation)
        assert.is_true(fileExists(unpacked), "the folders the file needed were not made")
      end)

      it("unpacks into an extract location reached through a symbolic link", function()
        if not testMode then
          pending("waiting for sysUnzipDone needs MUDLET_TEST_MODE")
          return
        end
        local base = getMudletHomeDir() .. "/mudlet-spec-unzipvialink"
        local real = base .. "/real"
        local link = base .. "/link"
        local archive = base .. "/vialink.zip"
        finally(function()
          os.remove(real .. "/a/b.txt")
          lfs.rmdir(real .. "/a")
          os.remove(link)
          lfs.rmdir(link)
          lfs.rmdir(real)
          os.remove(archive)
          lfs.rmdir(base)
        end)
        lfs.mkdir(base)
        lfs.mkdir(real)
        if not lfs.link(real, link, true) then
          pending("this system would not make a symbolic link here")
          return
        end
        writeArchiveOfEmptyFiles(archive, {"a/b.txt"})

        assert.is_true(unzipAsync(archive, link))

        local event, zipLocation = waitForEvent("sysUnzipDone", 10000)
        assert.equals("sysUnzipDone", event)
        assert.equals(archive, zipLocation)
        assert.is_true(fileExists(real .. "/a/b.txt"), "the archive was not unpacked through the linked extract location")
      end)

      it("survives the profile that asked for it closing before the extraction reports back", function()
        if not testMode then
          pending("pumping events after closing the other profile needs MUDLET_TEST_MODE")
          return
        end
        local name = "mudlet-spec-unzip-closed"
        local profileDirectory = getMudletHomeDir():match("^(.*)[/\\][^/\\]+$") .. "/" .. name

        local function removeTree(path)
          if lfs.attributes(path, "mode") ~= "directory" then
            return
          end
          for entry in lfs.dir(path) do
            if entry ~= "." and entry ~= ".." then
              local child = path .. "/" .. entry
              if lfs.attributes(child, "mode") == "directory" then
                removeTree(child)
              else
                os.remove(child)
              end
            end
          end
          lfs.rmdir(path)
        end
        -- written into the profile made here, so a profile of the same name that
        -- this spec did not make is never deleted
        local marker = profileDirectory .. "/mudlet-spec-fixture"
        if lfs.attributes(marker) then
          removeTree(profileDirectory)
        end
        assert.is_nil(lfs.attributes(profileDirectory), "a profile named " .. name .. " already exists and is not this spec's to delete")
        finally(function()
          if lfs.attributes(marker) then
            removeTree(profileDirectory)
          end
        end)

        -- Enough empty entries that the extraction is still running when the profile
        -- has gone; empty ones need no checksum, so the archive is quick to write here
        local entries = 5000
        local function le(value, bytes)
          local out = {}
          for i = 1, bytes do
            out[i] = string.char(value % 256)
            value = math.floor(value / 256)
          end
          return table.concat(out)
        end
        local localHeaders, centralDirectory, offset = {}, {}, 0
        for i = 1, entries do
          local entry = string.format("f%05d", i)
          local common = le(20, 2) .. le(0, 2) .. le(0, 2) .. le(0, 2) .. le(0x21, 2) .. le(0, 4) .. le(0, 4) .. le(0, 4) .. le(#entry, 2) .. le(0, 2)
          local header = le(0x04034b50, 4) .. common .. entry
          localHeaders[i] = header
          centralDirectory[i] = le(0x02014b50, 4) .. le(20, 2) .. common .. le(0, 2) .. le(0, 2) .. le(0, 2) .. le(0, 4) .. le(offset, 4) .. entry
          offset = offset + #header
        end
        local directory = table.concat(centralDirectory)
        local archive = profileDirectory .. "/many.zip"
        local unzipped = profileDirectory .. string.format("/unzipped/f%05d", entries)

        lfs.mkdir(profileDirectory)
        writeFile(marker, "")
        lfs.mkdir(profileDirectory .. "/current")
        writeFile(archive, table.concat(localHeaders) .. directory .. le(0x06054b50, 4) .. le(0, 2) .. le(0, 2) .. le(entries, 2) .. le(entries, 2) .. le(#directory, 4) .. le(offset, 4) .. le(0, 2))

        -- the unzipAsync() call has to come from the other profile's own Lua, so it
        -- runs from a script in the profile it loads
        local script = string.format("unzipAsync(%q, getMudletHomeDir() .. '/unzipped')", archive)
        writeFile(profileDirectory .. "/current/2026-01-01#00-00-00.xml", [[<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE MudletPackage>
<MudletPackage version="1.001">
  <ScriptPackage>
    <Script isActive="yes" isFolder="no">
      <name>mudlet-spec-unzip</name>
      <packageName></packageName>
      <script>]] .. script .. [[</script>
      <eventHandlerList />
    </Script>
  </ScriptPackage>
</MudletPackage>
]])

        assert.is_true(loadProfile(name, true))
        assert.is_true(closeProfile(name))

        for _ = 1, 300 do
          pumpEvents(100)
          if fileExists(unzipped) then
            break
          end
        end
        pumpEvents(500)
        assert.is_true(fileExists(unzipped), "the archive was not unpacked")
        assert.is_nil(waitForEvent("sysUnzipDone", 200), "the closed profile's extraction was reported here")
      end)
    end)

    describe("Tests the functionality of loadReplay", function()
      -- A replay file is a run of (offset, length, bytes) records written by
      -- QDataStream, which is big-endian, so one can be built here rather than
      -- committed as a binary fixture.
      local function bigEndian32(value)
        return string.char(math.floor(value / 16777216) % 256, math.floor(value / 65536) % 256, math.floor(value / 256) % 256, value % 256)
      end

      -- one record: the delay in milliseconds before it, the number of bytes
      -- in it, and then those bytes
      local function chunk(delay, payload)
        return bigEndian32(delay) .. bigEndian32(#payload) .. payload
      end

      -- the shape PR #4400 wrote for a while, where the delay took eight bytes
      -- instead of four - Mudlet still reads it
      local function wideChunk(delay, payload)
        return string.rep("\0", 4) .. chunk(delay, payload)
      end

      local function writeReplay(path, payload)
        writeFile(path, chunk(0, payload))
      end

      local function playedBack(mark, marker)
        for _ = 1, 40 do
          pumpEvents(50)
          if contains(textFrom(mark), marker) then
            return true
          end
        end
        return false
      end

      -- Whether a replay is running is application-wide, so each spec lets its
      -- own run out before the next asks for one. loadReplay() refuses while one
      -- runs before it looks at the file, so a missing file tells which it is.
      local function replayEnded()
        for _ = 1, 40 do
          local _, err = loadReplay(getMudletHomeDir() .. "/mudlet-spec-no-such-replay.dat")
          if not contains(err, "in progress") then
            return true
          end
          pumpEvents(50)
        end
        return false
      end

      it("raises a Lua error when called with no arguments", function()
        assertArgError(function() loadReplay() end, "loadReplay: bad argument #1 type")
      end)

      it("returns nil+msg for a blank file name", function()
        local ok, err = loadReplay("")
        assert.is_nil(ok)
        assert.equals("a blank string is not a valid replay file name", err)
      end)

      it("returns nil+msg for a file that is not there", function()
        local ok, err = loadReplay(getMudletHomeDir() .. "/mudlet-spec-no-such-replay.dat")
        assert.is_nil(ok)
        assert.is_true(contains(err, "Cannot read file"), tostring(err))
      end)

      it("returns nil+msg for a file that is not a replay", function()
        local corrupt = getMudletHomeDir() .. "/mudlet-spec-corrupt-replay.dat"
        finally(function() os.remove(corrupt) end)
        writeFile(corrupt, "this is not a replay")

        local ok, err = loadReplay(corrupt)
        assert.is_nil(ok)
        assert.is_true(contains(err, "replay file seems to be corrupt"), tostring(err))
      end)

      it("returns nil+msg for a chunk with a negative length", function()
        local corrupt = getMudletHomeDir() .. "/mudlet-spec-negative-replay.dat"
        finally(function() os.remove(corrupt) end)
        writeFile(corrupt, "\0\0\0\0\255\255\255\255")

        local ok, err = loadReplay(corrupt)
        assert.is_nil(ok)
        assert.is_true(contains(err, "replay file seems to be corrupt"), tostring(err))
      end)

      it("returns nil+msg for a file of nothing but zero bytes", function()
        local corrupt = getMudletHomeDir() .. "/mudlet-spec-zeroed-replay.dat"
        finally(function() os.remove(corrupt) end)
        writeFile(corrupt, string.rep("\0", 64))

        local ok, err = loadReplay(corrupt)
        assert.is_nil(ok)
        assert.is_true(contains(err, "replay file seems to be corrupt"), tostring(err))
      end)

      it("plays the recorded bytes back into the main console", function()
        if not testMode then
          pending("letting the replay timer run needs MUDLET_TEST_MODE")
          return
        end
        local replay = getMudletHomeDir() .. "/mudlet-spec-replay.dat"
        finally(function() os.remove(replay) end)
        writeReplay(replay, "mudlet-spec-replayed-line\r\n")
        local mark = getLastLineNumber("main")

        assert.is_true(loadReplay(replay))

        assert.is_true(playedBack(mark, "mudlet-spec-replayed-line"), "the replay did not reach the console")
        assert.is_true(replayEnded(), "the replay was still running")
      end)

      it("plays back a replay written with the eight byte delay", function()
        if not testMode then
          pending("letting the replay timer run needs MUDLET_TEST_MODE")
          return
        end
        local replay = getMudletHomeDir() .. "/mudlet-spec-wide-replay.dat"
        finally(function() os.remove(replay) end)
        writeFile(replay, wideChunk(10, "mudlet-spec-wide-replay-line\r\n"))
        local mark = getLastLineNumber("main")

        assert.is_true(loadReplay(replay))

        assert.is_true(playedBack(mark, "mudlet-spec-wide-replay-line"), "the replay did not reach the console")
        assert.is_true(replayEnded(), "the replay was still running")
      end)

      -- older Mudlets recorded an empty chunk when a compressed read
      -- inflated to nothing
      it("plays on past a chunk with no bytes in it", function()
        if not testMode then
          pending("letting the replay timer run needs MUDLET_TEST_MODE")
          return
        end
        local replay = getMudletHomeDir() .. "/mudlet-spec-empty-chunk-replay.dat"
        finally(function() os.remove(replay) end)
        writeFile(replay, chunk(0, "mudlet-spec-before-empty-line\r\n") .. chunk(10, "") .. chunk(10, "mudlet-spec-after-empty-line\r\n"))
        local mark = getLastLineNumber("main")

        assert.is_true(loadReplay(replay))

        assert.is_true(playedBack(mark, "mudlet-spec-after-empty-line"), "the replay did not reach the console")
        assert.is_true(replayEnded(), "the replay was still running")
      end)

      -- a first delay of zero makes the wider shape start with eight zero
      -- bytes, which the narrower one reads as an empty chunk
      it("plays back an eight byte delay replay with no first delay and an empty chunk", function()
        if not testMode then
          pending("letting the replay timer run needs MUDLET_TEST_MODE")
          return
        end
        local replay = getMudletHomeDir() .. "/mudlet-spec-wide-empty-chunk-replay.dat"
        finally(function() os.remove(replay) end)
        writeFile(replay, wideChunk(0, "mudlet-spec-wide-before-empty-line\r\n") .. wideChunk(10, "") .. wideChunk(10, "mudlet-spec-wide-after-empty-line\r\n"))
        local mark = getLastLineNumber("main")

        assert.is_true(loadReplay(replay))

        assert.is_true(playedBack(mark, "mudlet-spec-wide-after-empty-line"), "the replay did not reach the console")
        assert.is_true(contains(textFrom(mark), "mudlet-spec-wide-before-empty-line"), "the line before the empty chunk did not reach the console")
        assert.is_true(replayEnded(), "the replay was still running")
      end)

      -- read with four byte delays, this file runs out part way through a
      -- length, which must not pass for a chunk with no bytes in it
      it("plays back an eight byte delay replay that is too short to read with four byte delays", function()
        if not testMode then
          pending("letting the replay timer run needs MUDLET_TEST_MODE")
          return
        end
        local replay = getMudletHomeDir() .. "/mudlet-spec-wide-short-replay.dat"
        finally(function() os.remove(replay) end)
        writeFile(replay, wideChunk(0, "Zq\n"))
        local mark = getLastLineNumber("main")

        assert.is_true(loadReplay(replay))

        assert.is_true(playedBack(mark, "Zq"), "the replay did not reach the console")
        assert.is_true(replayEnded(), "the replay was still running")
      end)

      it("loads a replay after refusing a file too short to be one", function()
        if not testMode then
          pending("letting the replay timer run needs MUDLET_TEST_MODE")
          return
        end
        local short = getMudletHomeDir() .. "/mudlet-spec-short-replay.dat"
        local replay = getMudletHomeDir() .. "/mudlet-spec-after-short-replay.dat"
        finally(function()
          os.remove(short)
          os.remove(replay)
        end)
        writeFile(short, "\0\0")
        writeFile(replay, chunk(0, "mudlet-spec-after-short-line\r\n"))

        local ok, err = loadReplay(short)
        assert.is_nil(ok)
        assert.is_true(contains(err, "replay file seems to be corrupt"), tostring(err))

        local mark = getLastLineNumber("main")
        assert.is_true(loadReplay(replay))
        assert.is_true(playedBack(mark, "mudlet-spec-after-short-line"), "the replay did not reach the console")
        assert.is_true(replayEnded(), "the replay was still running")
      end)

      it("acts on telnet negotiation that was recorded with the text", function()
        if not testMode then
          pending("letting the replay timer run needs MUDLET_TEST_MODE")
          return
        end
        local replay = getMudletHomeDir() .. "/mudlet-spec-gmcp-replay.dat"
        -- the gmcp table is the profile's, so whatever was under this key before
        -- goes back afterwards
        local previousReplay = gmcp.Replay
        gmcp.Replay = nil
        finally(function()
          os.remove(replay)
          gmcp.Replay = previousReplay
        end)
        -- IAC SB <GMCP> ... IAC SE, which only the telnet state machine can pick
        -- out of the stream - played back as text it would just be printed
        writeFile(replay, chunk(10, "\255\250\201Replay.Marker {\"note\":\"seen\"}\255\240mudlet-spec-gmcp-replay-line\r\n"))
        local mark = getLastLineNumber("main")

        assert.is_true(loadReplay(replay))

        assert.is_true(playedBack(mark, "mudlet-spec-gmcp-replay-line"), "the replay did not reach the console")
        assert.is_truthy(gmcp.Replay and gmcp.Replay.Marker, "the subnegotiation recorded in the replay was played back as text instead of acted on")
        assert.equals("seen", gmcp.Replay.Marker.note)
        assert.is_true(replayEnded(), "the replay was still running")
      end)

      it("refuses a second replay while one is still running", function()
        if not testMode then
          pending("letting the replay timer run needs MUDLET_TEST_MODE")
          return
        end
        local first = getMudletHomeDir() .. "/mudlet-spec-first-replay.dat"
        local second = getMudletHomeDir() .. "/mudlet-spec-second-replay.dat"
        finally(function()
          os.remove(first)
          os.remove(second)
        end)
        -- Two chunks, so that the second is still in the file when the refused
        -- call comes, and would be lost if that call touched the file
        writeFile(first, chunk(400, "mudlet-spec-first-replay-line\r\n") .. chunk(10, "mudlet-spec-first-replay-tail\r\n"))
        writeFile(second, chunk(10, "mudlet-spec-second-replay-line\r\n"))
        local mark = getLastLineNumber("main")

        assert.is_true(loadReplay(first))
        local ok, err = loadReplay(second)

        assert.is_nil(ok)
        assert.is_true(contains(err, "already be in progress"), tostring(err))
        assert.is_true(playedBack(mark, "mudlet-spec-first-replay-line"), "the replay that was accepted did not reach the console")
        assert.is_true(playedBack(mark, "mudlet-spec-first-replay-tail"), "refusing the second replay cut the first one short")
        assert.is_false(contains(textFrom(mark), "mudlet-spec-second-replay-line"), "the replay that was refused played anyway")
        assert.is_true(replayEnded(), "the replay was still running")
      end)

      -- The file is only vetted when it is loaded, so this rewrites the second
      -- chunk's header once playback has begun. QFile reads ahead in 16KB
      -- blocks, so the first chunk is big enough that the second header is
      -- still on disk, not in that read-ahead, by the time it is rewritten.
      local function playReplayRewrittenWhilePlaying(name, rewrite, fieldOffset)
        local replay = getMudletHomeDir() .. "/" .. name
        local after = getMudletHomeDir() .. "/after-" .. name
        finally(function()
          os.remove(replay)
          os.remove(after)
        end)
        local head = "mudlet-spec-rewritten-replay-head\r\n" .. string.rep("\r", 50000)
        writeFile(replay, chunk(0, head) .. chunk(10, "mudlet-spec-rewritten-replay-tail\r\n"))
        local mark = getLastLineNumber("main")

        assert.is_true(loadReplay(replay))
        local handle = io.open(replay, "r+b")
        assert.is_not_nil(handle, "could not rewrite " .. replay)
        handle:seek("set", 8 + #head + (fieldOffset or 4))
        handle:write(rewrite)
        handle:close()

        assert.is_true(playedBack(mark, "replay has been aborted"), "the unreadable chunk did not end the replay")
        assert.is_false(contains(textFrom(mark), "mudlet-spec-rewritten-replay-tail"), "the chunk after the unreadable one was played")
        writeFile(after, chunk(0, "mudlet-spec-after-rewritten-line\r\n"))
        assert.is_true(loadReplay(after), "the aborted replay was still counted as running")
        assert.is_true(playedBack(mark, "mudlet-spec-after-rewritten-line"), "the replay after the aborted one did not reach the console")
        assert.is_true(replayEnded(), "the replay was still running")
      end

      it("ends a replay at a chunk whose length turned negative after loading", function()
        if not testMode then
          pending("letting the replay timer run needs MUDLET_TEST_MODE")
          return
        end
        playReplayRewrittenWhilePlaying("mudlet-spec-negative-later-replay.dat", "\255\255\255\255")
      end)

      it("ends a replay at a chunk that grew too long for the buffer after loading", function()
        if not testMode then
          pending("letting the replay timer run needs MUDLET_TEST_MODE")
          return
        end
        playReplayRewrittenWhilePlaying("mudlet-spec-oversized-later-replay.dat", bigEndian32(200000) .. string.rep("\r", 200000))
      end)

      -- A negative delay would start the replay timer with a negative interval,
      -- which never fires, leaving the replay stuck as running
      it("ends a replay at a chunk whose delay turned negative after loading", function()
        if not testMode then
          pending("letting the replay timer run needs MUDLET_TEST_MODE")
          return
        end
        playReplayRewrittenWhilePlaying("mudlet-spec-negative-delay-replay.dat", "\255\255\255\255", 0)
      end)
    end)

    describe("Tests the functionality of findItems", function()
      -- Named items can only be made permanently, and a permanent item cannot
      -- be removed again from Lua, so the name matching below is checked
      -- against the nested triggers the run-tests package (the one running
      -- these specs) ships: "Test selectCaptureGroup with nested hierarchy" >
      -- "Filter" > "Not Filter" > "Trigger".
      local function ids(...)
        local found = findItems(...)
        assert.is_table(found)
        table.sort(found)
        return found
      end

      local function joined(list)
        return table.concat(list, ",")
      end

      it("raises a Lua error when called with no arguments", function()
        assertArgError(function() findItems() end, "findItems: bad argument #1 type")
      end)

      it("raises a Lua error when given no item type", function()
        assertArgError(function() findItems("name") end, "findItems: bad argument #2 type")
      end)

      it("returns nil+msg for an item type it does not know", function()
        local ok, err = findItems("name", "sandwich")
        assert.is_nil(ok)
        assert.are.equal('item type must be "alias", "button", "script", "keybind", "timer" or "trigger", got "sandwich"', err)
      end)

      it("returns an empty table when nothing matches", function()
        assert.same({}, findItems("mudletSpecNeverAnItem", "alias"))
        assert.same({}, findItems("mudletSpecNeverAnItem", "trigger"))
      end)

      it("returns the id of a temporary item, which is named after that id", function()
        local aliasId = tempAlias("^mudletSpecFindAlias$", function() end)
        local triggerId = tempTrigger("mudletSpecFindTrigger", function() end)
        finally(function()
          killAlias(tostring(aliasId))
          killTrigger(tostring(triggerId))
        end)

        assert.same({aliasId}, findItems(tostring(aliasId), "alias"))
        assert.same({triggerId}, findItems(tostring(triggerId), "trigger"))
      end)

      it("finds items of every kind it accepts", function()
        for _, itemType in ipairs({"timer", "trigger", "alias", "keybind", "button", "script"}) do
          assert.is_table(findItems("mudletSpecNeverAnItem", itemType), itemType .. " was not accepted")
        end
        -- the harness's own scripts are the ones that are always there
        assert.is_true(#findItems("test scripts", "script") > 0, "the run-tests package's scripts are not installed")
      end)

      it("matches by exactly the name it was given", function()
        local exact = ids("Filter", "trigger")
        assert.is_true(#exact > 0, "the run-tests package's nested triggers are not installed")
        assert.same({}, findItems("ilte", "trigger"))
      end)

      it("matches part of a name when not asked for an exact match", function()
        local exact = ids("Filter", "trigger")
        local notFilter = ids("Not Filter", "trigger")
        assert.is_true(#notFilter > 0)

        local partial = ids("Filter", "trigger", false)

        -- "Not Filter" only shows up once an exact match is no longer required
        assert.is_true(#partial > #exact, joined(partial))
        for _, id in ipairs(notFilter) do
          assert.is_truthy(table.contains(partial, id), "the partial match missed " .. id)
        end
      end)

      it("ignores case when asked to", function()
        local exact = ids("Filter", "trigger")

        assert.same({}, findItems("FILTER", "trigger"))
        assert.same(exact, ids("FILTER", "trigger", true, false))
      end)
    end)

    describe("Tests the functionality of insertHTML", function()
      it("raises a Lua error when called with no arguments", function()
        assertArgError(function() insertHTML() end, "insertHTML: bad argument #1 type")
      end)

      it("inserts the text at the cursor", function()
        finally(function() moveCursorEnd() end)
        echo("mudlet-spec-insert-target\n")
        moveCursor(0, getLastLineNumber("main") - 1)

        assert.equals(0, select('#', insertHTML("mudlet-spec-inserted")))

        assert.equals("mudlet-spec-insertedmudlet-spec-insert-target", getCurrentLine())
      end)

      -- Inserting the markup verbatim is the contract ruled on in #9805
      it("inserts the markup verbatim without interpreting it", function()
        finally(function() moveCursorEnd() end)
        echo("mudlet-spec-html-target\n")
        moveCursor(0, getLastLineNumber("main") - 1)

        insertHTML("<b>mudlet-spec-bold</b>")

        assert.equals("<b>mudlet-spec-bold</b>mudlet-spec-html-target", getCurrentLine())
      end)

      it("takes no window name, inserting its first argument into the main console", function()
        local name = "mudlet-spec-inserthtml-miniconsole"
        createMiniConsole(name, 0, 0, 200, 100)
        finally(function()
          moveCursorEnd()
          deleteMiniConsole(name)
        end)
        echo("mudlet-spec-html-window-target\n")
        moveCursor(0, getLastLineNumber("main") - 1)

        insertHTML(name, "mudlet-spec-html-dropped")

        assert.equals(name .. "mudlet-spec-html-window-target", getCurrentLine("main"))
        assert.equals("", getCurrentLine(name))
      end)
    end)

    describe("Tests the functionality of echo", function()
      it("raises a Lua error when called with no arguments", function()
        assertArgError(function() echo() end, "echo: bad argument #1 type")
      end)

      it("raises a Lua error for a console name that is not a string", function()
        assertArgError(function() echo({}, "mudlet-spec-echo") end, "echo: bad argument #1 type")
      end)

      it("raises a Lua error for text that is not a string", function()
        assertArgError(function() echo("main", {}) end, "echo: bad argument #2 type")
      end)

      it("writes to the main console and answers true, named or not", function()
        local mark = getLastLineNumber("main")

        assert.same({true}, {echo("mudlet-spec-echo-unnamed ")})
        assert.same({true}, {echo("main", "mudlet-spec-echo-main ")})
        assert.same({true}, {echo("", "mudlet-spec-echo-empty\n")})

        assert.is_true(containsWrapped(textFrom(mark), "mudlet-spec-echo-unnamed mudlet-spec-echo-main mudlet-spec-echo-empty"), textFrom(mark))
      end)

      it("writes to a miniconsole and answers true", function()
        local name = "mudlet-spec-echo-miniconsole"
        createMiniConsole(name, 0, 0, 200, 100)
        finally(function() deleteMiniConsole(name) end)

        assert.same({true}, {echo(name, "mudlet-spec-echo-mini")})

        local text = table.concat(getLines(name, 0, getLastLineNumber(name) + 1), "")
        assert.is_true(contains(text, "mudlet-spec-echo-mini"), text)
      end)

      it("answers nil and a message for a console that does not exist", function()
        assert.same({nil, "console/label 'mudlet-spec-echo-nowhere' does not exist"}, {echo("mudlet-spec-echo-nowhere", "text")})
      end)
    end)

    describe("Tests the functionality of setMergeTables", function()
      it("raises a Lua error when a module is not a string", function()
        assertArgError(function() setMergeTables({}) end, "setMergeTables: bad argument #1 type")
      end)

      it("raises a Lua error naming the argument that is wrong", function()
        assertArgError(function() setMergeTables("MudletSpec.NeverAModule", {}) end, "setMergeTables: bad argument #2 type")
      end)

      it("returns nothing for any number of modules, including none", function()
        -- keys can be registered but never taken off again, so these are names
        -- no game will ever send rather than the real Char.* ones
        assert.equals(0, select('#', setMergeTables()))
        assert.equals(0, select('#', setMergeTables("MudletSpec.NeverAModule")))
        assert.equals(0, select('#', setMergeTables("MudletSpec.NeverAModule", "MudletSpec.NeverAnother")))
      end)

      -- the merge only happens as GMCP arrives from a server, so feed a real
      -- subnegotiation rather than filling the gmcp table directly
      local function feedGmcp(message)
        local ok, err = feedTelnet("<T_IAC><T_SB><O_GMCP>" .. message .. "<T_IAC><T_SE>")
        assert.is_true(ok, "start the suite with --offline, see the tests README - feedTelnet said: " .. tostring(err))
      end

      it("merges the keys it was given into an incoming GMCP table", function()
        -- gmcp outlives the spec and a merge key can never be taken off again,
        -- so own the module outright rather than assume an untouched session
        gmcp.MudletSpec = nil
        finally(function() gmcp.MudletSpec = nil end)
        setMergeTables("MudletSpec.Merged")

        feedGmcp('MudletSpec.Merged {"hp": 10, "mp": 20}')
        feedGmcp('MudletSpec.Merged {"hp": 5}')

        assert.equals(5, gmcp.MudletSpec.Merged.hp)
        assert.equals(20, gmcp.MudletSpec.Merged.mp, "the partial update replaced the table instead of merging into it")
      end)

      it("leaves a module it was not given to be replaced wholesale", function()
        gmcp.MudletSpec = nil
        finally(function() gmcp.MudletSpec = nil end)

        feedGmcp('MudletSpec.Replaced {"hp": 10, "mp": 20}')
        feedGmcp('MudletSpec.Replaced {"hp": 5}')

        assert.equals(5, gmcp.MudletSpec.Replaced.hp)
        assert.is_nil(gmcp.MudletSpec.Replaced.mp, "an unregistered module merged instead of being replaced")
      end)
    end)

    describe("Tests the functionality of send", function()
      -- send() is registered from the C++ sendRaw(), so its errors must not
      -- take that name from __func__
      it("raises a Lua error when called with no arguments", function()
        assertArgError(function() send() end, "send: bad argument #1 type")
      end)

      it("raises a Lua error when whether to show the command is not a boolean", function()
        assertArgError(function() send("mudletSpecSend", "yes") end, "send: bad argument #2 type")
      end)

      it("shows the command on the main console, unless told not to", function()
        -- whether the argument is listened to at all is the profile's to decide:
        -- the other two modes show every command, or none
        local originalMode = getConfig("showSentText", true)
        finally(function() setConfig("showSentText", originalMode) end)
        assert.is_true(setConfig("showSentText", "script"))
        local mark = getLastLineNumber("main")

        assert.is_true(send("mudletSpecShownCommand", true))

        assert.is_true(contains(textFrom(mark), "mudletSpecShownCommand"), textFrom(mark))

        mark = getLastLineNumber("main")
        assert.is_true(send("mudletSpecHiddenCommand", false))
        assert.is_false(contains(textFrom(mark), "mudletSpecHiddenCommand"), textFrom(mark))

        mark = getLastLineNumber("main")
        assert.is_true(send("mudletSpecDefaultCommand"))
        assert.is_true(contains(textFrom(mark), "mudletSpecDefaultCommand"), textFrom(mark))

        -- an explicit nil must count as omitted, so wrappers can pass their own optional argument on
        mark = getLastLineNumber("main")
        assert.is_true(send("mudletSpecNilCommand", nil))
        assert.is_true(contains(textFrom(mark), "mudletSpecNilCommand"), textFrom(mark))
      end)
    end)

    describe("Tests the functionality of denyCurrentSend", function()
      -- Offline, an allowed send shows only as the once-per-encoding warning for a command it cannot encode
      local unencodable = "\228\184\128" -- U+4E00, in no ISO 8859 encoding
      local restore, originalMode

      local function clearWarning()
        assert.is_true(setServerEncoding(getServerEncoding() == "ISO 8859-1" and "ISO 8859-2" or "ISO 8859-1"))
      end

      local function sentSince(mark, command)
        return containsWrapped(textFrom(mark), "Tried to send '" .. command)
      end

      -- for every spec that expects a command to be stopped: without it a silent
      -- deny would pass even if the warning had stopped being posted at all
      local function assertProbeWorks()
        clearWarning()
        local mark = getLastLineNumber("main")
        send("mudletSpecProbe" .. unencodable, false)
        assert.is_true(sentSince(mark, "mudletSpecProbe"), "an allowed send was not reported, so this spec cannot tell the two apart")
      end

      before_each(function()
        restore = restoreServerEncoding()
        originalMode = getConfig("showSentText", true)
        assert.is_true(setConfig("showSentText", "script"))
        clearWarning()
      end)

      after_each(function()
        setConfig("showSentText", originalMode)
        restore()
      end)

      it("returns nil and a message outside a send request handler", function()
        local ok, err = denyCurrentSend()
        assert.is_nil(ok)
        assert.is_true(contains(err, "sysDataSendRequest"), tostring(err))
      end)

      it("stops the command its send request handler is processing, and only that one", function()
        local returned
        local handler = registerAnonymousEventHandler("sysDataSendRequest", function(_, sending)
          if sending:find("^mudletSpecDenied") then
            returned = select('#', denyCurrentSend())
          end
        end)
        finally(function() killAnonymousEventHandler(handler) end)

        local mark = getLastLineNumber("main")
        send("mudletSpecDenied" .. unencodable, false)
        local deniedSent = sentSince(mark, "mudletSpecDenied")
        assertProbeWorks()
        assert.equals(0, returned)
        assert.is_false(deniedSent, "the denied command was sent anyway")
      end)

      it("lets a one-shot handler named by string deny one command and go", function()
        local handler = registerAnonymousEventHandler("sysDataSendRequest", "denyCurrentSend", true)
        finally(function() killAnonymousEventHandler(handler) end)

        local mark = getLastLineNumber("main")
        send("mudletSpecOneShotDenied" .. unencodable, false)
        local deniedSent = sentSince(mark, "mudletSpecOneShotDenied")
        assertProbeWorks()
        assert.is_false(deniedSent, "the one-shot handler did not deny the command")
      end)

      it("keeps the deny of a send made by a handler to that send", function()
        local handler = registerAnonymousEventHandler("sysDataSendRequest", function(_, sending)
          if sending:find("^mudletSpecNestedDenied") then
            denyCurrentSend()
          elseif sending:find("^mudletSpecOuterAllowed") then
            send("mudletSpecNestedDenied" .. unencodable, false)
          end
        end)
        finally(function() killAnonymousEventHandler(handler) end)

        local mark = getLastLineNumber("main")
        send("mudletSpecOuterAllowed" .. unencodable, false)
        assert.is_false(sentSince(mark, "mudletSpecNestedDenied"), "the nested send was sent although its handler denied it")
        assert.is_true(sentSince(mark, "mudletSpecOuterAllowed"), "the nested send's deny stopped the command being handled")
      end)

      it("keeps the deny of a send made by a one-shot handler that stays to that send", function()
        local handler = registerAnonymousEventHandler("sysDataSendRequest", function(_, sending)
          if sending:find("^mudletSpecOneShotNestedDenied") then
            denyCurrentSend()
          elseif sending:find("^mudletSpecOneShotOuterAllowed") then
            send("mudletSpecOneShotNestedDenied" .. unencodable, false)
          end
          return true
        end, true)
        finally(function() killAnonymousEventHandler(handler) end)

        local mark = getLastLineNumber("main")
        send("mudletSpecOneShotOuterAllowed" .. unencodable, false)
        assert.is_false(sentSince(mark, "mudletSpecOneShotNestedDenied"), "the nested send was sent although its handler denied it")
        assert.is_true(sentSince(mark, "mudletSpecOneShotOuterAllowed"), "the nested send's deny stopped the command being handled")
      end)

      describe("outside a send request handler", function()
        it("does not stop the next command", function()
          denyCurrentSend()
          local mark = getLastLineNumber("main")
          send("mudletSpecAfterBareDeny" .. unencodable, false)
          assert.is_true(sentSince(mark, "mudletSpecAfterBareDeny"), "a deny made outside a handler swallowed the next command")
        end)

        it("does not stop the first command of a sendAll", function()
          denyCurrentSend()
          local mark = getLastLineNumber("main")
          sendAll("mudletSpecFirstOfAll" .. unencodable, "mudletSpecSecondOfAll", false)
          assert.is_true(sentSince(mark, "mudletSpecFirstOfAll"), "a deny made outside a handler swallowed the first command of a sendAll")
        end)

        it("does not stop the command after a trigger that sent nothing", function()
          local trigger = tempTrigger("mudletSpecDenyTrigger", function() denyCurrentSend() end)
          finally(function() killTrigger(trigger) end)

          feedTriggers("mudletSpecDenyTrigger\n")
          local mark = getLastLineNumber("main")
          send("mudletSpecAfterTrigger" .. unencodable, false)
          assert.is_true(sentSince(mark, "mudletSpecAfterTrigger"), "a trigger's deny swallowed the next command")
        end)

        it("does not stop the command after an alias that sent nothing", function()
          local denyOnly = tempAlias("^mudletSpecDenyNoSend$", function() denyCurrentSend() end)
          finally(function() killAlias(denyOnly) end)

          expandAlias("mudletSpecDenyNoSend", false)
          local mark = getLastLineNumber("main")
          send("mudletSpecAfterDenyOnly" .. unencodable, false)
          assert.is_true(sentSince(mark, "mudletSpecAfterDenyOnly"), "an alias that denied and sent nothing swallowed the next command")
        end)

        it("does not stop a send from the alias that raised it", function()
          local denyAndSend = tempAlias("^mudletSpecDenyAndSend$", function()
            denyCurrentSend()
            send("mudletSpecSentByDenyingAlias" .. unencodable, false)
          end)
          finally(function() killAlias(denyAndSend) end)

          local mark = getLastLineNumber("main")
          expandAlias("mudletSpecDenyAndSend", false)
          assert.is_true(sentSince(mark, "mudletSpecSentByDenyingAlias"), "the alias's own send was denied")
        end)

        it("does not stop the command after the command separator", function()
          local separator = getCommandSeparator()
          assert.is_true(separator ~= "", "the profile has no command separator, so nothing gets split")
          local denyOnly = tempAlias("^mudletSpecDenyNoSend$", function() denyCurrentSend() end)
          finally(function() killAlias(denyOnly) end)

          local mark = getLastLineNumber("main")
          expandAlias("mudletSpecDenyNoSend" .. separator .. "mudletSpecAfterSeparator" .. unencodable, false)
          assert.is_true(sentSince(mark, "mudletSpecAfterSeparator"), "the command after the separator was swallowed")
        end)

        it("does not stop the send of an outer alias that expanded the denying one", function()
          local inner = tempAlias("^mudletSpecDenyInner$", function() denyCurrentSend() end)
          local outer = tempAlias("^mudletSpecOuter$", function()
            expandAlias("mudletSpecDenyInner", false)
            send("mudletSpecAfterNested" .. unencodable, false)
          end)
          finally(function()
            killAlias(outer)
            killAlias(inner)
          end)

          local mark = getLastLineNumber("main")
          expandAlias("mudletSpecOuter", false)
          assert.is_true(sentSince(mark, "mudletSpecAfterNested"), "the inner alias's deny blocked the outer alias's send")
        end)
      end)

      describe("in a send request handler that expands an alias", function()
        -- the alias re-arms the warning for the original to show if it slips through;
        -- an assert there would only reach the error console
        local warningCleared
        local function replacingAlias(denyFirst)
          warningCleared = false
          local replacement = tempAlias("^mudletSpecReplacement$", function()
            send("mudletSpecReplacementSent" .. unencodable, false)
            warningCleared = setServerEncoding(getServerEncoding() == "ISO 8859-1" and "ISO 8859-2" or "ISO 8859-1")
          end)
          local handler = registerAnonymousEventHandler("sysDataSendRequest", function(_, sending)
            if sending:find("^mudletSpecOriginal") then
              if denyFirst then
                denyCurrentSend()
              end
              expandAlias("mudletSpecReplacement", false)
              if not denyFirst then
                denyCurrentSend()
              end
            end
          end)
          return function()
            killAlias(replacement)
            killAnonymousEventHandler(handler)
          end
        end

        for _, denyFirst in ipairs({true, false}) do
          it("sends the alias's replacement and stops the original, denying " .. (denyFirst and "first" or "last"), function()
            finally(replacingAlias(denyFirst))

            local mark = getLastLineNumber("main")
            send("mudletSpecOriginal" .. unencodable, false)
            local replacementSent = sentSince(mark, "mudletSpecReplacementSent")
            local originalSent = sentSince(mark, "mudletSpecOriginal")
            assertProbeWorks()
            assert.is_true(warningCleared, "the alias could not clear the warning, so the original's send would go unseen")
            assert.is_true(replacementSent, "the replacement the alias sent was blocked")
            assert.is_false(originalSent, "the denied command was sent anyway")
          end)
        end

        it("still stops the command when the alias sends nothing", function()
          local silent = tempAlias("^mudletSpecSilentReplacement$", function() end)
          local handler = registerAnonymousEventHandler("sysDataSendRequest", function(_, sending)
            if sending:find("mudletSpecReplaced", 1, true) then
              denyCurrentSend()
              expandAlias("mudletSpecSilentReplacement", false)
            end
          end)
          finally(function()
            killAlias(silent)
            killAnonymousEventHandler(handler)
          end)

          local mark = getLastLineNumber("main")
          send("mudletSpecReplaced" .. unencodable, false)
          local deniedSent = sentSince(mark, "mudletSpecReplaced")
          assertProbeWorks()
          assert.is_false(deniedSent, "the denied command was sent anyway")
        end)

        it("stops the command when the alias denies it", function()
          local guard = tempAlias("^mudletSpecGuard (.*)$", function()
            if matches[2]:find("mudletSpecGuarded", 1, true) then
              denyCurrentSend()
            end
          end)
          local handler = registerAnonymousEventHandler("sysDataSendRequest", function(_, sending)
            if sending:find("^mudletSpecGuarded") then
              expandAlias("mudletSpecGuard " .. sending, false)
            end
          end)
          finally(function()
            killAlias(guard)
            killAnonymousEventHandler(handler)
          end)

          local mark = getLastLineNumber("main")
          send("mudletSpecGuarded" .. unencodable, false)
          local scriptSendSent = sentSince(mark, "mudletSpecGuarded")
          clearWarning()
          mark = getLastLineNumber("main")
          expandAlias("mudletSpecGuardedTyped" .. unencodable, false)
          local typedSent = sentSince(mark, "mudletSpecGuardedTyped")
          assertProbeWorks()
          assert.is_false(scriptSendSent, "the command the guard alias denied was sent anyway")
          assert.is_false(typedSent, "the typed command the guard alias denied was sent anyway")
        end)

        it("stops the command when the alias leaves the deny to a nested alias", function()
          local rule = tempAlias("^mudletSpecRule (.*)$", function()
            if matches[2]:find("mudletSpecDelegated", 1, true) then
              denyCurrentSend()
            end
          end)
          local check = tempAlias("^mudletSpecCheck (.*)$", function()
            expandAlias("mudletSpecRule " .. matches[2], false)
          end)
          local handler = registerAnonymousEventHandler("sysDataSendRequest", function(_, sending)
            if sending:find("^mudletSpecDelegated") then
              expandAlias("mudletSpecCheck " .. sending, false)
            end
          end)
          finally(function()
            killAlias(rule)
            killAlias(check)
            killAnonymousEventHandler(handler)
          end)

          local mark = getLastLineNumber("main")
          send("mudletSpecDelegated" .. unencodable, false)
          local delegatedSent = sentSince(mark, "mudletSpecDelegated")
          assertProbeWorks()
          assert.is_false(delegatedSent, "the command the nested alias denied was sent anyway")
        end)
      end)
    end)

    describe("Tests the functionality of isAncestorsActive", function()
      it("raises a Lua error when called with no arguments", function()
        assertArgError(function() isAncestorsActive() end, "isAncestorsActive: bad argument #1 type")
      end)

      it("raises a Lua error when given no item type", function()
        assertArgError(function() isAncestorsActive(1) end, "isAncestorsActive: bad argument #2 type")
      end)

      it("returns nil+msg for a negative item ID", function()
        local ok, err = isAncestorsActive(-1, "alias")
        assert.is_nil(ok)
        assert.is_true(contains(err, "does not seem to be parseable as a positive integer"), tostring(err))
      end)

      it("returns nil+msg for an item that does not exist", function()
        local ok, err = isAncestorsActive(9999999, "alias")
        assert.is_nil(ok)
        assert.is_true(contains(err, "does not exist"), tostring(err))
      end)

      it("returns nil+msg for an item type it does not know", function()
        local ok, err = isAncestorsActive(1, "sandwich")
        assert.is_nil(ok)
        assert.are.equal('item type must be "alias", "button", "script", "keybind", "timer" or "trigger", got "sandwich"', err)
      end)

      it("is true for a temporary item, which has no ancestors at all", function()
        local triggerId = tempTrigger("mudletSpecAncestorTrigger", function() end)
        local timerId = tempTimer(60, function() end)
        finally(function()
          killTrigger(tostring(triggerId))
          killTimer(timerId)
        end)

        assert.is_true(isAncestorsActive(triggerId, "trigger"))
        assert.is_true(isAncestorsActive(timerId, "timer"))
      end)

      it("follows the state of a nested item's parent group", function()
        -- Nesting needs permanent items, which cannot be removed again from
        -- Lua, so this uses the hierarchy the run-tests package (the one
        -- running these specs) already ships and puts its state back.
        local parentGroup = "Not Filter"
        local nested = findItems("Trigger", "trigger")
        -- both names have to be the harness's own, or this would be toggling
        -- some other package's trigger and asking about an unrelated item
        assert.equals(1, #nested, "expected exactly the run-tests package's nested 'Trigger'")
        assert.equals(1, #findItems(parentGroup, "trigger"), "expected exactly the run-tests package's '" .. parentGroup .. "' group")
        local childId = nested[1]
        finally(function() enableTrigger(parentGroup) end)

        assert.is_true(isAncestorsActive(childId, "trigger"))

        assert.is_true(disableTrigger(parentGroup))
        assert.is_false(isAncestorsActive(childId, "trigger"))

        assert.is_true(enableTrigger(parentGroup))
        assert.is_true(isAncestorsActive(childId, "trigger"))
      end)

      -- The profile these run in is saved on exit and reused by the next run,
      -- and Lua cannot delete a permanent item, so what an earlier run made is
      -- reused rather than stacked up again under the same name.
      local function nestedIn(groupName, groupKind, childName, childKind, makeChild)
        local id = findItems(childName, childKind)[1]
        if not id then
          assert.is_true(permGroup(groupName, groupKind), "could not create the " .. groupKind .. " group")
          id = makeChild()
        end
        assert.is_true(type(id) == "number" and id > 0, "could not nest a " .. childKind .. " in " .. groupName)
        return id
      end

      it("follows the state of a nested alias's parent group", function()
        local group = "mudletSpecIsActiveAliasGroup"
        local childId = nestedIn(group, "alias", "mudletSpecIsActiveAliasChild", "alias", function()
          return permAlias("mudletSpecIsActiveAliasChild", group, "^mudletSpecIsActiveNeverTyped$", "")
        end)
        finally(function() enableAlias(group) end)

        assert.is_true(enableAlias(group))
        assert.is_true(isAncestorsActive(childId, "alias"))
        assert.is_true(disableAlias(group))
        assert.is_false(isAncestorsActive(childId, "alias"))
      end)

      it("follows the state of a nested script's parent group", function()
        local group = "mudletSpecIsActiveScriptGroup"
        local childId = nestedIn(group, "script", "mudletSpecIsActiveScriptChild", "script", function()
          return permScript("mudletSpecIsActiveScriptChild", group, "")
        end)
        -- script and timer groups are made switched off, unlike the others
        finally(function() disableScript(group) end)

        assert.is_true(enableScript(group))
        assert.is_true(isAncestorsActive(childId, "script"))
        assert.is_true(disableScript(group))
        assert.is_false(isAncestorsActive(childId, "script"))
      end)

      it("follows whether the toolbar a button sits on is shown", function()
        local toolbar = "mudletSpecIsActiveToolbar"
        -- see "names the toolbar a button sits on" below for why it is hidden;
        -- hiding it switches it off, and that is saved with the profile, so a
        -- reused profile brings it back hidden and it has to be shown first
        finally(function() hideToolBar(toolbar) end)
        if exists(toolbar, "button") == 0 then
          assert.is_true(tempButtonToolbar(toolbar, 0, 0) > 0)
        end
        local buttonId = findItems("mudletSpecIsActiveButton", "button")[1]
            or tempButton(toolbar, "mudletSpecIsActiveButton", 0)
        assert.is_true(type(buttonId) == "number" and buttonId > 0, "could not put a button on " .. toolbar)

        showToolBar(toolbar)
        assert.is_true(isAncestorsActive(buttonId, "button"))
        hideToolBar(toolbar)
        assert.is_false(isAncestorsActive(buttonId, "button"))
      end)

      it("returns nil+msg for an item of any type that does not exist", function()
        for _, itemType in ipairs({"button", "keybind", "script", "timer", "trigger"}) do
          local ok, err = isAncestorsActive(9999999, itemType)
          assert.is_nil(ok)
          assert.is_true(contains(err, itemType .. " item ID 9999999 does not exist"), tostring(err))
        end
      end)
    end)

    describe("Tests the functionality of ancestors", function()
      -- Nesting needs permanent items, which Lua cannot delete again, so each
      -- item type gets one group and one child, built on first use and shared
      -- by the specs below.
      local nestedItems = {}

      local createChild = {
        timer = function(name, parent) return permTimer(name, parent, 0, "") end,
        alias = function(name, parent) return permAlias(name, parent, "^mudletSpecAncestorNeverTyped$", "") end,
        keybind = function(name, parent) return permKey(name, parent, mudlet.key.F12, "") end,
        script = function(name, parent) return permScript(name, parent, "") end,
      }
      -- permGroup spells the key type "key" where ancestors() spells it "keybind"
      local groupType = {timer = "timer", alias = "alias", keybind = "key", script = "script"}

      local function nested(itemType)
        if not nestedItems[itemType] then
          local groupName = "mudletSpecAncestorGroup" .. itemType
          local childName = "mudletSpecAncestorChild" .. itemType
          -- The profile these run in is saved on exit and reused by the next
          -- run, so a second run finds the first run's items still there. They
          -- cannot be deleted from Lua, and creating them again just stacks up
          -- another copy under the same name, so reuse what is already there.
          local id = findItems(childName, itemType)[1]
          if not id then
            assert.is_true(permGroup(groupName, groupType[itemType]), "could not create the " .. itemType .. " group")
            id = createChild[itemType](childName, groupName)
          end
          assert.is_true(type(id) == "number" and id > 0, "could not nest a " .. itemType .. " in " .. groupName)
          nestedItems[itemType] = {id = id, group = groupName}
        end
        return nestedItems[itemType].id, nestedItems[itemType].group
      end

      local function assertNamesTheGroup(list, groupName)
        assert.is_table(list)
        assert.equals(1, #list, "expected exactly the one group the item was created in")
        assert.equals(groupName, list[1].name)
        assert.equals("group", list[1].node)
        assert.is_number(list[1].id)
        assert.is_boolean(list[1].isActive)
      end

      it("raises a Lua error when called with no arguments", function()
        assertArgError(function() ancestors() end, "ancestors: bad argument #1 type")
      end)

      it("raises a Lua error when given no item type", function()
        assertArgError(function() ancestors(1) end, "ancestors: bad argument #2 type")
      end)

      it("returns nil+msg for a negative item ID", function()
        local ok, err = ancestors(-1, "alias")
        assert.is_nil(ok)
        assert.is_true(contains(err, "does not seem to be parseable as a positive integer"), tostring(err))
      end)

      it("returns nil+msg for an item that does not exist", function()
        local ok, err = ancestors(9999999, "trigger")
        assert.is_nil(ok)
        assert.is_true(contains(err, "does not exist"), tostring(err))
      end)

      it("returns nil+msg for an item type it does not know", function()
        local ok, err = ancestors(1, "sandwich")
        assert.is_nil(ok)
        assert.are.equal('item type must be "alias", "button", "script", "keybind", "timer" or "trigger", got "sandwich"', err)
      end)

      it("returns an empty list for a temporary item, which has no ancestors", function()
        local triggerId = tempTrigger("mudletSpecAncestorsTrigger", function() end)
        local timerId = tempTimer(60, function() end)
        finally(function()
          killTrigger(tostring(triggerId))
          killTimer(timerId)
        end)

        assert.same({}, ancestors(triggerId, "trigger"))
        assert.same({}, ancestors(timerId, "timer"))
      end)

      it("names every group between a nested trigger and the top, innermost first", function()
        -- the run-tests package (the one running these specs) is the only
        -- hierarchy a spec can count on being there
        local nestedTriggers = findItems("Trigger", "trigger")
        assert.equals(1, #nestedTriggers, "expected exactly the run-tests package's nested 'Trigger'")
        local list = ancestors(nestedTriggers[1], "trigger")

        assert.is_true(#list >= 3, "expected at least the three groups the trigger is nested in, got " .. #list)
        assert.equals("Not Filter", list[1].name)
        assert.equals("Filter", list[2].name)
        assert.equals("Test selectCaptureGroup with nested hierarchy", list[3].name)
        for index, ancestor in ipairs(list) do
          assert.is_number(ancestor.id)
          assert.is_true(ancestor.node == "group" or ancestor.node == "package",
            "ancestor " .. index .. " of a trigger should be a group or a package, got " .. tostring(ancestor.node))
        end
      end)

      it("reports each ancestor's own active state, not the item's", function()
        local nestedTriggers = findItems("Trigger", "trigger")
        assert.equals(1, #nestedTriggers, "expected exactly the run-tests package's nested 'Trigger'")
        local childId = nestedTriggers[1]
        finally(function() enableTrigger("Not Filter") end)

        assert.is_true(ancestors(childId, "trigger")[1].isActive)

        assert.is_true(disableTrigger("Not Filter"))
        local list = ancestors(childId, "trigger")
        assert.is_false(list[1].isActive, "the disabled group still reported itself as active")
        assert.is_true(list[2].isActive, "disabling one group should not touch the group above it")
      end)

      it("names the group a permanent timer sits in", function()
        local id, groupName = nested("timer")
        assertNamesTheGroup(ancestors(id, "timer"), groupName)
      end)

      it("names the group a permanent alias sits in", function()
        local id, groupName = nested("alias")
        assertNamesTheGroup(ancestors(id, "alias"), groupName)
      end)

      it("names the group a permanent keybind sits in", function()
        local id, groupName = nested("keybind")
        assertNamesTheGroup(ancestors(id, "keybind"), groupName)
      end)

      it("names the group a permanent script sits in", function()
        local id, groupName = nested("script")
        assertNamesTheGroup(ancestors(id, "script"), groupName)
      end)

      it("names the toolbar a button sits on", function()
        local toolbar = "mudletSpecAncestorToolbar"
        -- Lua cannot delete a toolbar again, and one left docked keeps its
        -- share of the main window's height for the rest of the run - which is
        -- enough to stop the window resize specs elsewhere from having room to
        -- measure. Hiding it hands that height back.
        finally(function() hideToolBar(toolbar) end)
        if exists(toolbar, "button") == 0 then
          assert.is_true(tempButtonToolbar(toolbar, 0, 0) > 0)
        end
        -- the toolbar and its button are saved with the profile, so a reused
        -- profile already has both and tempButton() refuses the duplicate name
        local buttonId = findItems("mudletSpecAncestorButton", "button")[1]
            or tempButton(toolbar, "mudletSpecAncestorButton", 0)
        assert.is_true(type(buttonId) == "number" and buttonId > 0, "could not put a button on " .. toolbar)

        assertNamesTheGroup(ancestors(buttonId, "button"), toolbar)
      end)

      -- A timer whose parent is another timer rather than a group is an offset
      -- timer: it runs relative to its parent, and the parent is an item in
      -- its own right, which is what the node says
      it("calls an offset timer's parent an item, not a group", function()
        local parentName = "mudletSpecAncestorOffsetParent"
        local childName = "mudletSpecAncestorOffsetChild"
        local childId = findItems(childName, "timer")[1]
        if not childId then
          assert.is_number(permTimer(parentName, "", 60, [[ ]]))
          childId = permTimer(childName, parentName, 30, [[ ]])
        end
        assert.is_true(type(childId) == "number" and childId > 0, "could not make an offset timer under " .. parentName)

        -- a permanent timer is made switched off, and is left that way
        finally(function() disableTimer(parentName) end)
        assert.is_true(disableTimer(parentName))

        local list = ancestors(childId, "timer")
        assert.is_table(list)
        assert.equals(1, #list)
        assert.equals(parentName, list[1].name)
        assert.equals("item", list[1].node)
        assert.is_false(list[1].isActive)
        assert.is_false(isAncestorsActive(childId, "timer"))

        assert.is_true(enableTimer(parentName))
        assert.is_true(ancestors(childId, "timer")[1].isActive)
        assert.is_true(isAncestorsActive(childId, "timer"))
      end)

      it("returns nil+msg for an item of any other type that does not exist", function()
        for _, itemType in ipairs({"timer", "alias", "keybind", "script", "button"}) do
          local ok, err = ancestors(9999999, itemType)
          assert.is_nil(ok)
          assert.is_true(contains(err, itemType .. " item ID 9999999 does not exist"), tostring(err))
        end
      end)

      it("is case insensitive about the item type", function()
        local id, groupName = nested("timer")
        -- the group is named again here rather than only comparing the two
        -- calls: two empty lists match each other just as well
        assertNamesTheGroup(ancestors(id, "TIMER"), groupName)
        assert.same(ancestors(id, "timer"), ancestors(id, "TIMER"))
      end)
    end)

    describe("Tests the functionality of getProfiles", function()
      it("lists this profile as loaded, with what it was set up with", function()
        local profiles = getProfiles()
        assert.is_table(profiles)

        local own = profiles[getProfileName()]
        assert.is_table(own, "the running profile is not in the list")
        assert.is_true(own.loaded)
        assert.is_boolean(own.connected)
        assert.equals(getProfileInformation(), own.description)
        if own.host then
          assert.is_string(own.host)
          assert.is_string(own.port)
        end

        assert.is_nil(profiles["mudlet-spec-never-a-profile"])
      end)

      it("lists a profile that is not loaded", function()
        local profilesDirectory = getMudletHomeDir():match("^(.*)[/\\]")
        assert.is_string(profilesDirectory, "could not work out the profiles folder from " .. getMudletHomeDir())
        local unloaded = profilesDirectory .. "/mudlet-spec-unloaded"
        -- a folder left behind would be listed as a profile by every later run,
        -- and by the connection dialog
        finally(function() assert.is_true(lfs.rmdir(unloaded), "could not remove " .. unloaded) end)
        assert.is_true(lfs.mkdir(unloaded))

        local entry = getProfiles()["mudlet-spec-unloaded"]
        assert.is_table(entry, "a profile folder that is not open was not listed")
        assert.is_false(entry.loaded)
        -- only a loaded profile has a connection to report on
        assert.is_nil(entry.connected)
        assert.equals("", entry.description)
      end)
    end)

    describe("Tests the argument handling of loadProfile", function()
      it("treats a nil offline mode as not given", function()
        local ok, result, message = pcall(loadProfile, "mudlet-spec-never-a-profile", nil)
        assert.is_true(ok, tostring(result))
        assert.is_nil(result)
        assert.equals("loadProfile: profile 'mudlet-spec-never-a-profile' does not exist", message)

        ok, result, message = pcall(loadProfile, getProfileName(), nil)
        assert.is_true(ok, tostring(result))
        assert.is_nil(result)
        assert.equals(string.format("loadProfile: profile '%s' is already loaded", getProfileName()), message)
      end)

      it("still refuses an offline mode that is not a boolean", function()
        assert.has_error(function() loadProfile("mudlet-spec-never-a-profile", "yes") end)
      end)
    end)

    -- closeProfile() and resetProfile() only queue the lua_close() of the
    -- caller's state, and a call after them that spins the event loop must not
    -- let it happen underneath: the close or reset waits for the script to
    -- finish. The self-test profile cannot close or reset itself, so the code
    -- runs from a second profile's own timer.
    describe("Tests a profile torn down while its script spins the event loop", function()
      local profilesDirectory = getMudletHomeDir():match("^(.*)[/\\]")
      local closing = "mudlet-spec-torn-down"
      local target = "mudlet-spec-load-target"
      local secondTarget = "mudlet-spec-second-load-target"
      local ownedProfiles = {closing, target, secondTarget}

      -- closing a profile saves the shared window layout beside the profiles
      -- directory, which the next Mudlet start reads, so put it back afterwards
      local configurationDirectory = profilesDirectory:match("^(.*)[/\\]")
      local layoutFiles = {
        configurationDirectory .. "/windowLayout.dat",
        configurationDirectory .. "/windowLayoutGeometry.dat",
      }
      local layoutBefore = {}

      setup(function()
        for _, path in ipairs(layoutFiles) do
          local handle = io.open(path, "rb")
          if handle then
            layoutBefore[path] = handle:read("*a")
            handle:close()
          end
        end
      end)

      teardown(function()
        for _, path in ipairs(layoutFiles) do
          if layoutBefore[path] then
            local handle = assert(io.open(path, "wb"))
            handle:write(layoutBefore[path])
            handle:close()
          else
            os.remove(path)
          end
        end
      end)

      local function removeTree(path)
        if lfs.symlinkattributes(path, "mode") ~= "directory" then
          os.remove(path)
          return
        end
        for entry in lfs.dir(path) do
          if entry ~= "." and entry ~= ".." then
            removeTree(path .. "/" .. entry)
          end
        end
        lfs.rmdir(path)
      end

      -- Only folders carrying this file were made by these specs, so a real
      -- profile that happens to share a name is never deleted
      local ownerMarker = "mudlet-spec-torn-down-owned"

      local function ownedByUs(name)
        return io.exists(profilesDirectory .. "/" .. name .. "/" .. ownerMarker)
      end

      local function removeOwnedProfile(name)
        if ownedByUs(name) then
          removeTree(profilesDirectory .. "/" .. name)
        end
      end

      local function createOwnedProfile(name)
        assert.is_true(lfs.mkdir(profilesDirectory .. "/" .. name))
        io.open(profilesDirectory .. "/" .. name .. "/" .. ownerMarker, "w"):close()
      end

      local function loaded(name)
        local entry = getProfiles()[name]
        return entry ~= nil and entry.loaded
      end

      local function waitUntil(condition)
        for _ = 1, 200 do
          if condition() then
            return true
          end
          pumpEvents(50)
        end
        return condition()
      end

      -- Loads a profile whose script runs code once, from a timer; the code
      -- answers through report(), which raises mudletSpecTornDownResult. The
      -- marker file turns a reset's re-run of the script into rerunCode and the
      -- global event mudletSpecTornDownRerun instead of starting it all over again.
      -- variablePackage is the profile's saved variables, as a save writes them.
      local function runInProfileBeingTornDown(code, rerunCode, variablePackage)
        for _, name in ipairs(ownedProfiles) do
          local path = profilesDirectory .. "/" .. name
          assert.is_true(lfs.attributes(path) == nil or ownedByUs(name),
            "refusing to touch " .. path .. ", which these specs did not create")
        end
        local run = {}
        local handlers = {
          registerAnonymousEventHandler("mudletSpecTornDownResult", function(_, ...)
            run.result = {...}
          end),
          registerAnonymousEventHandler("mudletSpecTornDownRerun", function()
            run.reset = true
          end),
        }
        finally(function()
          for _, handler in ipairs(handlers) do
            killAnonymousEventHandler(handler)
          end
          for _, name in ipairs(ownedProfiles) do
            if loaded(name) then
              closeProfile(name)
            end
          end
          waitUntil(function() return not loaded(closing) and not loaded(target) and not loaded(secondTarget) end)
          for _, name in ipairs(ownedProfiles) do
            removeOwnedProfile(name)
          end
        end)

        local script = string.format([[
local function report(...) raiseGlobalEvent("mudletSpecTornDownResult", ...) end
local marker = getMudletHomeDir() .. "/mudlet-spec-ran"
if io.exists(marker) then
  %s
  raiseGlobalEvent("mudletSpecTornDownRerun")
else
  io.open(marker, "w"):close()
  tempTimer(0, function()
    %s
  end)
end]], rerunCode or "", code)
        script = script:gsub("&", "&amp;"):gsub("<", "&lt;"):gsub(">", "&gt;")

        -- left behind by a run that crashed or was killed
        for _, name in ipairs(ownedProfiles) do
          removeOwnedProfile(name)
          createOwnedProfile(name)
        end
        assert.is_true(lfs.mkdir(profilesDirectory .. "/" .. closing .. "/current"))
        local file = assert(io.open(profilesDirectory .. "/" .. closing .. "/current/2020-01-01#00-00-00.xml", "w"))
        file:write(table.concat({
          '<?xml version="1.0" encoding="UTF-8"?>',
          '<!DOCTYPE MudletPackage>',
          '<MudletPackage version="1.001">',
          '<HostPackage><Host mFORCE_SAVE_ON_EXIT="yes"></Host></HostPackage>',
          '<ScriptPackage>',
          '<Script isActive="yes" isFolder="no"><name>mudletSpecTornDown</name><packageName></packageName>',
          '<script>' .. script .. '</script><eventHandlerList/></Script>',
          '</ScriptPackage>',
          variablePackage or '',
          '</MudletPackage>',
        }, "\n"))
        file:close()

        assert.is_true(loadProfile(closing, true))
        assert.is_true(waitUntil(function() return run.result ~= nil end), "the profile being torn down never answered")
        return run
      end

      local function needsTestMode()
        if not testMode then
          pending("waiting for the other profile needs pumpEvents()")
          return true
        end
        return false
      end

      it("loads another profile after closeProfile(), then closes", function()
        if needsTestMode() then
          return
        end
        local run = runInProfileBeingTornDown(
          string.format('closeProfile() report(tostring(loadProfile(%q, true)))', target))
        assert.equals("true", run.result[1])
        assert.is_true(waitUntil(function() return not loaded(closing) end), "the profile did not close")
        assert.is_true(loaded(target))
      end)

      it("loads two profiles after closing one that has a miniconsole", function()
        if needsTestMode() then
          return
        end
        local run = runInProfileBeingTornDown(string.format([[
createMiniConsole("mudletSpecDying", 0, 0, 200, 100)
closeProfile()
report(tostring(loadProfile(%q, true)), tostring(loadProfile(%q, true)))]], target, secondTarget))
        assert.equals("true", run.result[1])
        assert.equals("true", run.result[2])
        assert.is_true(waitUntil(function() return not loaded(closing) end), "the profile did not close")
      end)

      it("loads another profile after resetProfile(), then resets", function()
        if needsTestMode() then
          return
        end
        local run = runInProfileBeingTornDown(
          string.format('resetProfile() report(tostring(loadProfile(%q, true)))', target))
        assert.equals("true", run.result[1])
        assert.is_true(waitUntil(function() return run.reset end), "the profile was not reset")
        assert.is_true(loaded(target))
      end)

      -- lua_close() runs __gc finalisers; a timer one of them makes outlives that state
      it("never runs another function for a timer made while its state closed", function()
        if needsTestMode() then
          return
        end
        local wrong = {}
        local handler = registerAnonymousEventHandler("mudletSpecTornDownWrong", function(_, which)
          wrong[#wrong + 1] = which
        end)
        finally(function() killAnonymousEventHandler(handler) end)
        local run = runInProfileBeingTornDown([[
local keep = newproxy(true)
getmetatable(keep).__gc = function() tempTimer(0.2, function() end) end
mudletSpecKeep = keep
resetProfile()
report("reset")]], [[
for i = 1, 2000 do
  tempTimer(60, function() raiseGlobalEvent("mudletSpecTornDownWrong", i) end)
end]])
        assert.equals("reset", run.result[1])
        assert.is_true(waitUntil(function() return run.reset end), "the profile was not reset")
        pumpEvents(600)
        assert.are.same({}, wrong, "functions made after the reset ran early")
      end)

      it("closes another profile after closeProfile(), then closes", function()
        if needsTestMode() then
          return
        end
        local run = runInProfileBeingTornDown(
          string.format('loadProfile(%q, true) closeProfile() report(tostring(closeProfile(%q)))', target, target))
        assert.equals("true", run.result[1])
        assert.is_true(waitUntil(function() return not loaded(closing) and not loaded(target) end), "the profiles did not close")
      end)

      it("does not reuse an http request id after resetProfile()", function()
        if needsTestMode() then
          return
        end
        local idAfterReset
        local handler = registerAnonymousEventHandler("mudletSpecHttpIdAfterReset", function(_, id)
          idAfterReset = id
        end)
        finally(function() killAnonymousEventHandler(handler) end)
        local run = runInProfileBeingTornDown([[
local _, _, id = getHTTP("http://127.0.0.1:1/")
resetProfile()
report(id)]], [[
local _, _, id = getHTTP("http://127.0.0.1:1/")
raiseGlobalEvent("mudletSpecHttpIdAfterReset", id)]])
        assert.is_number(run.result[1])
        assert.is_true(waitUntil(function() return idAfterReset end), "the profile was not reset")
        assert.is_true(idAfterReset > run.result[1])
      end)

      it("puts back the usual escape sequences on resetProfile()", function()
        if needsTestMode() then
          return
        end
        local shown
        local handler = registerAnonymousEventHandler("mudletSpecEscapesAfterReset", function(_, text)
          shown = text
        end)
        finally(function() killAnonymousEventHandler(handler) end)
        runInProfileBeingTornDown([[
setCustomEscapeDelimiters("\27<", "\27>", "\27|")
resetProfile()
report("reset")]], [[
feedTelnet("before \27<swallowed\r\n")
feedTelnet("mudletSpecAfterEscape\r\n")
raiseGlobalEvent("mudletSpecEscapesAfterReset", table.concat(getLines(0, getLineCount() + 1), "\n"))]])
        assert.is_true(waitUntil(function() return shown end), "the profile was not reset")
        assert.is_truthy(shown:find("mudletSpecAfterEscape", 1, true), "text after an escape the old script had claimed was swallowed: " .. shown)
      end)

      it("keeps the saved variables through resetProfile(), with the values they had", function()
        if needsTestMode() then
          return
        end
        local afterReset = {}
        local handler = registerAnonymousEventHandler("mudletSpecSavedAfterReset", function(_, which, saved, member, added, notSaved)
          afterReset[which] = {saved, member, added, notSaved}
        end)
        finally(function() killAnonymousEventHandler(handler) end)
        -- The first re-run saves and resets again: a member a script added to a saved
        -- table has to stay saved after the reset that kept it, as after a reload
        local run = runInProfileBeingTornDown([[
mudletSpecSaved = mudletSpecSaved + 1
mudletSpecSavedTable.member = "changed"
mudletSpecSavedTable.added = true
mudletSpecNotSaved = "gone"
resetProfile()
report("reset")]], [[
local again = getMudletHomeDir() .. "/mudlet-spec-reset-again"
raiseGlobalEvent("mudletSpecSavedAfterReset", io.exists(again) and "second" or "first", tostring(mudletSpecSaved),
  tostring(mudletSpecSavedTable and mudletSpecSavedTable.member), tostring(mudletSpecSavedTable and mudletSpecSavedTable.added),
  tostring(mudletSpecNotSaved))
if not io.exists(again) then
  io.open(again, "w"):close()
  tempTimer(0, function()
    saveProfile(getMudletHomeDir(), "mudlet-spec-after-reset")
    resetProfile()
  end)
end]], table.concat({
          '<VariablePackage>',
          '<Variable><name>mudletSpecSaved</name><keyType>4</keyType><value>41</value><valueType>3</valueType></Variable>',
          '<VariableGroup><name>mudletSpecSavedTable</name><keyType>4</keyType><value></value><valueType>5</valueType>',
          '<Variable><name>member</name><keyType>4</keyType><value>original</value><valueType>4</valueType></Variable>',
          '</VariableGroup>',
          '</VariablePackage>',
        }, "\n"))
        assert.equals("reset", run.result[1])
        assert.is_true(waitUntil(function() return afterReset.second end), "the profile was not reset twice")
        assert.are.same({"42", "changed", "true", "nil"}, afterReset.first)
        assert.are.same({"42", "changed", "true", "nil"}, afterReset.second)
        local saved
        assert.is_true(waitUntil(function()
          local file = io.open(profilesDirectory .. "/" .. closing .. "/mudlet-spec-after-reset.xml")
          saved = file and file:read("*a")
          if file then
            file:close()
          end
          return saved and saved:find("</MudletPackage>", 1, true)
        end), "the profile was not saved after the reset")
        assert.truthy(saved:find("<name>added</name>", 1, true), "the save after the reset left out a member added to a saved table")
      end)

      it("keeps saved lists and nested tables through resetProfile()", function()
        if needsTestMode() then
          return
        end
        local afterReset
        local handler = registerAnonymousEventHandler("mudletSpecShapesAfterReset", function(_, length, first, second, nested, added)
          afterReset = {length, first, second, nested, added}
        end)
        finally(function() killAnonymousEventHandler(handler) end)
        local run = runInProfileBeingTornDown([[
mudletSpecList[2] = "goblin"
mudletSpecNested.colours.fg = "red"
mudletSpecNested.added = {inner = {leaf = "deep"}}
resetProfile()
report("reset")]], [[
local list, nested = mudletSpecList or {}, mudletSpecNested or {}
raiseGlobalEvent("mudletSpecShapesAfterReset", #list, tostring(list[1]), tostring(list[2]),
  tostring(nested.colours and nested.colours.fg), tostring(nested.added and nested.added.inner and nested.added.inner.leaf))]], table.concat({
          '<VariablePackage>',
          '<VariableGroup><name>mudletSpecList</name><keyType>4</keyType><value></value><valueType>5</valueType>',
          '<Variable><name>1</name><keyType>3</keyType><value>orc</value><valueType>4</valueType></Variable>',
          '</VariableGroup>',
          '<VariableGroup><name>mudletSpecNested</name><keyType>4</keyType><value></value><valueType>5</valueType>',
          '<VariableGroup><name>colours</name><keyType>4</keyType><value></value><valueType>5</valueType>',
          '<Variable><name>fg</name><keyType>4</keyType><value>blue</value><valueType>4</valueType></Variable>',
          '</VariableGroup>',
          '</VariableGroup>',
          '</VariablePackage>',
        }, "\n"))
        assert.equals("reset", run.result[1])
        assert.is_true(waitUntil(function() return afterReset end), "the profile was not reset")
        assert.are.same({2, "orc", "goblin", "red", "deep"}, afterReset)
      end)

      -- A reset keeps what a save and reload would, so it leaves out what a save leaves out
      it("keeps a left-out member and a saved table holding a function out through resetProfile()", function()
        if needsTestMode() then
          return
        end
        local afterReset
        local handler = registerAnonymousEventHandler("mudletSpecLeftOutAfterReset", function(_, kept, skip, fenced)
          afterReset = {kept, skip, fenced}
        end)
        finally(function() killAnonymousEventHandler(handler) end)
        local run = runInProfileBeingTornDown([[
mudletSpecWithSkip.kept = "changed"
mudletSpecWithSkip.skip = "x"
mudletSpecFenced.cmd = "look"
mudletSpecFenced.fn = function() end
resetProfile()
report("reset")]], [[
local withSkip = mudletSpecWithSkip or {}
raiseGlobalEvent("mudletSpecLeftOutAfterReset", tostring(withSkip.kept), tostring(withSkip.skip),
  mudletSpecFenced and tostring(next(mudletSpecFenced)) or "no table")]], table.concat({
          '<VariablePackage>',
          '<VariableGroup><name>mudletSpecWithSkip</name><keyType>4</keyType><value></value><valueType>5</valueType>',
          '<Variable><name>kept</name><keyType>4</keyType><value>original</value><valueType>4</valueType></Variable>',
          '</VariableGroup>',
          '<VariableGroup><name>mudletSpecFenced</name><keyType>4</keyType><value></value><valueType>5</valueType>',
          '</VariableGroup>',
          '<LeftOutVariables><name>mudletSpecWithSkip.skip</name></LeftOutVariables>',
          '</VariablePackage>',
        }, "\n"))
        assert.equals("reset", run.result[1])
        assert.is_true(waitUntil(function() return afterReset end), "the profile was not reset")
        assert.are.same({"changed", "nil", "nil"}, afterReset)
      end)

      it("closes after resetProfile() then closeProfile()", function()
        if needsTestMode() then
          return
        end
        local run = runInProfileBeingTornDown('resetProfile() report(tostring(closeProfile()))')
        assert.equals("true", run.result[1])
        assert.is_true(waitUntil(function() return not loaded(closing) end), "the profile did not close")
      end)

      it("reconnects after resetProfile(), then resets", function()
        if needsTestMode() then
          return
        end
        local telnetDir = os.getenv("MUDLET_TEST_TELNET_DIR")
        local portFile = telnetDir and io.open(telnetDir .. "/port", "r")
        if not portFile then
          local reason = "needs the telnet fixture (CI/telnet-fixture-server.py with MUDLET_TEST_TELNET_DIR set)"
          if os.getenv("MUDLET_TEST_REQUIRE_TELNET_FIXTURE") then
            assert.is_true(false, "MUDLET_TEST_REQUIRE_TELNET_FIXTURE is set but there is no fixture port file in " .. tostring(telnetDir))
          end
          pending(reason)
          return
        end
        local port = tonumber(portFile:read("*a"):match("%d+"))
        portFile:close()
        -- reconnect() only spins the event loop when there is a connection to drop
        local run = runInProfileBeingTornDown(string.format([[
connectToServer("127.0.0.1", %d)
local attempts = 0
local function resetOnceConnected()
  attempts = attempts + 1
  local _, _, connected = getConnectionInfo()
  if not connected and attempts < 100 then
    tempTimer(0.05, resetOnceConnected)
    return
  end
  resetProfile()
  reconnect()
  report(tostring(connected))
end
tempTimer(0.05, resetOnceConnected)]], port))
        assert.equals("true", run.result[1], "the profile never connected, so reconnect() had nothing to drop")
        assert.is_true(waitUntil(function() return run.reset end), "the profile was not reset")
      end)
    end)

    describe("Tests the functionality of getProfileStats", function()
      it("reports a count for every kind of item", function()
        local stats = getProfileStats()
        assert.is_table(stats)
        for _, kind in ipairs({"triggers", "aliases", "timers", "keys", "scripts"}) do
          assert.is_number(stats[kind].total, kind .. " has no total")
          assert.is_number(stats[kind].temp, kind .. " has no temp count")
          assert.is_number(stats[kind].active, kind .. " has no active count")
        end
        assert.is_number(stats.triggers.patterns.total)
        assert.is_number(stats.triggers.patterns.active)
        assert.is_number(stats.gifs.total)
      end)

      it("counts a temporary item that has just been created", function()
        local before = getProfileStats()
        local timerId = tempTimer(60, function() end)
        local triggerId = tempTrigger("mudletSpecStatsTrigger", function() end)
        finally(function()
          killTimer(timerId)
          killTrigger(triggerId)
        end)

        local after = getProfileStats()
        assert.equals(before.timers.total + 1, after.timers.total)
        assert.equals(before.timers.temp + 1, after.timers.temp)
        assert.equals(before.triggers.total + 1, after.triggers.total)
        assert.equals(before.triggers.temp + 1, after.triggers.temp)
      end)
    end)

    describe("Tests the profile icon functions", function()
      local iconSource = getMudletHomeDir() .. "/mudlet-spec-icon.png"
      local profileIcon = getMudletHomeDir() .. "/profileicon"

      -- The icon a player chose is theirs, and the profile outlives the run, so
      -- the specs below take a copy of it, work from a profile with no icon, and
      -- put the copy back.
      local function withNoProfileIcon()
        local original = readFile(profileIcon)
        finally(function()
          os.remove(iconSource)
          resetProfileIcon()
          if original then
            writeFile(profileIcon, original)
          end
        end)
        if original then
          assert.is_true(resetProfileIcon())
        end
        assert.is_false(fileExists(profileIcon), "the profile still has an icon")
      end

      describe("Tests the functionality of setProfileIcon", function()
        it("raises a Lua error when called with no arguments", function()
          assertArgError(function() setProfileIcon() end, "setProfileIcon: bad argument #1 type")
        end)

        it("returns nil+msg for a blank path", function()
          local ok, err = setProfileIcon("")
          assert.is_nil(ok)
          assert.equals("a blank string is not a valid icon file path", err)
        end)

        it("returns nil+msg for a file that is not there", function()
          local ok, err = setProfileIcon(getMudletHomeDir() .. "/mudlet-spec-no-such-icon.png")
          assert.is_nil(ok)
          assert.is_true(contains(err, "doesn't exist"), tostring(err))
        end)

        it("copies the icon into the profile", function()
          withNoProfileIcon()
          writeFile(iconSource, "mudlet-spec-icon-bytes")

          assert.is_true(setProfileIcon(iconSource))

          assert.is_true(fileExists(profileIcon), "no icon was copied into the profile")
          assert.equals("mudlet-spec-icon-bytes", readFile(profileIcon))
        end)
      end)

      describe("Tests the functionality of resetProfileIcon", function()
        it("takes the icon back out of the profile", function()
          withNoProfileIcon()
          writeFile(iconSource, "mudlet-spec-icon-bytes")
          assert.is_true(setProfileIcon(iconSource))
          assert.is_true(fileExists(profileIcon))

          assert.is_true(resetProfileIcon())

          assert.is_false(fileExists(profileIcon), "the icon was left in the profile")
        end)

        it("is happy to be asked when there is no icon to remove", function()
          withNoProfileIcon()

          assert.is_true(resetProfileIcon())

          assert.is_false(fileExists(profileIcon))
        end)
      end)
    end)

    describe("Tests the functionality of raiseGlobalEvent", function()
      it("raises a Lua error when called with no arguments", function()
        assertArgError(function() raiseGlobalEvent() end, "raiseGlobalEvent: missing argument #1")
      end)

      it("raises a Lua error for a first argument it cannot carry", function()
        assertArgError(function() raiseGlobalEvent({}) end, "raiseGlobalEvent: bad argument #1 type")
      end)

      it("raises a Lua error for a later argument it cannot carry", function()
        -- the arguments are all vetted before the TEvent is built, so this raise
        -- has nothing to strand; the leak-checking CI job is what would notice
        -- if that changed
        assertArgError(function() raiseGlobalEvent("mudletSpecGlobalEvent", {}) end, "raiseGlobalEvent: bad argument #2 type")
      end)

      it("does not deliver the event back to the profile that sent it", function()
        -- Only the half that one profile can see: that the sender is left out.
        -- Whether the other profiles receive it needs a second profile, so it
        -- belongs to the functional tests rather than here.
        local received = 0
        local handler = registerAnonymousEventHandler("mudletSpecGlobalEvent", function() received = received + 1 end)
        finally(function() killAnonymousEventHandler(handler) end)

        assert.is_true(raiseGlobalEvent("mudletSpecGlobalEvent", 1, "two", true, nil))

        if testMode then
          pumpEvents(200)
        end
        assert.equals(0, received)
        -- raiseEvent() is what a profile uses to talk to itself, and it proves
        -- the handler the count above is being read from does work
        raiseEvent("mudletSpecGlobalEvent")
        assert.equals(1, received)
      end)
    end)

    describe("Tests the functionality of wait", function()
      it("raises a Lua error when called with no arguments", function()
        assertArgError(function() wait() end, "wait: wrong number of arguments")
      end)

      it("raises a Lua error when the delay is not a number", function()
        assertArgError(function() wait("soon") end, "wait: bad argument #1 type")
      end)

      it("returns nothing and blocks for at least as long as it was asked to", function()
        local before = getEpoch()

        -- Kept short: wait() blocks the whole thread
        assert.equals(0, select('#', wait(10)))

        -- wait() and getEpoch() use different clocks, so 10 ms can read as 9 ms, which
        -- floating-point subtraction can leave just under 0.009
        assert.is_true(getEpoch() - before >= 0.0085)
      end)
    end)

    describe("Tests the functions whose effect needs a desktop or a person", function()
      -- These reach a browser, the system tray, a modal dialog or the physical
      -- keyboard, so only the refusals can be driven from here: every spec below
      -- gets the call turned away before it can do anything. That the call is
      -- reached at all is the point - it proves the function is registered and
      -- validates what it was handed.

      describe("Tests the functionality of openWebPage", function()
        it("raises a Lua error, rather than opening anything, when given no URL", function()
          assertArgError(function() openWebPage() end, "openWebPage: bad argument #1 type")
        end)
      end)

      describe("Tests the functionality of showNotification", function()
        it("raises a Lua error when called with no arguments", function()
          assertArgError(function() showNotification() end, "showNotification: bad argument #1 type")
        end)

        it("raises a Lua error when the expiry time is not a number", function()
          assertArgError(function() showNotification("title", "message", "soon") end, "showNotification: bad argument #3 type")
        end)
      end)

      describe("Tests the functionality of invokeFileDialog", function()
        it("raises a Lua error, rather than opening a dialog, when not told what to ask for", function()
          assertArgError(function() invokeFileDialog() end, "invokeFileDialog: bad argument #1 type")
        end)

        it("raises a Lua error when given no title", function()
          assertArgError(function() invokeFileDialog(true) end, "invokeFileDialog: bad argument #2 type")
        end)
      end)

      describe("Tests the functionality of holdingModifiers", function()
        it("raises a Lua error when the modifier is not a number", function()
          -- what it answers depends on which keys are held down as the specs
          -- run, so only the refusal can be asserted on
          assertArgError(function() holdingModifiers("ctrl") end, "holdingModifiers: bad argument #1 type")
        end)
      end)

      describe("Tests the functionality of showHandlerError", function()
        it("raises a Lua error when called with no arguments", function()
          assertArgError(function() showHandlerError() end, "showHandlerError: bad argument #1 type")
        end)

        it("raises a Lua error when given no error message", function()
          -- where the message goes is the editor's error console and, only for a
          -- profile that opted into echoing Lua errors, the main console;
          -- neither can be turned on from Lua
          assertArgError(function() showHandlerError("mudletSpecEvent") end, "showHandlerError: bad argument #2 type")
        end)
      end)

      describe("Tests the functionality of clearCmdLineBlacklist", function()
        it("returns nil+msg for a command line that does not exist", function()
          local ok, err = clearCmdLineBlacklist("mudlet-spec-no-such-command-line")
          assert.is_nil(ok)
          assert.is_true(contains(err, "not found"), tostring(err))
        end)

        it("returns nothing for the main command line", function()
          -- what it cleared cannot be read back: there is no getter for a
          -- command line's blacklist
          assert.equals(0, select('#', clearCmdLineBlacklist()))
          assert.equals(0, select('#', clearCmdLineBlacklist("main")))
        end)

        it("still reads the command line name when something trails it", function()
          local ok, err = clearCmdLineBlacklist("mudlet-spec-no-such-command-line", "trailing")
          assert.is_nil(ok)
          assert.is_true(contains(err, "not found"), tostring(err))
        end)
      end)

      describe("Tests the functionality of showUnzipProgress", function()
        it("says it does nothing, having been removed", function()
          local ok, err = showUnzipProgress()
          assert.is_nil(ok)
          assert.equals("removed command, this function is now inactive and does nothing", err)
        end)
      end)
    end)

    describe("The Miscallaneous specs clean up after themselves", function()
      it("leaves no file or folder of its own behind", function()
        -- the specs above write into the profile, and one of them into the
        -- folder profiles live in, which no other spec file watches: anything
        -- left there would be listed as a profile from the next run onwards
        for entry in lfs.dir(getMudletHomeDir()) do
          assert.is_nil(entry:find("mudlet%-spec%-"), "left " .. entry .. " in the profile")
        end
        local profilesDirectory = getMudletHomeDir():match("^(.*)[/\\]")
        for entry in lfs.dir(profilesDirectory) do
          assert.is_nil(entry:find("mudlet%-spec%-"), "left " .. entry .. " among the profiles")
        end
      end)
    end)

  end)

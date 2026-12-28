-- The C++ TCommandLine widget, reached through the command line Lua API. The
-- Geyser wrapper around a sub command line is covered in
-- GeyserCommandLine_spec.lua.

-- Hidden input cannot be asked for from Lua: the game server takes the ECHO
-- option, so the real telnet parser is what has to be fed to reach it. It can be
-- turned off, by the profile's "Show passwords as you type them" preference,
-- which the self-test profile leaves alone.
local echoActive = false
local function serverEcho(takesEcho)
  local ok, msg = feedTelnet(takesEcho and "<T_IAC><T_WILL><O_ECHO>" or "<T_IAC><T_WONT><O_ECHO>")
  assert.is_true(ok, "start the suite with --offline, see the tests README - feedTelnet said: " .. tostring(msg))
  echoActive = takesEcho
end

-- getCmdLine reads the command line and never the hidden-input box over it
describe("Tests the functionality of the main command line while the server asks for hidden input", function()
  -- cTelnet stops answering ECHO once five negotiations arrive with less than
  -- five seconds between consecutive ones, and it restarts that window on every
  -- one, so spacing prompts out does not help. A prompt costs two negotiations,
  -- so the tests below use four of the five: a third prompt needs a five second
  -- wait in front of it, or the hidden input it asks for never happens.
  -- https://github.com/Mudlet/Mudlet/issues/10367
  after_each(function()
    -- the ECHO state is process wide, so a prompt left open by a failed
    -- assertion would follow every later spec file
    if echoActive then
      serverEcho(false)
    end
    clearCmdLine("main")
  end)

  it("keeps a left-over command in the command line while the game asks for hidden input", function()
    -- what the profile does at a password prompt when auto-clear is off: the
    -- command that was just sent is still there, selected
    printCmdLine("main", "specCommandUnderPassword")
    selectCmdLineText("main")
    assert.are.equal("specCommandUnderPassword", getCmdLine("main"))

    -- a sub command line is not the main one, so the same prompt doubles as
    -- its control
    createCommandLine("specPasswordSubCmdLine", 0, 0, 200, 30)
    finally(function() deleteCommandLine("specPasswordSubCmdLine") end)
    printCmdLine("specPasswordSubCmdLine", "specSubCommandLineText")

    serverEcho(true)
    assert.are.equal("specCommandUnderPassword", getCmdLine("main"), "the prompt for hidden input touched the command that was left in the command line")
    assert.are.equal("specSubCommandLineText", getCmdLine("specPasswordSubCmdLine"),
                     "the prompt for hidden input emptied a sub command line, which it has no business touching")

    serverEcho(false)
    assert.are.equal("specCommandUnderPassword", getCmdLine("main"), "the command left in the command line did not survive the prompt ending")
  end)

  it("does not leave the password behind when the prompt ends", function()
    clearCmdLine("main")
    serverEcho(true)

    -- goes into the hidden-input box
    printCmdLine("main", "specSecretPassword")
    assert.are.equal("", getCmdLine("main"), "text written to the main command line during a prompt for hidden input was readable from the command line")

    serverEcho(false)
    assert.are.equal("", getCmdLine("main"), "the password was readable in the command line after the prompt ended")
  end)
end)

describe("Tests the functionality of the main command line writers with no prompt open", function()
  after_each(function()
    clearCmdLine("main")
  end)

  it("printCmdLine, appendCmdLine, selectCmdLineText and clearCmdLine reach the main command line", function()
    printCmdLine("main", "specWritten")
    assert.are.equal("specWritten", getCmdLine("main"))
    appendCmdLine("main", "Twice")
    assert.are.equal("specWrittenTwice", getCmdLine("main"))
    assert.is_true(selectCmdLineText("main"))
    clearCmdLine("main")
    assert.are.equal("", getCmdLine("main"))
  end)

  it("treats a lone argument as the text for the main command line", function()
    printCmdLine("specLoneArgument")
    assert.are.equal("specLoneArgument", getCmdLine())
    appendCmdLine("!")
    assert.are.equal("specLoneArgument!", getCmdLine())
  end)
end)

-- Neither the suggestion list nor the tab completion blacklist can be read back
-- from Lua, and only a Tab keypress consumes them, so what these pin is which
-- argument the command line name is taken from: one argument is the word for
-- the main command line, two make the first one a name.
describe("Tests the functionality of addCmdLineSuggestion, removeCmdLineSuggestion, addCmdLineBlacklist and removeCmdLineBlacklist", function()
  local missing = "mudlet-spec-no-such-command-line"
  local functions = {"addCmdLineSuggestion", "removeCmdLineSuggestion", "addCmdLineBlacklist", "removeCmdLineBlacklist"}

  teardown(function()
    clearCmdLineSuggestions("main")
    clearCmdLineBlacklist("main")
  end)

  for _, name in ipairs(functions) do
    it(name .. " takes a lone argument as the word for the main command line", function()
      assert.are.equal(0, select("#", _G[name](missing)))
    end)

    it(name .. " takes the first of two arguments as the command line name", function()
      local ok, err = _G[name](missing, "specWord")
      assert.is_nil(ok)
      assert.are.equal('command line "' .. missing .. '" not found', err)
    end)

    it(name .. " raises a Lua error when the command line name is not a string", function()
      local ok, err = pcall(_G[name], {}, "specWord")
      assert.is_false(ok)
      assert.is_truthy(tostring(err):find(name .. ": bad argument #1 type (command line name as string expected, got table)!", 1, true), tostring(err))
    end)
  end

  -- clearCmdLineSuggestions and clearCmdLineBlacklist read their arguments the
  -- other way round, so the lone-argument call that silently adds a word above
  -- is a named lookup here
  for _, name in ipairs({"clearCmdLineSuggestions", "clearCmdLineBlacklist"}) do
    it(name .. " takes a lone argument as the command line name, unlike its add and remove siblings", function()
      local ok, err = _G[name](missing)
      assert.is_nil(ok)
      assert.are.equal('command line "' .. missing .. '" not found', err)
    end)
  end
end)

-- Every one of these finds its command line by name: an empty name or "main"
-- is the main command line, and any other is one made by createCommandLine()
-- or a mini console's own. Every kind of window shares the one name space, so
-- a name that belongs to some other kind must not be taken for a command line.
describe("Tests that the command line functions find their command line by name", function()
  local suffix = ("-%d-%d"):format(os.time(), math.random(100000))
  local cmdLine = "specByNameCmdLine" .. suffix
  local unknown = "specByNameNoSuchLine" .. suffix
  local menuLabel = "specByNameMenuLabel" .. suffix

  -- an array rather than a keyed table so the specs are always generated in
  -- the same order
  local calls = {
    {"getCmdLine", function(n) return getCmdLine(n) end},
    {"printCmdLine", function(n) return printCmdLine(n, "text") end},
    {"appendCmdLine", function(n) return appendCmdLine(n, "text") end},
    {"clearCmdLine", function(n) return clearCmdLine(n) end},
    {"selectCmdLineText", function(n) return selectCmdLineText(n) end},
    {"addCmdLineSuggestion", function(n) return addCmdLineSuggestion(n, "word") end},
    {"removeCmdLineSuggestion", function(n) return removeCmdLineSuggestion(n, "word") end},
    {"clearCmdLineSuggestions", function(n) return clearCmdLineSuggestions(n) end},
    {"addCmdLineBlacklist", function(n) return addCmdLineBlacklist(n, "word") end},
    {"removeCmdLineBlacklist", function(n) return removeCmdLineBlacklist(n, "word") end},
    {"clearCmdLineBlacklist", function(n) return clearCmdLineBlacklist(n) end},
    {"addCommandLineMenuEvent", function(n) return addCommandLineMenuEvent(n, menuLabel, "event") end},
    {"removeCommandLineMenuEvent", function(n) return removeCommandLineMenuEvent(n, menuLabel) end},
    {"getSaveCommandHistory", function(n) return getSaveCommandHistory(n) end},
    {"setSaveCommandHistory", function(n) return setSaveCommandHistory(n, true) end},
    {"enableCommandLine", function(n) return enableCommandLine(n) end},
    {"disableCommandLine", function(n) return disableCommandLine(n) end},
  }

  -- these two take a console's name for the command line at its foot, so a
  -- mini console is not "some other kind of window" to them
  local takesAConsole = {enableCommandLine = true, disableCommandLine = true}

  local function assertRefusesAll(windowName, skip)
    for _, entry in ipairs(calls) do
      local functionName, call = entry[1], entry[2]
      if not (skip and skip[functionName]) then
        assert.are.equal(2, select("#", call(windowName)), functionName)
        local ok, err = call(windowName)
        assert.is_nil(ok, functionName)
        assert.are.equal(('command line "%s" not found'):format(windowName), err, functionName)
      end
    end
  end

  setup(function()
    createCommandLine(cmdLine, 10, 10, 150, 30)
  end)

  teardown(function()
    deleteCommandLine(cmdLine)
  end)

  after_each(function()
    clearCmdLine("main")
    removeCommandLineMenuEvent("main", menuLabel)
  end)

  it("refuses a name that is no window at all", function()
    assertRefusesAll(unknown)
  end)

  describe("with the name of another kind of window", function()
    local otherName = "specByNameOtherWindow" .. suffix

    after_each(function()
      deleteLabel(otherName)
      deleteScrollBox(otherName)
      deleteTextEdit(otherName)
      deleteMiniConsole(otherName)
    end)

    local kinds = {
      {"label", function() return createLabel(otherName, 0, 0, 50, 20, 1) end},
      {"scroll box", function() return createScrollBox(otherName, 0, 0, 50, 20) end},
      {"text edit", function() return createTextEdit("main", otherName, 0, 0, 50, 20) end},
    }

    for _, kind in ipairs(kinds) do
      it("refuses every command line function for a " .. kind[1], function()
        assert.is_true(kind[2]())
        assertRefusesAll(otherName)
      end)
    end

    it("refuses a mini console that has no command line of its own", function()
      createMiniConsole(otherName, 0, 0, 50, 20)
      assertRefusesAll(otherName, takesAConsole)
    end)

    it("reaches a mini console's own command line by the mini console's name", function()
      createMiniConsole(otherName, 0, 0, 200, 50)
      assert.is_true(enableCommandLine(otherName))
      printCmdLine(otherName, "in the mini console")
      appendCmdLine(otherName, "!")
      assert.are.equal("in the mini console!", getCmdLine(otherName))
      assert.are.equal("", getCmdLine("main"))
      assert.is_true(selectCmdLineText(otherName))
      clearCmdLine(otherName)
      assert.are.equal("", getCmdLine(otherName))
      assert.is_true(disableCommandLine(otherName))
    end)
  end)

  it("takes an empty name, like \"main\", for the main command line", function()
    printCmdLine("", "via the empty name")
    assert.are.equal("via the empty name", getCmdLine("main"))
    assert.are.equal("via the empty name", getCmdLine(""))
    appendCmdLine("", "!")
    assert.are.equal("via the empty name!", getCmdLine("main"))
    assert.is_true(selectCmdLineText(""))
    clearCmdLine("")
    assert.are.equal("", getCmdLine("main"))

    for _, name in ipairs({"addCmdLineSuggestion", "removeCmdLineSuggestion", "addCmdLineBlacklist", "removeCmdLineBlacklist"}) do
      assert.are.equal(0, select("#", _G[name]("", "specByNameWord")), name)
    end
    assert.are.equal(0, select("#", clearCmdLineSuggestions("")))
    assert.are.equal(0, select("#", clearCmdLineBlacklist("")))

    assert.is_true(addCommandLineMenuEvent("", menuLabel, "event"))
    assert.is_true(removeCommandLineMenuEvent("main", menuLabel))
    assert.is_true(addCommandLineMenuEvent("main", menuLabel, "event"))
    assert.is_true(removeCommandLineMenuEvent("", menuLabel))

    local original = getSaveCommandHistory()
    finally(function() setSaveCommandHistory("main", original) end)
    assert.is_true(setSaveCommandHistory("", false))
    assert.is_false((getSaveCommandHistory("main")))
    assert.is_true(setSaveCommandHistory("main", true))
    assert.is_true((getSaveCommandHistory("")))
  end)

  it("leaves the main command line alone when given another one's name", function()
    printCmdLine("main", "main text")
    printCmdLine(cmdLine, "named")
    assert.are.equal("named", getCmdLine(cmdLine))
    appendCmdLine(cmdLine, " text")
    assert.are.equal("named text", getCmdLine(cmdLine))
    clearCmdLine(cmdLine)
    assert.are.equal("", getCmdLine(cmdLine))
    assert.are.equal("main text", getCmdLine("main"))

    assert.is_true(addCommandLineMenuEvent(cmdLine, menuLabel, "event"))
    local ok, err = removeCommandLineMenuEvent("main", menuLabel)
    assert.is_nil(ok)
    assert.are.equal(("cannot remove '%s', menu item does not exist"):format(menuLabel), err)
    assert.is_true(removeCommandLineMenuEvent(cmdLine, menuLabel))
    ok, err = removeCommandLineMenuEvent(cmdLine, menuLabel)
    assert.is_nil(ok)
    assert.are.equal(("cannot remove '%s', menu item does not exist"):format(menuLabel), err)

    local mainSaves = getSaveCommandHistory("main")
    assert.is_true(setSaveCommandHistory(cmdLine, false))
    assert.is_false((getSaveCommandHistory(cmdLine)))
    assert.are.equal(mainSaves, (getSaveCommandHistory("main")))
    assert.is_true(setSaveCommandHistory(cmdLine, true))
    assert.is_true((getSaveCommandHistory(cmdLine)))
  end)

  -- the arguments are all checked before the command line is looked for, so a
  -- bad one is raised even for a command line that is not there
  local badArguments = {
    {"printCmdLine", function() return printCmdLine(unknown, {}) end},
    {"appendCmdLine", function() return appendCmdLine(unknown, {}) end},
    {"addCmdLineSuggestion", function() return addCmdLineSuggestion(unknown, {}) end},
    {"removeCmdLineSuggestion", function() return removeCmdLineSuggestion(unknown, {}) end},
    {"addCmdLineBlacklist", function() return addCmdLineBlacklist(unknown, {}) end},
    {"removeCmdLineBlacklist", function() return removeCmdLineBlacklist(unknown, {}) end},
    {"addCommandLineMenuEvent", function() return addCommandLineMenuEvent(unknown, {}, "event") end},
    {"addCommandLineMenuEvent", function() return addCommandLineMenuEvent(unknown, "label", {}) end, 3},
    {"removeCommandLineMenuEvent", function() return removeCommandLineMenuEvent(unknown, {}) end},
    {"setSaveCommandHistory", function() return setSaveCommandHistory(unknown, "yes") end},
  }
  for _, entry in ipairs(badArguments) do
    local functionName, call, position = entry[1], entry[2], entry[3] or 2
    it(("%s raises a bad argument #%d ahead of an unknown command line"):format(functionName, position), function()
      local ok, err = pcall(call)
      assert.is_false(ok)
      assert.is_truthy(tostring(err):find(("%s: bad argument #%d type"):format(functionName, position), 1, true), tostring(err))
    end)
  end

  it("reports history saving turned off for the profile ahead of an unknown command line", function()
    local savedLines = getConfig("commandLineHistorySaveSize")
    finally(function() setConfig("commandLineHistorySaveSize", savedLines) end)
    setConfig("commandLineHistorySaveSize", 0)

    local saving, message = getSaveCommandHistory(unknown)
    assert.is_false(saving)
    assert.are.equal("disabled by profile global preference", message)
    local ok, err = setSaveCommandHistory(unknown, true)
    assert.is_nil(ok)
    assert.are.equal("disabled by profile global preference", err)
  end)
end)

-- The hint a command line shows while it is empty. Nothing saves it with the
-- profile, so every test here puts the main command line's back.
describe("Tests the functionality of setCmdLinePlaceholder, resetCmdLinePlaceholder and getCmdLinePlaceholder", function()
  local suffix = ("-%d-%d"):format(os.time(), math.random(100000))
  local cmdLine = "specPlaceholderCmdLine" .. suffix
  local missing = "specPlaceholderNoSuchLine" .. suffix
  -- "" unless this is Mudlet's first launch, which has a hint of its own, so it
  -- is read before any test sets one rather than written down here
  local mainDefault

  setup(function()
    mainDefault = getCmdLinePlaceholder()
    createCommandLine(cmdLine, 10, 10, 150, 30)
  end)

  teardown(function()
    deleteCommandLine(cmdLine)
  end)

  after_each(function()
    resetCmdLinePlaceholder()
    resetCmdLinePlaceholder(cmdLine)
  end)

  it("sets the main command line's placeholder with no name, with \"main\" and with an empty name", function()
    assert.is_true(setCmdLinePlaceholder("specNoName"))
    assert.are.equal("specNoName", getCmdLinePlaceholder())
    assert.are.equal("specNoName", getCmdLinePlaceholder(nil))
    assert.are.equal("specNoName", getCmdLinePlaceholder("main"))
    assert.are.equal("specNoName", getCmdLinePlaceholder(""))

    assert.is_true(setCmdLinePlaceholder("main", "specMain"))
    assert.are.equal("specMain", getCmdLinePlaceholder())

    assert.is_true(setCmdLinePlaceholder("", "specEmptyName"))
    assert.are.equal("specEmptyName", getCmdLinePlaceholder("main"))
  end)

  it("takes an empty text, which shows no placeholder", function()
    assert.is_true(setCmdLinePlaceholder("main", "specSomething"))
    assert.is_true(setCmdLinePlaceholder("main", ""))
    assert.are.equal("", getCmdLinePlaceholder())
  end)

  it("takes a number as its text, as the other command line setters do", function()
    assert.is_true(setCmdLinePlaceholder("main", 42))
    assert.are.equal("42", getCmdLinePlaceholder())
  end)

  it("leaves what is typed in the command line alone", function()
    printCmdLine("main", "specTyped")
    finally(function() clearCmdLine("main") end)
    assert.is_true(setCmdLinePlaceholder("specHint"))
    assert.are.equal("specTyped", getCmdLine("main"))
    clearCmdLine("main")
    assert.are.equal("", getCmdLine("main"))
    assert.are.equal("specHint", getCmdLinePlaceholder())
  end)

  it("resets the main command line's placeholder to the one it started with", function()
    for _, reset in ipairs({
      function() return resetCmdLinePlaceholder() end,
      function() return resetCmdLinePlaceholder(nil) end,
      function() return resetCmdLinePlaceholder("main") end,
      function() return resetCmdLinePlaceholder("") end,
    }) do
      assert.is_true(setCmdLinePlaceholder("specChanged"))
      assert.are.equal("specChanged", getCmdLinePlaceholder())
      assert.is_true(reset())
      assert.are.equal(mainDefault, getCmdLinePlaceholder())
    end
  end)

  it("keeps a named command line's placeholder apart from the main one's", function()
    assert.are.equal("", getCmdLinePlaceholder(cmdLine))
    assert.is_true(setCmdLinePlaceholder(cmdLine, "specNamed"))
    assert.are.equal("specNamed", getCmdLinePlaceholder(cmdLine))
    assert.are.equal(mainDefault, getCmdLinePlaceholder())

    assert.is_true(setCmdLinePlaceholder("main", "specMainOwn"))
    assert.are.equal("specNamed", getCmdLinePlaceholder(cmdLine))
    assert.are.equal("specMainOwn", getCmdLinePlaceholder())
  end)

  it("resets a named command line's placeholder to none, leaving the main one's alone", function()
    assert.is_true(setCmdLinePlaceholder("main", "specMainKept"))
    assert.is_true(setCmdLinePlaceholder(cmdLine, "specNamed"))
    assert.is_true(resetCmdLinePlaceholder(cmdLine))
    assert.are.equal("", getCmdLinePlaceholder(cmdLine))
    assert.are.equal("specMainKept", getCmdLinePlaceholder())
  end)

  it("reaches a mini console's own command line by the mini console's name, once it has one", function()
    local console = "specPlaceholderMini" .. suffix
    createMiniConsole(console, 0, 0, 200, 50)
    finally(function() deleteMiniConsole(console) end)
    local ok, err = setCmdLinePlaceholder(console, "specTooSoon")
    assert.is_nil(ok)
    assert.are.equal(("command-line name '%s' not found"):format(console), err)

    assert.is_true(enableCommandLine(console))
    assert.are.equal("", getCmdLinePlaceholder(console))
    assert.is_true(setCmdLinePlaceholder(console, "specMini"))
    assert.are.equal("specMini", getCmdLinePlaceholder(console))
    assert.are.equal(mainDefault, getCmdLinePlaceholder())
    assert.is_true(resetCmdLinePlaceholder(console))
    assert.are.equal("", getCmdLinePlaceholder(console))
  end)

  it("gives a command line made again under a deleted one's name no placeholder", function()
    local reused = "specPlaceholderReused" .. suffix
    createCommandLine(reused, 0, 0, 100, 30)
    finally(function() deleteCommandLine(reused) end)
    assert.is_true(setCmdLinePlaceholder(reused, "specGone"))
    assert.is_true(deleteCommandLine(reused))
    local placeholder, err = getCmdLinePlaceholder(reused)
    assert.is_nil(placeholder)
    assert.are.equal(("command-line name '%s' not found"):format(reused), err)
    createCommandLine(reused, 0, 0, 100, 30)
    assert.are.equal("", getCmdLinePlaceholder(reused))
  end)

  local byName = {
    {"setCmdLinePlaceholder", function(n) return setCmdLinePlaceholder(n, "specText") end},
    {"resetCmdLinePlaceholder", function(n) return resetCmdLinePlaceholder(n) end},
    {"getCmdLinePlaceholder", function(n) return getCmdLinePlaceholder(n) end},
  }
  for _, entry in ipairs(byName) do
    local functionName, call = entry[1], entry[2]

    it(functionName .. " answers nil and a message for a command line that does not exist", function()
      assert.are.equal(2, select("#", call(missing)))
      local ok, err = call(missing)
      assert.is_nil(ok)
      assert.are.equal(("command-line name '%s' not found"):format(missing), err)
    end)

    it(functionName .. " refuses the name of a label", function()
      local label = "specPlaceholderLabel" .. suffix
      assert.is_true(createLabel(label, 0, 0, 50, 20, 1))
      finally(function() deleteLabel(label) end)
      local ok, err = call(label)
      assert.is_nil(ok)
      assert.are.equal(("command-line name '%s' not found"):format(label), err)
    end)
  end

  -- the arguments are all checked before the command line is looked for, so a
  -- bad one is raised even for a command line that is not there
  local badArguments = {
    {"setCmdLinePlaceholder", function() return setCmdLinePlaceholder() end, 1},
    {"setCmdLinePlaceholder", function() return setCmdLinePlaceholder({}) end, 1},
    {"setCmdLinePlaceholder", function() return setCmdLinePlaceholder(true) end, 1},
    {"setCmdLinePlaceholder", function() return setCmdLinePlaceholder({}, "specText") end, 1},
    {"setCmdLinePlaceholder", function() return setCmdLinePlaceholder(missing, {}) end, 2},
    {"setCmdLinePlaceholder", function() return setCmdLinePlaceholder("main", nil) end, 2},
    {"resetCmdLinePlaceholder", function() return resetCmdLinePlaceholder({}) end, 1},
    {"resetCmdLinePlaceholder", function() return resetCmdLinePlaceholder(true) end, 1},
    {"getCmdLinePlaceholder", function() return getCmdLinePlaceholder({}) end, 1},
    {"getCmdLinePlaceholder", function() return getCmdLinePlaceholder(true) end, 1},
  }
  for index, entry in ipairs(badArguments) do
    local functionName, call, position = entry[1], entry[2], entry[3]
    it(("%s raises a bad argument #%d (case %d)"):format(functionName, position, index), function()
      local before = getCmdLinePlaceholder()
      local ok, err = pcall(call)
      assert.is_false(ok)
      assert.is_truthy(tostring(err):find(("%s: bad argument #%d type"):format(functionName, position), 1, true), tostring(err))
      assert.are.equal(before, getCmdLinePlaceholder())
    end)
  end
end)

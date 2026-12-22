-- The demo of Markdown Text for MUDs that the "!markdown-demo" command writes into the main console. Needs --offline
-- for feedTelnet(), as the tests README says, and MUDLET_TEST_MODE for pumpEvents().

local ESC = "\27"
local ON = ESC .. "]67;1" .. ESC .. "\\"
local OFF = ESC .. "]67;0" .. ESC .. "\\"
local phrase = "!markdown-demo"
local OPEN, DONE = "☐", "☑"

local function feed(data)
  local ok, message = feedTelnet(data)
  assert(ok, "start the suite with --offline, see the tests README - feedTelnet said: " .. tostring(message))
end

local function lineText(number)
  return getLines("main", number, number + 1)[1]
end

-- The newest row from this one on whose text holds the words
local function rowWith(words, from)
  for row = getLastLineNumber("main"), from, -1 do
    if (lineText(row) or ""):find(words, 1, true) then
      return row
    end
  end
  return nil
end

local function blockWith(words, from)
  local row = rowWith(words, from)
  assert(row, "no line holds " .. words)
  return getMarkdownBlock("main", row)
end

-- Shows the demo and gives the row its lines begin at, so that nothing is found in an earlier showing
local function show()
  local from = getLastLineNumber("main")
  send(phrase, true)
  return from
end

-- What a click on the link of the task holding these words sends
local function toggle(words, from)
  local destination = blockWith(words, from).links[1].destination
  assert.are.equal("send:", destination:sub(1, 5))
  send(destination:sub(6), false)
end

local function sentToTheGame()
  local sent = {}
  local handler = registerAnonymousEventHandler("sysDataSendRequest", function(_, command)
    sent[#sent + 1] = command
  end)
  finally(function() killAnonymousEventHandler(handler) end)
  return sent
end

describe("The Markdown demo command", function()
  before_each(function()
    feed(OFF .. "\n")
  end)

  after_each(function()
    feed(OFF .. "\n")
  end)

  it("writes the demo into the main console as Markdown, and is neither echoed nor sent to the game", function()
    local sent = sentToTheGame()
    local from = show()
    send("SpecDemoOrdinary", true)
    assert.is_truthy(rowWith("SpecDemoOrdinary", from), "a command is not echoed here, so the demo's would not be either")
    assert.is_nil(rowWith(phrase, from))
    assert.are.same({"SpecDemoOrdinary"}, sent)
    assert.are.equal("heading", blockWith("Markdown Text Examples", from).kind)
    assert.are.equal("tableRow", blockWith("keeps the rolls", from).kind)
    assert.are.equal("summary", blockWith("A folded section", from).kind)
    assert.are.equal("warn", blockWith("marked warn", from).mark)
    assert.are.equal("ff8800", blockWith("a color the game chooses", from).mark)
    assert.are.equal("c084fc", blockWith("meet me at the quay", from).mark)
    assert.are.equal(1, #blockWith("A command:", from).links)
    assert.is_nil(blockWith("A line of ordinary text", from), "the line sent with Markdown off was read as Markdown")
    assert.are.equal("paragraph", blockWith("Now resize the window", from).kind)
    assert.is_truthy(lineText(rowWith("Sweep the hearth", from)):find(DONE, 1, true))
    assert.is_nil(blockWith("Light the lamps", from).links)
  end)

  it("runs none of the player's triggers on its lines", function()
    local fired = 0
    local trigger = tempTrigger("You are bleeding.", function() fired = fired + 1 end)
    finally(function() killTrigger(trigger) end)
    local from = show()
    assert.is_truthy(rowWith("You are bleeding.", from))
    assert.are.equal(0, fired)
    feed("You are bleeding.\n")
    assert.are.equal(1, fired, "the trigger does not fire on the game's own line, so the demo's lines prove nothing")
  end)

  it("changes each busy mark in its turn", function()
    local from = show()
    for _, words in ipairs({"healing draught", "lock of the vault", "tempers your blade"}) do
      assert.are.equal("busy", blockWith(words, from).mark)
    end
    assert(pumpEvents(3300), "pumpEvents needs MUDLET_TEST_MODE set")
    assert.are.equal("ok", blockWith("healing draught", from).mark)
    assert.are.equal("busy", blockWith("lock of the vault", from).mark)
    -- A timer this long is a coarse one, which Qt may fire a twentieth late
    pumpEvents(4500)
    assert.are.equal("error", blockWith("lock of the vault", from).mark)
    assert.are.equal("ok", blockWith("tempers your blade", from).mark)
  end)

  it("changes each showing's own messages", function()
    local first = show()
    local second = show()
    pumpEvents(3300)
    assert.are.equal("ok", getMarkdownBlock("main", rowWith("healing draught", second)).mark)
    local earlier
    for row = second, first, -1 do
      if lineText(row):find("healing draught", 1, true) then
        earlier = row
        break
      end
    end
    assert.is_truthy(earlier, "the first showing's lines are gone")
    assert.are.equal("ok", getMarkdownBlock("main", earlier).mark)
  end)

  it("leaves the game's Markdown on when it was on, and off when it was off", function()
    feed(ON .. "SpecDemoGameOn\n")
    show()
    feed("# SpecDemoStillOn\n" .. OFF .. "\n")
    local from = getLastLineNumber("main") - 3
    assert.are.equal("heading", blockWith("SpecDemoStillOn", from).kind)
    show()
    feed("# SpecDemoStillOff\n")
    assert.is_nil(blockWith("SpecDemoStillOff", from))
  end)

  it("answers at the game's prompt, where a command is echoed onto the prompt's line", function()
    feed("SpecDemoPrompt> \255\249")
    -- ends the prompt for the telnet parser too, whatever the assertions do
    finally(function() feed("\r\n") end)
    local prompt = getLastLineNumber("main") - 1
    assert.are.equal("SpecDemoPrompt> ", lineText(prompt))
    local from = show()
    assert.are.equal("heading", blockWith("Markdown Text Examples", from).kind)
    assert.are.equal("SpecDemoPrompt> ", lineText(prompt))
  end)

  it("ticks and clears a chore when its link's command is sent, in its own showing only", function()
    local first = show()
    local second = show()
    local earlier
    for row = second, first, -1 do
      if lineText(row):find("Feed the cat", 1, true) then
        earlier = row
        break
      end
    end
    assert.is_truthy(earlier, "the first showing's lines are gone")
    local later = rowWith("Feed the cat", second)
    toggle("Feed the cat", second)
    assert.is_truthy(lineText(earlier):find(OPEN, 1, true))
    assert.is_truthy(lineText(later):find(DONE, 1, true))
    toggle("Feed the cat", second)
    assert.is_truthy(lineText(later):find(OPEN, 1, true))
    send(getMarkdownBlock("main", earlier).links[1].destination:sub(6), false)
    assert.is_truthy(lineText(earlier):find(DONE, 1, true))
    assert.is_truthy(lineText(later):find(OPEN, 1, true))
  end)

  it("marks the chores ok while every one of them is done", function()
    local from = show()
    toggle("Feed the cat", from)
    assert.are.equal("neutral", blockWith("Feed the cat", from).mark)
    toggle("Water the plants", from)
    assert.are.equal("ok", blockWith("Feed the cat", from).mark)
    toggle("Sweep the hearth", from)
    assert.are.equal("neutral", blockWith("Feed the cat", from).mark)
  end)

  it("leaves a command that only starts like its own to the game", function()
    local from = show()
    local showing = blockWith("Feed the cat", from).links[1].destination:match("toggle (%d+) 1$")
    assert.is_truthy(showing)
    local sent = sentToTheGame()
    local others = {phrase .. "s", phrase .. " toggle", phrase .. " toggle 9999 1", phrase .. " toggle 0 1", phrase .. " toggle x 1"}
    for _, chore in ipairs({"0", "4"}) do
      others[#others + 1] = phrase .. " toggle " .. showing .. " " .. chore
    end
    local after = getLastLineNumber("main")
    for _, command in ipairs(others) do
      send(command, false)
    end
    assert.are.same(others, sent)
    assert.is_nil(rowWith("Markdown Text Examples", after))
  end)

  it("leaves a sequence the game's last packet cut short to the game's next packet", function()
    -- After a prompt the game's packets reach the buffer as they come, so one can end inside a sequence
    feed("\255\249")
    finally(function() feed("\27[0m\r\n") end)
    feed("SpecDemoCut \27[3")
    local from = show()
    feed("1mSpecDemoCutRest\n")
    assert.is_nil(rowWith("1mSpecDemoCutRest", from), "the rest of the game's sequence was shown as text")
    assert.is_truthy(rowWith("SpecDemoCutRest", from))
  end)

  it("runs the player's triggers on the game's text that is waiting for the rest of its line", function()
    local fired = {}
    local trigger = tempTrigger("SpecDemoWaiting", function() fired[#fired + 1] = line end)
    feed("\255\249")
    finally(function()
      killTrigger(trigger)
      feed("\r\n")
    end)
    feed("SpecDemoWaiting at the prompt")
    assert.are.same({}, fired, "the game's text was not waiting, so the demo proves nothing")
    show()
    assert.are.same({"SpecDemoWaiting at the prompt"}, fired)
  end)

  it("runs the player's triggers on a game line held to be joined to the next", function()
    local savedUndo, savedWidth = getConfig("undoServerWrap"), getConfig("undoServerWrapWidth")
    local fired = 0
    local trigger = tempTrigger("SpecDemoHeld", function() fired = fired + 1 end)
    finally(function()
      killTrigger(trigger)
      -- A blank line is no continuation, so it commits a line still held
      feed("\r\n")
      setConfig("undoServerWrap", savedUndo)
      setConfig("undoServerWrapWidth", savedWidth)
    end)
    assert.is_true(setConfig("undoServerWrap", true))
    assert.is_true(setConfig("undoServerWrapWidth", 80))
    -- Ends inside the game's wrap column, as ServerWrap_spec.lua's held lines do
    feed("SpecDemoHeld " .. string.rep("x", 62) .. "\r\n")
    assert.are.equal(0, fired, "the line was not held, so the demo proves nothing")
    show()
    assert.are.equal(1, fired)
  end)

  it("starts in the profile's colors and leaves the game's as the game left them", function()
    local function foreground(words, from)
      moveCursor("main", 0, rowWith(words, from))
      selectSection("main", 0, 1)
      local color = {getFgColor("main")}
      deselect("main")
      moveCursorEnd("main")
      return color
    end
    local before = getLastLineNumber("main")
    feed("\27[31mSpecDemoRedBefore\n")
    finally(function() feed("\27[0m\n") end)
    local from = show()
    feed("SpecDemoRedAfter\n")
    local red = foreground("SpecDemoRedBefore", before)
    assert.are.same(red, foreground("SpecDemoRedAfter", from))
    assert.are_not.same(red, foreground("Markdown Text Examples", from))
  end)
end)

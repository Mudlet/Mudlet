-- Tasks in Markdown from the game: how they are numbered within a message, and how the game ticks or clears one after
-- sending it. Needs --offline for feedTelnet(), as the tests README says.

local ESC = "\27"
local ON = ESC .. "]67;1" .. ESC .. "\\"
local OFF = ESC .. "]67;0" .. ESC .. "\\"

local function feed(data)
  local ok, message = feedTelnet(data)
  assert(ok, "start the suite with --offline, see the tests README - feedTelnet said: " .. tostring(message))
  -- Until the game sends a GA, what follows the last newline waits for the game to go quiet (300ms)
  if data:sub(-1) ~= "\n" then
    assert(pumpEvents(600), "pumpEvents needs MUDLET_TEST_MODE set, see the tests README")
  end
end

local function lineText(number)
  return getLines("main", number, number + 1)[1]
end

-- The newest row whose text holds the words, among the last sixty
local function rowWith(words)
  local last = getLastLineNumber("main")
  for row = last, math.max(0, last - 60), -1 do
    if (lineText(row) or ""):find(words, 1, true) then
      return row
    end
  end
  error("no line holds " .. words)
end

local OPEN, DONE = "☐", "☑"

-- Markdown on for a message the game names
local function named(id, parameters)
  return ESC .. "]67;1;id=" .. id .. (parameters and (":" .. parameters) or "") .. ESC .. "\\"
end

local function change(parameters)
  feed(ESC .. "]67;2;" .. parameters .. ESC .. "\\")
end

local function task(words)
  return getMarkdownBlock("main", rowWith(words)).task
end

describe("Tasks in Markdown from the game", function()
  before_each(function()
    feed(OFF .. "\n")
  end)

  after_each(function()
    feed(OFF .. "\n")
  end)

  it("are numbered in the order sent, within their message", function()
    feed(ON .. "- [ ] SpecNumA\n  - [x] SpecNumB\n1. [ ] SpecNumC\n> - [x] SpecNumD\n- [ ]\n- SpecNumPlain\n"
      .. "<details>\n<summary>SpecNumSummary</summary>\n- [ ] SpecNumE\n</details>\n" .. OFF .. "\n")
    for number, words in ipairs({"SpecNumA", "SpecNumB", "SpecNumC", "SpecNumD"}) do
      assert.are.equal(number, getMarkdownBlock("main", rowWith(words)).taskNumber, words)
    end
    local brackets = getMarkdownBlock("main", rowWith("SpecNumD") + 1)
    assert.are.equal("[ ]", brackets.text)
    assert.is_nil(brackets.taskNumber, "brackets with no text after them were counted as a task")
    assert.is_nil(getMarkdownBlock("main", rowWith("SpecNumPlain")).taskNumber)
    assert.are.equal(5, getMarkdownBlock("main", rowWith("SpecNumE")).taskNumber)
    feed(ON .. "- [ ] SpecNumNext\n" .. OFF .. "\n")
    assert.are.equal(1, getMarkdownBlock("main", rowWith("SpecNumNext")).taskNumber)
  end)

  it("are ticked when the game names one", function()
    feed(named("sptick") .. "- [ ] SpecTickA\n- [ ] SpecTickB\n" .. OFF .. "\n")
    assert.is_truthy(lineText(rowWith("SpecTickA")):find(OPEN, 1, true))
    change("id=sptick:check=1")
    assert.are.equal("done", task("SpecTickA"))
    local text = lineText(rowWith("SpecTickA"))
    assert.is_truthy(text:find(DONE, 1, true), "the line still shows an empty box: " .. text)
    assert.is_nil(text:find(OPEN, 1, true))
    assert.are.equal("open", task("SpecTickB"))
    assert.is_truthy(lineText(rowWith("SpecTickB")):find(OPEN, 1, true))
  end)

  it("are cleared when the game names one", function()
    feed(named("spclear") .. "- [x] SpecClearA\n1. [x] SpecClearB\n" .. OFF .. "\n")
    change("id=spclear:uncheck=2")
    assert.are.equal("open", task("SpecClearB"))
    assert.is_truthy(lineText(rowWith("SpecClearB")):find("2. " .. OPEN, 1, true) or lineText(rowWith("SpecClearB")):find("1. " .. OPEN, 1, true))
    assert.are.equal("done", task("SpecClearA"))
  end)

  it("keep every other character and colour of their line", function()
    feed(named("spkeep") .. "- [ ] SpecKeep \27[31mSpecKeepRed\27[0m after\n" .. OFF .. "\n")
    local row = rowWith("SpecKeepRed")
    local before = lineText(row)
    moveCursor("main", 0, row)
    selectString("SpecKeepRed", 1)
    local red, green, blue = getFgColor("main")
    deselect("main")
    change("id=spkeep:check=1")
    assert.are.equal((before:gsub(OPEN, DONE)), lineText(row))
    moveCursor("main", 0, row)
    selectString("SpecKeepRed", 1)
    assert.are.same({red, green, blue}, {getFgColor("main")})
    deselect("main")
    assert.is_true(red > green and red > blue, "the word was not red, so nothing here was tested")
  end)

  it("change with the message's mark in one sequence", function()
    feed(named("spboth", "mark=busy") .. "- [ ] SpecBothA\n" .. OFF .. "\n")
    change("id=spboth:check=1:mark=ok")
    assert.are.equal("done", task("SpecBothA"))
    assert.are.equal("ok", getMarkdownBlock("main", rowWith("SpecBothA")).mark)
  end)

  it("take both a tick and a clearing in one sequence", function()
    feed(named("sptwo") .. "- [ ] SpecTwoA\n- [x] SpecTwoB\n" .. OFF .. "\n")
    change("id=sptwo:check=1:uncheck=2")
    assert.are.equal("done", task("SpecTwoA"))
    assert.are.equal("open", task("SpecTwoB"))
  end)

  it("stay as they are when a change names a number the message does not have", function()
    feed(named("spnone", "mark=busy") .. "- [ ] SpecNoneA\n" .. OFF .. "\n")
    change("id=spnone:check=2:mark=ok")
    assert.are.equal("open", task("SpecNoneA"))
    assert.are.equal("ok", getMarkdownBlock("main", rowWith("SpecNoneA")).mark, "the mark beside a number that is not there was dropped")
  end)

  it("stay as they are when check and uncheck name the same one", function()
    feed(named("spsame") .. "- [ ] SpecSameA\n- [x] SpecSameB\n" .. OFF .. "\n")
    change("id=spsame:check=1:uncheck=1")
    change("id=spsame:uncheck=2:check=2")
    assert.are.equal("open", task("SpecSameA"))
    assert.are.equal("done", task("SpecSameB"))
  end)

  it("stay as they are for a number that is not 1 to 9999 in digits", function()
    feed(named("spbad", "mark=busy") .. "- [ ] SpecBadA\n" .. OFF .. "\n")
    for _, value in ipairs({"0", "00001", "12345", "1a", "x", "-1"}) do
      change("id=spbad:check=" .. value .. ":mark=ok")
      assert.are.equal("open", task("SpecBadA"), "check=" .. value)
    end
    assert.are.equal("ok", getMarkdownBlock("main", rowWith("SpecBadA")).mark)
    change("id=spbad:check=0001")
    assert.are.equal("done", task("SpecBadA"))
  end)

  it("stay as they are for a message the game never named, and for a change with no id", function()
    feed(named("spid") .. "- [ ] SpecIdA\n" .. OFF .. "\n")
    change("id=spidother:check=1")
    change("check=1")
    assert.are.equal("open", task("SpecIdA"))
  end)

  it("do not have their line's triggers run again", function()
    local fired = 0
    local id = tempTrigger("SpecTrigTask", function() fired = fired + 1 end)
    finally(function() killTrigger(id) end)
    feed(named("sptrig") .. "- [ ] SpecTrigTask\n" .. OFF .. "\n")
    assert.are.equal(1, fired)
    change("id=sptrig:check=1")
    assert.are.equal("done", task("SpecTrigTask"))
    assert.are.equal(1, fired)
  end)

  it("keep their numbers when an earlier line of the message is gone", function()
    feed(named("sptrim") .. "- [ ] SpecTrimA\n- [ ] SpecTrimB\n- [ ] SpecTrimC\n" .. OFF .. "\n")
    moveCursor("main", 0, rowWith("SpecTrimA"))
    deleteLine("main")
    change("id=sptrim:check=3")
    assert.are.equal("done", task("SpecTrimC"))
    assert.are.equal("open", task("SpecTrimB"))
    change("id=sptrim:check=1")
    assert.are.equal("open", task("SpecTrimB"), "the task sent second was taken for the first")
  end)

  it("are left alone when the row their box was on is gone", function()
    local savedWrap = getWindowWrap("main")
    setWindowWrap("main", 20)
    finally(function() setWindowWrap("main", savedWrap) end)
    feed(named("sprow") .. "- [ ] SpecRowGone one two three four five six seven eight\n" .. OFF .. "\n")
    local head = rowWith("SpecRowGone")
    moveCursor("main", 0, head)
    deleteLine("main")
    local rest = lineText(head)
    assert.are.equal("open", getMarkdownBlock("main", head).task, "what is left is no longer a task, so nothing here was tested")
    change("id=sprow:check=1")
    assert.are.equal(rest, lineText(head))
    assert.are.equal("open", getMarkdownBlock("main", head).task)
  end)

  it("are left alone when a trigger gagged or rewrote their line", function()
    local gag = tempTrigger("SpecGagTask", function() deleteLine() end)
    local rewrite = tempTrigger("SpecRewriteTask", function()
      selectCurrentLine()
      replace("SpecRewritten by a script")
    end)
    finally(function()
      killTrigger(gag)
      killTrigger(rewrite)
    end)
    feed(named("spgag") .. "- [ ] SpecGagTask\n- [ ] SpecRewriteTask\n- [ ] SpecGagKept\n" .. OFF .. "\n")
    local rewritten = rowWith("SpecRewritten by a script")
    change("id=spgag:check=1")
    change("id=spgag:check=2")
    assert.are.equal("SpecRewritten by a script", lineText(rewritten))
    assert.are.equal("open", task("SpecGagKept"))
    change("id=spgag:check=3")
    assert.are.equal("done", task("SpecGagKept"))
  end)

  it("ignore a change a script feeds", function()
    feed(named("spfed") .. "- [ ] SpecFedTask\n" .. OFF .. "\n")
    feedTriggers(ESC .. "]67;2;id=spfed:check=1" .. ESC .. "\\\n")
    assert.are.equal("open", task("SpecFedTask"))
  end)
end)

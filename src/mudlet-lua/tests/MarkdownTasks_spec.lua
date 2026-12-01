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
end)

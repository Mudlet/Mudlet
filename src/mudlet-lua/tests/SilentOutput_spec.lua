local function lastLines(count)
  local last = getLastLineNumber("main")
  return getLines("main", last - count + 1, last + 1)
end

local function formatAt(window, line, column, length)
  moveCursor(window, column, line)
  selectSection(window, column, length)
  local format = getTextFormat(window)
  deselect(window)
  return format
end

local function silencedAt(window, line, column)
  return formatAt(window, line, column, 1).silenced
end

-- One character per entry: true where the text in that column of the line is silenced
local function silencedColumns(window, line)
  local text = getLines(window, line, line + 1)[1]
  local marks = {}
  for column = 0, utf8.len(text) - 1 do
    marks[#marks + 1] = silencedAt(window, line, column)
  end
  moveCursorEnd(window)
  return marks
end

local function marksOf(pattern)
  local marks = {}
  for flag in pattern:gmatch(".") do
    marks[#marks + 1] = flag == "S"
  end
  return marks
end

local function resetMain()
  deselect("main")
  setSilenced(false)
  resetFormat("main")
  moveCursorEnd("main")
end

for _, variant in ipairs({
  {name = "silentCecho", first = "<red:blue>", second = "<green>", reset = "<reset>", bold = "<b>", unbold = "</b>", fg = color_table.red, bg = color_table.blue},
  {name = "silentDecho", first = "<255,0,0:0,0,255>", second = "<0,255,0>", reset = "<r>", bold = "<b>", unbold = "</b>", fg = {255, 0, 0}, bg = {0, 0, 255}},
  {name = "silentHecho", first = "#ff0000,0000ff", second = "#00ff00", reset = "#r", bold = "#b", unbold = "#/b", fg = {255, 0, 0}, bg = {0, 0, 255}},
}) do
  describe("Tests " .. variant.name, function()
    local function write(...)
      return _G[variant.name](...)
    end

    local function assertSingleTrue(...)
      assert.equals(1, select("#", ...))
      assert.is_true((...))
    end

    local function assertArgError(fn, needle)
      local ok, err = pcall(fn)
      assert.is_false(ok)
      assert.is_truthy(tostring(err):find(variant.name .. ":", 1, true), tostring(err))
      assert.is_truthy(tostring(err):find(needle, 1, true), tostring(err))
    end

    before_each(function()
      echo("\n")
      resetMain()
    end)

    after_each(resetMain)

    it("returns only true and strips colour and formatting tags", function()
      assertSingleTrue(write(variant.first .. variant.bold .. "AB" .. variant.unbold .. variant.second .. "CD" .. variant.reset .. "\n"))
      assert.are.same({"ABCD", ""}, lastLines(2))
      moveCursor("main", 0, getLastLineNumber("main") - 1)
      selectSection("main", 0, 2)
      local format = getTextFormat("main")
      assert.are.same(variant.fg, format.foreground)
      assert.are.same(variant.bg, format.background)
      assert.is_true(format.bold)
      assert.is_true(format.silenced)
      selectSection("main", 2, 2)
      format = getTextFormat("main")
      assert.are.same({0, 255, 0}, format.foreground)
      assert.is_false(format.bold)
      assert.is_true(format.silenced)
    end)

    it("accepts empty text and consecutive tags", function()
      assertSingleTrue(write(""))
      assertSingleTrue(write(variant.first .. variant.second .. variant.reset))
      assert.are.same({""}, lastLines(1))
    end)

    it("preserves Unicode and normalizes carriage returns like silentEcho", function()
      write(variant.first .. "á😀\r\nse\rgundo\n")
      assert.are.same({"á😀", "segundo", ""}, lastLines(3))
    end)

    it("accepts numbers like silentEcho", function()
      assertSingleTrue(write(123))
      assert.are.same({"123"}, lastLines(1))
    end)

    it("requires exactly one argument, including when extra arguments are nil", function()
      assertArgError(function() write() end, "exactly one argument expected")
      assertArgError(function() write("main", "text") end, "exactly one argument expected")
      assertArgError(function() write("text", nil) end, "exactly one argument expected")
      assert.are.same({""}, lastLines(1))
    end)

    it("rejects invalid text before writing", function()
      assertArgError(function() write(nil) end, "string expected")
      assertArgError(function() write(true) end, "string expected")
      assertArgError(function() write({}) end, "string expected")
      assertArgError(function() write(function() end) end, "string expected")
      assert.are.same({""}, lastLines(1))
    end)

    it("restores the default format for following output", function()
      echo("reference\n")
      local default = formatAt("main", getLastLineNumber("main") - 1, 0, 1)
      moveCursorEnd("main")
      write(variant.first .. variant.bold .. "hidden")
      echo("following\n")
      assert.are.same({"hiddenfollowing", ""}, lastLines(2))
      moveCursor("main", 6, getLastLineNumber("main") - 1)
      selectSection("main", 6, 1)
      assert.are.same(default, getTextFormat("main"))
      assert.are.same(marksOf("SSSSSSaaaaaaaaa"), silencedColumns("main", getLastLineNumber("main") - 1))
    end)

    it("writes coloured fragments on the triggering line", function()
      local result
      local id = tempExactMatchTrigger("SpecSilentColorSource", function()
        result = {write(variant.first .. "ST" .. variant.second .. "UV" .. variant.reset)}
      end)
      finally(function() killTrigger(id) end)
      feedTriggers("SpecSilentColorSource\n")
      assert.are.same({true}, result)
      assert.are.same({"SpecSilentColorSourceSTUV", ""}, lastLines(2))
      assert.are.same(marksOf("aaaaaaaaaaaaaaaaaaaaaSSSS"), silencedColumns("main", getLastLineNumber("main") - 1))
    end)

    it("keeps silencing on when it was already on", function()
      setSilenced(true)
      write(variant.first .. "inside" .. variant.reset)
      assert.is_true(getSilenced())
      echo("after\n")
      assert.are.same(marksOf("SSSSSSSSSSS"), silencedColumns("main", getLastLineNumber("main") - 1))
    end)
  end)
end

describe("Tests silentEcho", function()
  before_each(function()
    echo("\n")
    resetMain()
  end)

  after_each(resetMain)

  it("silences only what it writes", function()
    echo("loud ")
    assert.are.same({true}, {silentEcho("quiet")})
    echo(" loud\n")
    assert.are.same(marksOf("aaaaaSSSSSaaaaa"), silencedColumns("main", getLastLineNumber("main") - 1))
  end)

  it("puts silencing back as it was when the write raises an error", function()
    local realEcho = _G.echo
    finally(function() _G.echo = realEcho end)
    _G.echo = function() error("echo failed") end
    local ok, err = pcall(silentEcho, "text")
    _G.echo = realEcho
    assert.is_false(ok)
    assert.is_truthy(tostring(err):find("echo failed", 1, true), tostring(err))
    assert.is_false(getSilenced())

    setSilenced(true)
    _G.echo = function() error("echo failed") end
    ok = pcall(silentEcho, "text")
    _G.echo = realEcho
    assert.is_false(ok)
    assert.is_true(getSilenced())
  end)

  it("leaves a selection made during the write as it was", function()
    echo("open")
    setSilenced(true)
    echo("shut\n")
    setSilenced(false)
    local line = getLastLineNumber("main") - 1
    local realEcho = _G.echo
    finally(function() _G.echo = realEcho end)
    _G.echo = function(...)
      moveCursor("main", 0, line)
      selectSection("main", 0, 8)
      moveCursorEnd("main")
      return realEcho(...)
    end
    silentEcho("quiet\n")
    _G.echo = realEcho
    assert.are.same(marksOf("aaaaSSSS"), silencedColumns("main", line))
  end)

  it("leaves a selection made beforehand as it was", function()
    echo("open")
    setSilenced(true)
    echo("shut\n")
    setSilenced(false)
    local line = getLastLineNumber("main") - 1
    moveCursor("main", 0, line)
    selectSection("main", 0, 8)
    moveCursorEnd("main")
    silentEcho("quiet\n")
    assert.are.same(marksOf("aaaaSSSS"), silencedColumns("main", line))
    assert.are.same(marksOf("SSSSS"), silencedColumns("main", line + 1))
  end)
end)

describe("Tests setSilenced", function()
  before_each(function()
    echo("\n")
    resetMain()
  end)

  after_each(resetMain)

  it("silences only the selected columns and leaves later writes audible", function()
    echo("alpha beta gamma\n")
    local line = getLastLineNumber("main") - 1
    moveCursor("main", 0, line)
    selectSection("main", 6, 4)
    assert.are.same({true}, {setSilenced(true)})
    assert.is_true(getSilenced())
    resetFormat("main")
    assert.is_false(getSilenced())
    moveCursorEnd("main")
    echo("after\n")
    assert.are.same(marksOf("aaaaaaSSSSaaaaaa"), silencedColumns("main", line))
    assert.are.same(marksOf("aaaaa"), silencedColumns("main", line + 1))
  end)

  it("unsilences a selection", function()
    setSilenced(true)
    echo("abcdef\n")
    setSilenced(false)
    local line = getLastLineNumber("main") - 1
    moveCursor("main", 0, line)
    selectSection("main", 2, 2)
    setSilenced(false)
    deselect("main")
    assert.are.same(marksOf("SSaaSS"), silencedColumns("main", line))
  end)

  it("marks text from every kind of write while it is on", function()
    setSilenced(true)
    echo("E")
    cecho("<red>C<reset>")
    decho("<0,255,0>D<r>")
    hecho("#0000ffH#r")
    echoLink("L", "", "hint")
    echoLink("M", "", "hint", true)
    setSilenced(false)
    echo("a\n")
    assert.are.same({"ECDHLMa", ""}, lastLines(2))
    assert.are.same(marksOf("SSSSSSa"), silencedColumns("main", getLastLineNumber("main") - 1))
  end)

  it("marks inserted text and links while it is on", function()
    echo("abcd\n")
    local line = getLastLineNumber("main") - 1
    moveCursor("main", 2, line)
    setSilenced(true)
    insertText("XY")
    moveCursor("main", 4, line)
    insertLink("Z", "", "hint")
    setSilenced(false)
    assert.are.same({"abXYZcd"}, getLines("main", line, line + 1))
    assert.are.same(marksOf("aaSSSaa"), silencedColumns("main", line))
  end)

  it("survives fg, bg, setTextFormat and setBold, but not resetFormat", function()
    setSilenced(true)
    fg("red")
    bg("blue")
    setBold(true)
    setTextFormat("main", 255, 0, 0, 0, 0, 255, false, false, false, false)
    assert.is_true(getSilenced())
    echo("kept")
    resetFormat("main")
    assert.is_false(getSilenced())
    echo("reset\n")
    assert.are.same(marksOf("SSSSaaaaa"), silencedColumns("main", getLastLineNumber("main") - 1))
  end)

  it("keeps silencing through tags that reset the format", function()
    setSilenced(true)
    cecho("<red>a<reset>b")
    decho("<255,0,0>c<r>d")
    hecho("#ff0000e#rf")
    assert.is_true(getSilenced())
    setSilenced(false)
    echo("g\n")
    assert.are.same(marksOf("SSSSSSa"), silencedColumns("main", getLastLineNumber("main") - 1))
  end)

  it("keeps silencing through prefix() and suffix()", function()
    local silencedAfter
    local id = tempExactMatchTrigger("SpecSilenceAffix", function()
      setSilenced(true)
      prefix("<")
      suffix(">", cecho)
      silencedAfter = getSilenced()
      echo("!")
      setSilenced(false)
    end)
    finally(function() killTrigger(id) end)
    feedTriggers("SpecSilenceAffix\n")
    assert.is_true(silencedAfter)
    assert.are.same({"<SpecSilenceAffix>!", ""}, lastLines(2))
    assert.are.same(marksOf("S" .. string.rep("a", 16) .. "SS"), silencedColumns("main", getLastLineNumber("main") - 1))
  end)

  it("reports the write format, not the selection", function()
    setSilenced(true)
    echo("quiet\n")
    setSilenced(false)
    moveCursor("main", 0, getLastLineNumber("main") - 1)
    selectSection("main", 0, 5)
    assert.is_false(getSilenced())
  end)

  it("applies to the named window only", function()
    local mini = "silentOutputSpecMini"
    createMiniConsole(mini, 0, 0, 300, 100)
    finally(function() deleteMiniConsole(mini) end)
    assert.are.same({true}, {setSilenced(mini, true)})
    assert.is_true(getSilenced(mini))
    assert.is_false(getSilenced())
    assert.is_false(getSilenced("main"))
    echo(mini, "q")
    setSilenced(mini, false)
    echo(mini, "a")
    assert.are.same(marksOf("Sa"), silencedColumns(mini, getLastLineNumber(mini)))
  end)

  it("keeps a window's silencing through cecho() into that window", function()
    local mini = "silentOutputSpecMini"
    createMiniConsole(mini, 0, 0, 300, 100)
    finally(function() deleteMiniConsole(mini) end)
    setSilenced(mini, true)
    cecho(mini, "<red>a<reset>b")
    setSilenced(mini, false)
    echo(mini, "c\n")
    setSilenced(true)
    cecho(mini, "<red>x<reset>y")
    setSilenced(false)
    local last = getLastLineNumber(mini)
    assert.are.same(marksOf("SSa"), silencedColumns(mini, last - 1))
    assert.are.same(marksOf("aa"), silencedColumns(mini, last))
  end)
end)

-- The "lua" alias from the run-lua-code package every new profile gets: a newcomer's
-- first scripting is typed here, so its mistakes have to show up where they typed.
describe("Tests the lua alias from the run-lua-code package", function()
  local function lastLines(count)
    local last = getLastLineNumber("main")
    return getLines("main", last - count + 1, last + 1)
  end

  -- the line the alias left its output on, and that line's colour
  local function runAlias(code)
    echo("\n")
    expandAlias("lua " .. code, false)
    local last = getLastLineNumber("main")
    local text = getLines("main", last - 1, last)[1]
    moveCursor("main", 0, last - 1)
    selectSection("main", 0, 1)
    local r, g, b = getFgColor("main")
    deselect("main")
    moveCursorEnd("main")
    return text, {r, g, b}
  end

  it("is installed", function()
    assert.is_true(exists("run lua code", "alias") > 0)
  end)

  it("shows the value of an expression", function()
    local text = runAlias("1+1")
    assert.are.equal("2", text)
  end)

  it("shows a syntax error in red", function()
    local text, colour = runAlias("print(1+)")
    assert.are.equal("lua:1: unexpected symbol near ')'", text)
    assert.are.same({220, 50, 47}, colour)
  end)

  it("shows a runtime error in red", function()
    local text, colour = runAlias("qaRunLuaCodeNoSuchTable.bar()")
    assert.are.equal("lua:1: attempt to index global 'qaRunLuaCodeNoSuchTable' (a nil value)", text)
    assert.are.same({220, 50, 47}, colour)
  end)

  it("leaves the colour as it was for what is echoed next", function()
    runAlias("error('qaRunLuaCodeProbe')")
    echo("qaRunLuaCodeAfter\n")
    local last = getLastLineNumber("main")
    moveCursor("main", 0, last - 1)
    selectSection("main", 0, 1)
    local afterColour = {getFgColor("main")}
    deselect("main")
    moveCursorEnd("main")
    assert.are.same({"qaRunLuaCodeAfter", ""}, lastLines(2))
    assert.are_not.same({220, 50, 47}, afterColour)
  end)

  it("still runs statements that are not expressions", function()
    runAlias("qaRunLuaCodeValue = 7")
    assert.are.equal(7, qaRunLuaCodeValue)
    qaRunLuaCodeValue = nil
  end)
end)

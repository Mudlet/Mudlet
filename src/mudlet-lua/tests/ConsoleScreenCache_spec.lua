local procStatus = io.open("/proc/self/status")
if procStatus then
  procStatus:close()
end

if not os.getenv("MUDLET_TEST_MODE") or not procStatus then

describe("A console's cached screen", function()
  it("needs test mode and /proc/self/status", function()
    pending("these specs wait for a console to paint, which needs pumpEvents(), and read the memory the process holds")
  end)
end)

else

-- A console paints into a cached screen as many columns wide as it counts, and
-- the memory the process holds is the one place a script can see that cache.
describe("A console's cached screen", function()
  local suffix = ("-%d-%d"):format(os.time(), math.random(100000))
  local limitMb = 32

  local function residentKb()
    local status = io.open("/proc/self/status")
    local text = status:read("*a")
    status:close()
    return tonumber(text:match("VmRSS:%s*(%d+)"))
  end

  local function growthMb(show)
    collectgarbage()
    pumpEvents(100)
    local before = residentKb()
    show()
    pumpEvents(100)
    pumpEvents(100)
    return (residentKb() - before) / 1024
  end

  it("stays one column wide for a pane narrower than one column", function()
    local name = "specNarrowPane" .. suffix
    assert.is_true(createBuffer(name))
    finally(function() deleteMiniConsole(name) end)
    assert.is_true(setMiniConsoleFontSize(name, 104))
    local cellWidth = calcFontSize(name, true)
    local width = math.floor(cellWidth / 2)
    -- Tall enough that a cache more than about a dozen columns wide exceeds the
    -- limit: it is twice the pane's height, at 4 bytes a pixel
    local height = math.ceil(limitMb * 1024 * 1024 / (12 * cellWidth * 2 * 4))

    local grown = growthMb(function()
      assert.is_true(resizeWindow(name, width, height))
      assert.is_true(showWindow(name))
    end)

    assert.is_true(grown < limitMb, ("showing a %dx%d pane in %dpx wide cells grew the process by %d MB"):format(width, height, cellWidth, grown))
  end)

  it("stays no wider than its guess for a wide console with a sliver showing", function()
    local name = "specSliverPane" .. suffix
    assert.is_true(createMiniConsole(name, 0, 0, 100, 100))
    finally(function() deleteMiniConsole(name) end)
    local cellWidth, cellHeight = calcFontSize(name, true)
    local mainWidth = getMainWindowSize()
    local sliver = math.floor(cellWidth / 2)
    local height = 10 * cellHeight
    -- Wide enough that caching all of it would exceed the limit eight times over
    local width = math.ceil(8 * limitMb * 1024 * 1024 / (height * 2 * 4))

    local grown = growthMb(function()
      assert.is_true(moveWindow(name, mainWidth - sliver, 0))
      assert.is_true(resizeWindow(name, width, height))
    end)

    assert.is_true(grown < limitMb, ("showing %dpx of a %dx%d console grew the process by %d MB"):format(sliver, width, height, grown))
  end)
end)

end

if not os.getenv("MUDLET_TEST_MODE") then

describe("A console's cached screen", function()
  it("needs test mode", function()
    pending("these specs wait for a console to paint, which needs pumpEvents()")
  end)
end)

else

-- A console paints into a cached screen as many columns wide as it counts, and
-- the memory the process holds is the one place a script can see that cache.
describe("A console's cached screen", function()
  local function residentKb()
    local status = io.open("/proc/self/status")
    if not status then
      return nil
    end
    local text = status:read("*a")
    status:close()
    return tonumber(text:match("VmRSS:%s*(%d+)"))
  end

  it("stays the size of a pane narrower than one column, however tall", function()
    if not residentKb() then
      pending("needs /proc/self/status to read the memory the process holds")
      return
    end
    local name = ("specNarrowPane-%d-%d"):format(os.time(), math.random(100000))
    createBuffer(name)
    finally(function() deleteMiniConsole(name) end)
    setMiniConsoleFontSize(name, 104)
    -- A scroll bar would take what little width there is, leaving no text pane to paint
    disableScrollBar(name)
    local cellWidth, cellHeight = calcFontSize(name)
    local width = math.floor(cellWidth / 2)
    -- Tall enough that caching more than about a dozen columns passes the limit below
    local limitMb = 32
    local height = math.ceil(limitMb * 1024 * 1024 / (12 * cellWidth * 2 * 4))

    collectgarbage()
    pumpEvents(100)
    local before = residentKb()
    resizeWindow(name, width, height)
    showWindow(name)
    pumpEvents(100)
    pumpEvents(100)
    local grownMb = (residentKb() - before) / 1024

    assert.is_true(grownMb < limitMb, ("showing a %dx%d pane in %dx%d cells grew the process by %d MB"):format(width, height, cellWidth, cellHeight, grownMb))
  end)
end)

end

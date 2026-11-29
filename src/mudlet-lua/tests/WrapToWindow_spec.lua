local function readFile(path)
  local file = io.open(path, "r")
  if not file then
    return nil
  end
  local contents = file:read("*a")
  file:close()
  return contents
end

local testMode = os.getenv("MUDLET_TEST_MODE")

-- With "wrapToWindow" on, the main console wraps at the columns its window
-- shows beside the timestamp gutter, so no line runs off the right edge. A
-- wrap a script sets with setWindowWrap() is the player's from then on.
describe("Tests the main console's wrap to fit the window", function()
  local gutter = #"hh:mm:ss.zzz "
  local savedFit, savedWrap, savedTimeStamps

  before_each(function()
    savedFit = getConfig("wrapToWindow")
    savedWrap = getWindowWrap("main")
    savedTimeStamps = timeStampsEnabled("main")
    disableTimeStamps("main")
  end)

  after_each(function()
    if savedTimeStamps then
      enableTimeStamps("main")
    else
      disableTimeStamps("main")
    end
    setWindowWrap("main", savedWrap)
    setConfig("wrapToWindow", savedFit)
  end)

  it("is a setting getConfig() and setConfig() know", function()
    assert.are.equal("boolean", type(getConfig("wrapToWindow")))
    assert.is_true(getConfig().wrapToWindow ~= nil)
    assert.is_true(setConfig("wrapToWindow", false))
    assert.is_false(getConfig("wrapToWindow"))
    assert.is_true(setConfig("wrapToWindow", true))
    assert.is_true(getConfig("wrapToWindow"))
  end)

  it("wraps at no more columns than the window shows", function()
    setWindowWrap("main", 1000)
    assert.are.equal(1000, getWindowWrap("main"))
    setConfig("wrapToWindow", true)
    local fitted = getWindowWrap("main")
    -- the console draws whole-pixel cells, and its scroll bar takes a few of them
    local width = getMainWindowSize()
    local cells = math.floor(width / calcFontSize("main"))
    assert.is_true(fitted <= cells, ("%d columns fitted to a window of %d"):format(fitted, cells))
    assert.is_true(fitted > cells - 5, ("%d columns fitted to a window of %d"):format(fitted, cells))
  end)

  it("splits a long line where the window ends", function()
    setConfig("wrapToWindow", true)
    local fitted = getWindowWrap("main")
    local text = string.rep("x", fitted) .. "END"
    echo("\n" .. text .. "\n")
    local last = getLastLineNumber("main")
    local lines = getLines("main", last - 2, last)
    assert.are.same({string.rep("x", fitted), "END"}, {lines[1], lines[2]})
  end)

  it("leaves room for the timestamps as they are turned on and off", function()
    setConfig("wrapToWindow", true)
    local without = getWindowWrap("main")
    enableTimeStamps("main")
    assert.are.equal(without - gutter, getWindowWrap("main"))
    disableTimeStamps("main")
    assert.are.equal(without, getWindowWrap("main"))
  end)

  it("is turned off by a script that sets the main console's wrap", function()
    setConfig("wrapToWindow", true)
    assert.is_true(setWindowWrap("main", 61))
    assert.is_false(getConfig("wrapToWindow"))
    assert.are.equal(61, getWindowWrap("main"))
    enableTimeStamps("main")
    assert.are.equal(61, getWindowWrap("main"))
  end)

  it("is left on by a wrap set on another console", function()
    local name = ("specWrapToWindowMini-%d-%d"):format(os.time(), math.random(100000))
    createMiniConsole(name, 0, 0, 300, 200)
    finally(function() deleteMiniConsole(name) end)
    setConfig("wrapToWindow", true)
    local fitted = getWindowWrap("main")
    assert.is_true(setWindowWrap(name, 20))
    assert.is_true(getConfig("wrapToWindow"))
    assert.are.equal(fitted, getWindowWrap("main"))
  end)

  it("fits the window again when it is turned back on", function()
    setConfig("wrapToWindow", true)
    local fitted = getWindowWrap("main")
    setWindowWrap("main", 33)
    setConfig("wrapToWindow", true)
    assert.are.equal(fitted, getWindowWrap("main"))
  end)

  -- The write runs on a pool thread, and only test mode can pump the event loop to wait for it
  for _, fit in ipairs({true, false}) do
    it("saves the setting " .. (fit and "on" or "off") .. " with the profile", function()
      if not testMode then
        pending("waiting for the save needs pumpEvents()")
        return
      end
      setConfig("wrapToWindow", fit)
      local folder = getMudletHomeDir() .. "/wraptowindow-spec"
      lfs.mkdir(folder)
      local saved, path
      for _ = 1, 100 do
        saved, path = saveProfile(folder)
        if saved or not tostring(path):find("a save is already in progress", 1, true) then
          break
        end
        pumpEvents(50)
      end
      assert.is_true(saved, path)
      local contents
      for _ = 1, 200 do
        contents = readFile(path)
        if contents and contents:find("</MudletPackage>", 1, true) then
          break
        end
        pumpEvents(50)
      end
      os.remove(path)
      lfs.rmdir(folder)
      local expected = ('wrapToWindow="%s"'):format(fit and "yes" or "no")
      assert.is_truthy(contents and contents:find(expected, 1, true), "the saved profile does not hold " .. expected)
    end)
  end

  -- Last: a package's host section resets the profile's other settings to their defaults
  it("is left on by a package from before the setting", function()
    local name = ("specWrapToWindowPackage-%d-%d"):format(os.time(), math.random(100000))
    local path = getMudletHomeDir() .. "/" .. name .. ".xml"
    local file = assert(io.open(path, "w"))
    file:write('<?xml version="1.0" encoding="UTF-8"?>\n<!DOCTYPE MudletPackage>\n'
      .. '<MudletPackage version="1.001"><HostPackage><Host></Host></HostPackage></MudletPackage>\n')
    file:close()
    finally(function()
      uninstallPackage(name)
      os.remove(path)
    end)
    setConfig("wrapToWindow", true)
    assert.is_true(installPackage(path))
    assert.is_true(getConfig("wrapToWindow"))
  end)
end)

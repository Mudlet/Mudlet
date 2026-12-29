-- The starter UI's chat window opens on a line saying what will collect there.
-- A console keeps the wrap a line had when it was printed, so a welcome printed
-- while the window was still small stays narrow after the window grows, unless
-- the starter UI prints it again. Only the welcome is ever printed again: chat
-- the game sent keeps the lines it arrived on.
--
-- A new self-test profile comes with the starter UI. One without it has it installed
-- for these specs and taken away again after them.

describe("Tests the starter UI's chat welcome as the window is resized", function()
  local packageName = "mudlet-base-ui"
  local pane = "BaseUI_chat_all"
  local welcome = "Tells, says and channel chat from the game will be collected here."
  local windowWidth, windowHeight
  local installedHere = false
  local borders, wrap, msdpEnabled, ownUI, savedSettings

  local function waitUntil(condition, timeoutMilliseconds)
    local waited = 0
    while waited < timeoutMilliseconds do
      if condition() then
        return true
      end
      pumpEvents(50)
      waited = waited + 50
    end
    return condition() and true or false
  end

  local function packageIsInstalled()
    return table.contains(getPackages(), packageName)
  end

  -- see UI_spec's "Toolbar buttons"
  local function waitForProfileSaveToPass()
    local _, err = installPackage("")
    return not tostring(err):find("still in progress", 1, true)
  end

  -- see Actions_spec: setMainWindowSize() sizes the whole window and
  -- getMainWindowSize() reads the console, so the difference is the chrome
  local function sizeMainWindow(width, height)
    setMainWindowSize(width, height)
    pumpEvents(50)
    local innerWidth, innerHeight = getMainWindowSize()
    setMainWindowSize(width + (width - innerWidth), height + (height - innerHeight))
    pumpEvents(200)
  end

  -- A display that refuses the size ends the spec here. Only the window's size is looked
  -- at, so a dock that does not follow it still fails.
  local function sizeTo(width)
    sizeMainWindow(width, 600)
    local gotWidth, gotHeight = getMainWindowSize()
    if math.abs(gotWidth - width) > 1 or math.abs(gotHeight - 600) > 1 then
      local refused = ("this display made the window %dx%d when asked for %dx600"):format(gotWidth, gotHeight, width)
      assert.is_nil(os.getenv("MUDLET_TEST_REQUIRE_WINDOW_RESIZE"), refused)
      pending(refused)
    end
  end

  -- getLineCount() is the index of the empty line the buffer sits on
  local function paneLines()
    return getLines(pane, 0, getLineCount(pane)) or {}
  end

  -- a wrap drops the space it breaks at
  local function stripped(text)
    return (text:gsub("%s", ""))
  end

  local function welcomeRows()
    local rows = {}
    for _, line in ipairs(paneLines()) do
      if line ~= "" then
        rows[#rows + 1] = line
      end
    end
    return rows
  end

  -- Builds the dock in a narrow window and widens it
  local function widenWelcome()
    sizeTo(800)
    BaseUI.build()
    pumpEvents(100)
    local narrowWrap = getWindowWrap(pane)
    local narrowRows = welcomeRows()
    assert.equals(stripped(welcome), stripped(table.concat(narrowRows)))

    sizeTo(1600)
    local wideWrap = getWindowWrap(pane)
    assert.is_true(wideWrap > narrowWrap, "the chat window did not get wider: " .. narrowWrap .. " then " .. wideWrap)
    local wideRows = welcomeRows()
    assert.equals(stripped(welcome), stripped(table.concat(wideRows)))
    assert.is_true(#wideRows < #narrowRows, table.concat(wideRows, "|"))
    assert.is_true(#wideRows[1] > narrowWrap, table.concat(wideRows, "|"))
  end

  setup(function()
    windowWidth, windowHeight = getMainWindowSize()
    borders, wrap = getBorderSizes(), getWindowWrap("main")
    -- the starter UI switches this on when it is first run
    msdpEnabled = getConfig("enableMSDP")
    if packageIsInstalled() then
      ownUI, savedSettings = BaseUI, table.deepcopy(BaseUI.settings)
    else
      assert.is_true(waitUntil(waitForProfileSaveToPass, 5000), "a profile save never finished")
      local installed, reason = installPackage(":/packages/mudlet-base-ui/mudlet-base-ui.mpackage")
      assert.is_true(installed, "could not install the starter UI: " .. tostring(reason))
      installedHere = true
      assert.is_true(waitUntil(packageIsInstalled, 5000), packageName .. " did not turn up in getPackages()")
    end
  end)

  teardown(function()
    if BaseUI then
      BaseUI.uninstall()
    end
    sizeMainWindow(windowWidth, windowHeight)
    if savedSettings then
      -- in the table it had, as busted puts that one back once this file ends
      for key in pairs(ownUI) do
        ownUI[key] = nil
      end
      _G.BaseUI = ownUI
      table.save(getMudletHomeDir() .. "/base_ui_settings.lua", savedSettings)
      assert(loadstring(getScript("Mudlet base UI")))()
    end
    if installedHere and packageIsInstalled() then
      assert.is_true(waitUntil(function() return uninstallPackage(packageName) == true end, 5000),
        packageName .. " could not be uninstalled")
      assert.is_true(waitUntil(function() return not packageIsInstalled() end, 5000),
        packageName .. " was still installed after being uninstalled")
    end
    setConfig("enableMSDP", msdpEnabled)
    setBorderSizes(borders.top, borders.right, borders.bottom, borders.left)
    setWindowWrap("main", wrap)
    -- the save the uninstall queues must finish before Mudlet shuts down
    pumpEvents(300)
    assert.is_true(waitUntil(waitForProfileSaveToPass, 5000), "the profile save the uninstall queued never finished")
  end)

  -- a starter UI with nothing built yet
  before_each(function()
    if BaseUI then
      BaseUI.uninstall()
    end
    assert(loadstring(getScript("Mudlet base UI")))()
    -- the profile's one map widget cannot be unmade, so none is made here
    BaseUI.mapHasData = function() return false end
  end)

  it("prints the welcome again at the wrap of a window that grew after it was built", function()
    widenWelcome()
  end)

  it("leaves the chat window as it is once the game has sent chat to it", function()
    widenWelcome()
    BaseUI.chats.all:echo("Ana tells you, 'meet me at the fountain when the bells ring for the third time today'\n")
    local before = paneLines()
    local wideWrap = getWindowWrap(pane)

    sizeTo(800)
    assert.is_true(getWindowWrap(pane) < wideWrap, "the chat window did not get narrower")
    assert.are.same(before, paneLines())
  end)
end)

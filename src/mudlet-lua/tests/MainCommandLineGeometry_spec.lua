-- setMainCommandLineGeometry() takes the main command line out of the footer row and places it in the main
-- window, a user window or a scroll box; resetMainCommandLineGeometry() puts it back. What happens to the
-- widgets themselves is in MainCommandLinePlacementTest.cpp.
describe("the main command line placed by a script", function()
  local suffix = ("-%d-%d"):format(os.time(), math.random(100000))

  -- mudlet-headless and Mudlet Web have no footer row to take it out of
  if not getMousePosition() then
    it("is refused without a main window", function()
      assert.are.same({nil, "the profile has no main window"}, {setMainCommandLineGeometry(10, 10, 200, 30)})
      assert.is_nil(getMainCommandLineGeometry())
      assert.is_true(resetMainCommandLineGeometry())
    end)
    return
  end

  local moves, handler

  local function needsPumpEvents()
    if not os.getenv("MUDLET_TEST_MODE") then
      pending("the line goes back to the footer after Qt has hidden its window, which needs pumpEvents()")
    end
  end

  before_each(function()
    moves = {}
    handler = registerAnonymousEventHandler("sysMainCommandLineMoved", function(_, where)
      moves[#moves + 1] = where
    end)
  end)

  after_each(function()
    resetMainCommandLineGeometry()
    killAnonymousEventHandler(handler)
    clearCmdLine("main")
  end)

  it("stays in the footer row until a script places it", function()
    assert.is_nil(getMainCommandLineGeometry())
    assert.is_true(resetMainCommandLineGeometry())
    assert.are.same({}, moves)
  end)

  it("takes the geometry it is given, in the main window with or without its name", function()
    assert.is_true(setMainCommandLineGeometry(20, 40, 400, 40))
    assert.are.same({20, 40, 400, 40, "main"}, {getMainCommandLineGeometry()})
    assert.is_true(setMainCommandLineGeometry("main", 30, 50, 300, 60))
    assert.are.same({30, 50, 300, 60, "main"}, {getMainCommandLineGeometry()})
    assert.are.same({"placed", "placed"}, moves)

    assert.is_true(resetMainCommandLineGeometry())
    assert.is_nil(getMainCommandLineGeometry())
    assert.are.same({"placed", "placed", "footer"}, moves)

    assert.is_true(resetMainCommandLineGeometry())
    assert.are.same({"placed", "placed", "footer"}, moves)
  end)

  it("gives the footer row's room to the main window while it is placed", function()
    local width, height = getMainWindowSize()
    local resizes = {}
    local resizeHandler = registerAnonymousEventHandler("sysWindowResizeEvent", function(_, newWidth, newHeight)
      resizes[#resizes + 1] = ("%dx%d"):format(newWidth, newHeight)
    end)
    finally(function()
      killAnonymousEventHandler(resizeHandler)
    end)

    assert.is_true(setMainCommandLineGeometry(20, 40, 400, 40))
    local placedWidth, placedHeight = getMainWindowSize()
    assert.equals(width, placedWidth)
    assert.is_true(placedHeight > height, ("the main window stayed %d high with the footer row gone"):format(placedHeight))
    assert.is_truthy(table.contains(resizes, ("%dx%d"):format(placedWidth, placedHeight)),
      "no sysWindowResizeEvent reported the room the footer row gave up: " .. table.concat(resizes, " "))

    assert.is_true(resetMainCommandLineGeometry())
    assert.are.same({width, height}, {getMainWindowSize()})
  end)

  it("still answers to the command line functions while placed", function()
    local styleSheet = getCmdLineStyleSheet("main")
    finally(function()
      setCmdLineStyleSheet("main", styleSheet)
    end)
    assert.is_true(setMainCommandLineGeometry(20, 40, 400, 40))

    printCmdLine("main", "hello")
    assert.equals("hello", getCmdLine("main"))
    appendCmdLine("main", " world")
    assert.equals("hello world", getCmdLine())
    clearCmdLine("main")
    assert.equals("", getCmdLine("main"))

    local css = "QPlainTextEdit { border: 2px solid red; }"
    setCmdLineStyleSheet("main", css)
    assert.equals(css, getCmdLineStyleSheet("main"))
    assert.are.same({20, 40, 400, 40, "main"}, {getMainCommandLineGeometry()})
  end)

  it("refuses a size too small to show a row in, and a window there is not", function()
    local unknown = "mclNoSuchWindow" .. suffix
    assert.are.same({nil, "width 10 is too narrow, it must be at least 50"}, {setMainCommandLineGeometry(0, 0, 10, 40)})
    assert.are.same({nil, "height 5 is too short, it must be at least 10"}, {setMainCommandLineGeometry(0, 0, 200, 5)})
    assert.are.same({nil, ("window '%s' not found"):format(unknown)}, {setMainCommandLineGeometry(unknown, 0, 0, 200, 40)})
    assert.is_nil(getMainCommandLineGeometry())
    assert.are.same({}, moves)

    -- A refused move leaves a placed line where it was
    assert.is_true(setMainCommandLineGeometry(20, 40, 400, 40))
    assert.is_nil(setMainCommandLineGeometry(0, 0, 10, 40))
    assert.are.same({20, 40, 400, 40, "main"}, {getMainCommandLineGeometry()})
    assert.are.same({"placed"}, moves)
  end)

  it("goes into a user window, and back to the footer when that is hidden", function()
    needsPumpEvents()
    local window = "mclUserWindow" .. suffix
    finally(function()
      deleteMiniConsole(window)
    end)
    assert.is_true(openUserWindow(window, false, false, "f"))
    pumpEvents(100)

    assert.is_true(setMainCommandLineGeometry(window, 5, 5, 200, 40))
    assert.are.same({5, 5, 200, 40, window}, {getMainCommandLineGeometry()})

    hideWindow(window)
    pumpEvents(100)
    assert.is_nil(getMainCommandLineGeometry())
    assert.are.same({"placed", "footer"}, moves)
    assert.are.same({nil, ("window '%s' is hidden"):format(window)}, {setMainCommandLineGeometry(window, 5, 5, 200, 40)})
  end)

  it("goes into a scroll box, and back to the footer when that is hidden", function()
    needsPumpEvents()
    local box = "mclScrollBox" .. suffix
    finally(function()
      deleteScrollBox(box)
    end)
    assert.is_true(createScrollBox(box, 10, 10, 300, 100))

    assert.is_true(setMainCommandLineGeometry(box, 5, 5, 200, 40))
    assert.are.same({5, 5, 200, 40, box}, {getMainCommandLineGeometry()})

    hideWindow(box)
    pumpEvents(100)
    assert.is_nil(getMainCommandLineGeometry())
    assert.are.same({"placed", "footer"}, moves)
  end)

  it("is back in the footer as soon as a script deletes the window holding it", function()
    local window = "mclDeletedUserWindow" .. suffix
    local box = "mclDeletedScrollBox" .. suffix
    assert.is_true(openUserWindow(window, false, false, "f"))
    assert.is_true(setMainCommandLineGeometry(window, 5, 5, 200, 40))
    deleteMiniConsole(window)
    assert.is_nil(getMainCommandLineGeometry())

    assert.is_true(createScrollBox(box, 10, 10, 300, 100))
    assert.is_true(setMainCommandLineGeometry(box, 5, 5, 200, 40))
    deleteScrollBox(box)
    assert.is_nil(getMainCommandLineGeometry())
    assert.are.same({"placed", "footer", "placed", "footer"}, moves)
  end)

  describe("Geyser.MainCommandLine", function()
    local container

    before_each(function()
      container = Geyser.Container:new({name = "mclContainer" .. suffix, x = 100, y = 50, width = 400, height = 200})
    end)

    after_each(function()
      container:delete()
    end)

    it("places the main command line where it is and follows its container", function()
      local line = Geyser.MainCommandLine:new({name = "mclGeyser" .. suffix, x = 10, y = "50%", width = "50%", height = 40}, container)
      assert.are.same({110, 150, 200, 40, "main"}, {getMainCommandLineGeometry()})

      container:move(120, 60)
      assert.are.same({130, 160, 200, 40, "main"}, {getMainCommandLineGeometry()})
      container:resize(600, 200)
      assert.are.same({130, 160, 300, 40, "main"}, {getMainCommandLineGeometry()})

      line:hide()
      assert.is_nil(getMainCommandLineGeometry())
      line:show()
      assert.are.same({130, 160, 300, 40, "main"}, {getMainCommandLineGeometry()})
    end)

    it("lets the line go when something else moves it, until it is shown again", function()
      local line = Geyser.MainCommandLine:new({name = "mclGeyserLetGo" .. suffix, x = 0, y = 0, width = 300, height = 40}, container)
      assert.is_true(resetMainCommandLineGeometry())
      container:move(150, 80)
      assert.is_nil(getMainCommandLineGeometry())

      line:show()
      assert.are.same({150, 80, 300, 40, "main"}, {getMainCommandLineGeometry()})
    end)

    it("hands the line to a second one made after it", function()
      local first = Geyser.MainCommandLine:new({name = "mclGeyserFirst" .. suffix, x = 0, y = 0, width = 300, height = 40}, container)
      local second = Geyser.MainCommandLine:new({name = "mclGeyserSecond" .. suffix, x = 0, y = 100, width = 200, height = 50}, container)
      assert.are.same({100, 150, 200, 50, "main"}, {getMainCommandLineGeometry()})
      assert.is_false(first.placed)

      container:move(120, 60)
      assert.are.same({120, 160, 200, 50, "main"}, {getMainCommandLineGeometry()})
      -- Hiding the one without the line leaves it where the other put it
      first:hide()
      assert.are.same({120, 160, 200, 50, "main"}, {getMainCommandLineGeometry()})
      second:hide()
      assert.is_nil(getMainCommandLineGeometry())
    end)

    it("puts the line back in the footer as it is deleted", function()
      Geyser.MainCommandLine:new({name = "mclGeyserDeleted" .. suffix, x = 0, y = 0, width = 300, height = 40}, container)
      assert.is_truthy(getMainCommandLineGeometry())
      container:delete()
      assert.is_nil(getMainCommandLineGeometry())
      container = Geyser.Container:new({name = "mclContainer" .. suffix, x = 100, y = 50, width = 400, height = 200})
    end)
  end)
end)

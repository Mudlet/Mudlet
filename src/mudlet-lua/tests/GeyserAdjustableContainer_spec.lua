-- deleteLabel() leaves the widget to a deferred delete that cannot run until the
-- whole suite is over, so its callbacks, and the containers they hold, are let go here
local realDeleteLabel
setup(function()
  local globals = package.loaded._G
  realDeleteLabel = globals.deleteLabel
  local clearers = {globals.setLabelClickCallback, globals.setLabelDoubleClickCallback, globals.setLabelReleaseCallback,
                    globals.setLabelMoveCallback, globals.setLabelWheelCallback, globals.setLabelOnEnter, globals.setLabelOnLeave}
  globals.deleteLabel = function(name, ...)
    for _, clear in ipairs(clearers) do
      pcall(clear, name, nil)
    end
    return realDeleteLabel(name, ...)
  end
end)

teardown(function()
  package.loaded._G.deleteLabel = realDeleteLabel
end)

describe("Tests functionality of Adjustable.Container", function()
  describe("Tests the functionality of Adjustable.Container:addConnectMenu", function()
    local testContainer

    before_each(function()
      -- Create a fresh AdjustableContainer for each test
      testContainer = Adjustable.Container:new({
        name = "testAdjustableContainer",
        x = 0,
        y = 0,
        width = "200px",
        height = "200px",
        autoLoad = false,
        autoSave = false
      })
    end)

    after_each(function()
      -- deleting rather than hiding keeps the container, its right click menu
      -- and the submenu addConnectMenu builds out of every later spec file
      if testContainer and Geyser.windowList.testAdjustableContainer == testContainer then
        testContainer:delete()
      end
      testContainer = nil
    end)

    it("should successfully add connect menu on first call", function()
      -- Should not error on first call
      assert.has_no.errors(function()
        testContainer:addConnectMenu()
      end)

      -- Verify the menu was created
      local connectMenu = testContainer.adjLabel:findMenuElement("Connect To: ")
      assert.is_not_nil(connectMenu)
    end)

    it("should handle multiple calls without error (issue #6318)", function()
      -- This tests the fix for issue #6318 where calling addConnectMenu()
      -- multiple times would cause script errors
      assert.has_no.errors(function()
        testContainer:addConnectMenu()
        testContainer:addConnectMenu()
        testContainer:addConnectMenu()
      end)

      -- Verify the menu still exists and wasn't duplicated
      local connectMenu = testContainer.adjLabel:findMenuElement("Connect To: ")
      assert.is_not_nil(connectMenu)
    end)

    it("should be idempotent - multiple calls should have no observable effect", function()
      -- Call once
      testContainer:addConnectMenu()
      local menuAfterFirstCall = testContainer.rCLabel.MenuItems

      -- Count menu items after first call
      local countAfterFirst = #menuAfterFirstCall

      -- Call again
      testContainer:addConnectMenu()
      local menuAfterSecondCall = testContainer.rCLabel.MenuItems

      -- Count menu items after second call
      local countAfterSecond = #menuAfterSecondCall

      -- The menu should not have grown - it should be the same
      assert.equals(countAfterFirst, countAfterSecond)
    end)

    it("should create the Disconnect menu item", function()
      testContainer:addConnectMenu()

      -- Verify the Disconnect menu was also created
      local disconnectMenu = testContainer.adjLabel:findMenuElement("Disconnect ")
      assert.is_not_nil(disconnectMenu)
    end)

    it("should create the border direction submenu items", function()
      testContainer:addConnectMenu()

      -- Verify the submenu items for connecting to borders were created
      local topMenu = testContainer.adjLabel:findMenuElement("Connect To: .top")
      local bottomMenu = testContainer.adjLabel:findMenuElement("Connect To: .bottom")
      local leftMenu = testContainer.adjLabel:findMenuElement("Connect To: .left")
      local rightMenu = testContainer.adjLabel:findMenuElement("Connect To: .right")

      assert.is_not_nil(topMenu)
      assert.is_not_nil(bottomMenu)
      assert.is_not_nil(leftMenu)
      assert.is_not_nil(rightMenu)
    end)
  end)

  describe("Tests the functionality of Adjustable.Container:new", function()
    it("creates an adjustable container with certain defaults if called with no constraints", function()
      local ac = Adjustable.Container:new({
        name = "testContainer",
        autoLoad = false,
        autoSave = false
      })

      assert.equals("table", type(ac))
      assert.equals("testContainer", ac.name)
      assert.is_not_nil(ac.adjLabel)
      assert.is_not_nil(ac.Inside)
      assert.equals(false, ac.minimized)
      assert.equals(false, ac.locked)
      assert.equals(10, ac.padding)
      assert.equals("standard", ac.lockStyle)
      local lockText = loadTranslations("AdjustableContainer").lock.message
      assert.equals(lockText, ac.lockLabel.txt:sub(-#lockText), "the menu texts are not the translated ones")
      -- the title bar is a drag handle, the close button is a button
      assert.equals("text", getLabelAccessibleRole(ac.adjLabel.name))
      assert.equals("button", getLabelAccessibleRole(ac.exitLabel.name))

      ac:delete()
    end)

    -- registered before new() so a constructor that raises part way still
    -- takes its half built container out of Geyser
    local function deleteOnFinish(name)
      finally(function()
        if Geyser.windowList[name] then
          Geyser.windowList[name]:delete()
        end
      end)
    end

    it("comes up collapsed to its title bar when created minimized", function()
      deleteOnFinish("testMinimizedContainer")
      local ac = Adjustable.Container:new({
        name = "testMinimizedContainer",
        x = 0, y = 0, width = 200, height = 200,
        minimized = true,
        autoLoad = false,
        autoSave = false
      })

      assert.is_true(ac.minimized)
      assert.equals(tonumber(ac.buttonsize) + 10, ac:get_height())
      assert.is_true(ac.Inside.hidden)
      ac:restore()
      assert.equals(200, ac:get_height())
    end)

    it("comes up collapsed and locked when created minimized and locked", function()
      deleteOnFinish("testMinimizedLockedContainer")
      local ac = Adjustable.Container:new({
        name = "testMinimizedLockedContainer",
        x = 0, y = 0, width = 200, height = 200,
        minimized = true,
        locked = true,
        autoLoad = false,
        autoSave = false
      })

      assert.equals(tonumber(ac.buttonsize) + 10, ac:get_height())
      assert.is_true(ac.locked)
      assert.is_false(windowVisible(ac.exitLabel.name))
      assert.is_false(windowVisible(ac.minimizeLabel.name))
      ac:restore()
      assert.equals(200, ac:get_height())
      assert.is_false(windowVisible(ac.exitLabel.name))
    end)

    it("is created with its untranslated menu texts when the translations cannot be found, looking only once", function()
      local realLocale, realLoadTranslations = Adjustable.Container.Locale, _G.loadTranslations
      local names = {"testUntranslatedContainer", "testUntranslatedContainer2"}
      finally(function()
        Adjustable.Container.Locale, _G.loadTranslations = realLocale, realLoadTranslations
        if Geyser.Label.closeAllTimer then
          killTimer(Geyser.Label.closeAllTimer)
          Geyser.Label.closeAllTimer = nil
        end
        for _, name in ipairs(names) do
          if Geyser.windowList[name] then
            Geyser.windowList[name]:delete()
          end
        end
      end)
      local loads = 0
      Adjustable.Container.Locale = nil
      _G.loadTranslations = function()
        loads = loads + 1
        return nil, "unable to find 'mudlet-lua.json'"
      end

      local created = {}
      for _, name in ipairs(names) do
        created[#created + 1] = Adjustable.Container:new({name = name, x = 0, y = 0, width = 200, height = 200, autoLoad = false, autoSave = false})
      end

      assert.equals(1, loads)
      for _, container in ipairs(created) do
        assert.equals("lock", container.lockLabel.txt:match("</font>(.*)$"))
        assert.equals("custom", container.customItemsLabel.txt:match("</font>(.*)$"))
        container:addConnectMenu()
        assert.is_not_nil(container.adjLabel:findMenuElement("Connect To: "))
        container:onEnterAtt()
        assert.equals("<center>" .. container:validAttachPositions()[1], container.att[1].message)
      end
    end)
  end)

  -- Geometry, visibility and title readback, asserted on the widgets the
  -- container builds rather than on its bookkeeping alone.
  describe("Adjustable.Container widget state", function()
    local container
    local topLevelBefore

    local function geometry(name)
      local x, y, width, height = getWindowGeometry(name)
      return {x = x, y = y, width = width, height = height}
    end

    -- Every top level Geyser object registered since this spec's container was
    -- built. Snapshotting rather than matching on the container's name catches
    -- leaks whatever they are called, such as the menu's "More..." labels.
    local function newTopLevelObjects()
      local new = {}
      for name in pairs(Geyser.windowList) do
        if not topLevelBefore[name] then
          new[#new + 1] = name
        end
      end
      table.sort(new)
      return new
    end

    before_each(function()
      topLevelBefore = {}
      for name in pairs(Geyser.windowList) do
        topLevelBefore[name] = true
      end
      container = Adjustable.Container:new({
        name = "gasContainer",
        x = 20,
        y = 30,
        width = 200,
        height = 200,
        autoLoad = false,
        autoSave = false,
      })
    end)

    after_each(function()
      -- a delete that throws must not skip the sweep below, or it strands the
      -- container and its menu labels for the rest of the suite
      local deleted, deleteError = true, nil
      if container and Geyser.windowList.gasContainer == container then
        deleted, deleteError = pcall(function() container:delete() end)
      end
      container = nil
      -- the whole suite shares one Lua state, so anything left registered here
      -- would follow later spec files around: sweep it, but report it rather
      -- than quietly repairing a delete that stopped cleaning up after itself
      local leftovers = newTopLevelObjects()
      for _, name in ipairs(leftovers) do
        local object = Geyser.windowList[name]
        if object then
          object:delete()
        end
      end
      Adjustable.Container.all.gasContainer = nil
      local index = table.index_of(Adjustable.Container.all_windows, "gasContainer")
      if index then
        table.remove(Adjustable.Container.all_windows, index)
      end
      -- the delete throwing is the root cause, so report it ahead of the leak
      -- it would have caused
      if not deleted then
        error(deleteError)
      end
      assert.are.same({}, leftovers)
    end)

    -- #9568: add() puts the child in the Inside container, but there was no
    -- remove() override, so removal reached only the outer container's own
    -- lists. The child stayed tracked by Inside, and a later delete() on the
    -- container destroyed it along with the children it really did own.
    it("stops tracking a child that was removed from it", function()
      local child = Geyser.MiniConsole:new({name = "gasRemovedChild"}, container)
      assert.is_truthy(container.Inside.windowList.gasRemovedChild, "setup: the child never reached the Inside container")

      container:remove(child)

      assert.is_nil(container.Inside.windowList.gasRemovedChild, "the Inside container still tracks a child that was removed")
      assert.is_nil(container.windowList.gasRemovedChild)

      child:delete()
    end)

    it("puts its backdrop label over the container's geometry", function()
      assert.are.equal("label", windowType("gasContaineradjLabel"))
      assert.are.same({x = 20, y = 30, width = 200, height = 200}, geometry("gasContaineradjLabel"))
      assert.is_true(windowVisible("gasContaineradjLabel"))
    end)

    it("drags its labels along when the container moves and resizes", function()
      container:move(60, 70)
      container:resize(100, 120)
      assert.are.same({x = 60, y = 70, width = 100, height = 120}, geometry("gasContaineradjLabel"))
    end)

    it("puts a child inside the padding and below the title bar", function()
      Geyser.Label:new({name = "gasChild", x = 0, y = 0, width = "100%", height = "100%"}, container)
      -- padding on the left and right, twice that at the top to leave room for
      -- the title bar
      assert.are.equal(10, container.padding)
      assert.are.same({x = 30, y = 50, width = 180, height = 170}, geometry("gasChild"))
    end)

    it("setPadding moves and resizes the children", function()
      Geyser.Label:new({name = "gasPaddedChild", x = 0, y = 0, width = "100%", height = "100%"}, container)
      container:setPadding(30)
      assert.are.equal(30, container.padding)
      assert.are.same({x = 50, y = 90, width = 140, height = 110}, geometry("gasPaddedChild"))
    end)

    it("setPadding refuses a negative, non-numeric or huge padding and leaves the container usable", function()
      Geyser.Label:new({name = "gasBadPaddingChild", x = 0, y = 0, width = "100%", height = "100%"}, container)
      -- 25 rather than the default 10, so that falling back to the default shows
      assert.is_true(container:setPadding(25))
      -- 1e305 and up overflow to inf when rounded to 4 decimal places; the extra pass is setPadding(nil)
      local paddings = {-5, "nonsense", false, 0 / 0, "nan", math.huge, "inf", 1e20, 1e13, 1e305, "1e305", 1.7e308}
      for i = 1, #paddings + 1 do
        local padding = paddings[i]
        local ok, message
        assert.has_no.errors(function() ok, message = container:setPadding(padding) end)
        assert.is_nil(ok, tostring(padding))
        assert.is_truthy(message:find("padding as a number of 0 or more and below 1e13 expected", 1, true))
        assert.are.equal(25, container.padding, tostring(padding))
        container:move(20, 30)
        container:unlockContainer()
        assert.are.same({x = 45, y = 80, width = 150, height = 125}, geometry("gasBadPaddingChild"))
      end
    end)

    it("ignores an invalid padding given to new() and says so", function()
      local messages = {}
      -- busted runs a spec in its own environment, so the stub has to go into _G to reach Geyser
      local realDebugc = _G.debugc
      _G.debugc = function(message) messages[#messages + 1] = message end
      finally(function() _G.debugc = realDebugc end)
      for _, padding in ipairs({-5, "nonsense", math.huge}) do
        local made
        assert.has_no.errors(function()
          made = Adjustable.Container:new({name = "gasBadNewPadding", x = 20, y = 30, width = 200, height = 200,
                                           padding = padding, autoLoad = false, autoSave = false})
        end)
        Geyser.Label:new({name = "gasBadNewPaddingChild", x = 0, y = 0, width = "100%", height = "100%"}, made)
        assert.are.equal(10, made.padding)
        made:unlockContainer()
        assert.are.same({x = 30, y = 50, width = 180, height = 170}, geometry("gasBadNewPaddingChild"))
        made:delete()
        assert.is_truthy(table.concat(messages, "\n"):find("ignored the invalid padding " .. tostring(padding), 1, true), table.concat(messages, "\n"))
      end
    end)

    it("setPadding takes a padding too small to print without an exponent", function()
      Geyser.Label:new({name = "gasTinyPaddingChild", x = 0, y = 0, width = "100%", height = "100%"}, container)
      for _, padding in ipairs({"0.00001", 0.00001}) do
        assert.has_no.errors(function() assert.is_true(container:setPadding(padding)) end)
        assert.are.equal(0, container.padding)
        container:move(20, 30)
        container:unlockContainer()
        assert.are.same({x = 20, y = 30, width = 200, height = 200}, geometry("gasTinyPaddingChild"))
      end
      container:setPadding(10)
    end)

    it("hides and shows every widget it owns", function()
      container:hide()
      assert.is_false(windowVisible("gasContaineradjLabel"))
      container:show()
      assert.is_true(windowVisible("gasContaineradjLabel"))
    end)

    it("writes the title onto the backdrop label", function()
      container:setTitle("My Title", "red", "c")
      local text = getLabelText("gasContaineradjLabel")
      assert.is_truthy(text:find("My Title", 1, true))
      assert.is_truthy(text:find("color: #ff0000", 1, true))
      assert.is_truthy(text:find('align="center"', 1, true))
      assert.are.equal("My Title", container.titleText)
    end)

    it("titles itself after its name to begin with", function()
      assert.are.equal("gasContainer - Adjustable Container", container.titleText)
      assert.is_truthy(getLabelText("gasContaineradjLabel"):find("gasContainer - Adjustable Container", 1, true))
    end)

    it("stops drawing the title while the container is locked", function()
      container:setTitle("before lock")
      assert.is_truthy(getLabelText("gasContaineradjLabel"):find("before lock", 1, true))
      -- the standard lock style clears the title bar so the container reads as
      -- locked down
      container:lockContainer()
      assert.is_true(container.locked)
      assert.is_nil(getLabelText("gasContaineradjLabel"):find("before lock", 1, true))
      container:setTitle("after lock")
      assert.are.equal("after lock", container.titleText)
      assert.is_nil(getLabelText("gasContaineradjLabel"):find("after lock", 1, true))
      -- unlocking redraws the title that was stored while locked
      container:unlockContainer()
      assert.is_false(container.locked)
      assert.is_truthy(getLabelText("gasContaineradjLabel"):find("after lock", 1, true))
    end)

    it("shrinks to the title bar when minimized and grows back when restored", function()
      container:minimize()
      assert.is_true(container.minimized)
      local minimized = geometry("gasContaineradjLabel")
      assert.are.equal(200, minimized.width)
      assert.is_true(minimized.height < 200)
      -- buttonsize is stored as a string, hence the conversion
      assert.are.equal(tonumber(container.buttonsize) + 10, minimized.height)
      container:restore()
      assert.is_false(container.minimized)
      assert.are.same({x = 20, y = 30, width = 200, height = 200}, geometry("gasContaineradjLabel"))
    end)

    it("keeps the height to restore to when minimized twice", function()
      container:minimize()
      local origh = container.origh
      container:minimize()
      assert.are.equal(origh, container.origh)
      assert.is_true(container.Inside.hidden)
      assert.are.equal(tonumber(container.buttonsize) + 10, geometry("gasContaineradjLabel").height)
      container:restore()
      assert.is_false(container.minimized)
      assert.are.same({x = 20, y = 30, width = 200, height = 200}, geometry("gasContaineradjLabel"))
    end)

    it("minimizes and restores when its minimized flag is truthy but not true", function()
      container.minimized = 1
      container:minimize()
      assert.is_true(container.minimized)
      assert.are.equal(tonumber(container.buttonsize) + 10, geometry("gasContaineradjLabel").height)
      container:restore()
      assert.are.equal(200, geometry("gasContaineradjLabel").height)
    end)

    it("minimizes from its button and locks when its minimized flag is truthy but not true", function()
      container.minimized = 1
      container:onClickMin()
      assert.is_true(container.minimized)
      assert.are.equal(tonumber(container.buttonsize) + 10, geometry("gasContaineradjLabel").height)
      container:onClickMin()
      assert.are.equal(200, geometry("gasContaineradjLabel").height)
      container.minimized = 1
      container:lockContainer()
      assert.is_true(container.locked)
    end)

    it("titles itself after its name again after resetTitle", function()
      container:setTitle("My Title", "red", "c")
      container:resetTitle()
      assert.are.equal("gasContainer - Adjustable Container", container.titleText)
      -- back to what the constructor produced, colour and alignment included
      assert.are.equal("grey", container.titleTxtColor)
      assert.are.equal("l", container.titleFormat)
      local text = getLabelText("gasContaineradjLabel")
      assert.is_truthy(text:find("gasContainer - Adjustable Container", 1, true))
      assert.is_truthy(text:find("color: " .. Geyser.Color.hex("grey"), 1, true))
    end)

    it("deletes the container and its backdrop label", function()
      container:delete()
      assert.is_nil(getWindowGeometry("gasContaineradjLabel"))
      assert.is_nil(getWindowGeometry("gasContainerexitLabel"))
      assert.is_nil(Geyser.windowList.gasContainer)
    end)

    it("takes its right click menu labels and its registration with it", function()
      -- menu labels are registered as top level Geyser objects rather than as
      -- children of the menu, so the cascade reaches them only through the menu
      local menuLabelName = container.lockLabel.name
      local lockStyleLabelName = container.adjLabel:findMenuElement("lockStylesLabel.standard").name
      assert.is_not_nil(Geyser.windowList[menuLabelName])
      assert.is_not_nil(Geyser.windowList[lockStyleLabelName])
      container:delete()
      -- listed by name: a leaked Geyser object prints as the whole widget tree
      assert.are.same({}, newTopLevelObjects())
      assert.is_nil(getWindowGeometry(menuLabelName))
      assert.is_nil(getWindowGeometry(lockStyleLabelName))
      assert.is_nil(Adjustable.Container.all.gasContainer)
      assert.is_nil(table.index_of(Adjustable.Container.all_windows, "gasContainer"))
    end)

    it("leaves the menu labels of a same named container that replaced it", function()
      local stale = Adjustable.Container:new({name = "gasReplaced", x = 0, y = 0, width = 100, height = 100, autoLoad = false, autoSave = false})
      local live = Adjustable.Container:new({name = "gasReplaced", x = 0, y = 0, width = 100, height = 100, autoLoad = false, autoSave = false})
      finally(function() live:delete() end)
      stale:delete()
      local lock = live.lockLabel
      assert.are.equal(lock, lock.container.windowList[lock.name])
      assert.is_not_nil(getWindowGeometry(lock.name))
    end)

    it("takes the attach labels its attach menu left out with it", function()
      local attLabel = container.attLabel
      local attachLabels = {}
      for _, label in pairs(attLabel.MenuLabels) do
        attachLabels[#attachLabels + 1] = label.name
      end
      -- onEnterAtt lists only the borders the container can attach to
      attLabel.nestedLabels = {attLabel.nestedLabels[1]}
      container:delete()
      for _, name in ipairs(attachLabels) do
        assert.is_nil(getWindowGeometry(name))
      end
    end)

    it("takes the menu labels of a container inside a user window with it", function()
      -- menu labels of a container in a user window are registered in that
      -- window's list rather than in Geyser.windowList
      local userWindow = Geyser.UserWindow:new({name = "gasUserWindow", x = 0, y = 0, width = 300, height = 300})
      finally(function()
        -- a user window gets a root container of its own, which is what has to
        -- go for the window and everything in it to be cleaned up
        local root = Geyser.windowList.gasUserWindowContainer
        if root then
          root:delete()
        end
      end)
      local inWindow = Adjustable.Container:new({
        name = "gasInUserWindow",
        x = 0, y = 0, width = 100, height = 100,
        autoLoad = false,
        autoSave = false,
      }, userWindow)
      local menuLabelName = inWindow.lockLabel.name
      assert.is_not_nil(getWindowGeometry(menuLabelName))
      inWindow:delete()
      assert.is_nil(getWindowGeometry(menuLabelName))
    end)

    it("takes its autosave handler with it", function()
      local saving = Adjustable.Container:new({
        name = "gasSavingContainer",
        x = 0, y = 0, width = 100, height = 100,
        autoLoad = false,
      })
      local handler = saving.autoSaveHandler
      assert.is_not_nil(handler)
      saving:delete()
      -- left registered, the handler would write a deleted container's geometry
      -- back out at exit, over whatever took its name in the meantime
      assert.is_nil(saving.autoSaveHandler)
      -- killAnonymousEventHandler answers falsy for an id it no longer holds,
      -- which is how a killed registration is told apart from a blanked field
      assert.is_falsy(killAnonymousEventHandler(handler))
      assert.is_false(saving.autoSave)
    end)

    it("leaves another adjustable container's registration alone", function()
      local other = Adjustable.Container:new({
        name = "gasOtherContainer",
        x = 0, y = 0, width = 100, height = 100,
        autoLoad = false,
        autoSave = false,
      })
      finally(function()
        if Geyser.windowList.gasOtherContainer == other then
          other:delete()
        end
      end)
      local otherMenuLabelName = other.lockLabel.name
      container:delete()
      assert.are.equal(other, Adjustable.Container.all.gasOtherContainer)
      assert.is_not_nil(table.index_of(Adjustable.Container.all_windows, "gasOtherContainer"))
      assert.are.equal(other.lockLabel, Geyser.windowList[otherMenuLabelName])
      assert.is_not_nil(getWindowGeometry(otherMenuLabelName))
      other:delete()
    end)
  end)

  -- Adjustable.Container.Attached is keyed by container name, so two live
  -- containers sharing a name land on the same key. resetBorder/adjustBorder
  -- walk those entries to work out how much border to reserve, so a container
  -- that is still attached but no longer registered loses its reservation and
  -- the main console is drawn underneath it.
  describe("Tests the functionality of Adjustable.Container:attachToBorder/detach", function()
    local containers
    local borderBefore
    local otherBordersBefore

    local function make(name, width)
      local container = Adjustable.Container:new({
        name = name,
        x = 0, y = 0, width = width, height = 100,
        autoLoad = false,
        autoSave = false,
      })
      containers[#containers + 1] = container
      return container
    end

    before_each(function()
      containers = {}
      borderBefore = getBorderLeft()
      otherBordersBefore = {top = getBorderTop(), right = getBorderRight(), bottom = getBorderBottom()}
    end)

    -- Deliberately same named containers share their children's names too, so
    -- the one that still holds the registration is deleted first and takes the
    -- widgets with it; the superseded one is then deleted for its own event
    -- handlers and bookkeeping, which nothing else would clear.
    after_each(function()
      for index = #containers, 1, -1 do
        local container = containers[index]
        if container.attached then
          container:detach()
        end
        container:delete()
      end
      containers = {}
      setBorderLeft(borderBefore)
      setBorderTop(otherBordersBefore.top)
      setBorderRight(otherBordersBefore.right)
      setBorderBottom(otherBordersBefore.bottom)
      assert.is_nil(Adjustable.Container.Attached.left.gasAttachPlain)
      assert.is_nil(Adjustable.Container.Attached.left.gasAttachName)
      assert.is_nil(Adjustable.Container.Attached.left.gasDetachName)
      assert.is_nil(Adjustable.Container.Attached.left.gasDetachFresh)
      assert.is_nil(Adjustable.Container.Attached.left.gasAttachKeep)
      assert.is_nil(Adjustable.Container.Attached.left.gasAttachKeepName)
      assert.is_nil(Adjustable.Container.Attached.left.gasAttachKeepBad)
      assert.is_nil(Adjustable.Container.Attached.left.gasAttachCaseNew)
    end)

    it("attaches a minimized container to its border again when it is restored", function()
      local container = make("gasAttachMinRestore", 200)
      assert.is_true(container:attachToBorder("left"))
      container:minimize()
      assert.is_falsy(container.attached)
      assert.is_true(getBorderLeft() < 200)

      container:restore()
      assert.are.equal("left", container.attached)
      assert.is_true(getBorderLeft() >= 200)
    end)

    it("attaches a container hidden and then minimized to its border again when it is shown and restored", function()
      local container = make("gasAttachHideMin", 200)
      assert.is_true(container:attachToBorder("left"))
      container:hide()
      container:minimize()
      container:show()
      assert.is_falsy(container.attached)

      container:restore()
      assert.are.equal("left", container.attached)
      assert.is_true(getBorderLeft() >= 200)
    end)

    it("stops answering window resizes once a container hidden while attached is minimized", function()
      local container = make("gasAttachHideMinHandler", 200)
      assert.is_true(container:attachToBorder("left"))
      container:hide()
      assert.is_number(container.resizeHandlerID)
      container:minimize()
      assert.is_nil(container.resizeHandlerID)
    end)

    it("leaves a container detached on restore once detach() was called while minimized", function()
      local container = make("gasAttachMinDetach", 200)
      assert.is_true(container:attachToBorder("left"))
      container:minimize()
      container:detach()

      container:restore()
      assert.is_falsy(container.attached)
    end)

    it("leaves a container detached on restore once it was moved away from its border", function()
      local container = make("gasAttachMinMoved", 200)
      assert.is_true(container:attachToBorder("left"))
      container:minimize()
      container:move("60%", nil)

      container:restore()
      assert.is_falsy(container.attached)
    end)

    -- each fractional edge rounds the way the widget's does, so the border ends
    -- where the widget does and neither overlaps the other
    for _, case in ipairs({
      {where = "left", cons = function() return {x = 0, y = 0, width = "300.5px", height = 100} end},
      {where = "top", cons = function() return {x = 0, y = 0, width = 100, height = "100.5px"} end},
      {where = "right", cons = function()
        return {x = (getMainWindowSize() - 300.5) .. "px", y = 0, width = "300.5px", height = 100}
      end},
      {where = "bottom", cons = function()
        local _, height = getMainWindowSize()
        return {x = 0, y = (height - 100.5) .. "px", width = 100, height = "100.5px"}
      end},
    }) do
      it("reserves the " .. case.where .. " border up to the widget's rounded edge", function()
        local getter = _G["getBorder" .. string.title(case.where)]
        local cons = case.cons()
        cons.name = "gasAttachHalf" .. case.where
        cons.attachedMargin = 0
        cons.autoLoad, cons.autoSave = false, false
        local container = Adjustable.Container:new(cons)
        containers[#containers + 1] = container
        container:attachToBorder(case.where)
        local widget = {getWindowGeometry(cons.name .. "adjLabel")}
        local winw, winh = getMainWindowSize()
        local edge = ({
          left = widget[1] + widget[3],
          top = widget[2] + widget[4],
          right = winw - widget[1],
          bottom = winh - widget[2],
        })[case.where]
        assert.are.equal(edge, getter())
      end)
    end

    it("reserves a border while attached and gives it back on detach", function()
      local container = make("gasAttachPlain", 200)
      container:attachToBorder("left")
      assert.are.equal("left", container.attached)
      assert.are.equal(container.borderSize, getBorderLeft())
      assert.are.equal(container, Adjustable.Container.Attached.left.gasAttachPlain)
      container:detach()
      assert.is_false(container.attached)
      assert.is_nil(container.resizeHandlerID)
      assert.is_nil(Adjustable.Container.Attached.left.gasAttachPlain)
      assert.are.equal(0, getBorderLeft())
    end)

    -- handing the border back raises a resize event, which a container with no recorded size would answer
    it("gives the border back when detached before any resize event reached it", function()
      local container = make("gasDetachFresh", 200)
      container:attachToBorder("left")
      assert.is_nil(container.old_w_value)
      container:detach()
      assert.are.equal(borderBefore, getBorderLeft())
    end)

    it("detaches a same named container it takes the registration from", function()
      local first = make("gasAttachName", 200)
      local second = make("gasAttachName", 400)
      first:attachToBorder("left")
      assert.are.equal(first.borderSize, getBorderLeft())
      second:attachToBorder("left")
      assert.are.equal(second, Adjustable.Container.Attached.left.gasAttachName)
      assert.are.equal(second.borderSize, getBorderLeft())
      -- the superseded container must not be left believing it is attached
      -- while nothing reserves a border for it any more
      assert.is_false(first.attached)
      assert.is_nil(first.borderSize)
    end)

    it("leaves a same named container's reservation alone when a superseded one detaches", function()
      local first = make("gasDetachName", 200)
      local second = make("gasDetachName", 400)
      first:attachToBorder("left")
      second:attachToBorder("left")
      local reserved = getBorderLeft()
      first:detach()
      assert.are.equal(second, Adjustable.Container.Attached.left.gasDetachName)
      assert.are.equal("left", second.attached)
      assert.are.equal(reserved, getBorderLeft())
    end)

    it("accepts a border name in any case", function()
      local container = make("gasAttachCase", 200)
      assert.is_true(container:attachToBorder("Left"))
      assert.are.equal("left", container.attached)
      assert.is_number(container.resizeHandlerID)
      assert.are.equal(container, Adjustable.Container.Attached.left.gasAttachCase)
      assert.is_true(getBorderLeft() > 0)
      assert.are.equal(container.borderSize, getBorderLeft())
      assert.is_nil(Adjustable.Container.Attached.Left)
    end)

    it("reports an attachment that adjustBorder refuses", function()
      local far = make("gasAttachFar", 100)
      local ok, message = far:attachToBorder("right")
      assert.is_nil(ok)
      assert.is_truthy(message:find("too far from the right border", 1, true))
      assert.is_falsy(far.attached)
      assert.is_nil(far.resizeHandlerID)

      local minimized = make("gasAttachMinimized", 100)
      minimized:minimize()
      ok, message = minimized:attachToBorder("left")
      assert.is_nil(ok)
      assert.is_truthy(message:find("minimized or too far", 1, true))
      assert.is_falsy(minimized.attached)
      assert.is_nil(minimized.resizeHandlerID)
      assert.is_nil(Adjustable.Container.Attached.left.gasAttachMinimized)
    end)

    it("lets a hidden container take the border once it is shown", function()
      local container = make("gasAttachHidden", 150)
      container:hide()
      assert.is_true(container:attachToBorder("left"))
      assert.are.equal(borderBefore, getBorderLeft())
      assert.is_nil(Adjustable.Container.Attached.left.gasAttachHidden)
      container:show()
      assert.are.equal("left", container.attached)
      assert.are.equal(container.borderSize, getBorderLeft())
    end)

    it("refuses a hidden container that could not take the border when shown", function()
      local far = make("gasAttachHiddenFar", 100)
      far:move("60%", nil)
      far:hide()
      local ok, message = far:attachToBorder("left")
      assert.is_nil(ok)
      assert.is_truthy(message:find("too far from the left border", 1, true))
      assert.is_nil(far.hiddenAttached)

      local minimized = make("gasAttachHiddenMinimized", 100)
      minimized:minimize()
      minimized:hide()
      ok, message = minimized:attachToBorder("left")
      assert.is_nil(ok)
      assert.is_truthy(message:find("minimized", 1, true))
      assert.is_nil(minimized.hiddenAttached)
    end)

    it("refuses a container that has been deleted", function()
      local container = make("gasAttachDeleted", 150)
      container:delete()
      local ok, message = container:attachToBorder("left")
      assert.is_nil(ok)
      assert.is_truthy(message:find("deleted", 1, true))
      assert.is_falsy(container.attached)
      assert.is_nil(Adjustable.Container.Attached.left.gasAttachDeleted)
      assert.are.equal(borderBefore, getBorderLeft())
    end)

    it("refuses a container in a user window, whose borders are not the main window's", function()
      local userWindow = Geyser.UserWindow:new({name = "gasAttachUserWindow", x = 0, y = 0, width = 300, height = 300})
      local inWindow = Adjustable.Container:new({
        name = "gasAttachInUserWindow",
        x = 0, y = 0, width = 150, height = 100,
        autoLoad = false,
        autoSave = false,
      }, userWindow)
      finally(function()
        if inWindow.attached then
          inWindow:detach()
        end
        inWindow:delete()
        local root = Geyser.windowList.gasAttachUserWindowContainer
        if root then
          root:delete()
        end
      end)
      local ok, message = inWindow:attachToBorder("left")
      assert.is_nil(ok)
      assert.is_truthy(message:find("main window", 1, true))
      assert.is_falsy(inWindow.attached)
      assert.are.equal(borderBefore, getBorderLeft())
    end)

    it("offers no border to attach to for a container in a user window", function()
      local userWindow = Geyser.UserWindow:new({name = "gasAttachMenuUserWindow", x = 0, y = 0, width = 300, height = 300})
      local inWindow = Adjustable.Container:new({
        name = "gasAttachMenuInUserWindow",
        x = 0, y = 0, width = 150, height = 100,
        autoLoad = false,
        autoSave = false,
      }, userWindow)
      finally(function()
        inWindow:delete()
        local root = Geyser.windowList.gasAttachMenuUserWindowContainer
        if root then
          root:delete()
        end
      end)
      assert.are.same({}, inWindow:validAttachPositions())

      inWindow:onEnterAtt()

      assert.are.equal(0, #inWindow.attLabel.nestedLabels)
    end)

    it("lets go of the main window's border when moved into a user window", function()
      local container = make("gasAttachMovedToUserWindow", 150)
      local userWindow = Geyser.UserWindow:new({name = "gasAttachMovedUserWindow", x = 0, y = 0, width = 300, height = 300})
      finally(function()
        -- back out first, so that after_each deletes it rather than the root taking it along
        container:changeContainer(Geyser)
        local root = Geyser.windowList.gasAttachMovedUserWindowContainer
        if root then
          root:delete()
        end
      end)
      assert.is_true(container:attachToBorder("left"))

      container:changeContainer(userWindow)

      assert.is_falsy(container.attached)
      assert.is_nil(Adjustable.Container.Attached.left.gasAttachMovedToUserWindow)
      assert.are.equal(borderBefore, getBorderLeft())
    end)

    it("keeps its border when a move to another one is refused", function()
      local container = make("gasAttachKeep", 200)
      assert.is_true(container:attachToBorder("left"))
      local reserved, handler = getBorderLeft(), container.resizeHandlerID
      -- a border a script set, which nothing attached to the right has any claim on
      local rightBefore = getBorderRight()
      setBorderRight(37)
      finally(function() setBorderRight(rightBefore) end)

      local ok, message = container:attachToBorder("right")

      assert.is_nil(ok)
      assert.is_truthy(message:find("too far from the right border", 1, true))
      assert.are.equal("left", container.attached)
      assert.are.equal(container, Adjustable.Container.Attached.left.gasAttachKeep)
      assert.are.equal(handler, container.resizeHandlerID)
      assert.are.equal(reserved, getBorderLeft())
      assert.are.equal(37, getBorderRight())
    end)

    it("leaves a same named container attached when its own attach is refused", function()
      local minimized = make("gasAttachKeepName", 200)
      local live = make("gasAttachKeepName", 200)
      assert.is_true(live:attachToBorder("left"))
      local reserved = getBorderLeft()
      minimized:minimize()

      assert.is_nil((minimized:attachToBorder("left")))

      assert.are.equal("left", live.attached)
      assert.are.equal(live, Adjustable.Container.Attached.left.gasAttachKeepName)
      assert.are.equal(reserved, getBorderLeft())
    end)

    it("leaves a same named container attached when a minimized one's attach is refused", function()
      local minimized = make("gasAttachKeepNameMin", 200)
      minimized:minimize()
      local live = make("gasAttachKeepNameMin", 200)
      assert.is_true(live:attachToBorder("left"))
      local reserved = getBorderLeft()

      assert.is_nil((minimized:attachToBorder("left")))

      assert.are.equal("left", live.attached)
      assert.are.equal(live, Adjustable.Container.Attached.left.gasAttachKeepNameMin)
      assert.are.equal(reserved, getBorderLeft())
    end)

    it("takes the new border when shown after a resize handler hides it mid-move", function()
      local container = make("gasAttachHiddenMidMove", 200)
      assert.is_true(container:attachToBorder("left"))
      local topBefore, bottomBefore = getBorderTop(), getBorderBottom()
      local hider = registerAnonymousEventHandler("sysWindowResizeEvent", function() container:hide() end)
      finally(function()
        killAnonymousEventHandler(hider)
        setBorderTop(topBefore)
        setBorderBottom(bottomBefore)
      end)

      assert.is_true(container:attachToBorder("top"))
      killAnonymousEventHandler(hider)

      assert.is_falsy(container.attached)
      assert.are.equal("top", container.hiddenAttached)
      assert.is_nil(Adjustable.Container.Attached.left.gasAttachHiddenMidMove)
      assert.is_nil(Adjustable.Container.Attached.top and Adjustable.Container.Attached.top.gasAttachHiddenMidMove)
      assert.are.equal(borderBefore, getBorderLeft())
      assert.are.equal(topBefore, getBorderTop())
      container:show()
      assert.are.equal("top", container.attached)
    end)

    it("ends detached when a resize handler moves it out of reach mid-move", function()
      local container = make("gasAttachMovedMidMove", 200)
      assert.is_true(container:attachToBorder("left"))
      local topBefore, bottomBefore = getBorderTop(), getBorderBottom()
      local mover = registerAnonymousEventHandler("sysWindowResizeEvent", function()
        Geyser.Container.move(container, nil, "60%")
      end)
      finally(function()
        killAnonymousEventHandler(mover)
        setBorderTop(topBefore)
        setBorderBottom(bottomBefore)
      end)

      local ok, message = container:attachToBorder("top")

      assert.is_nil(ok)
      assert.is_truthy(message:find("too far from the top border", 1, true))
      assert.is_falsy(container.attached)
      assert.is_nil(container.resizeHandlerID)
      assert.are.equal(borderBefore, getBorderLeft())
      assert.are.equal(topBefore, getBorderTop())
    end)

    it("stays attached when asked for a border that does not exist", function()
      local container = make("gasAttachKeepBad", 200)
      assert.is_true(container:attachToBorder("left"))
      local reserved = getBorderLeft()
      for _, border in ipairs({"middle", 5}) do
        local ok, message = container:attachToBorder(border)
        assert.is_nil(ok)
        assert.is_truthy(message:find('"top", "bottom", "left" or "right" expected', 1, true))
      end
      assert.is_nil((container:attachToBorder(nil)))
      assert.are.equal("left", container.attached)
      assert.are.equal(container, Adjustable.Container.Attached.left.gasAttachKeepBad)
      assert.are.equal(reserved, getBorderLeft())
    end)

    it("attaches to a border named in any case when created", function()
      local container = Adjustable.Container:new({
        name = "gasAttachCaseNew",
        x = 0, y = 0, width = 200, height = 100,
        attached = "Left",
        autoLoad = false,
        autoSave = false,
      })
      containers[#containers + 1] = container
      assert.are.equal("left", container.attached)
      assert.is_number(container.resizeHandlerID)
      assert.are.equal(container, Adjustable.Container.Attached.left.gasAttachCaseNew)
      assert.are.equal(container.borderSize, getBorderLeft())
    end)

    it("refuses a border that does not exist and stays detached", function()
      local container = make("gasAttachNowhere", 200)
      local ok, message = container:attachToBorder("middle")
      assert.is_nil(ok)
      assert.is_truthy(message:find('"top", "bottom", "left" or "right" expected', 1, true))
      assert.is_falsy(container.attached)
      assert.is_nil(Adjustable.Container.Attached.middle)
    end)
  end)
end)

-- The handlers Adjustable.Container hangs off its own labels. A real mouse is
-- what normally calls them, with the event table Mudlet builds for a label
-- callback ({button = ..., x = ..., y = ..., globalX = ..., globalY = ...}), so
-- these specs hand them that table directly and read back what they did.
describe("Tests the Adjustable.Container mouse handlers", function()
  local container
  local containerName = "gahContainer"

  local function mouseEvent(button, x, y)
    x, y = x or 5, y or 5
    return {button = button, buttons = {button}, x = x, y = y, globalX = x, globalY = y}
  end

  before_each(function()
    container = Adjustable.Container:new({
      name = containerName,
      x = 20, y = 30, width = 200, height = 200,
      autoLoad = false,
      autoSave = false,
    })
    -- Adjustable.Container keeps which edge is being dragged in one table
    -- shared by every container, and only a completed left click empties it,
    -- so start each spec from a released mouse rather than from whatever the
    -- last spec left mid-drag
    container:onClick(container.adjLabel, mouseEvent("LeftButton", 100, 100))
    container:onRelease(container.adjLabel, mouseEvent("LeftButton", 100, 100))
  end)

  after_each(function()
    -- onEnterAtt and the right click path both open a nest, which arms a timer
    -- that would fire on deleted labels seconds later
    if Geyser.Label.closeAllTimer then
      killTimer(Geyser.Label.closeAllTimer)
      Geyser.Label.closeAllTimer = nil
    end
    if container then
      -- and leave the drag state pointing at nothing rather than at a label
      -- about to be deleted: Adjustable.Container:reposition reads it. A locked
      -- container refuses the click, so unlock before making it
      if container.locked then
        container:unlockContainer()
      end
      container:onClick(container.adjLabel, mouseEvent("LeftButton", 100, 100))
      container:onRelease(container.adjLabel, mouseEvent("LeftButton", 100, 100))
      for _, label in ipairs({container.adjLabel, container.attLabel, container.rCLabel}) do
        if label then
          -- keyed by the label object, so an entry outlives the label
          Geyser.Label.scrollV[label] = nil
          Geyser.Label.scrollH[label] = nil
        end
      end
      container:deleteSaveFile()
      if Geyser.windowList[containerName] == container then
        container:delete()
      end
    end
    container = nil
    Adjustable.Container.all[containerName] = nil
    local index = table.index_of(Adjustable.Container.all_windows, containerName)
    if index then
      table.remove(Adjustable.Container.all_windows, index)
    end
  end)

  describe("Adjustable.Container:onClick and onRelease", function()
    it("raises the reposition event once a left click is let go of", function()
      local seen
      local handler = registerAnonymousEventHandler("AdjustableContainerRepositionFinish",
        function(_, name, width, height, x, y) seen = {name, width, height, x, y} end)
      finally(function() killAnonymousEventHandler(handler) end)

      container:onClick(container.adjLabel, mouseEvent("LeftButton"))
      container:onRelease(container.adjLabel, mouseEvent("LeftButton"))

      assert.is_table(seen)
      assert.are.same({containerName, container:get_width(), container:get_height(), container:get_x(), container:get_y()}, seen)
    end)

    it("stays quiet when the release was not of a left click", function()
      local raised = false
      local handler = registerAnonymousEventHandler("AdjustableContainerRepositionFinish", function() raised = true end)
      finally(function() killAnonymousEventHandler(handler) end)

      container:onClick(container.adjLabel, mouseEvent("LeftButton"))
      container:onRelease(container.adjLabel, mouseEvent("RightButton"))

      assert.is_false(raised)
    end)

    it("stays quiet for a label that was not the one clicked", function()
      local raised = false
      local handler = registerAnonymousEventHandler("AdjustableContainerRepositionFinish", function() raised = true end)
      finally(function() killAnonymousEventHandler(handler) end)

      container:onClick(container.adjLabel, mouseEvent("LeftButton"))
      container:onRelease(container.exitLabel, mouseEvent("LeftButton"))

      assert.is_false(raised)
    end)

    it("only raises the event once per click", function()
      local raises = 0
      local handler = registerAnonymousEventHandler("AdjustableContainerRepositionFinish", function() raises = raises + 1 end)
      finally(function() killAnonymousEventHandler(handler) end)

      container:onClick(container.adjLabel, mouseEvent("LeftButton"))
      container:onRelease(container.adjLabel, mouseEvent("LeftButton"))
      container:onRelease(container.adjLabel, mouseEvent("LeftButton"))

      assert.are.equal(1, raises)
    end)

    it("takes the grabbing hand back after the drag", function()
      container.adjLabel:setCursor("ClosedHand")
      container:onClick(container.adjLabel, mouseEvent("LeftButton"))
      container:onRelease(container.adjLabel, mouseEvent("LeftButton"))
      assert.are.equal("OpenHand", container.adjLabel.cursorShape)
    end)

    it("ignores a left click on a locked container that is on its own", function()
      local raised = false
      local handler = registerAnonymousEventHandler("AdjustableContainerRepositionFinish", function() raised = true end)
      finally(function() killAnonymousEventHandler(handler) end)

      container:lockContainer()
      container:onClick(container.adjLabel, mouseEvent("LeftButton"))
      container:onRelease(container.adjLabel, mouseEvent("LeftButton"))

      -- the click never registered, so there is no drag to finish
      assert.is_false(raised)
    end)
  end)

  describe("Adjustable.Container:onMove", function()
    it("turns the container's position into a percentage of the main window", function()
      local originalX, originalY = container:get_x(), container:get_y()

      container:onClick(container.adjLabel, mouseEvent("LeftButton"))
      container:onMove(container.adjLabel, mouseEvent("LeftButton"))

      -- the mouse has not actually moved between the two, so the container
      -- lands where it already was, but now expressed against the window
      assert.is_truthy(tostring(container.x):find("%%$"))
      assert.is_truthy(tostring(container.y):find("%%$"))
      assert.is_true(math.abs(container:get_x() - originalX) <= 1)
      assert.is_true(math.abs(container:get_y() - originalY) <= 1)
      -- moving does not touch the size, which is what tells this apart from
      -- the resize branch below
      assert.are.equal("200px", container.width)
      assert.are.equal("200px", container.height)
    end)

    it("shows the grabbing hand while the container is being dragged", function()
      container:onClick(container.adjLabel, mouseEvent("LeftButton"))
      container:onMove(container.adjLabel, mouseEvent("LeftButton"))
      assert.are.equal("ClosedHand", container.adjLabel.cursorShape)
    end)

    -- as in mudlet-headless, which has no main window to ask where the pointer is
    describe("when the pointer position is unknown", function()
      local realMousePosition
      before_each(function()
        realMousePosition = getMousePosition
        _G.getMousePosition = function() return nil, "the profile has no main window" end
      end)
      after_each(function()
        _G.getMousePosition = realMousePosition
      end)

      -- each event is against where the label is by then, as Qt reports it, so the
      -- label's own place has to be part of where the pointer is taken to be
      local function drag(grabX, grabY, steps, stepX)
        container:onClick(container.adjLabel, mouseEvent("LeftButton", grabX, grabY))
        container:onClick(container.adjLabel, mouseEvent("LeftButton", grabX, grabY))
        local pointerX = container.adjLabel:get_x() + grabX
        for _ = 1, steps do
          pointerX = pointerX + stepX
          container:onMove(container.adjLabel, mouseEvent("LeftButton", pointerX - container.adjLabel:get_x(), grabY))
        end
      end

      it("follows a drag of several steps", function()
        local originalX = container:get_x()
        drag(100, 100, 3, 10)
        assert.is_true(math.abs(container:get_x() - (originalX + 30)) <= 1, tostring(container:get_x() - originalX))
        assert.are.equal(200, container:get_width())
      end)

      it("follows a resize of several steps from the right edge", function()
        local originalX = container:get_x()
        drag(195, 100, 3, 10)
        assert.is_true(math.abs(container:get_width() - 230) <= 1, tostring(container:get_width()))
        assert.is_true(math.abs(container:get_x() - originalX) <= 1)
      end)

      -- one event only: its position is relative to the label, which has not moved yet
      local function dragEdge(grabX, grabY, moveX, moveY)
        container:onClick(container.adjLabel, mouseEvent("LeftButton", grabX, grabY))
        container:onClick(container.adjLabel, mouseEvent("LeftButton", grabX, grabY))
        container:onMove(container.adjLabel, mouseEvent("LeftButton", grabX + moveX, grabY + moveY))
      end

      local function near(expected, actual)
        assert.is_true(math.abs(expected - actual) <= 1, string.format("expected %s, got %s", expected, actual))
      end

      it("keeps the right edge put when the left edge is dragged past the minimum width", function()
        local right = container:get_x() + container:get_width()
        dragEdge(5, 100, 300, 0)
        near(75, container:get_width())
        near(right, container:get_x() + container:get_width())
      end)

      it("keeps the right edge put when the left edge is dragged past the window's edge", function()
        local right = container:get_x() + container:get_width()
        dragEdge(5, 100, -100, 0)
        near(0, container:get_x())
        near(right, container:get_x() + container:get_width())
      end)

      it("keeps the bottom edge put when the top edge is dragged past the minimum height", function()
        local bottom = container:get_y() + container:get_height()
        dragEdge(100, 2, 0, 300)
        near(25, container:get_height())
        near(bottom, container:get_y() + container:get_height())
      end)

      it("keeps the left edge put when the right edge is dragged past the window's edge", function()
        local left = container:get_x()
        local winw = getMainWindowSize()
        dragEdge(195, 100, winw, 0)
        near(left, container:get_x())
        near(winw, container:get_x() + container:get_width())
      end)

      -- a negative position would be read as one measured from the window's far edge
      it("keeps a container wider than the window at the window's left edge when dragged", function()
        local winw = getMainWindowSize()
        container:resize(winw + 100, nil)
        drag(100, 100, 1, 10)
        near(0, container:get_x())
      end)

      it("brings a container partly past the window's left edge back in when its bottom edge is dragged", function()
        local winw = getMainWindowSize()
        container:move(-(winw + 50), nil)
        near(-50, container:get_x())
        dragEdge(100, 195, 0, 10)
        near(0, container:get_x())
        near(200, container:get_width())
      end)

      it("keeps the right edge of a container partly past the window's left edge put when its left edge is dragged", function()
        local winw = getMainWindowSize()
        container:move(-(winw + 50), nil)
        dragEdge(5, 100, 10, 0)
        near(0, container:get_x())
        near(150, container:get_width())
      end)

      it("raises for an event with no position rather than guess one", function()
        container:onClick(container.adjLabel, mouseEvent("LeftButton", 100, 100))
        container:onClick(container.adjLabel, mouseEvent("LeftButton", 100, 100))
        assert.has_error(function()
          container:onMove(container.adjLabel, {button = "LeftButton", buttons = {"LeftButton"}})
        end)
      end)
    end)

    it("takes the cursor away again and moves nothing while locked", function()
      container.adjLabel:setCursor("OpenHand")
      container:lockContainer()

      container:onMove(container.adjLabel, mouseEvent("NoButton"))

      assert.are.equal(0, container.adjLabel.cursorShape)
      -- still the pixel position the constructor was given: a drag would have
      -- made it a percentage of the main window, whatever pixel that works out
      -- to. Geyser rewrites the plain number into "20px" when it constrains it
      assert.are.equal("20px", container.x)
    end)

    -- a click that lands within ten pixels of an edge grabs that edge, and the
    -- next click sees it and switches from moving to resizing
    it("resizes rather than moves when the drag started on an edge", function()
      container:onClick(container.adjLabel, mouseEvent("LeftButton", 5, 5))
      container:onClick(container.adjLabel, mouseEvent("LeftButton", 5, 5))
      container:onMove(container.adjLabel, mouseEvent("LeftButton", 5, 5))

      -- resizing rewrites the size as well as the position, where moving left
      -- the size alone
      assert.is_truthy(tostring(container.width):find("%%$"))
      assert.is_truthy(tostring(container.height):find("%%$"))
      -- the mouse did not move, so the left edge it grabbed stays where it was
      assert.is_true(math.abs(container:get_width() - 200) <= 1)
    end)

    describe("on a container that is not resizable", function()
      local realMousePosition
      before_each(function()
        realMousePosition = getMousePosition
      end)
      after_each(function()
        _G.getMousePosition = realMousePosition
      end)

      it("moves it rather than resizing it when the drag started on an edge", function()
        assert.is_true(container:setResizable(false))
        local originalX = container:get_x()
        local pointerX = 300
        _G.getMousePosition = function() return pointerX, 100 end

        container:onMove(container.adjLabel, mouseEvent("NoButton", 5, 50))
        container:onClick(container.adjLabel, mouseEvent("LeftButton", 5, 50))
        pointerX = pointerX + 30
        container:onMove(container.adjLabel, mouseEvent("LeftButton", 5, 50))

        assert.are.equal("200px", container.width)
        assert.are.equal("200px", container.height)
        assert.is_true(math.abs(container:get_x() - (originalX + 30)) <= 1)
      end)

      it("moves it when made not resizable while the pointer rested on an edge", function()
        local originalX = container:get_x()
        local pointerX = 300
        _G.getMousePosition = function() return pointerX, 100 end

        container:onMove(container.adjLabel, mouseEvent("NoButton", 5, 50))
        container:setResizable(false)
        container:onClick(container.adjLabel, mouseEvent("LeftButton", 5, 50))
        pointerX = pointerX + 30
        container:onMove(container.adjLabel, mouseEvent("LeftButton", 5, 50))

        assert.are.equal("200px", container.width)
        assert.is_true(math.abs(container:get_x() - (originalX + 30)) <= 1)
      end)

      it("resizes it when made resizable again while the pointer rested on an edge", function()
        container:setResizable(false)
        local originalX = container:get_x()
        local pointerX = 300
        _G.getMousePosition = function() return pointerX, 100 end

        container:onMove(container.adjLabel, mouseEvent("NoButton", 5, 50))
        container:setResizable(true)
        container:onClick(container.adjLabel, mouseEvent("LeftButton", 5, 50))
        pointerX = pointerX + 30
        container:onMove(container.adjLabel, mouseEvent("LeftButton", 5, 50))
        container:onRelease(container.adjLabel, mouseEvent("LeftButton", 5, 50))

        assert.is_true(math.abs(container:get_width() - 170) <= 1)
        assert.is_true(math.abs(container:get_x() - (originalX + 30)) <= 1)
      end)

      it("stops a resize already under way when made not resizable", function()
        local pointerX = 300
        _G.getMousePosition = function() return pointerX, 100 end

        container:onMove(container.adjLabel, mouseEvent("NoButton", 5, 50))
        container:onClick(container.adjLabel, mouseEvent("LeftButton", 5, 50))
        pointerX = pointerX + 10
        container:onMove(container.adjLabel, mouseEvent("LeftButton", 5, 50))
        local widthMidDrag, xMidDrag = container:get_width(), container:get_x()
        assert.is_true(math.abs(widthMidDrag - 190) <= 1)

        container:setResizable(false)
        pointerX = pointerX + 20
        container:onMove(container.adjLabel, mouseEvent("LeftButton", 5, 50))
        container:onRelease(container.adjLabel, mouseEvent("LeftButton", 5, 50))

        assert.is_true(math.abs(container:get_width() - widthMidDrag) <= 1)
        assert.is_true(math.abs(container:get_x() - xMidDrag) <= 1)
      end)

      -- a connected container is never moved by a drag, so there is nothing left for one to do
      it("leaves one connected to other containers alone", function()
        local follower
        local raised = false
        local handler = registerAnonymousEventHandler("AdjustableContainerRepositionFinish", function() raised = true end)
        local realTempTimer = tempTimer
        finally(function()
          killAnonymousEventHandler(handler)
          _G.tempTimer = realTempTimer
          container:setResizable(true)
          if follower then
            follower:delete()
          end
        end)
        -- resizeBorder arms a timer that nothing keeps the id of
        _G.tempTimer = function() return -1 end

        container:move(0, 0)
        container:attachToBorder("left")
        follower = Adjustable.Container:new({
          name = "gahNoResizeFollower",
          x = 0, y = 200, width = 60, height = 50,
          autoLoad = false, autoSave = false,
        })
        follower:attachToBorder("left")
        follower:connectToBorder("left")
        container:setResizable(false)

        local grabX = container.adjLabel:get_width() - 2
        local pointerX = 300
        _G.getMousePosition = function() return pointerX, 100 end
        container:onMove(container.adjLabel, mouseEvent("NoButton", grabX, 100))
        assert.are.equal(0, container.adjLabel.cursorShape)

        container:onClick(container.adjLabel, mouseEvent("LeftButton", grabX, 100))
        pointerX = pointerX + 30
        container:onMove(container.adjLabel, mouseEvent("LeftButton", grabX, 100))
        container:onRelease(container.adjLabel, mouseEvent("LeftButton", grabX, 100))

        assert.are.equal(0, container:get_x())
        assert.is_true(math.abs(container:get_width() - 200) <= 1)
        assert.is_false(raised)
      end)

      it("shows the open hand rather than a resize cursor over an edge", function()
        container:onMove(container.adjLabel, mouseEvent("NoButton", 5, 50))
        assert.are.equal("ResizeHorizontal", container.adjLabel.cursorShape)

        container:setResizable(false)
        container:onMove(container.adjLabel, mouseEvent("NoButton", 5, 50))
        assert.are.equal("OpenHand", container.adjLabel.cursorShape)
      end)

      it("can be made resizable again", function()
        container:setResizable(false)
        assert.is_true(container:setResizable(true))

        container:onClick(container.adjLabel, mouseEvent("LeftButton", 5, 5))
        container:onClick(container.adjLabel, mouseEvent("LeftButton", 5, 5))
        container:onMove(container.adjLabel, mouseEvent("LeftButton", 5, 5))

        assert.is_truthy(tostring(container.width):find("%%$"))
      end)

      it("is what the noResize constructor option asks for", function()
        local other = Adjustable.Container:new({name = "gahNoResize", x = 20, y = 30, width = 200, height = 200,
                                                noResize = true, autoLoad = false, autoSave = false})
        finally(function()
          other:onClick(other.adjLabel, mouseEvent("LeftButton", 100, 100))
          other:onRelease(other.adjLabel, mouseEvent("LeftButton", 100, 100))
          other:delete()
        end)

        other:onClick(other.adjLabel, mouseEvent("LeftButton", 5, 5))
        other:onClick(other.adjLabel, mouseEvent("LeftButton", 5, 5))
        other:onMove(other.adjLabel, mouseEvent("LeftButton", 5, 5))

        assert.are.equal("200px", other.width)
        assert.are.equal("200px", other.height)
      end)

      it("refuses anything but a boolean", function()
        container:setResizable(false)
        local ok, message = container:setResizable("no")
        assert.is_nil(ok)
        assert.is_truthy(message:find("boolean expected", 1, true))
        assert.is_true(container.noResize)
      end)
    end)

    -- the border an attached container reserves is the container's own size, so
    -- it has to be measured from the geometry the drag applied and not from the
    -- geometry that drag replaced
    it("leaves the border matching the size the drag just applied", function()
      -- resizeBorder arms a timer on the resize event that setBorder raises, and
      -- nothing keeps its id, so it would fire on a deleted container later.
      -- finally() only holds one function, so both stand-ins are undone from the
      -- same one. The top border needs no restore of its own: the after_each
      -- deletes the container, and type_delete() detaches, which hands it back.
      local realTempTimer, realMousePosition = tempTimer, getMousePosition
      finally(function()
        _G.tempTimer = realTempTimer
        _G.getMousePosition = realMousePosition
      end)
      _G.tempTimer = function() return -1 end

      container:move(0, 0)
      container:attachToBorder("top")

      -- adjust_Info reads the grabbed edge from the pointer against the label,
      -- so a click within ten pixels of the bottom takes the bottom edge
      local grabY = container:get_height() - 5
      local pointerY = 300
      _G.getMousePosition = function() return 100, pointerY end

      container:onClick(container.adjLabel, mouseEvent("LeftButton", 5, grabY))
      container:onClick(container.adjLabel, mouseEvent("LeftButton", 5, grabY))
      -- the drag pulls the bottom edge thirty pixels further down
      pointerY = pointerY + 30
      container:onMove(container.adjLabel, mouseEvent("LeftButton", 5, grabY))

      assert.are.equal("top", container.attached)
      -- the drag stores the height as a percentage, so it comes back as a
      -- fraction of a pixel and the border ends at the widget's rounded edge
      local _, y, _, height = getWindowGeometry(container.name .. "adjLabel")
      assert.are.equal(y + height + container.attachedMargin, getBorderTop())
      -- and it really did follow the drag: the height it replaced was 200
      assert.is_true(container:get_height() > 200)
    end)

    -- The three specs below drive the left border rather than the top one: the
    -- self-test profile's main window is only a handful of pixels tall, so
    -- validAttachPositions()' "top" test (get_y() <= winh*0.2) can never go
    -- false there, and a move drag is clamped to winh - height anyway. The
    -- width is ordinary, so the same reach limit is reachable on the left.

    -- adjustBorder() is what notices the container has left its border's reach,
    -- so running it after the move means the move that carries it out of reach
    -- is the one that detaches, rather than the one after it
    it("detaches within the mouse move that carried it out of reach", function()
      local realTempTimer, realMousePosition = tempTimer, getMousePosition
      finally(function()
        _G.tempTimer = realTempTimer
        _G.getMousePosition = realMousePosition
      end)
      _G.tempTimer = function() return -1 end

      container:move(0, 0)
      container:attachToBorder("left")
      assert.are.equal("left", container.attached)

      local winw = getMainWindowSize()
      local pointerX = 200
      _G.getMousePosition = function() return pointerX, 100 end
      -- the middle of the label is clear of every edge, so this grabs a move
      container:onClick(container.adjLabel, mouseEvent("LeftButton", 100, 100))
      container:onClick(container.adjLabel, mouseEvent("LeftButton", 100, 100))
      -- one move, far enough right to put the left edge out of reach
      pointerX = pointerX + math.floor(winw * 0.5)
      container:onMove(container.adjLabel, mouseEvent("LeftButton", 100, 100))

      assert.is_true(container:get_x() > winw * 0.2)
      assert.is_false(container.attached)
    end)

    -- Coverage rather than a regression guard: the suite never drove a drag on a
    -- container with a connected one before. Measured to pass under both
    -- orderings, so it does not pin the reorder - the follower is attached in its
    -- own right, and whatever it writes to the border it writes either way.
    it("hands a connected container the size the drag just applied", function()
      local follower
      local realTempTimer, realMousePosition = tempTimer, getMousePosition
      finally(function()
        _G.tempTimer = realTempTimer
        _G.getMousePosition = realMousePosition
        if follower then
          follower:delete()
        end
      end)
      _G.tempTimer = function() return -1 end

      container:move(0, 0)
      container:attachToBorder("left")
      follower = Adjustable.Container:new({
        name = "gapDragFollower",
        x = 0, y = 200, width = 60, height = 50,
        autoLoad = false, autoSave = false,
      })
      follower:attachToBorder("left")
      follower:connectToBorder("left")

      local grabX = container.adjLabel:get_width() - 2
      local pointerX = 300
      _G.getMousePosition = function() return pointerX, 100 end
      container:onClick(container.adjLabel, mouseEvent("LeftButton", grabX, 100))
      container:onClick(container.adjLabel, mouseEvent("LeftButton", grabX, 100))
      -- the drag pulls the right edge thirty pixels further out
      pointerX = pointerX + 30
      container:onMove(container.adjLabel, mouseEvent("LeftButton", grabX, 100))

      assert.is_true(container:get_width() > 200)
      -- same border, so the follower is given the anchor's new width
      assert.are.equal(container:get_width(), follower:get_width())
      -- the drag stores a percentage, so the width is fractional and the border
      -- has to end at the widget's rounded edge rather than a truncated one
      local x, _, width = getWindowGeometry(container.name .. "adjLabel")
      assert.are.equal(x + width + container.attachedMargin, getBorderLeft())
    end)

    it("keeps a widened anchor and its follower on the right while a container holds the left", function()
      local follower, wide
      local realTempTimer, realMousePosition = tempTimer, getMousePosition
      finally(function()
        _G.tempTimer = realTempTimer
        _G.getMousePosition = realMousePosition
        for _, other in ipairs({follower, wide}) do
          if other.attached then
            other:detach()
          end
          other:delete()
        end
      end)
      _G.tempTimer = function() return -1 end

      local winw = getMainWindowSize()
      wide = Adjustable.Container:new({name = "gapDragWide", x = 0, y = 300, width = winw - 160, height = 100, autoLoad = false, autoSave = false})
      wide:attachToBorder("left")
      container:resize(150, 100)
      container:move(winw - 150, 0)
      container:attachToBorder("right")
      follower = Adjustable.Container:new({name = "gapDragRightFollower", x = winw - 150, y = 200, width = 150, height = 100, autoLoad = false, autoSave = false})
      follower:attachToBorder("right")
      assert.is_true(follower:connectToBorder("right"))

      -- the inner edge, pulled 250 pixels towards the console
      local pointerX = winw - 148
      _G.getMousePosition = function() return pointerX, 50 end
      container:onClick(container.adjLabel, mouseEvent("LeftButton", 2, 50))
      container:onClick(container.adjLabel, mouseEvent("LeftButton", 2, 50))
      pointerX = pointerX - 250
      container:onMove(container.adjLabel, mouseEvent("LeftButton", 2, 50))

      assert.is_true(container:get_width() > 300, "the drag was undone")
      assert.are.equal(container:get_x(), follower:get_x())
      assert.are.equal(container:get_width(), follower:get_width())
      assert.are.equal("right", follower.attached)
    end)

    it("reports the pixels its widget was placed at in both reposition events", function()
      local reported, finished
      local handler = registerAnonymousEventHandler("AdjustableContainerReposition",
        function(_, name, width, height, x, y)
          if name == container.name then
            reported = {x = x, y = y, width = width, height = height}
          end
        end)
      local finishHandler = registerAnonymousEventHandler("AdjustableContainerRepositionFinish",
        function(_, name, width, height, x, y)
          if name == container.name then
            finished = {x = x, y = y, width = width, height = height}
          end
        end)
      finally(function()
        killAnonymousEventHandler(handler)
        killAnonymousEventHandler(finishHandler)
      end)
      container:move("33.4px", "10.4px")
      container:resize("33.4px", "50.6px")
      local x, y, width, height = getWindowGeometry(container.name .. "adjLabel")
      local widget = {x = x, y = y, width = width, height = height}
      assert.are.same({x = 33, y = 10, width = 34, height = 51}, widget)
      assert.are.same(widget, reported)
      container:onClick(container.adjLabel, mouseEvent("LeftButton", 10, 10))
      container:onRelease(container.adjLabel, mouseEvent("LeftButton", 10, 10))
      assert.are.same(widget, finished)
    end)

    -- the only script-visible surface of the reordering, and the suite asserted
    -- nothing about it before: every other spec of a drag watches the Finish
    -- event, which a mouse move does not raise
    it("raises AdjustableContainerReposition while the drag is in progress", function()
      local seen = {}
      local handler = registerAnonymousEventHandler("AdjustableContainerReposition",
        function(_, name, width, height, x, y, isMouseAction)
          seen[#seen + 1] = {name = name, isMouseAction = isMouseAction}
        end)
      local realTempTimer, realMousePosition = tempTimer, getMousePosition
      finally(function()
        killAnonymousEventHandler(handler)
        _G.tempTimer = realTempTimer
        _G.getMousePosition = realMousePosition
      end)
      _G.tempTimer = function() return -1 end

      container:move(0, 0)
      container:attachToBorder("left")

      local pointerX = 300
      _G.getMousePosition = function() return pointerX, 100 end
      container:onClick(container.adjLabel, mouseEvent("LeftButton", 100, 100))
      container:onClick(container.adjLabel, mouseEvent("LeftButton", 100, 100))
      pointerX = pointerX + 30
      container:onMove(container.adjLabel, mouseEvent("LeftButton", 100, 100))

      local mine = {}
      for _, event in ipairs(seen) do
        if event.name == containerName then
          mine[#mine + 1] = event
        end
      end
      -- four under this ordering and three under the old one, measured both
      -- ways: the border write now lands after the drag has applied, which
      -- repositions once more. That extra event is the one script-visible
      -- consequence the change has
      assert.are.equal(4, #mine)
      -- the drag is a mouse action, and the flag is what tells a script that
      assert.is_true(mine[#mine].isMouseAction)
    end)
  end)

  describe("Adjustable.Container:onClickL", function()
    it("locks an unlocked container and hides its buttons", function()
      assert.is_false(container.locked)
      container:onClickL()
      assert.is_true(container.locked)
      assert.is_false(windowVisible(container.exitLabel.name))
      assert.is_false(windowVisible(container.minimizeLabel.name))
    end)

    it("unlocks a locked one and gives the buttons back", function()
      container:onClickL()
      container:onClickL()
      assert.is_false(container.locked)
      assert.is_true(windowVisible(container.exitLabel.name))
      assert.is_true(windowVisible(container.minimizeLabel.name))
    end)
  end)

  describe("Adjustable.Container:onClickMin", function()
    it("minimizes an open container down to its title bar", function()
      assert.is_false(container.minimized)
      container:onClickMin()
      assert.is_true(container.minimized)
      -- Inside is a plain Geyser.Container with no widget of its own, so its
      -- own flag is the only place its visibility is readable
      assert.is_true(container.Inside.hidden)
      assert.are.equal(container.buttonsize + 10, container:get_height())
    end)

    it("restores a minimized one to the height it had", function()
      local originalHeight = container:get_height()
      container:onClickMin()
      container:onClickMin()
      assert.is_false(container.minimized)
      assert.is_false(container.Inside.hidden)
      assert.are.equal(originalHeight, container:get_height())
    end)
  end)

  describe("Adjustable.Container:onClickSave and onClickLoad", function()
    local saveFile

    before_each(function()
      saveFile = string.format("%s%s.lua", container.defaultDir, containerName)
      container:deleteSaveFile()
    end)

    it("writes the container's layout to its save file", function()
      assert.is_false(io.exists(saveFile))
      container:onClickSave()
      assert.is_true(io.exists(saveFile))
    end)

    it("puts a saved layout back over whatever the container has now", function()
      container:onClickSave()
      container:move(300, 400)
      assert.are.equal(300, container:get_x())

      container:onClickLoad()

      assert.are.equal(20, container:get_x())
      assert.are.equal(30, container:get_y())
    end)

    it("brings the locked state back with the layout", function()
      container:onClickL()
      container:onClickSave()
      container:onClickL()
      assert.is_false(container.locked)

      container:onClickLoad()

      assert.is_true(container.locked)
    end)

    -- the script decides it, so a layout autoSave wrote either way does not overrule the script
    it("leaves whether the container is resizable as the script set it", function()
      container:setResizable(false)
      container:onClickSave()
      container:onClickLoad()
      assert.is_true(container.noResize)

      container:setResizable(true)
      container:onClickLoad()
      assert.is_false(container.noResize)

      container:onClickSave()
      container:setResizable(false)
      container:onClickLoad()
      assert.is_true(container.noResize)
    end)

    it("does nothing to a container that has never been saved", function()
      container:move(300, 400)
      container:onClickLoad()
      assert.are.equal(300, container:get_x())
    end)
  end)

  describe("the right click menu after the container was hidden and shown", function()
    it("opens the lock style menu", function()
      container:hide()
      container:show()
      container.adjLabel:onRightClick(mouseEvent("RightButton"))
      doNestEnter(container.lockStylesLabel)
      for _, style in ipairs(container.lockStylesLabel.nestedLabels) do
        assert.is_true(windowVisible(style.name), style.name .. " should show")
      end
    end)
  end)

  describe("Adjustable.Container:onEnterAtt", function()
    it("fills the attach menu with the borders the container can reach", function()
      local positions = container:validAttachPositions()
      assert.is_true(#positions > 0, "a container at the top left should be able to attach somewhere")

      container:onEnterAtt()

      assert.are.equal(#positions, #container.attLabel.nestedLabels)
      for index = 1, #positions do
        assert.are.equal(container.att[index], container.attLabel.nestedLabels[index])
        assert.are.equal("Adjustable.Container.attachToBorder", container.att[index].clickCallback)
      end
    end)

    it("opens the menu it just built", function()
      container:onEnterAtt()
      assert.is_true(windowVisible(container.att[1].name))
    end)

    it("opens the menu it just built after the container was hidden and shown", function()
      container:hide()
      container:show()
      container:onEnterAtt()
      assert.is_true(windowVisible(container.att[1].name))
    end)

    it("rebuilds the menu rather than adding to it when hovered again", function()
      container:onEnterAtt()
      local first = #container.attLabel.nestedLabels
      container:onEnterAtt()
      assert.are.equal(first, #container.attLabel.nestedLabels)
    end)

    it("drops the borders the container has moved away from", function()
      -- the container starts at (20, 30), within reach of the top and left
      assert.is_truthy(table.contains(container:validAttachPositions(), "top"))
      assert.is_truthy(table.contains(container:validAttachPositions(), "left"))

      local winWidth, winHeight = getMainWindowSize()
      container:move(winWidth * 0.5, winHeight * 0.5)
      local reachable = container:validAttachPositions()
      -- half a window away is out of reach of both, whatever the window size
      assert.is_false(table.contains(reachable, "top"))
      assert.is_false(table.contains(reachable, "left"))

      container:onEnterAtt()

      assert.are.equal(#reachable, #container.attLabel.nestedLabels)
    end)
  end)
end)

-- Dragging a container out of the container it is nested in. onMove follows the
-- real mouse pointer through getMousePosition(), which a headless run cannot
-- drive, so these specs go at the two functions onMove hands a drag to: the
-- decision that the pointer has left the parent, and the move out itself.
describe("Tests dragging an Adjustable.Container out of its parent", function()
  local dock, child
  local dockName, childName = "gadDock", "gadChild"

  local function makeChild(cons)
    cons = cons or {}
    cons.name = childName
    cons.x, cons.y = cons.x or 20, cons.y or 20
    cons.width, cons.height = cons.width or "50%", cons.height or "50%"
    cons.autoLoad, cons.autoSave = false, false
    child = Adjustable.Container:new(cons, dock)
    return child
  end

  local function assertNear(actual, expected, what)
    assert.is_true(math.abs(actual - expected) <= 1,
      string.format("%s: expected %s, got %s", what, tostring(expected), tostring(actual)))
  end

  -- drives a drag through the handlers a mouse would call. The handlers ask
  -- getMousePosition where the pointer is, so the stand-in goes in through the
  -- handler's own environment: that holds whether or not the environment is the
  -- globals table the spec sees
  local function drag(container, grabX, grabY, stepX, stepY, steps)
    local geyser = getfenv(Adjustable.Container.onMove)
    local realGetMousePosition = geyser.getMousePosition
    local pointerX, pointerY = 500, 400
    local event = {button = "LeftButton", buttons = {"LeftButton"}, x = grabX, y = grabY, globalX = pointerX, globalY = pointerY}
    geyser.getMousePosition = function() return pointerX, pointerY end
    local ok, err = pcall(function()
      -- which edge is being dragged is kept in one table shared by every
      -- container, and only a completed click empties it, so start from a
      -- released mouse rather than from whatever the last spec left behind
      container:onClick(container.adjLabel, event)
      container:onRelease(container.adjLabel, event)
      container:onClick(container.adjLabel, event)
      for _ = 1, steps do
        pointerX, pointerY = pointerX + stepX, pointerY + stepY
        container:onMove(container.adjLabel, event)
      end
      container:onRelease(container.adjLabel, event)
    end)
    geyser.getMousePosition = realGetMousePosition
    if not ok then
      error(err, 0)
    end
  end

  before_each(function()
    -- the window is whatever size the machine running the specs gives them, so
    -- the container everything else nests in is sized to fit in it rather than
    -- assumed to. Everything below goes by what it reads back, not by these
    local winWidth, winHeight = getMainWindowSize()
    local width, height = math.min(400, winWidth - 100), math.min(300, winHeight - 100)
    assert.is_true(width >= 200 and height >= 150,
      string.format("these specs need a window with room for a container in it, this one is %dx%d", winWidth, winHeight))
    dock = Adjustable.Container:new({
      name = dockName,
      x = 50, y = 50, width = width, height = height,
      autoLoad = false,
      autoSave = false,
    })
  end)

  local function cleanUp(container)
    if container and Adjustable.Container.all[container.name] == container then
      container:deleteSaveFile()
      container:delete()
    end
  end

  after_each(function()
    -- the child first: dragged out it is no longer the dock's to delete, and
    -- still inside it the dock's cascade would have taken it along
    cleanUp(child)
    cleanUp(dock)
    child, dock = nil, nil
  end)

  it("holds a nested container inside its parent by default", function()
    makeChild()
    -- a container puts its children in an inside container of its own, which is
    -- the parent a nested container is held inside of
    assert.are.equal(dock.Inside, child.container)
    assert.is_false(child.dragOut)
    assert.is_false(child:dragLeavesParent(-500, -500, 5, 5))
  end)

  it("stays inside while the pointer is still over the parent", function()
    makeChild({dragOut = true})
    local inside = child.container
    assert.is_false(child:dragLeavesParent(0, 0, 5, 5))
    assert.is_false(child:dragLeavesParent(inside.get_width() - 50, inside.get_height() - 50, 5, 5))
  end)

  it("puts up with a small overshoot at the parent's edge", function()
    makeChild({dragOut = true})
    -- pushing a container flush into the corner of its parent and going a little
    -- too far, which is not what asking for it to come out looks like
    assert.is_false(child:dragLeavesParent(-25, 0, 5, 5))
  end)

  it("stays in while the pointer is over the parent's own title bar", function()
    makeChild({dragOut = true})
    -- a container holds its children below its title bar, so a pointer over that
    -- title bar is already outside the area the children are placed in
    dock:setPadding(30)
    assert.is_false(child:dragLeavesParent(-40, -40, 5, 5))
    assert.is_true(child:dragLeavesParent(-40, -120, 5, 5))
  end)

  it("goes by where the pointer is rather than by where the container was pushed to", function()
    makeChild({dragOut = true, width = "80%"})
    local inside = child.container
    local grabX = child:get_width() - 20

    -- the drag asking for far to the left of the parent, but the container was
    -- grabbed near its right hand end, so the pointer is still over the parent
    assert.is_false(child:dragLeavesParent(-100, 10, grabX, 5))
    -- and the other way about: the container barely past the right hand edge,
    -- but the pointer that dragged it there is well clear of the parent
    assert.is_true(child:dragLeavesParent(inside.get_width() - 50, 10, grabX, 5))
  end)

  it("comes out once the pointer is dragged clear of the parent", function()
    makeChild({dragOut = true})
    local inside = child.container
    assert.is_true(child:dragLeavesParent(-100, 0, 5, 5))
    assert.is_true(child:dragLeavesParent(0, -100, 5, 5))
    assert.is_true(child:dragLeavesParent(inside.get_width() + 100, 0, 5, 5))
    assert.is_true(child:dragLeavesParent(0, inside.get_height() + 100, 5, 5))
  end)

  it("leaves a container that is not nested in another one alone", function()
    makeChild({dragOut = true})
    child:changeContainer(Geyser)
    assert.is_false(child:dragLeavesParent(-500, -500, 5, 5))
  end)

  it("holds on to an attached container", function()
    makeChild({dragOut = true})
    -- set rather than attached for real: attachToBorder only takes a container
    -- near enough to a border, which depends on the size of the window the tests
    -- happen to run in, and it reserves a main window border and registers a
    -- resize handler that a failing spec would leave behind
    finally(function() child.attached = false end)
    child.attached = "left"
    assert.is_false(child:dragLeavesParent(-500, -500, 5, 5))
    child.attached = false
    assert.is_true(child:dragLeavesParent(-500, -500, 5, 5))
  end)

  it("stays where it is on screen when it comes out of its parent", function()
    makeChild({dragOut = true})
    local inside = child.container
    local x, y = child:get_x(), child:get_y()
    local width, height = child:get_width(), child:get_height()

    -- the position the drag asks for is the one the container is already at
    assert.is_true(child:dragOutOfParent(x - inside.get_x(), y - inside.get_y()))

    assert.are.equal(Geyser, child.container)
    assert.are.equal(child, Geyser.windowList[childName])
    assert.is_true(child.draggedOut)
    assertNear(child:get_x(), x, "x")
    assertNear(child:get_y(), y, "y")
    assertNear(child:get_width(), width, "width")
    assertNear(child:get_height(), height, "height")
    -- and the widget went with it rather than only the bookkeeping
    local widgetX, widgetY = getWindowGeometry(childName .. "adjLabel")
    assertNear(widgetX, x, "widget x")
    assertNear(widgetY, y, "widget y")
  end)

  it("follows the drag out to where the pointer took it", function()
    makeChild({dragOut = true})
    local inside = child.container
    local insideX, insideY = inside.get_x(), inside.get_y()

    child:dragOutOfParent(-50, 10)

    assertNear(child:get_x(), insideX - 50, "x")
    assertNear(child:get_y(), insideY + 10, "y")
  end)

  it("keeps the size it had, whether that was a share of the parent or pixels", function()
    makeChild({dragOut = true, width = "50%", height = 100})
    local width = child:get_width()

    child:dragOutOfParent(0, 0)

    assert.is_truthy(tostring(child.width):find("%%$"))
    assertNear(child:get_width(), width, "width")
    assert.are.equal("100px", child.height)
    assert.are.equal(100, child:get_height())
  end)

  it("keeps the size of a container measured from its parent's far edge", function()
    -- a negative size is the parent's, less that many pixels, so it means a
    -- different size in the window the container comes out into
    makeChild({dragOut = true, width = "-100"})
    local width = child:get_width()

    child:dragOutOfParent(0, 0)

    assert.is_truthy(tostring(child.width):find("%%$"))
    assertNear(child:get_width(), width, "width")
  end)

  it("keeps a container that comes out at the edge inside the window", function()
    makeChild({dragOut = true})
    local winWidth, winHeight = getMainWindowSize()

    child:dragOutOfParent(-100000, -100000)
    assert.are.equal(0, child:get_x())
    assert.are.equal(0, child:get_y())

    child:changeContainer(dock.Inside)
    child:dragOutOfParent(100000, 100000)
    assertNear(child:get_x(), winWidth - child:get_width(), "x")
    assertNear(child:get_y(), winHeight - child:get_height(), "y")
  end)

  it("restores a minimized container to the height it had", function()
    makeChild({dragOut = true})
    local height = child:get_height()
    child:minimize()

    child:dragOutOfParent(0, 0)
    child:restore()

    assert.is_false(child.minimized)
    -- the height it restores to was a share of the parent it has left
    assertNear(child:get_height(), height, "restored height")
  end)

  it("names the container when the height it restores to cannot be read", function()
    makeChild({dragOut = true})
    child:minimize()
    child.origh = "50 %"

    local ok, message = pcall(function() child:dragOutOfParent(0, 0) end)

    assert.is_false(ok)
    assert.is_truthy(tostring(message):find("element '" .. childName .. "' has an invalid height constraint", 1, true), tostring(message))
  end)

  it("does nothing for a container that is not nested in another one", function()
    makeChild({dragOut = true})
    child:changeContainer(Geyser)
    local x = child:get_x()

    assert.is_false(child:dragOutOfParent(-500, -500))

    assert.are.equal(x, child:get_x())
  end)

  it("is not dragged out any more once a script puts it back in a container", function()
    makeChild({dragOut = true})
    child:dragOutOfParent(0, 0)
    assert.is_true(child.draggedOut)

    child:changeContainer(dock.Inside)

    assert.are.equal(dock.Inside, child.container)
    assert.is_false(child.draggedOut)
  end)

  it("comes back out of its parent when its saved settings are loaded", function()
    makeChild({dragOut = true})
    child:dragOutOfParent(-50, 10)
    local x, y = child:get_x(), child:get_y()
    child:save()
    child:delete()

    local reloaded = makeChild({dragOut = true})
    assert.are.equal(dock.Inside, reloaded.container)
    reloaded:load()

    assert.are.equal(Geyser, reloaded.container)
    assert.is_true(reloaded.draggedOut)
    assertNear(reloaded:get_x(), x, "x")
    assertNear(reloaded:get_y(), y, "y")
  end)

  it("restores a minimized container that was dragged out to the height it had", function()
    makeChild({dragOut = true})
    local height = child:get_height()
    child:minimize()
    child:dragOutOfParent(-50, 10)
    child:save()
    child:delete()

    local reloaded = makeChild({dragOut = true})
    reloaded:load()
    reloaded:restore()

    assert.are.equal(Geyser, reloaded.container)
    assertNear(reloaded:get_height(), height, "restored height")
  end)

  it("goes back into its parent for settings that were saved before it was dragged out", function()
    makeChild({dragOut = true})
    local x, y = child:get_x(), child:get_y()
    child:save()

    child:dragOutOfParent(-50, 10)
    child:load()

    -- those settings are a position inside the parent, which is only that
    -- position while the container is back inside the parent
    assert.are.equal(dock.Inside, child.container)
    assert.is_false(child.draggedOut)
    assertNear(child:get_x(), x, "x")
    assertNear(child:get_y(), y, "y")
  end)

  it("comes out into the user window it is in rather than into the main window", function()
    local userWindow = Geyser.UserWindow:new({name = "gadUserWindow", x = 0, y = 0, width = 200, height = 200})
    finally(function()
      -- the user window's own root container is what takes the window and
      -- everything left in it with it
      local root = Geyser.windowList.gadUserWindowContainer
      if root then
        root:delete()
      end
    end)
    local windowDock = Adjustable.Container:new({
      name = "gadWindowDock",
      x = 0, y = 0, width = 150, height = 150,
      autoLoad = false, autoSave = false,
    }, userWindow)
    local windowChild = Adjustable.Container:new({
      name = "gadWindowChild",
      x = 10, y = 10, width = 100, height = 60,
      autoLoad = false, autoSave = false,
      dragOut = true,
    }, windowDock)
    assert.are.equal(windowDock.Inside, windowChild.container)

    assert.is_true(windowChild:dragOutOfParent(0, 0))

    assert.are.equal(userWindow, windowChild.container)
    assert.are.equal("gadUserWindow", windowChild.windowname)
  end)

  it("leaves a container without dragOut where the package that made it put it", function()
    makeChild({dragOut = true})
    child:dragOutOfParent(-50, 10)
    child:save()
    child:delete()

    local reloaded = makeChild()
    reloaded:load()

    assert.are.equal(dock.Inside, reloaded.container)
  end)

  it("comes out to the window rather than to the container in between", function()
    local middle, deep
    finally(function()
      cleanUp(deep)
      cleanUp(middle)
    end)
    middle = Adjustable.Container:new({
      name = "gadMiddle",
      x = 10, y = 10, width = "80%", height = "80%",
      autoLoad = false, autoSave = false,
    }, dock)
    deep = Adjustable.Container:new({
      name = "gadDeep",
      x = 5, y = 5, width = 60, height = 40,
      autoLoad = false, autoSave = false,
      dragOut = true,
    }, middle)
    assert.are.equal(middle.Inside, deep.container)
    local x, y = deep:get_x(), deep:get_y()

    assert.is_true(deep:dragOutOfParent(x - middle.Inside.get_x(), y - middle.Inside.get_y()))

    assert.are.equal(Geyser, deep.container)
    -- the position of a container two levels down counts in every container it
    -- is inside of, so it has to come out of all of them onto the same spot
    assertNear(deep:get_x(), x, "x")
    assertNear(deep:get_y(), y, "y")
  end)

  it("keeps a container bigger than the window at the window's corner", function()
    local winWidth, winHeight = getMainWindowSize()
    makeChild({dragOut = true, width = winWidth + 200, height = winHeight + 200})

    child:dragOutOfParent(0, 0)

    -- there is nowhere to put a container that does not fit that keeps all of it
    -- on screen, so it goes at the corner rather than off the top left of it
    assert.are.equal(0, child:get_x())
    assert.are.equal(0, child:get_y())
  end)

  it("does not hold a container back at the edge of a scroll box", function()
    local box
    finally(function()
      -- deleting the box takes everything that was put in it with it
      if box then
        box:delete()
      end
    end)
    box = Geyser.ScrollBox:new({name = "gadScrollBox", x = 0, y = 0, width = 200, height = 200})
    local boxDock = Adjustable.Container:new({
      name = "gadBoxDock",
      x = 0, y = 0, width = 150, height = 150,
      autoLoad = false, autoSave = false,
    }, box)
    local boxChild = Adjustable.Container:new({
      name = "gadBoxChild",
      x = 10, y = 10, width = 60, height = 40,
      autoLoad = false, autoSave = false,
      dragOut = true,
    }, boxDock)
    assert.are.equal("gadScrollBox", boxChild.windowname)

    assert.is_true(boxChild:dragOutOfParent(400, 400))

    assert.are.equal(box, boxChild.container)
    -- a scroll box is scrolled to what does not fit into it, so a container
    -- dragged out beyond its edge is not pulled back to it
    assert.is_true(boxChild:get_x() > box.get_width() - boxChild:get_width())
  end)

  it("hands back what Geyser makes of a container it will not move into", function()
    makeChild({dragOut = true})

    local moved, message = child:changeContainer(nil)

    assert.is_nil(moved)
    assert.is_string(message)
    assert.are.equal(dock.Inside, child.container)
  end)

  it("carries a drag that keeps pushing past the parent out of it", function()
    makeChild({dragOut = true})
    local inside = child.container

    -- grabbed 60 pixels in and dragged 200 to the left, which is far enough for
    -- the pointer to leave the parent long after the container stopped at its edge
    drag(child, 60, 30, -10, 0, 20)

    assert.are.equal(Geyser, child.container)
    assert.is_true(child.draggedOut)
    assert.is_true(child:get_x() < inside.get_x(), "the container ended up outside its old parent")
  end)

  it("holds a drag inside the parent when the container was not given dragOut", function()
    makeChild()
    local inside = child.container

    drag(child, 60, 30, -10, 0, 20)

    assert.are.equal(inside, child.container)
    -- held against the inside of its parent, which is what a drag out is opting
    -- out of and every container without the constraint still does
    assertNear(child:get_x(), inside.get_x(), "x")
    assert.is_truthy(tostring(child.x):find("%%$"))
  end)

  it("does not take a locked container out of its parent", function()
    makeChild({dragOut = true})
    local inside = child.container
    local x = child:get_x()
    child:lockContainer()

    drag(child, 60, 30, -10, 0, 20)

    assert.are.equal(inside, child.container)
    assert.are.equal(x, child:get_x())
  end)
end)

-- Dragging an edge used to set the position and then the size, laying the whole
-- subtree out twice for one mouse-move.
describe("Tests the cost of resizing an Adjustable.Container by its edge", function()
  local container
  local containerName = "gadEdge"

  before_each(function()
    container = Adjustable.Container:new({
      name = containerName,
      x = 50, y = 50, width = 300, height = 200,
      autoLoad = false,
      autoSave = false,
    })
    Geyser.Label:new({name = containerName .. "Leaf", x = 0, y = 0, width = "50%", height = "50%"},
      container.Inside or container)
  end)

  after_each(function()
    if container and Adjustable.Container.all[containerName] == container then
      container:deleteSaveFile()
      container:delete()
    end
    container = nil
  end)

  -- as with getMousePosition above, the counter goes in through Geyser's own environment
  local function placements(work)
    local geyser = getfenv(Geyser.Container.reposition)
    local count = 0
    local realMoveWindow = geyser.moveWindow
    geyser.moveWindow = function(...)
      count = count + 1
      return realMoveWindow(...)
    end
    local ok, err = pcall(work)
    geyser.moveWindow = realMoveWindow
    assert.is_true(ok, tostring(err))
    assert.is_true(count > 0, "nothing was placed, so the counter is not hooked up")
    return count
  end

  it("lays the container out once per mouse-move rather than twice", function()
    local geyser = getfenv(Adjustable.Container.onMove)
    local realGetMousePosition = geyser.getMousePosition
    local pointerX, pointerY = 500, 400
    geyser.getMousePosition = function() return pointerX, pointerY end

    -- grabbing within ten pixels of the far edge is what adjust_Info reads as a
    -- resize rather than a move, and it takes a click for onClick to see that
    local grabX = container.adjLabel:get_width() - 2
    local grabY = container.adjLabel:get_height() - 2
    local event = {button = "LeftButton", buttons = {"LeftButton"},
                   x = grabX, y = grabY, globalX = pointerX, globalY = pointerY}
    -- finally() only holds one function, so the mouse stand-in and the drag are
    -- undone from the same one: a second call would drop the first, leaving
    -- every later spec running against a mouse frozen at (500, 400)
    finally(function()
      pcall(function() container:onRelease(container.adjLabel, event) end)
      geyser.getMousePosition = realGetMousePosition
    end)
    container:onRelease(container.adjLabel, event)
    container:onClick(container.adjLabel, event)
    container:onClick(container.adjLabel, event)

    -- one geometry update over this container and its child is the yardstick, so
    -- the spec holds whatever the machine's window size makes the subtree cost
    local oneUpdate = placements(function() container:set_constraints(container) end)
    local steps = 3
    local wholeDrag = placements(function()
      for _ = 1, steps do
        pointerX, pointerY = pointerX - 5, pointerY - 5
        container:onMove(container.adjLabel, event)
      end
    end)

    assert.is_true(container:get_width() < 300, "the drag has to have resized the container")
    assert.are.equal(oneUpdate * steps, wholeDrag)
  end)
end)

-- The parts of Adjustable.Container that are not driven by the mouse: the main
-- window borders it reserves, the settings it writes to disk, the lock styles
-- and custom items it puts in its own right click menu, and the two functions
-- that switch its constraints between pixels and percentages.
describe("Tests Adjustable.Container borders, persistence and menu items", function()
  local containers
  local topLevelBefore
  local borderBefore
  local bordersBefore
  local scratchDir = getMudletHomeDir() .. "/gapAdjustableScratch/"

  local function newTopLevelObjects()
    local new = {}
    for name in pairs(Geyser.windowList) do
      if not topLevelBefore[name] then
        new[#new + 1] = name
      end
    end
    table.sort(new)
    return new
  end

  -- Every container is made with autoLoad and autoSave off: loading would pick
  -- up whatever a previous run left in the profile, and saving would write this
  -- file's layouts into it.
  local function make(name, cons)
    cons = cons or {}
    cons.name = name
    cons.x, cons.y = cons.x or 0, cons.y or 0
    cons.width, cons.height = cons.width or 200, cons.height or 100
    cons.autoLoad, cons.autoSave = false, false
    local container = Adjustable.Container:new(cons)
    containers[#containers + 1] = container
    return container
  end

  -- setMainWindowSize sizes the application window while getMainWindowSize
  -- reads the console inside it, so the difference between the two has to be
  -- measured before the console can be resized to a wanted size. Measuring it
  -- means shrinking the window, so this puts it back before it returns
  local function consoleChrome()
    local width, height = getMainWindowSize()
    setMainWindowSize(width, height)
    pumpEvents(50)
    local innerWidth, innerHeight = getMainWindowSize()
    setMainWindowSize(width + (width - innerWidth), height + (height - innerHeight))
    pumpEvents(50)
    return width - innerWidth, height - innerHeight
  end

  -- In a compact main window the starter UI's bars and chat buttons hold the top and
  -- bottom borders, which the exact comparisons here need to themselves, and it lays
  -- itself out again on every resize made here. A hidden strip still counts as on its
  -- border, since show() takes the border back, so it is let go of the border too.
  local starterFitDock
  local starterStripBorders = {}
  setup(function()
    if type(BaseUI) == "table" and type(BaseUI.fitDock) == "function" then
      starterFitDock = BaseUI.fitDock
      BaseUI.fitDock = function() end
      for _, strip in ipairs({ "vitalsBar", "chatButtonRow", "chatSheet" }) do
        local container = BaseUI[strip]
        if container then
          container:hide()
          starterStripBorders[strip] = container.hiddenAttached
          container.hiddenAttached = nil
        end
      end
    end
  end)

  teardown(function()
    if starterFitDock then
      for strip, border in pairs(starterStripBorders) do
        BaseUI[strip].hiddenAttached = border
      end
      BaseUI.fitDock = starterFitDock
      BaseUI.fitDock()
    end
  end)

  before_each(function()
    containers = {}
    borderBefore = getBorderLeft()
    -- every border of an axis is written when either side of it is reserved, so an
    -- exact comparison below is only meaningful while this block owns both sides -
    -- and a reservation stranded here would follow the shared console into the next
    -- spec file, so all four are put back in after_each rather than per spec
    bordersBefore = {getBorderTop(), getBorderBottom(), getBorderLeft(), getBorderRight()}
    assert.is_true(table.is_empty(Adjustable.Container.Attached.left or {}),
                   "something is still attached to the left border")
    topLevelBefore = {}
    for name in pairs(Geyser.windowList) do
      topLevelBefore[name] = true
    end
  end)

  after_each(function()
    -- the right click menu opens a nest, which arms a timer that would fire on
    -- deleted labels seconds later
    if Geyser.Label.closeAllTimer then
      killTimer(Geyser.Label.closeAllTimer)
      Geyser.Label.closeAllTimer = nil
    end
    -- pcall, because a raise in one teardown would otherwise strand every
    -- container after it, each still holding a border reservation and a live
    -- sysWindowResizeEvent handler
    local teardownError
    for index = #containers, 1, -1 do
      local container = containers[index]
      local ok, err = pcall(function()
        if container.attached then
          container:detach()
        end
        container:deleteSaveFile()
        container:deleteSaveFile(scratchDir)
        if Adjustable.Container.all[container.name] == container then
          container:delete()
        end
      end)
      teardownError = teardownError or (not ok and err)
      Adjustable.Container.all[container.name] = nil
      local registered = table.index_of(Adjustable.Container.all_windows, container.name)
      if registered then
        table.remove(Adjustable.Container.all_windows, registered)
      end
    end
    containers = {}
    -- menu labels are registered at the top of Geyser rather than under the
    -- container, so anything a failed delete stranded is swept here
    for _, name in ipairs(newTopLevelObjects()) do
      local object = Geyser.windowList[name]
      if object then
        -- the scroll tables are keyed by the label object and outlive it
        Geyser.Label.scrollV[object] = nil
        Geyser.Label.scrollH[object] = nil
        object:delete()
      end
    end
    if lfs.attributes(scratchDir, "mode") == "directory" then
      for file in lfs.dir(scratchDir) do
        if file ~= "." and file ~= ".." then
          os.remove(scratchDir .. file)
        end
      end
      lfs.rmdir(scratchDir)
    end
    -- last, because detaching above is what hands the borders back: a restore from
    -- an inner after_each, or from a spec's own finally(), runs before that and nets
    -- nothing. Before the raise too, so a teardown failure cannot strand a
    -- reservation on the console every later spec file shares
    setBorderTop(bordersBefore[1])
    setBorderBottom(bordersBefore[2])
    setBorderLeft(bordersBefore[3])
    setBorderRight(bordersBefore[4])
    if teardownError then
      error(teardownError)
    end
  end)

  describe("Adjustable.Container:adjustBorder/setBorderMargin/resetBorder", function()
    it("does nothing for a container that is not attached", function()
      local container = make("gapLoose")
      assert.is_false(container:adjustBorder())
      assert.are.equal(borderBefore, getBorderLeft())
    end)

    it("reserves the container's own width plus its margin", function()
      local container = make("gapMargin", {width = 200})
      container:attachToBorder("left")
      assert.are.equal(5, container.attachedMargin)
      assert.are.equal(container:get_width() + container:get_x() + 5, getBorderLeft())
    end)

    it("setBorderMargin widens the reservation by the margin it is given", function()
      local container = make("gapWiderMargin", {width = 200})
      container:attachToBorder("left")
      local reserved = getBorderLeft()

      container:setBorderMargin(25)

      assert.are.equal(25, container.attachedMargin)
      assert.are.equal(reserved + 20, getBorderLeft())
    end)

    it("re-reserves after the container is resized", function()
      local container = make("gapResized", {width = 200})
      container:attachToBorder("left")
      container:resize(300, 100)
      container:adjustBorder()
      assert.are.equal(container:get_width() + container:get_x() + 5, getBorderLeft())
    end)

    it("follows a container a script lays out again with set_constraints and reposition", function()
      local container = make("gapSetConstraints", {width = 112})
      container:attachToBorder("left")
      container:resize(350, nil)
      assert.are.equal(350 + container:get_x() + 5, getBorderLeft())

      container:set_constraints({x = 0, y = 0, width = 112, height = 100})
      container:reposition()

      assert.are.equal(112, container:get_width())
      assert.are.equal(112 + container:get_x() + 5, getBorderLeft())
    end)

    -- a script setting it from its own sysWindowResizeEvent handler would otherwise trade writes with the container forever
    it("leaves a border a script sets alone while the container stays where it is", function()
      local container = make("gapScriptBorder", {width = 112})
      container:attachToBorder("left")
      -- primes resizeBorder()'s recorded window size; until then any resize event re-reserves the border
      raiseEvent("sysWindowResizeEvent", getMainWindowSize())

      setBorderLeft(300)
      raiseEvent("sysWindowResizeEvent", getMainWindowSize())

      assert.are.equal(300, getBorderLeft())
    end)

    it("detaches a container a script lays out again out of reach of its border, though its request is unchanged", function()
      local winw = getMainWindowSize()
      local container = make("gapShrunkInPlace", {x = winw - 300, width = 300})
      container:attachToBorder("right")
      raiseEvent("sysWindowResizeEvent", getMainWindowSize())

      container:set_constraints({x = winw - 300, y = 0, width = 40, height = 100})
      container:reposition()

      assert.is_false(container.attached)
    end)

    it("re-reserves a container a resize handler lays out again while its own border is being written", function()
      local winw = getMainWindowSize()
      local near = make("gapMidWriteNear", {width = 112})
      local far = make("gapMidWriteFar", {x = winw - 100, width = 100})
      near:attachToBorder("left")
      far:attachToBorder("right")
      raiseEvent("sysWindowResizeEvent", getMainWindowSize())
      local fired = false
      local handler = registerAnonymousEventHandler("sysWindowResizeEvent", function()
        if not fired then
          fired = true
          near:set_constraints({x = 0, y = 0, width = 200, height = 100})
          near:reposition()
        end
      end)
      finally(function() killAnonymousEventHandler(handler) end)

      near:setBorderMargin(6)
      raiseEvent("sysWindowResizeEvent", getMainWindowSize())

      assert.are.equal(200 + near:get_x() + 6, getBorderLeft())
    end)

    it("detaches a container that has been moved out of reach of its border", function()
      local container = make("gapOutOfReach", {width = 100})
      container:attachToBorder("left")
      assert.are.equal("left", container.attached)

      local mainWidth = getMainWindowSize()
      container:move(mainWidth * 0.5, 10)
      container:adjustBorder()

      assert.is_false(container.attached)
      assert.are.equal(0, getBorderLeft())
    end)

    it("detaches a container that has been minimized or hidden", function()
      local minimized = make("gapMinimized", {width = 100})
      minimized:attachToBorder("left")
      minimized:minimize()
      assert.is_false(minimized.attached)
      assert.are.equal(0, getBorderLeft())

      -- Geyser's own hide, as Adjustable's gives the border back by itself
      local hidden = make("gapHidden", {width = 100})
      hidden:attachToBorder("left")
      Geyser.Container.hide(hidden)
      hidden:adjustBorder()
      assert.is_false(hidden.attached)
      assert.are.equal(0, getBorderLeft())
    end)

    it("keeps the widest reservation when two containers share a border", function()
      local narrow = make("gapNarrow", {width = 100})
      local wide = make("gapWide", {width = 300})
      narrow:attachToBorder("left")
      wide:attachToBorder("left")
      assert.are.equal(wide.borderSize, getBorderLeft())

      -- the wide one going away leaves the narrow one's reservation behind
      wide:detach()
      assert.are.equal(narrow.borderSize, getBorderLeft())
    end)

    it("resetBorder gives the whole border back once nothing is attached", function()
      local container = make("gapReset", {width = 200})
      container:attachToBorder("left")
      assert.is_true(getBorderLeft() > 0)
      container:detach()
      assert.are.equal(0, getBorderLeft())
      -- and asking again is idempotent rather than reserving anything back
      container:resetBorder("left")
      assert.are.equal(0, getBorderLeft())
    end)

    it("leaves the console some of the window when the container is as big as it", function()
      local winw = getMainWindowSize()
      local container = make("gapFullWidth", {width = winw})
      container:attachToBorder("left")
      assert.is_true(getBorderLeft() < winw, "the container reserved the whole window")
      assert.is_true(getColumnCount() > 0, "no columns were left for text")
    end)

    -- the top and bottom borders are bounded against the window's height, which
    -- the left-attached cases above never reach
    it("leaves the console some of the window when the container is as tall as it", function()
      local _, winh = getMainWindowSize()
      local topBefore = getBorderTop()
      finally(function() setBorderTop(topBefore) end)
      local container = make("gapFullHeight", {height = winh})
      container:attachToBorder("top")
      assert.is_true(getBorderTop() < winh, "the container reserved the whole window")
      assert.is_true(getRowCount() > 0, "no rows were left for text")
    end)

    -- a container that stops short of the edge keeps the reservation that clears
    -- its own far edge, so no text is laid out underneath it
    it("leaves a container that does not reach the edge reserving its whole width", function()
      local winw = getMainWindowSize()
      local container = make("gapShortOfEdge", {width = math.floor(winw * 0.85)})
      container:attachToBorder("left")
      assert.are.equal(container:get_width() + container:get_x() + container.attachedMargin, getBorderLeft())
    end)

    -- detaching re-settles the whole axis, so the border left behind is what the
    -- containers still on it ask for and not what the one that left was holding
    it("keeps the capped reservation when a smaller container detaches", function()
      local winw = getMainWindowSize()
      local narrow = make("gapCapNarrow", {width = 100})
      local wide = make("gapCapWide", {width = winw})
      narrow:attachToBorder("left")
      wide:attachToBorder("left")
      local capped = getBorderLeft()

      narrow:detach()

      assert.are.equal(capped, getBorderLeft())
      assert.is_true(getColumnCount() > 0, "no columns were left for text")
    end)

    -- the pair the specs below share: one container filling the window from the top
    -- edge, and a short one sitting on the bottom edge. The exact comparisons they
    -- make are only meaningful while this block owns both sides of the axis
    local function oppositePair(prefix)
      local _, winh = getMainWindowSize()
      assert.is_true(table.is_empty(Adjustable.Container.Attached.top or {}),
                     "something is still attached to the top border")
      assert.is_true(table.is_empty(Adjustable.Container.Attached.bottom or {}),
                     "something is still attached to the bottom border")
      local short = make(prefix .. "Short", {height = math.floor(winh * 0.12), y = math.floor(winh * 0.88)})
      local tall = make(prefix .. "Tall", {height = winh})
      return short, tall
    end

    -- what the two borders of the vertical axis have between them, by the same rule
    -- the library uses. Derived from the font rather than written down, so these
    -- specs hold at whatever size the console happens to be
    local function spareHeight()
      local _, winh = getMainWindowSize()
      local _, charHeight = calcFontSize("main")
      return winh - math.max(40, 2 * charHeight)
    end

    local function wantedBottom(container)
      local _, winh = getMainWindowSize()
      return winh + container.attachedMargin - container:get_y()
    end

    -- a bound that only looks at one border is no bound at all: the container facing
    -- it across the console reserves against the same height
    it("leaves the console rows with a container on the top and the bottom at once", function()
      local _, winh = getMainWindowSize()
      local short, tall = oppositePair("gapOpposite")

      short:attachToBorder("bottom")
      tall:attachToBorder("top")

      -- the premise: a short container is only allowed onto the bottom border while
      -- it is near it, and these figures are meaningless once it has been turned away
      assert.are.equal("bottom", short.attached)
      assert.is_true(getBorderTop() + getBorderBottom() < winh, "the two containers reserved the whole height")
      assert.is_true(getRowCount() > 0, "no rows were left for text")
      -- exact, both sides: the short container asks for less than half of what the
      -- axis can spare and so keeps all of it, and the tall one keeps the rest. An
      -- implementation that halved the axis, or reserved nothing at all, satisfies
      -- the two assertions above and fails these
      assert.are.equal(wantedBottom(short), getBorderBottom())
      assert.are.equal(spareHeight() - getBorderBottom(), getBorderTop())
    end)

    it("leaves the console columns with a container on the left and the right at once", function()
      local winw = getMainWindowSize()
      local charWidth = calcFontSize("main")
      local spare = winw - math.max(40, 2 * charWidth)
      assert.is_true(table.is_empty(Adjustable.Container.Attached.right or {}),
                     "something is still attached to the right border")
      local first = make("gapOppositeFirst", {width = winw})
      local second = make("gapOppositeSecond", {width = winw})

      first:attachToBorder("left")
      second:attachToBorder("right")

      assert.is_true(getBorderLeft() + getBorderRight() < winw, "the two containers reserved the whole width")
      assert.is_true(getColumnCount() > 0, "no columns were left for text")
      -- two equally greedy containers halve what the axis can spare. The equality
      -- alone would also hold of an implementation that reserved nothing
      assert.are.equal(math.floor(spare / 2), getBorderLeft())
      assert.are.equal(math.floor(spare / 2), getBorderRight())
    end)

    it("hands a side back exactly what it gave up when the container facing it detaches", function()
      local short, tall = oppositePair("gapReturn")
      short:attachToBorder("bottom")
      tall:attachToBorder("top")
      local shared = getBorderTop()

      short:detach()

      assert.is_true(shared < getBorderTop(), "the top border gave up nothing to the container below it")
      assert.are.equal(spareHeight(), getBorderTop())
      assert.are.equal(0, getBorderBottom(), "the border the detached container held was not released")
      assert.is_true(getRowCount() > 0, "no rows were left for text")

      tall:detach()

      assert.are.equal(0, getBorderTop())
      assert.are.equal(0, getBorderBottom())
    end)

    -- the other detach order settles an axis whose near side is empty and whose far
    -- side still has a container on it, which nothing else here reaches
    it("releases both borders when the greedy container detaches first", function()
      local short, tall = oppositePair("gapReverse")
      short:attachToBorder("bottom")
      tall:attachToBorder("top")

      tall:detach()

      assert.are.equal(0, getBorderTop())
      assert.are.equal(wantedBottom(short), getBorderBottom())

      short:detach()

      assert.are.equal(0, getBorderTop())
      assert.are.equal(0, getBorderBottom())
    end)

    -- both sides are measured whenever either is reserved, so neither container gets
    -- a better share for having been attached first
    it("reserves the same borders whichever of two opposite containers is attached first", function()
      local short, tall = oppositePair("gapOrder")

      short:attachToBorder("bottom")
      tall:attachToBorder("top")
      local topFirst, bottomFirst = getBorderTop(), getBorderBottom()
      short:detach()
      tall:detach()

      tall:attachToBorder("top")
      short:attachToBorder("bottom")

      assert.are.equal(topFirst, getBorderTop())
      assert.are.equal(bottomFirst, getBorderBottom())
      -- the discriminating one: both orders agree on an unbounded pair too, so what
      -- has to be pinned is that the pair they agree on is the whole of what the
      -- axis can spare and no more
      assert.are.equal(spareHeight(), getBorderTop() + getBorderBottom())
      assert.is_true(getRowCount() > 0, "no rows were left for text")
    end)

    -- the facing side is measured again rather than read from what it last asked
    -- for: only a fresh measurement notices that the container facing this one has
    -- changed size without its own handler running
    it("measures the facing side again when that is the side that changed", function()
      local _, winh = getMainWindowSize()
      local shrunk = math.floor(winh * 0.5)
      local short, tall = oppositePair("gapStale")
      short:attachToBorder("bottom")
      tall:attachToBorder("top")
      assert.is_true(getBorderTop() > shrunk + tall.attachedMargin,
                     "the top container is not the one giving room up, so shrinking it proves nothing")

      -- Geyser's own resize, so the Adjustable override and its adjustBorder() are
      -- both bypassed and tall's reservation is left stale
      Geyser.Container.resize(tall, nil, shrunk)
      short:adjustBorder()

      assert.are.equal(shrunk + tall:get_y() + tall.attachedMargin, getBorderTop())
      assert.are.equal(wantedBottom(short), getBorderBottom())
    end)

    -- Geyser's own hide leaves a container attached, so the first border written
    -- here dispatches a resize event into a handler that detaches it: the facing
    -- border has to be measured after that, or it reserves room for something that
    -- is no longer there and the console is left with no rows after all
    it("reserves nothing for a container a nested detach took off the facing border", function()
      local _, winh = getMainWindowSize()
      local short, tall = oppositePair("gapNested")
      short:attachToBorder("bottom")
      Geyser.Container.hide(short)

      tall:attachToBorder("top")

      assert.is_false(short.attached)
      assert.are.equal(0, getBorderBottom(), "room was kept for a container that is no longer attached")
      assert.are.equal(spareHeight(), getBorderTop())
      assert.is_true(getRowCount() > 0, "no rows were left for text")
    end)

    -- a border nobody is attached to is not this code's to write
    it("leaves a hand-set border on a side nothing is attached to alone", function()
      local winw = getMainWindowSize()
      assert.is_true(table.is_empty(Adjustable.Container.Attached.right or {}),
                     "something is still attached to the right border")
      setBorderRight(120)
      local wide = make("gapHandSet", {width = winw})

      wide:attachToBorder("left")

      assert.are.equal(120, getBorderRight())
      assert.is_true(getBorderLeft() > 0, "the container on the left reserved nothing")
    end)

    -- the widest container on a side decides what that side asks for, and the split
    -- is then between the two sides rather than between the containers
    it("takes the widest request on a crowded side into a contested axis", function()
      local _, winh = getMainWindowSize()
      local short, tall = oppositePair("gapCrowd")
      local shorter = make("gapCrowdShorter", {height = math.floor(winh * 0.05), y = math.floor(winh * 0.95)})

      short:attachToBorder("bottom")
      shorter:attachToBorder("bottom")
      tall:attachToBorder("top")

      assert.are.equal(wantedBottom(short), getBorderBottom())
      assert.are.equal(spareHeight() - getBorderBottom(), getBorderTop())
      assert.is_true(getRowCount() > 0, "no rows were left for text")
    end)

    -- settling an axis writes two borders, and each write dispatches a resize event
    -- into every attached container's handler, which settles the axis again. Only
    -- Host::setBorders ignoring an unchanged border ends that chain, so a change
    -- that broke the chain would hang the suite rather than fail it
    it("settles a contested axis in a bounded number of border writes", function()
      local short, tall = oppositePair("gapWrites")
      short:attachToBorder("bottom")
      local writes = 0
      local realTop, realBottom = setBorderTop, setBorderBottom
      _G.setBorderTop = function(...) writes = writes + 1 return realTop(...) end
      _G.setBorderBottom = function(...) writes = writes + 1 return realBottom(...) end
      finally(function() _G.setBorderTop, _G.setBorderBottom = realTop, realBottom end)

      tall:attachToBorder("top")

      assert.is_true(writes > 0, "no border was written at all")
      assert.is_true(writes <= 8,
        string.format("attaching the second container of a pair wrote a border %d times", writes))
    end)

    it("keeps the console its rows through a window resize with both sides attached", function()
      local chromeWidth, chromeHeight = consoleChrome()
      local startWidth, startHeight = getMainWindowSize()
      local short, tall = oppositePair("gapResizePair")
      short:attachToBorder("bottom")
      tall:attachToBorder("top")
      assert.are.equal(spareHeight(), getBorderTop() + getBorderBottom())

      setMainWindowSize(startWidth + chromeWidth, math.floor(startHeight * 0.6) + chromeHeight)
      pumpEvents(50)
      local shrunkHeight = select(2, getMainWindowSize())
      local shrunkTop, shrunkBottom, shrunkRows = getBorderTop(), getBorderBottom(), getRowCount()
      local shrunkSpare = spareHeight()
      setMainWindowSize(startWidth + chromeWidth, startHeight + chromeHeight)
      pumpEvents(50)

      assert.is_true(shrunkHeight < startHeight * 0.8,
        string.format("the window did not resize, so nothing here is under test: asked for 60%% of %dpx and the console became %dpx", startHeight, shrunkHeight))
      assert.are.equal(shrunkSpare, shrunkTop + shrunkBottom)
      assert.is_true(shrunkRows > 0, "no rows were left for text in the shrunk window")
      assert.are.equal(spareHeight(), getBorderTop() + getBorderBottom())
      assert.is_true(getRowCount() > 0, "no rows were left for text once the window was put back")
    end)
  end)

  describe("Adjustable.Container:connectToBorder/disconnect", function()
    it("does nothing for a container that is not attached", function()
      local container = make("gapUnattached")
      local ok, message = container:connectToBorder("left")
      assert.is_nil(ok)
      assert.is_truthy(message:find("not attached to a border", 1, true))
      assert.is_nil(container.connectedToBorder)
      assert.is_nil(container.connectedContainers)
    end)

    it("records the connection on both containers", function()
      local anchor = make("gapAnchor", {width = 150})
      local follower = make("gapFollower", {width = 150, y = 200})
      anchor:attachToBorder("left")
      follower:attachToBorder("left")

      follower:connectToBorder("left")

      assert.is_true(follower.connectedToBorder.left)
      assert.is_true(anchor.connectedToBorder.left)
      assert.is_true(anchor.connectedContainers[follower.name])
    end)

    it("lines a connected container up with the one it is connected to", function()
      local anchor = make("gapLineAnchor", {width = 150})
      local follower = make("gapLineFollower", {width = 60, y = 200})
      anchor:attachToBorder("left")
      follower:attachToBorder("left")

      follower:connectToBorder("left")

      -- both are on the same border, so the follower takes the anchor's width
      assert.are.equal(anchor:get_width(), follower:get_width())
      assert.are.equal(anchor:get_x(), follower:get_x())
    end)

    it("disconnect unhooks it from every container it was connected to", function()
      local anchor = make("gapDropAnchor", {width = 150})
      local follower = make("gapDropFollower", {width = 150, y = 200})
      anchor:attachToBorder("left")
      follower:attachToBorder("left")
      follower:connectToBorder("left")

      follower:disconnect()

      assert.is_nil(follower.connectedToBorder)
      assert.is_nil(follower.connectedContainers)
      assert.is_nil(anchor.connectedContainers)
    end)

    it("refuses a border whose last container has detached", function()
      local top = make("gapEmptyTop", {width = 300, height = 50})
      local follower = make("gapEmptyFollower", {width = 150, y = 200})
      top:attachToBorder("top")
      top:detach()
      follower:attachToBorder("left")
      assert.is_true(table.is_empty(Adjustable.Container.Attached.top))

      local ok, message = follower:connectToBorder("top")

      assert.is_nil(ok)
      assert.is_truthy(message:find("nothing is attached to the top border", 1, true))
      assert.is_nil(follower.connectedToBorder)
    end)

    it("connects to a border named in any case", function()
      local anchor = make("gapCaseAnchor", {width = 150})
      local follower = make("gapCaseFollower", {width = 150, y = 200})
      anchor:attachToBorder("left")
      follower:attachToBorder("left")
      assert.is_true(follower:connectToBorder("Left"))
      assert.is_true(follower.connectedToBorder.left)
      assert.is_nil(follower.connectedToBorder.Left)
      assert.is_true(anchor.connectedToBorder.left)
      assert.are.equal(anchor, follower.connectedContainers[anchor.name])
      assert.is_true(anchor.connectedContainers[follower.name])
    end)

    it("refuses a border that does not exist", function()
      local anchor = make("gapBadAnchor", {width = 150})
      local follower = make("gapBadFollower", {width = 150, y = 200})
      anchor:attachToBorder("left")
      follower:attachToBorder("left")
      for _, border in ipairs({"middle", 5}) do
        local ok, message = follower:connectToBorder(border)
        assert.is_nil(ok)
        assert.is_truthy(message:find('"top", "bottom", "left" or "right" expected', 1, true))
      end
      assert.is_nil((follower:connectToBorder(nil)))
      assert.is_nil(follower.connectedToBorder)
      assert.is_nil(anchor.connectedContainers)
    end)

    it("disconnect is safe on a container that was never connected", function()
      local container = make("gapNeverConnected")
      assert.has_no.errors(function() container:disconnect() end)
    end)

    it("adjustConnectedContainers does nothing without a border or connections", function()
      local container = make("gapNoConnections")
      assert.is_false(container:adjustConnectedContainers())
      container:attachToBorder("left")
      assert.is_false(container:adjustConnectedContainers())
    end)
  end)

  describe("Adjustable.Container:resizeBorder", function()
    -- measured on the resize event itself: a border that trails the window by a timer is one the text lags behind for a whole drag
    -- tempTimer is stubbed so a regression to the deferred form leaves no timer to fire on a deleted container 0.2s later; armed() catches one that defers as well as measures
    local function countTimers()
      local armed = 0
      local realTempTimer = tempTimer
      _G.tempTimer = function() armed = armed + 1 return -1 end
      finally(function() _G.tempTimer = realTempTimer end)
      return function() return armed end
    end

    -- resize() renews the reservation itself now, so this goes behind the border's back: bump the margin, forget the size last seen
    local function stale(container)
      container.attachedMargin = container.attachedMargin + 15
      container.old_w_value, container.old_h_value = -1, -1
    end

    it("re-measures the border on the event, arming no timer", function()
      local container = make("gapResizeBorder", {width = 200})
      container:attachToBorder("left")
      local armed = countTimers()

      stale(container)
      container:resizeBorder()

      assert.are.equal(container:get_width() + container:get_x() + container.attachedMargin, getBorderLeft())
      assert.are.equal(0, armed())
    end)

    it("re-measures a container attached to the top, so a vertical resize is not deferred either", function()
      local topBefore = getBorderTop()
      finally(function() setBorderTop(topBefore) end)
      local container = make("gapResizeBorderTop", {height = 100})
      container:attachToBorder("top")
      local armed = countTimers()

      stale(container)
      container:resizeBorder()

      assert.are.equal(container:get_height() + container:get_y() + container.attachedMargin, getBorderTop())
      assert.are.equal(0, armed())
    end)

    it("leaves the border alone when the window size has not moved", function()
      local container = make("gapResizeUnmoved", {width = 200})
      container:attachToBorder("left")
      countTimers()
      container:resizeBorder()
      local reserved = getBorderLeft()

      container.attachedMargin = container.attachedMargin + 15
      container:resizeBorder()

      assert.are.equal(reserved, getBorderLeft())
    end)

    it("sets the border once, though setting it raises another resize event", function()
      local container = make("gapResizeOnce", {width = 200})
      container:attachToBorder("left")
      local sets = 0
      local real = setBorderLeft
      _G.setBorderLeft = function(...) sets = sets + 1 return real(...) end
      finally(function() _G.setBorderLeft = real end)

      stale(container)
      container:resizeBorder()

      assert.are.equal(container:get_width() + container:get_x() + container.attachedMargin, getBorderLeft())
      assert.are.equal(1, sets)
    end)

    it("is run by the resize event itself", function()
      local container = make("gapResizeEvent", {width = 200})
      container:attachToBorder("left")

      stale(container)
      raiseEvent("sysWindowResizeEvent", getMainWindowSize())

      assert.are.equal(container:get_width() + container:get_x() + container.attachedMargin, getBorderLeft())
    end)

    -- handlers run in registration order, so one registered after attaching finds the border already measured
    it("follows a container that a later handler of the same event resizes", function()
      local container = make("gapResizeLater", {width = 150})
      container:attachToBorder("left")
      local handler = registerAnonymousEventHandler("sysWindowResizeEvent", function() container:resize(400, nil) end)
      finally(function() killAnonymousEventHandler(handler) end)

      container.old_w_value, container.old_h_value = -1, -1
      raiseEvent("sysWindowResizeEvent", getMainWindowSize())

      assert.are.equal(400 + container:get_x() + container.attachedMargin, getBorderLeft())
    end)

    it("moves a connected container along with it", function()
      local anchor = make("gapResizeAnchor", {width = 150})
      local follower = make("gapResizeFollower", {width = 150, y = 200})
      anchor:attachToBorder("left")
      follower:attachToBorder("left")
      follower:connectToBorder("left")
      anchor.old_w_value, anchor.old_h_value = getMainWindowSize()
      follower.old_w_value, follower.old_h_value = getMainWindowSize()

      anchor:resize(300, 100)
      anchor.old_w_value, anchor.old_h_value = -1, -1
      anchor:resizeBorder()

      assert.are.equal(300, follower:get_width())
    end)

    it("remembers the size it last saw", function()
      local container = make("gapResizeRemembers")
      countTimers()
      local mainWidth, mainHeight = getMainWindowSize()
      container:resizeBorder()
      assert.are.equal(mainWidth, container.old_w_value)
      assert.are.equal(mainHeight, container.old_h_value)
    end)
  end)

  describe("Adjustable.Container:save/load", function()
    it("writes to the directory it is given and reads back from it", function()
      local container = make("gapSaveDir", {x = 20, y = 30})
      assert.is_true(container:save(nil, scratchDir))
      assert.is_true(io.exists(scratchDir .. "gapSaveDir.lua"))
      assert.is_false(io.exists(container.defaultDir .. "gapSaveDir.lua"))

      container:move(300, 400)
      container:load(nil, scratchDir)
      assert.are.equal(20, container:get_x())
      assert.are.equal(30, container:get_y())
    end)

    it("creates every missing directory in the path it is given", function()
      local container = make("gapSaveNested", {x = 20, y = 30})
      local dir = scratchDir .. "nested/deeper/"
      -- the after_each only empties the scratch directory itself
      finally(function()
        os.remove(dir .. "gapSaveNested.lua")
        lfs.rmdir(scratchDir .. "nested/deeper")
        lfs.rmdir(scratchDir .. "nested")
      end)
      assert.is_true(container:save(nil, dir))
      assert.is_true(io.exists(dir .. "gapSaveNested.lua"))

      container:move(300, 400)
      container:load(nil, dir)
      assert.are.equal(20, container:get_x())
    end)

    it("reports settings it could not write rather than claim to have saved them", function()
      local container = make("gapSaveBlocked")
      lfs.mkdir(scratchDir)
      local blocker = scratchDir .. "notADirectory"
      local file = io.open(blocker, "w")
      file:write("")
      file:close()

      local ok, message = container:save(nil, blocker .. "/sub/")
      assert.is_nil(ok)
      assert.is_truthy(message:find("couldn't save settings", 1, true))
    end)

    it("writes over a corrupt save file rather than raising", function()
      local container = make("gapSaveOverCorrupt", {x = 20, y = 30})
      lfs.mkdir(scratchDir)
      local corrupt = io.open(scratchDir .. "gapSaveOverCorrupt.lua", "w")
      corrupt:write("this is not a saved layout {")
      corrupt:close()

      local ok, saved = pcall(container.save, container, "backup", scratchDir)
      assert.is_true(ok, tostring(saved))
      assert.is_true(saved)
      container:move(300, 400)
      container:load("backup", scratchDir)
      assert.are.equal(20, container:get_x())
    end)

    it("keeps a slot apart from the settings saved without one", function()
      local container = make("gapSlots", {x = 20, y = 30})
      container:save(nil, scratchDir)
      container:move(120, 60)
      container:save("backup", scratchDir)

      container:move(300, 400)
      container:load("backup", scratchDir)
      assert.are.equal(120, container:get_x())
      assert.are.equal(60, container:get_y())

      container:load(nil, scratchDir)
      assert.are.equal(20, container:get_x())
      assert.are.equal(30, container:get_y())
    end)

    it("attaches a container saved minimized to its border again when restored after loading", function()
      local container = make("gapMinAttached", {width = 150})
      assert.is_true(container:attachToBorder("left"))
      container:minimize()
      container:save(nil, scratchDir)
      container:restore()
      container:detach()

      container:load(nil, scratchDir)
      assert.is_true(container.minimized)
      container:restore()
      assert.are.equal("left", container.attached)
    end)

    it("attaches a container saved hidden and minimized to its border again when shown and restored after loading", function()
      local container = make("gapHideMinAttached", {width = 150})
      assert.is_true(container:attachToBorder("left"))
      container:hide()
      container:minimize()
      container:save(nil, scratchDir)
      container:show()
      container:restore()
      container:detach()

      container:load(nil, scratchDir)
      container:show()
      container:restore()
      assert.are.equal("left", container.attached)
    end)

    it("falls back to the default settings for a slot that was never saved", function()
      local container = make("gapMissingSlot", {x = 20, y = 30})
      container:save(nil, scratchDir)
      container:move(300, 400)
      container:load("nosuchslot", scratchDir)
      assert.are.equal(20, container:get_x())
    end)

    it("lower cases a border connection saved in mixed case", function()
      local anchor = make("gapSavedCaseAnchor", {width = 150})
      local follower = make("gapSavedCaseFollower", {width = 150, y = 200})
      anchor:attachToBorder("left")
      follower:attachToBorder("left")
      follower:connectToBorder("left")
      follower:save(nil, scratchDir)
      local file = scratchDir .. "gapSavedCaseFollower.lua"
      local saved = {}
      table.load(file, saved)
      saved.connectedToBorder = {Left = true}
      table.save(file, saved)

      follower:load(nil, scratchDir)

      assert.are.same({left = true}, follower.connectedToBorder)
    end)

    it("says so rather than raising when there is nothing to load", function()
      local container = make("gapNothingSaved")
      local message = container:load(nil, scratchDir)
      assert.is_string(message)
      assert.is_truthy(message:find("Couldn't load settings from", 1, true))
    end)

    it("keeps its padding when the saved one is invalid, and says so", function()
      local container = make("gapSavedBadPadding")
      Geyser.Label:new({name = "gapSavedBadPaddingChild", x = 0, y = 0, width = "100%", height = "100%"}, container)
      container:setPadding(25)
      container:save(nil, scratchDir)
      local messages = {}
      -- busted runs a spec in its own environment, so the stub has to go into _G to reach Geyser
      local realDebugc = _G.debugc
      _G.debugc = function(message) messages[#messages + 1] = message end
      finally(function() _G.debugc = realDebugc end)
      for _, padding in ipairs({-5, "nonsense", 1e20}) do
        local saved = {}
        table.load(scratchDir .. "gapSavedBadPadding.lua", saved)
        saved.padding = padding
        table.save(scratchDir .. "gapSavedBadPadding.lua", saved)

        assert.has_no.errors(function() container:load(nil, scratchDir) end)
        assert.are.equal(25, container.padding)
        assert.is_truthy(table.concat(messages, "\n"):find("ignored the invalid padding " .. tostring(padding), 1, true), table.concat(messages, "\n"))
        container:unlockContainer()
        assert.are.same({25, 50, 150, 25}, {getWindowGeometry("gapSavedBadPaddingChild")})
      end
    end)

    it("names the padding it ends up with when new() ignores one and a saved padding is loaded", function()
      local saving = make("gapNewBadPaddingLoaded", {defaultDir = scratchDir})
      saving:setPadding(25)
      assert.is_true(saving:save())
      saving:delete()
      local messages = {}
      -- busted runs a spec in its own environment, so the stub has to go into _G to reach Geyser
      local realDebugc = _G.debugc
      _G.debugc = function(message) messages[#messages + 1] = message end
      finally(function() _G.debugc = realDebugc end)
      local made = Adjustable.Container:new({name = "gapNewBadPaddingLoaded", x = 0, y = 0, width = 200, height = 100,
                                             padding = -5, defaultDir = scratchDir, autoSave = false})
      containers[#containers + 1] = made
      assert.are.equal(25, made.padding)
      local log = table.concat(messages, "\n")
      assert.is_truthy(log:find("ignored the invalid padding -5 given for gapNewBadPaddingLoaded, using 25", 1, true), log)
    end)

    it("brings back the padding, lock style and border margin", function()
      local container = make("gapSavedFields")
      container:setPadding(25)
      container:setBorderMargin(12)
      container:lockContainer("full")
      container:save(nil, scratchDir)

      container:unlockContainer()
      container:setPadding(10)
      container:setBorderMargin(5)

      container:load(nil, scratchDir)

      assert.are.equal(25, container.padding)
      assert.are.equal(12, container.attachedMargin)
      assert.are.equal("full", container.lockStyle)
      assert.is_true(container.locked)
    end)

    it("saves the full height to restore to after being minimized twice", function()
      local container = make("gapSavedMinimized", {height = 200})
      container:minimize()
      container:minimize()
      container:save(nil, scratchDir)
      container:delete()
      local saved = {}
      table.load(scratchDir .. "gapSavedMinimized.lua", saved)
      assert.are.equal("200px", saved.origh)

      -- reloaded at another height, so only the saved origh can give back 200
      local reloaded = make("gapSavedMinimized", {height = 300})
      reloaded:load(nil, scratchDir)
      reloaded:restore()
      assert.are.equal(200, reloaded:get_height())
    end)

    it("restores a layout saved with the collapsed height as the one to restore to", function()
      local container = make("gapSavedCollapsed", {height = 200})
      container:minimize()
      container:save(nil, scratchDir)
      local saved = {}
      table.load(scratchDir .. "gapSavedCollapsed.lua", saved)
      saved.origh = saved.height
      table.save(scratchDir .. "gapSavedCollapsed.lua", saved)
      container:delete()

      local reloaded = make("gapSavedCollapsed", {height = 200})
      reloaded:load(nil, scratchDir)
      assert.are.equal(tonumber(reloaded.buttonsize) + 10, reloaded:get_height())
      reloaded:restore()
      assert.are.equal(200, reloaded:get_height())
    end)

    it("rejects a slot or a directory of the wrong type", function()
      local container = make("gapBadArgs")
      assert.has_error(function() container:save({}) end)
      assert.has_error(function() container:save(nil, 5) end)
      assert.has_error(function() container:load({}) end)
      assert.has_error(function() container:load(nil, 5) end)
      assert.has_error(function() container:deleteSaveFile(5) end)
    end)

    -- which border a container was on is part of what it saves, so a layout that left
    -- the console without room for text would come back that way every time the
    -- profile was opened
    it("brings back a pair of opposite containers with the console still usable", function()
      local _, winh = getMainWindowSize()
      assert.is_true(table.is_empty(Adjustable.Container.Attached.top or {}),
                     "something is still attached to the top border")
      assert.is_true(table.is_empty(Adjustable.Container.Attached.bottom or {}),
                     "something is still attached to the bottom border")
      local short = make("gapSavedShort", {height = math.floor(winh * 0.12), y = math.floor(winh * 0.88)})
      local tall = make("gapSavedTall", {height = winh})
      short:attachToBorder("bottom")
      tall:attachToBorder("top")
      local savedTop, savedBottom = getBorderTop(), getBorderBottom()
      short:save(nil, scratchDir)
      tall:save(nil, scratchDir)
      short:detach()
      tall:detach()

      -- the order the two are restored in is whatever pairs() hands loadAll, so both
      -- have to end up at the same pair
      for _, order in ipairs({{short, tall}, {tall, short}}) do
        order[1]:load(nil, scratchDir)
        order[2]:load(nil, scratchDir)
        assert.are.equal(savedTop, getBorderTop())
        assert.are.equal(savedBottom, getBorderBottom())
        assert.is_true(getRowCount() > 0, "a saved layout came back with no rows for text")
        short:detach()
        tall:detach()
      end
    end)

    it("deleteSaveFile removes the file and says so when there is none", function()
      local container = make("gapDeleteSave")
      container:save(nil, scratchDir)
      assert.is_true(container:deleteSaveFile(scratchDir))
      assert.is_false(io.exists(scratchDir .. "gapDeleteSave.lua"))
      local message = container:deleteSaveFile(scratchDir)
      assert.is_string(message)
      assert.is_truthy(message:find("Couldn't find file to delete", 1, true))
    end)

    it("load deletes the corrupt file it read, not the one in the default directory", function()
      local container = make("gapCorruptLoad")
      container:save()
      container:save(nil, scratchDir)
      local corrupt = io.open(scratchDir .. "gapCorruptLoad.lua", "w")
      corrupt:write("this is not a saved layout {")
      corrupt:close()

      assert.is_false(container:load(nil, scratchDir))
      assert.is_false(io.exists(scratchDir .. "gapCorruptLoad.lua"))
      assert.is_true(io.exists(container.defaultDir .. "gapCorruptLoad.lua"))
    end)
  end)

  -- All three of these walk Adjustable.Container.all, which in a real profile
  -- also holds the containers a package such as the base UI built. Saving and
  -- then loading those would put a whole UI through a settings round trip in
  -- the middle of the suite, so the registry is narrowed to this block's own
  -- containers for the duration - which is what these functions iterate, so
  -- nothing about what they do goes unexercised.
  describe("Adjustable.Container:saveAll/loadAll/doAll", function()
    local function onlyTheseContainers(...)
      local registry = {}
      for _, container in ipairs({...}) do
        registry[container.name] = container
      end
      local real = Adjustable.Container.all
      Adjustable.Container.all = registry
      finally(function() Adjustable.Container.all = real end)
    end

    it("doAll runs the function over every registered container", function()
      local first = make("gapDoAllOne")
      local second = make("gapDoAllTwo")
      onlyTheseContainers(first, second)
      local seen = {}

      Adjustable.Container:doAll(function(container) seen[container.name] = true end)

      assert.is_true(seen[first.name])
      assert.is_true(seen[second.name])
    end)

    it("saveAll and loadAll cover every container at once", function()
      local first = make("gapAllOne", {x = 10, y = 10})
      local second = make("gapAllTwo", {x = 40, y = 40})
      onlyTheseContainers(first, second)

      Adjustable.Container:saveAll(nil, scratchDir)
      assert.is_true(io.exists(scratchDir .. "gapAllOne.lua"))
      assert.is_true(io.exists(scratchDir .. "gapAllTwo.lua"))

      first:move(300, 300)
      second:move(320, 320)

      Adjustable.Container:loadAll(nil, scratchDir)

      assert.are.equal(10, first:get_x())
      assert.are.equal(40, second:get_x())
    end)
  end)

  describe("Adjustable.Container:enableAutoSave/disableAutoSave", function()
    -- killAnonymousEventHandler answers nil and "Handler with ID 'n' not
    -- found." for an id it no longer holds, which is how a registration can be
    -- told apart from a dead one without raising sysExitEvent
    local function handlerAlive(id)
      if not id then
        return false
      end
      if killAnonymousEventHandler(id) then
        return true
      end
      return false
    end

    it("registers a handler that saves on exit, and kills it again", function()
      local container = make("gapAutoSave")
      -- made with autoSave off, so there is nothing registered to begin with
      assert.is_false(container.autoSave)
      assert.is_nil(container.autoSaveHandler)

      container:enableAutoSave()
      assert.is_true(container.autoSave)
      local handler = container.autoSaveHandler
      assert.is_not_nil(handler)

      container:disableAutoSave()
      assert.is_false(container.autoSave)
      -- the handler is really gone rather than only flagged off
      assert.is_false(handlerAlive(handler))
    end)

    it("keeps the one handler it already has rather than stacking a second", function()
      local container = make("gapAutoSaveOnce")
      container:enableAutoSave()
      local handler = container.autoSaveHandler
      container:enableAutoSave()
      assert.are.equal(handler, container.autoSaveHandler)
      container:disableAutoSave()
    end)

    it("registers a different, live handler again after disableAutoSave", function()
      local container = make("gapAutoSaveReenable")
      container:enableAutoSave()
      local firstHandler = container.autoSaveHandler
      assert.is_not_nil(firstHandler)

      container:disableAutoSave()
      assert.is_false(handlerAlive(firstHandler))
      assert.is_nil(container.autoSaveHandler)

      container:enableAutoSave()
      local secondHandler = container.autoSaveHandler
      assert.is_true(container.autoSave)
      assert.are_not.equal(firstHandler, secondHandler)
      assert.is_true(handlerAlive(secondHandler))
      container:disableAutoSave()
    end)

    it("does not error when disableAutoSave is called twice in a row", function()
      local container = make("gapAutoSaveTwice")
      -- starting from autoSave off means even the first call has no handler
      assert.has_no.errors(function() container:disableAutoSave() end)
      container:enableAutoSave()
      container:disableAutoSave()
      assert.has_no.errors(function() container:disableAutoSave() end)
      assert.is_false(container.autoSave)
      assert.is_nil(container.autoSaveHandler)
    end)
  end)

  describe("Adjustable.Container lock styles", function()
    it("locks with the style it is named", function()
      local container = make("gapLockNamed")
      assert.is_true(container:lockContainer("full"))
      assert.is_true(container.locked)
      assert.are.equal("full", container.lockStyle)
      -- the full style leaves no padding for the title bar
      assert.are.equal(container:get_x(), container.Inside:get_x())
      assert.are.equal(container:get_y(), container.Inside:get_y())
    end)

    it("locks with the style at the number it is given", function()
      local container = make("gapLockNumbered")
      -- the built in styles are registered in order: standard, border, full, light
      container:lockContainer(2)
      assert.are.equal("border", container.lockStyle)
      assert.are.equal(container.padding, container.Inside:get_y() - container:get_y())
    end)

    it("refuses a style name it does not know and stays unlocked", function()
      local container = make("gapLockUnknown")
      local ok, message = container:lockContainer("nonsense")
      assert.is_nil(ok)
      assert.is_truthy(message:find('unknown lock style "nonsense"', 1, true))
      assert.is_false(container.locked)
    end)

    it("refuses a style number it does not have and stays unlocked", function()
      local container = make("gapLockBadNumber")
      for _, lockNr in ipairs({99, 0, -1, 2.5}) do
        local ok, message = container:lockContainer(lockNr)
        assert.is_nil(ok)
        assert.is_truthy(message:find("there is no lock style number", 1, true))
      end
      assert.is_false(container.locked)
    end)

    it("newLockStyle refuses a style without a function and adds no menu item for it", function()
      local container = make("gapLockNoFunction")
      local styleCount = #container.lockStyles
      local ok, message = container:newLockStyle("gapEmptyStyle")
      assert.is_nil(ok)
      assert.is_truthy(message:find('"gapEmptyStyle" needs a function', 1, true))
      assert.are.equal(styleCount, #container.lockStyles)
      assert.is_nil(container.adjLabel:findMenuElement("lockStylesLabel.gapEmptyStyle"))
      ok, message = container:lockContainer("gapEmptyStyle")
      assert.is_nil(ok)
      assert.is_truthy(message:find('unknown lock style "gapEmptyStyle"', 1, true))
      assert.is_false(container.locked)
    end)

    it("locks with a style whose function is a callable table", function()
      local container = make("gapLockCallable")
      local ran = 0
      container:newLockStyle("gapCallableStyle", setmetatable({}, {__call = function() ran = ran + 1 end}))
      assert.is_true(container:lockContainer("gapCallableStyle"))
      assert.are.equal(1, ran)
      assert.is_true(container.locked)
    end)

    it("locks with the style its number names", function()
      local container = make("gapLockNumber")
      assert.is_true(container:lockContainer(3))
      assert.are.equal(container.lockStyles[3][1], container.lockStyle)
      assert.is_true(container.locked)
    end)

    -- a label's click callback gets Mudlet's mouse event table as its last argument
    it("ignores a mouse event as its first argument and locks with its current style", function()
      local container = make("gapLockClickEvent")
      container.lockStyle = "border"
      local event = {button = "LeftButton", buttons = {"LeftButton"}, x = 5, y = 5, globalX = 5, globalY = 5}
      assert.is_true(container:lockContainer(event))
      assert.are.equal("border", container.lockStyle)
      assert.is_true(container.locked)
      container:unlockContainer()
      assert.is_true(container:lockContainer(false, "full"))
      assert.are.equal("full", container.lockStyle)
    end)

    it("refuses an unknown style given as the second argument", function()
      local container = make("gapLockUnknownSecond")
      local ok, message = container:lockContainer(nil, "bogus")
      assert.is_nil(ok)
      assert.is_truthy(message:find('unknown lock style "bogus"', 1, true))
      assert.is_false(container.locked)
    end)

    it("keeps its lock and its style when it refuses a style", function()
      local container = make("gapLockKeep")
      assert.is_true(container:lockContainer("border"))
      assert.is_nil(container:lockContainer("bordr"))
      assert.is_nil(container:lockContainer(99))
      assert.is_true(container.locked)
      assert.are.equal("border", container.lockStyle)
    end)

    it("falls back to the standard style when its remembered one no longer exists", function()
      local container = make("gapLockStale")
      container.lockStyle = "goneSinceSaved"
      assert.is_true(container:lockContainer())
      assert.are.equal("standard", container.lockStyle)
      assert.is_true(container.locked)
    end)

    it("leaves a minimized container unlocked", function()
      local container = make("gapLockMinimized")
      container:minimize()
      local ok, message = container:lockContainer()
      assert.is_nil(ok)
      assert.is_truthy(message:find("a minimized container cannot be locked", 1, true))
      assert.is_false(container.locked)
      assert.is_nil(container:lockContainer("full"))
      assert.are.equal("standard", container.lockStyle)
    end)

    it("uses a remembered style once newLockStyle adds it, and saves it until then", function()
      local container = make("gapLockLater")
      container.lockStyle = "gapLaterStyle"
      assert.is_true(container:lockContainer())
      assert.are.equal("standard", container.lockStyle)
      container:save(nil, scratchDir)
      local saved = {}
      table.load(scratchDir .. "gapLockLater.lua", saved)
      assert.are.equal("gapLaterStyle", saved.lockStyle)

      local ran = 0
      container:newLockStyle("gapLaterStyle", function() ran = ran + 1 end)
      assert.are.equal(1, ran)
      assert.are.equal("gapLaterStyle", container.lockStyle)
      assert.is_true(container.locked)
    end)

    it("forgets a remembered style it could not use once another style is chosen", function()
      local container = make("gapLockStaleReplaced")
      container.lockStyle = "gapGoneStyle"
      assert.is_true(container:lockContainer())
      container:unlockContainer()
      container.lockStyle = "full"
      assert.is_true(container:lockContainer())
      container:save(nil, scratchDir)
      local saved = {}
      table.load(scratchDir .. "gapLockStaleReplaced.lua", saved)
      assert.are.equal("full", saved.lockStyle)
    end)

    it("takes a new style while locked and minimized and shows it once restored", function()
      local container = make("gapLockMinimizedRestyle")
      local reference = make("gapLockMinimizedReference")
      assert.is_true(reference:lockContainer("border"))
      assert.is_true(container:lockContainer("full"))
      container:minimize()
      assert.is_true(container:lockContainer("border"))
      assert.are.equal("border", container.lockStyle)
      container:restore()
      assert.are.equal(reference.Inside:get_y() - reference:get_y(), container.Inside:get_y() - container:get_y())
      assert.are.equal(reference.Inside:get_width(), container.Inside:get_width())
      assert.are.equal(reference.Inside:get_height(), container.Inside:get_height())
    end)

    it("newLockStyle applies a remembered style to a container that is locked and minimized", function()
      local container = make("gapLockLaterMinimized")
      container.lockStyle = "gapLaterMinimizedStyle"
      assert.is_true(container:lockContainer())
      container:minimize()
      local ran = 0
      assert.is_true(container:newLockStyle("gapLaterMinimizedStyle", function() ran = ran + 1 end))
      assert.are.equal(1, ran)
      assert.are.equal("gapLaterMinimizedStyle", container.lockStyle)
    end)

    it("is created locked and minimized when asked for both", function()
      local container = make("gapLockMinimizedNew", {minimized = true, locked = true, lockStyle = "border"})
      local reference = make("gapLockMinimizedNewReference", {minimized = true})
      assert.is_true(container.locked)
      assert.is_true(container.minimized)
      assert.is_true(container.exitLabel.hidden)
      assert.are.equal(reference:get_height(), container:get_height())
      container:restore()
      assert.are.equal(container.padding, container.Inside:get_y() - container:get_y())
    end)

    it("loads a layout saved locked and minimized as locked and minimized", function()
      local container = make("gapLockMinimizedSaved")
      assert.is_true(container:lockContainer("border"))
      container:minimize()
      container:save(nil, scratchDir)
      container:unlockContainer()
      container:restore()

      container:load(nil, scratchDir)
      assert.is_true(container.minimized)
      assert.is_true(container.locked)
      assert.are.equal("border", container.lockStyle)
    end)

    it("newLockStyle adds a style and a menu item for it", function()
      local container = make("gapNewLockStyle")
      local ran = 0
      assert.is_true(container:newLockStyle("gapCustomStyle", function() ran = ran + 1 end))

      assert.is_not_nil(container.lockStyles.gapCustomStyle)
      assert.is_not_nil(container.adjLabel:findMenuElement("lockStylesLabel.gapCustomStyle"))

      container:lockContainer("gapCustomStyle")
      assert.are.equal(1, ran)
      assert.are.equal("gapCustomStyle", container.lockStyle)
    end)

    it("newLockStyle ignores a name it already has", function()
      local container = make("gapDuplicateLockStyle")
      local styleCount = #container.lockStyles
      assert.is_true(container:newLockStyle("standard", function() end))
      assert.are.equal(styleCount, #container.lockStyles)
    end)

    it("unlockContainer puts the padding and the title back", function()
      local container = make("gapUnlock")
      container:setTitle("visible again")
      container:lockContainer("full")
      assert.is_nil(getLabelText(container.adjLabel.name):find("visible again", 1, true))

      container:unlockContainer()

      assert.is_false(container.locked)
      assert.are.equal(container.padding, container.Inside:get_x() - container:get_x())
      assert.are.equal(container.padding * 2, container.Inside:get_y() - container:get_y())
      assert.is_truthy(getLabelText(container.adjLabel.name):find("visible again", 1, true))
    end)
  end)

  describe("Adjustable.Container custom menu items", function()
    it("newCustomItem adds a menu item that runs the function it was given", function()
      local container = make("gapCustomItem")
      local seen
      container:newCustomItem("gapDoThing", function(self) seen = self end)

      local item = container.adjLabel:findMenuElement("customItemsLabel.gapDoThing")
      assert.is_not_nil(item)
      assert.are.equal("Adjustable.Container.customMenu", item.clickCallback)
      assert.are.same({container, "gapDoThing"}, item.clickArgs)

      container:customMenu("gapDoThing")
      assert.are.equal(container, seen)
    end)

    it("newCustomItem ignores a name it already has", function()
      local container = make("gapCustomItemTwice")
      container:newCustomItem("gapOnce", function() end)
      local itemCount = #container.customItems
      container:newCustomItem("gapOnce", function() end)
      assert.are.equal(itemCount, #container.customItems)
    end)

    it("newCustomItem says which menu parent is missing", function()
      -- addMenuLabel answers rather than raising, so without that answer being
      -- checked this comes out as a nil index on the line after it
      local container = make("gapCustomItemNoParent")
      -- take the submenu table away from "customItemsLabel", so it is still in
      -- the menu but has nowhere to put a child. Removing the label itself
      -- instead would orphan that table, and findMenuElement recurses forever
      -- on a submenu whose parent entry is gone.
      local menuItems = container.adjLabel.rightClickMenu.MenuItems
      table.remove(menuItems, table.index_of(menuItems, "customItemsLabel") + 1)

      local ok, message = pcall(function() container:newCustomItem("gapOrphan", function() end) end)

      assert.is_false(ok)
      assert.is_truthy(tostring(message):find("Couldn't find menu parent customItemsLabel", 1, true))
    end)

    it("customMenu does nothing while the container is minimized", function()
      local container = make("gapCustomMinimized")
      local runs = 0
      container:newCustomItem("gapCounted", function() runs = runs + 1 end)
      container:minimize()

      container:customMenu("gapCounted")

      assert.are.equal(0, runs)
      container:restore()
      container:customMenu("gapCounted")
      assert.are.equal(1, runs)
    end)
  end)

  describe("Adjustable.Container:changeMenuStyle/echoRightClickMenu", function()
    it("restyles every item in the right click menu", function()
      local container = make("gapMenuStyle")
      local light = getLabelStyleSheet(container.lockLabel.name)

      container:changeMenuStyle("dark")

      assert.are.equal("dark", container.menuStyleMode)
      local dark = getLabelStyleSheet(container.lockLabel.name)
      assert.are_not.equal(light, dark)
      assert.are.equal(dark, getLabelStyleSheet(container.saveLabel.name))
    end)

    it("echoRightClickMenu writes each item's text back onto its label", function()
      local container = make("gapEchoMenu")
      container.lockLabel:rawEcho("wiped")
      assert.are.equal("wiped", getLabelText(container.lockLabel.name))

      container:echoRightClickMenu()

      assert.are_not.equal("wiped", getLabelText(container.lockLabel.name))
      assert.is_truthy(getLabelText(container.lockLabel.name):find(container.lockLabel.txt, 1, true))
    end)
  end)

  describe("Adjustable.Container:hideObj", function()
    it("hides the container and gives its border reservation back", function()
      local container = make("gapHideObj", {width = 150})
      container:attachToBorder("left")
      assert.is_true(getBorderLeft() > 0)

      container:hideObj()

      assert.is_true(container.hidden)
      assert.is_false(windowVisible(container.adjLabel.name))
      assert.is_false(container.attached)
      assert.are.equal(0, getBorderLeft())
    end)

    it("takes its border back when shown again after the close button", function()
      local container = make("gapHideObjShow", {width = 150})
      container:attachToBorder("left")
      local reserved = getBorderLeft()

      container:hideObj()
      container:show()

      assert.are.equal("left", container.attached)
      assert.are.equal(reserved, getBorderLeft())
    end)

    it("gives its border back while hidden by hide() and takes it back on show()", function()
      local container = make("gapHideShow", {width = 150})
      container:attachToBorder("left")
      local reserved = getBorderLeft()

      container:hide()
      assert.is_false(container.attached)
      assert.are.equal(0, getBorderLeft())

      container:show()
      assert.are.equal("left", container.attached)
      assert.are.equal(reserved, getBorderLeft())
    end)

    it("stays detached when shown after being detached while hidden", function()
      local container = make("gapHideDetach", {width = 150})
      container:attachToBorder("left")
      container:hide()
      container:detach()
      container:show()
      assert.is_false(container.attached)
      assert.are.equal(0, getBorderLeft())
    end)

    it("comes back attached from a layout saved while hidden", function()
      local container = make("gapHiddenSaved", {width = 150})
      container:attachToBorder("left")
      local reserved = getBorderLeft()
      container:hide()
      container:save(nil, scratchDir)
      container:show()
      container:detach()

      container:load(nil, scratchDir)
      assert.is_true(container.hidden)
      assert.are.equal(0, getBorderLeft())
      container:show()
      assert.are.equal("left", container.attached)
      assert.are.equal(reserved, getBorderLeft())
    end)

    it("keeps following the container it is connected to while hidden", function()
      local anchor = make("gapHiddenAnchor", {width = 150, height = 200})
      local follower = make("gapHiddenFollower", {width = 150, y = 250, height = 200})
      anchor:attachToBorder("left")
      follower:attachToBorder("left")
      follower:connectToBorder("left")

      follower:hide()
      anchor:resize(250, nil)
      anchor:adjustConnectedContainers()
      assert.are.equal(anchor:get_x(), follower:get_x())
      assert.are.equal(anchor:get_width(), follower:get_width())

      follower:show()
      assert.are.equal("left", follower.attached)
      assert.are.equal(anchor:get_width(), follower:get_width())
    end)

    it("disconnect unhooks it from a container that is hidden", function()
      local anchor = make("gapHiddenDropAnchor", {width = 150, height = 200})
      local follower = make("gapHiddenDropFollower", {width = 150, y = 250, height = 200})
      anchor:attachToBorder("left")
      follower:attachToBorder("left")
      follower:connectToBorder("left")
      local followerWidth = follower:get_width()

      anchor:hide()
      follower:disconnect()
      anchor:show()

      assert.is_nil(anchor.connectedContainers)
      anchor:resize(250, nil)
      anchor:adjustConnectedContainers()
      assert.are.equal(followerWidth, follower:get_width())
    end)

    it("connects again from a layout saved while hidden", function()
      local anchor = make("gapHiddenSavedAnchor", {width = 150, height = 200})
      local follower = make("gapHiddenSavedFollower", {width = 150, y = 250, height = 200})
      anchor:attachToBorder("left")
      follower:attachToBorder("left")
      follower:connectToBorder("left")
      follower:hide()
      follower:save(nil, scratchDir)
      -- as at the next start, where nothing has connected to it yet
      follower:disconnect()

      follower:load(nil, scratchDir)
      follower:show()
      assert.is_true(anchor.connectedContainers[follower.name])
      anchor:resize(250, nil)
      anchor:adjustConnectedContainers()
      assert.are.equal(anchor:get_width(), follower:get_width())
    end)

    it("does not take back the border it was hidden from when loading a layout", function()
      local container = make("gapHiddenLoadOrder", {width = 150, height = 150})
      container:attachToBorder("left")
      container:save(nil, scratchDir)
      container:detach()
      container:attachToBorder("top")
      container:hide()

      local borders = {}
      container.attachToBorder = function(self, border)
        borders[#borders + 1] = border
        return Adjustable.Container.attachToBorder(self, border)
      end
      finally(function() container.attachToBorder = nil end)
      container:load(nil, scratchDir)

      assert.are.same({"left"}, borders)
      assert.are.equal("left", container.attached)
      assert.are.equal(0, getBorderTop())
    end)

    it("lets go of its border when shown out of reach of it", function()
      local container = make("gapHiddenMovedAway", {width = 150})
      container:attachToBorder("left")
      container:hide()
      container:move("60%", nil)

      container:show()

      assert.is_false(container.attached)
      assert.is_nil(container.hiddenAttached)
      assert.is_nil(container.resizeHandlerID)
      assert.are.equal(0, getBorderLeft())
    end)

    it("keeps the border it gave back when an attach to another one is refused while hidden", function()
      local container = make("gapHiddenRefused", {width = 150})
      container:attachToBorder("left")
      container:hide()
      local handler = container.resizeHandlerID

      assert.is_nil((container:attachToBorder("right")))
      assert.are.equal("left", container.hiddenAttached)
      assert.are.equal(handler, container.resizeHandlerID)

      container:show()
      assert.are.equal("left", container.attached)
      assert.are.equal(container.borderSize, getBorderLeft())
    end)

    it("reserves nothing for a container deleted while hidden", function()
      local container = make("gapDeletedHidden", {width = 600, height = 120})
      container:attachToBorder("top")
      container:hide()
      local handler = container.resizeHandlerID
      container:delete()
      assert.is_nil(container.hiddenAttached)
      assert.is_nil(container.resizeHandlerID)
      assert.is_false(killAnonymousEventHandler(handler) == true)

      container:show()

      assert.are.equal(0, getBorderTop())
      assert.is_nil(Adjustable.Container.Attached.top and Adjustable.Container.Attached.top.gapDeletedHidden)
    end)

    it("connects to a border whose only container is hidden", function()
      local anchor = make("gapHiddenOnlyAnchor", {width = 150, height = 400})
      local top = make("gapHiddenOnlyTop", {width = 500, height = 100})
      anchor:attachToBorder("left")
      top:attachToBorder("top")
      anchor:hide()

      assert.is_true(top:connectToBorder("left"))
      anchor:show()

      assert.is_true(anchor.connectedContainers[top.name])
      assert.are.equal(anchor:get_x() + anchor:get_width(), top:get_x())
    end)

    it("is followed once shown by a container that connected while it was hidden", function()
      local anchor = make("gapHiddenLateAnchor", {width = 150, height = 200})
      local follower = make("gapHiddenLateFollower", {width = 150, y = 250, height = 200})
      anchor:attachToBorder("left")
      follower:attachToBorder("left")
      anchor:hide()

      follower:connectToBorder("left")
      anchor:show()
      anchor:resize(250, nil)

      assert.are.equal(250, follower:get_width())
    end)

    it("keeps the size it was given while hidden and hands it to the containers connected to it", function()
      local anchor = make("gapHiddenResizeAnchor", {width = 150, height = 200})
      local follower = make("gapHiddenResizeFollower", {width = 150, y = 250, height = 200})
      anchor:attachToBorder("left")
      follower:attachToBorder("left")
      follower:connectToBorder("left")

      anchor:hide()
      anchor:resize(250, nil)
      anchor:show()

      assert.are.equal(250, anchor:get_width())
      assert.are.equal(250, follower:get_width())
    end)

    it("still leads the containers connected to it after being hidden and shown", function()
      local anchor = make("gapHiddenLeadAnchor", {width = 150, height = 200})
      local follower = make("gapHiddenLeadFollower", {width = 150, y = 250, height = 200})
      anchor:attachToBorder("left")
      follower:attachToBorder("left")
      follower:connectToBorder("left")

      anchor:hide()
      anchor:show()
      anchor:resize(320, nil)

      assert.are.equal(320, anchor:get_width())
      assert.are.equal(320, follower:get_width())
    end)

    it("lets a container on another border close up the gap while the one it follows is hidden", function()
      local left = make("gapGapLeft", {width = 150, height = 400})
      local top = make("gapGapTop", {x = 150, width = 500, height = 100})
      left:attachToBorder("left")
      top:attachToBorder("top")
      top:connectToBorder("left")
      local farEdge = top:get_x() + top:get_width()

      left:hide()
      assert.are.equal(0, top:get_x())
      assert.are.equal(farEdge, top:get_x() + top:get_width())

      left:show()
      assert.are.equal(left:get_x() + left:get_width(), top:get_x())
      assert.are.equal(farEdge, top:get_x() + top:get_width())
    end)

    it("lets a container on another border close up to the containers left on the border it follows", function()
      local wide = make("gapGapWide", {width = 300, height = 400})
      local top = make("gapGapWideTop", {x = 300, width = 500, height = 100})
      wide:attachToBorder("left")
      top:attachToBorder("top")
      top:connectToBorder("left")
      local narrow = make("gapGapNarrow", {width = 150, height = 400})
      narrow:attachToBorder("left")
      local farEdge = top:get_x() + top:get_width()
      assert.are.equal(300, top:get_x())

      wide:hide()
      assert.are.equal(narrow:get_x() + narrow:get_width(), top:get_x())
      assert.are.equal(farEdge, top:get_x() + top:get_width())

      narrow:hide()
      assert.are.equal(0, getBorderLeft())
      assert.are.equal(0, top:get_x())
      assert.are.equal(farEdge, top:get_x() + top:get_width())

      narrow:show()
      wide:show()
      assert.are.equal(wide:get_x() + wide:get_width(), top:get_x())
      assert.are.equal(farEdge, top:get_x() + top:get_width())
    end)

    it("lines a container up with the window's edge when it connects to a border whose containers are hidden", function()
      local left = make("gapGapHiddenFirst", {width = 150, height = 400})
      local top = make("gapGapHiddenFirstTop", {x = 200, width = 500, height = 100})
      left:attachToBorder("left")
      top:attachToBorder("top")
      local farEdge = top:get_x() + top:get_width()
      left:hide()

      assert.is_true(top:connectToBorder("left"))
      assert.are.equal(0, top:get_x())
      assert.are.equal(farEdge, top:get_x() + top:get_width())

      left:show()
      assert.are.equal(left:get_x() + left:get_width(), top:get_x())
    end)
  end)

  describe("Adjustable.Container:setAbsolute/setPercent", function()
    it("turns the constraints into pixels without moving the container", function()
      local container = make("gapAbsolute", {x = "10%", y = "10%", width = "20%", height = "20%"})
      local x, y = container:get_x(), container:get_y()
      local width, height = container:get_width(), container:get_height()

      container:setAbsolute(true, true)

      -- Geyser normalises a number into a pixel string as it applies it, and a
      -- percentage of the window this suite happens to run in is rarely a whole
      -- pixel, so the rounding that costs is allowed for
      assert.is_truthy(tostring(container.x):find("px$"))
      assert.is_truthy(tostring(container.width):find("px$"))
      assert.is_true(math.abs(container:get_x() - x) <= 1)
      assert.is_true(math.abs(container:get_y() - y) <= 1)
      assert.is_true(math.abs(container:get_width() - width) <= 1)
      assert.is_true(math.abs(container:get_height() - height) <= 1)
    end)

    it("turns the constraints into percentages without moving the container", function()
      local container = make("gapPercent", {x = 40, y = 50, width = 200, height = 100})

      container:setPercent(true, true)

      assert.is_truthy(tostring(container.x):find("%%$"))
      assert.is_truthy(tostring(container.width):find("%%$"))
      assert.is_true(math.abs(container:get_x() - 40) <= 1)
      assert.is_true(math.abs(container:get_y() - 50) <= 1)
      assert.is_true(math.abs(container:get_width() - 200) <= 1)
      assert.is_true(math.abs(container:get_height() - 100) <= 1)
    end)

    it("converts only the half it is asked to", function()
      local container = make("gapHalfAbsolute", {x = "10%", y = "10%", width = "20%", height = "20%"})

      container:setAbsolute(false, true)

      assert.is_truthy(tostring(container.x):find("px$"))
      assert.are.equal("20%", container.width)
    end)

    it("keeps a container inside another one where it is when its position turns into pixels", function()
      local parent = Geyser.Container:new({name = "gapAbsoluteParent", x = 100, y = 80, width = 400, height = 300})
      finally(function() parent:delete() end)
      local container = Adjustable.Container:new({name = "gapAbsoluteNested", x = "10%", y = "10%", width = "50%", height = "50%", autoLoad = false, autoSave = false}, parent)
      containers[#containers + 1] = container

      container:setAbsolute(false, true)

      assert.are.equal("40px", container.x)
      assert.are.equal("30px", container.y)
      assert.are.equal(140, container:get_x())
      assert.are.equal(110, container:get_y())
    end)

    it("keeps a container that sticks out left of and above its parent where it is when its position turns into pixels", function()
      local parent = Geyser.Container:new({name = "gapAbsoluteOutParent", x = 100, y = 80, width = 400, height = 300})
      finally(function() parent:delete() end)
      local container = Adjustable.Container:new({name = "gapAbsoluteOut", x = "0%-20", y = "0%-30", width = "50%", height = "50%", autoLoad = false, autoSave = false}, parent)
      containers[#containers + 1] = container
      assert.are.equal(80, container:get_x())
      assert.are.equal(50, container:get_y())

      container:setAbsolute(false, true)

      assert.are.equal(80, container:get_x())
      assert.are.equal(50, container:get_y())
    end)

    it("keeps a container inside a parent at a fractional position where it is when its position turns into pixels", function()
      local outer = Geyser.Container:new({name = "gapAbsoluteFracOuter", x = 0, y = 0, width = 1421, height = 1421})
      finally(function() outer:delete() end)
      local parent = Geyser.Container:new({name = "gapAbsoluteFracParent", x = "33.33333%", y = "33.33333%", width = "50%", height = "50%"}, outer)
      local container = Adjustable.Container:new({name = "gapAbsoluteFrac", x = 40, y = 40, width = "50%", height = "50%", autoLoad = false, autoSave = false}, parent)
      containers[#containers + 1] = container
      local x, y = container:get_x(), container:get_y()

      container:setAbsolute(false, true)

      assert.are.equal("40px", container.x)
      assert.are.equal("40px", container.y)
      assert.are.equal(x, container:get_x())
      assert.are.equal(y, container:get_y())
    end)

    it("turns the axis its container has a size on into percentages", function()
      local flat = Geyser.Container:new({name = "gapFlatParent", x = 0, y = 0, width = 300, height = 0})
      finally(function() flat:delete() end)
      local container = Adjustable.Container:new({name = "gapFlat", x = 30, y = 0, width = 150, height = 0, autoLoad = false, autoSave = false}, flat)
      containers[#containers + 1] = container

      container:setPercent(true, true)

      local function percent(value)
        return tonumber(tostring(value):match("^(.-)%%$"))
      end
      assert.are.equal(10, percent(container.x))
      assert.are.equal(50, percent(container.width))
      assert.are.equal("0px", container.y)
      assert.are.equal("0px", container.height)
    end)
  end)

  describe("Adjustable.Container:oldnew", function()
    it("builds a container that adds its children the old way", function()
      local container = Adjustable.Container:oldnew({
        name = "gapOldNew",
        x = 0, y = 0, width = 200, height = 100,
        autoLoad = false, autoSave = false,
      })
      containers[#containers + 1] = container
      assert.is_false(container.useAdd2)
      assert.are.equal("adjustablecontainer", container.type)
      assert.is_not_nil(container.adjLabel)
      -- a child still lands inside the container's inner container
      local label = Geyser.Label:new({name = "gapOldNewChild", x = 0, y = 0, width = "100%", height = "100%"}, container)
      assert.are.equal(container.Inside, label.container)
      local x, y, width, height = getWindowGeometry("gapOldNewChild")
      assert.are.same({
        container.Inside:get_x(),
        container.Inside:get_y(),
        container.Inside:get_width(),
        container.Inside:get_height(),
      }, {x, y, width, height})
    end)
  end)
  describe("Tests the functionality of Adjustable.Container:connectToBorder", function()
    local containers
    local bordersBefore

    local function make(props)
      props.autoLoad = false
      props.autoSave = false
      local container = Adjustable.Container:new(props)
      containers[#containers + 1] = container
      return container
    end

    before_each(function()
      containers = {}
    end)

    after_each(function()
      for index = #containers, 1, -1 do
        local container = containers[index]
        if container.attached then
          container:detach()
        end
        container:delete()
      end
      containers = {}
    end)

    -- The connected container's new size is worked out in pixels, so storing it
    -- as one froze it at the window size it was connected at and it stopped
    -- following the window from then on
    it("leaves a connected container's size able to follow the window", function()
      make({name = "gasConnectTop", x = "0%", y = "0%", width = "100%", height = "10%", attached = "top"})
      local side = make({name = "gasConnectSide", x = "0%", y = "10%", width = "25%", height = "90%", attached = "left"})
      local heightBefore = side:get_height()

      side:connectToBorder("top")

      assert.is_truthy(tostring(side.height):find("%%"),
        "the height came back as " .. tostring(side.height) .. ", which cannot follow the window")
      assert.is_true(math.abs(side:get_height() - heightBefore) <= 1,
        "connecting to the border moved the bottom edge, it should only have made the height scalable")
    end)

    it("leaves a container that was sized absolutely absolute", function()
      make({name = "gasConnectTopFixed", x = "0%", y = "0%", width = "100%", height = "10%", attached = "top"})
      local side = make({name = "gasConnectSideFixed", x = "0%", y = "10%", width = "25%", height = 300, attached = "left"})

      side:connectToBorder("top")

      assert.is_falsy(tostring(side.height):find("%%"),
        "an absolute height came back as " .. tostring(side.height) .. ", so it would start following the window")
    end)

    it("leaves a container that was positioned absolutely absolute", function()
      make({name = "gasConnectTopPos", x = "0%", y = "0%", width = "100%", height = "10%", attached = "top"})
      local side = make({name = "gasConnectSidePos", x = 0, y = 120, width = "25%", height = "90%", attached = "left"})

      side:connectToBorder("top")

      assert.is_falsy(tostring(side.y):find("%%"),
        "an absolute y came back as " .. tostring(side.y) .. ", so it would start following the window")
    end)

    -- What the share is for: asserting on the constraint string cannot show
    -- that the container actually tracks the window afterwards
    it("keeps a connected container following the window once it is resized", function()
      local chromeWidth, chromeHeight = consoleChrome()
      local startWidth, startHeight = getMainWindowSize()

      make({name = "gasFollowTop", x = "0%", y = "0%", width = "100%", height = "10%", attached = "top"})
      local side = make({name = "gasFollowSide", x = "0%", y = "10%", width = "25%", height = "90%", attached = "left"})

      side:connectToBorder("top")
      local before = side:get_height()
      setMainWindowSize(startWidth + chromeWidth, math.floor(startHeight * 0.6) + chromeHeight)
      pumpEvents(50)
      local shrunkWidth, shrunkHeight = getMainWindowSize()
      local after = side:get_height()
      setMainWindowSize(startWidth + chromeWidth, startHeight + chromeHeight)
      pumpEvents(50)

      assert.is_true(shrunkHeight < startHeight * 0.8,
        string.format("the window did not resize, so nothing here is under test: asked for 60%% of %dpx and the console became %dpx", startHeight, shrunkHeight))
      assert.is_true(after < before * 0.8,
        "the container was " .. before .. "px and stayed " .. after .. "px in a window shrunk to 60%, so it is not following it")
    end)

    -- Dragging the anchor past the connected container's far edge makes the new
    -- size negative, and Geyser reads a negative share as its complement - so an
    -- unclamped -5% comes back as 95% of the parent
    it("does not balloon a connected container when the anchor passes its far edge", function()
      local top = make({name = "gasNegTop", x = "0%", y = "0%", width = "100%", height = "10%", attached = "top"})
      local side = make({name = "gasNegSide", x = "0%", y = "10%", width = "25%", height = "30%", attached = "left"})

      side:connectToBorder("top")
      local heightBefore = side:get_height()
      top:resize(nil, "45%")
      top:adjustConnectedContainers()

      assert.is_falsy(tostring(side.height):find("^%-"),
        "the height came back as " .. tostring(side.height) .. ", which Geyser resolves as its complement")
      assert.is_true(side:get_height() <= heightBefore,
        "the container grew from " .. heightBefore .. "px to " .. side:get_height() .. "px when the anchor swallowed it")
    end)

    -- Geyser resolves a share against the container's own parent, so measuring
    -- one against the main window gives a container in a smaller parent a size
    -- that has nothing to do with the space it is in
    it("measures a nested container's share against its own parent", function()
      local dock = Geyser.Container:new({name = "gasDock", x = "0%", y = "0%", width = "40%", height = 400})
      make({name = "gasNestTop", x = "0%", y = "0%", width = "100%", height = "10%", attached = "top"})
      local side = Adjustable.Container:new({
        name = "gasNestSide", x = "0%", y = "10%", width = "50%", height = "90%",
        attached = "left", autoLoad = false, autoSave = false,
      }, dock)
      containers[#containers + 1] = side
      local heightBefore = side:get_height()

      side:connectToBorder("top")
      local heightAfter = side:get_height()
      local dockHeight = dock:get_height()
      dock:hide()

      -- measured against the main window instead, the share comes out roughly
      -- the parent's size over the window's and the container shrinks to it
      assert.is_true(heightAfter >= heightBefore * 0.9,
        "the nested container was " .. heightBefore .. "px in a " .. dockHeight .. "px parent and came back "
          .. heightAfter .. "px, so its share was measured against the main window rather than that parent")
    end)

    -- Geyser resolves a percentage against the parent, so a parent with no size
    -- gives nothing to measure against. Dividing by it makes a nan that
    -- calc_constraints raises on, and this runs from onMove on every mouse move
    it("leaves a connected container alone inside a parent with no size", function()
      local dock = Geyser.Container:new({name = "gasZeroDock", x = "0%", y = "10%", width = "40%", height = 0})
      local top = Adjustable.Container:new({
        name = "gasZeroTop", x = "0%", y = "0%", width = "100%", height = "10%",
        attached = "top", autoLoad = false, autoSave = false,
      }, dock)
      containers[#containers + 1] = top
      local side = Adjustable.Container:new({
        name = "gasZeroSide", x = "0%", y = "10%", width = "50%", height = "90%",
        attached = "left", autoLoad = false, autoSave = false,
      }, dock)
      containers[#containers + 1] = side

      local ok, err = pcall(function() side:connectToBorder("top") end)
      local heightAfter, yAfter = tostring(side.height), tostring(side.y)
      dock:hide()

      assert.is_true(ok, "connecting inside a parent with no size raised: " .. tostring(err))
      assert.is_falsy(heightAfter:find("nan") or yAfter:find("nan"),
        "the constraints came back as " .. heightAfter .. " and " .. yAfter .. ", which calc_constraints cannot parse")
    end)

    -- A position is resolved from the parent's corner, so the parent's own origin
    -- has to come off the pixels before they become a share of it. The dock sits
    -- part way down the window on purpose: at the top its origin is zero and
    -- leaving it in would make no difference
    it("measures a nested container's position from its own parent's origin", function()
      local dock = Geyser.Container:new({name = "gasOriginDock", x = "0%", y = "20%", width = "40%", height = 300})
      local top = Adjustable.Container:new({
        name = "gasOriginTop", x = "0%", y = "0%", width = "100%", height = "10%",
        attached = "top", autoLoad = false, autoSave = false,
      }, dock)
      containers[#containers + 1] = top
      local side = Adjustable.Container:new({
        name = "gasOriginSide", x = "0%", y = "10%", width = "50%", height = "90%",
        attached = "left", autoLoad = false, autoSave = false,
      }, dock)
      containers[#containers + 1] = side

      side:connectToBorder("top")
      local anchorBottom = top:get_y() + top:get_height()
      local sideTop = side:get_y()
      dock:hide()

      assert.is_true(math.abs(sideTop - anchorBottom) <= 1,
        "the anchor's bottom is at " .. anchorBottom .. "px and the container's top at " .. sideTop
          .. "px, so the parent's own origin was left in the share")
    end)

    -- A negative constraint is a fixed gap from the parent's far edge. Turning
    -- it into a share of the parent would change what the constraint means, and
    -- save() would persist the new meaning
    it("does not turn a height measured from the far edge into a share", function()
      make({name = "gasFarTop", x = "0%", y = "0%", width = "100%", height = "10%", attached = "top"})
      local side = make({name = "gasFarSide", x = "0%", y = "10%", width = "25%", height = "-100", attached = "left"})

      side:connectToBorder("top")

      assert.is_falsy(tostring(side.height):find("%%"),
        "a far-edge height came back as " .. tostring(side.height) .. ", so the fixed gap became a proportional one that save() would persist")
    end)

    -- A far-edge constraint recomputes itself from wherever its container ends
    -- up, so it has to come through untouched. Rewritten as the pixels it
    -- happens to measure right now it stops following the far edge, which only
    -- shows once the window changes without the anchor moving
    it("leaves a far-edge constraint measuring from the far edge", function()
      local chromeWidth, chromeHeight = consoleChrome()
      local startWidth, startHeight = getMainWindowSize()

      make({name = "gasKeepTop", x = "0%", y = "0%", width = "100%", height = "10%", attached = "top"})
      local side = make({name = "gasKeepSide", x = "0%", y = "10%", width = "25%", height = "-100", attached = "left"})
      side:connectToBorder("top")
      local gapBefore = startHeight - (side:get_y() + side:get_height())

      setMainWindowSize(startWidth + chromeWidth, math.floor(startHeight * 0.7) + chromeHeight)
      pumpEvents(50)
      local shrunkHeight = select(2, getMainWindowSize())
      local gapAfter = shrunkHeight - (side:get_y() + side:get_height())
      setMainWindowSize(startWidth + chromeWidth, startHeight + chromeHeight)
      pumpEvents(50)

      assert.is_true(shrunkHeight < startHeight * 0.9,
        string.format("the window did not resize, so nothing here is under test: asked for 70%% of %dpx and the console became %dpx", startHeight, shrunkHeight))
      assert.is_true(math.abs(gapAfter - gapBefore) <= 2,
        "the container sat " .. gapBefore .. "px above the parent's bottom and " .. gapAfter
          .. "px above it once the window changed, so its constraint was rewritten as a fixed size")
    end)

    -- Geyser reads a percentage before it reads a negative, so a negative share
    -- is a share of the parent and not a gap from its far edge. Mistaken for one
    -- it would be left alone, and the container would keep a height that no
    -- longer fits under the anchor
    it("treats a negative share as a share rather than a far-edge constraint", function()
      local top = make({name = "gasNegPctTop", x = "0%", y = "0%", width = "100%", height = "10%", attached = "top"})
      local side = make({name = "gasNegPctSide", x = "0%", y = "10%", width = "25%", height = "-25%", attached = "left"})
      side:connectToBorder("top")
      local bottomBefore = side:get_y() + side:get_height()

      top:resize(nil, "30%")
      top:adjustConnectedContainers()

      local bottomAfter = side:get_y() + side:get_height()
      assert.is_true(math.abs(bottomAfter - bottomBefore) <= 1,
        "the container's bottom was at " .. bottomBefore .. "px and moved to " .. bottomAfter
          .. "px, so its negative share was taken for a far-edge constraint and left as it was")
    end)

    -- Squeezed to nothing the container has no size left to show, but the far
    -- edge it had has to survive, or the anchor coming back leaves it somewhere
    -- it has never been
    it("gives a squeezed connected container its size back when the anchor returns", function()
      local top = make({name = "gasSqueezeTop", x = "0%", y = "0%", width = "100%", height = "10%", attached = "top"})
      local side = make({name = "gasSqueezeSide", x = "0%", y = "10%", width = "25%", height = "20%", attached = "left"})
      side:connectToBorder("top")
      local bottomBefore = side:get_y() + side:get_height()

      top:resize(nil, "40%")
      top:adjustConnectedContainers()
      top:resize(nil, "10%")
      top:adjustConnectedContainers()

      local bottomAfter = side:get_y() + side:get_height()
      assert.is_true(math.abs(bottomAfter - bottomBefore) <= 1,
        "the container's bottom was at " .. bottomBefore .. "px and came back at " .. bottomAfter
          .. "px, so the anchor pushing past it moved the bottom for good")
    end)

    -- Only a size counted from the far edge re-derives itself from the container's
    -- own position: Geyser gives a negative width and height the container's own x
    -- or y to work from and a negative x and y nothing, so a position measured that
    -- way is fixed and has to take the new value like a plain one would
    it("moves a connected container whose position is counted from the far edge", function()
      local top = make({name = "gasNegPosTop", x = "0%", y = "0%", width = "100%", height = "10%", attached = "top"})
      local side = make({name = "gasNegPosSide", x = "0%", y = "-300", width = "25%", height = 200, attached = "left"})
      side:connectToBorder("top")

      top:resize(nil, "30%")
      top:adjustConnectedContainers()

      local anchorBottom = top:get_y() + top:get_height()
      assert.is_true(math.abs(side:get_y() - anchorBottom) <= 1,
        "the anchor's bottom is at " .. anchorBottom .. "px and the container's top is at " .. side:get_y()
          .. "px, so a position counted from the far edge did not follow the anchor")
    end)

    -- adjustConnectedContainers runs from onMove on every mouse-move event, and
    -- Geyser stores a pixel value with its fraction truncated. Working the size
    -- out from the position asked for rather than the one the move stored drops
    -- that fraction twice, so the container loses a pixel every pass
    it("does not shrink a connected container over repeated adjustment", function()
      local top = make({name = "gasRepeatTop", x = "0%", y = "0%", width = "100%", height = "10%", attached = "top"})
      local side = make({name = "gasRepeatSide", x = "0%", y = 120, width = "25%", height = 200, attached = "left"})
      side:connectToBorder("top")
      local bottomBefore = side:get_y() + side:get_height()

      for _ = 1, 40 do
        top:adjustConnectedContainers()
      end

      local bottomAfter = side:get_y() + side:get_height()
      assert.is_true(math.abs(bottomAfter - bottomBefore) <= 1,
        "the container's bottom was at " .. bottomBefore .. "px and drifted to " .. bottomAfter
          .. "px over 40 passes, so every pass costs it a pixel")
    end)

    -- The left branch is the mirror of the top one and carries the same three
    -- writes, so it needs its own case rather than the assumption that the two
    -- behave alike
    it("holds a container connected to a left border anchor inside its right edge", function()
      local anchor = make({name = "gasLeftAnchor", x = "0%", y = "0%", width = "10%", height = "100%", attached = "left"})
      local top = make({name = "gasLeftTop", x = "10%", y = "0%", width = "60%", height = "20%", attached = "top"})
      top:connectToBorder("left")
      local rightBefore = top:get_x() + top:get_width()

      anchor:resize("95%", nil)
      anchor:adjustConnectedContainers()
      local squeezed = top:get_width()
      anchor:resize("10%", nil)
      anchor:adjustConnectedContainers()

      local rightAfter = top:get_x() + top:get_width()
      assert.is_true(squeezed <= 1,
        "the container stayed " .. squeezed .. "px wide with the anchor over it, so it did not collapse")
      assert.is_true(math.abs(rightAfter - rightBefore) <= 1,
        "the container's right edge was at " .. rightBefore .. "px and came back at " .. rightAfter
          .. "px, so the anchor passing it moved the edge for good")
    end)

    -- An anchor that only resizes its connected container has no move to hold
    -- back, so the share itself has to be floored: Geyser reads a negative share
    -- as its complement and the container fills the parent instead of emptying
    it("does not balloon a connected container when a bottom anchor passes its top", function()
      local bar = make({name = "gasBotBar", x = "0%", y = "80%", width = "100%", height = "20%", attached = "bottom"})
      local side = make({name = "gasBotSide", x = "0%", y = "60%", width = "25%", height = "20%", attached = "left"})
      side:connectToBorder("bottom")
      local heightBefore = side:get_height()

      bar:move(nil, "20%")
      bar:resize(nil, "80%")
      bar:adjustConnectedContainers()

      assert.is_true(side:get_height() <= heightBefore,
        "the container was " .. heightBefore .. "px and grew to " .. side:get_height()
          .. "px when the anchor passed its top, so a negative share came back as its complement")
    end)
  end)
end)

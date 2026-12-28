-- A gauge is a container holding three labels: back (the full size backdrop),
-- front (the part that shrinks with the value) and text (the caption). Only
-- the front label changes geometry, so that is where setValue is measured.
local function geometry(name)
  local x, y, width, height = getWindowGeometry(name)
  return {x = x, y = y, width = width, height = height}
end

describe("Tests functionality of Geyser.Gauge", function()
  local created

  local function track(object)
    created[#created + 1] = object
    return object
  end

  local function alive(object)
    if not object or not object.container or not object.container.windowList then
      return false
    end
    return object.container.windowList[object.name] == object
  end

  before_each(function()
    created = {}
  end)

  after_each(function()
    for _, object in ipairs(created) do
      if alive(object) then
        object:delete()
      end
    end
    created = {}
  end)

  describe("Geyser.Gauge:new/new2", function()
    it("builds a back, front and text label over the gauge's geometry", function()
      local gauge = track(Geyser.Gauge:new({name = "ggsNew", x = 10, y = 20, width = 200, height = 40}))
      assert.are.equal("gauge", gauge.type)
      assert.are.equal(100, gauge.value)
      assert.are.same({"ggsNew_back", "ggsNew_front", "ggsNew_text"}, gauge.windows)
      for _, name in ipairs({"ggsNew_back", "ggsNew_front", "ggsNew_text"}) do
        assert.are.equal("label", windowType(name))
        assert.are.same({x = 10, y = 20, width = 200, height = 40}, geometry(name))
      end
      -- the gauge itself is a container, so it has no widget
      assert.is_nil(getWindowGeometry("ggsNew"))
    end)

    it("defaults to a horizontal, non strict gauge", function()
      local gauge = track(Geyser.Gauge:new({name = "ggsDefaults", x = 0, y = 0, width = 100, height = 20}))
      assert.are.equal("horizontal", gauge.orientation)
      assert.is_false(gauge.strict)
    end)

    it("fills to the value constraint it was given", function()
      local gauge = track(Geyser.Gauge:new({name = "ggsValueCons", x = 0, y = 0, width = 200, height = 40, value = 25}))
      assert.are.equal(25, gauge.value)
      assert.are.same({x = 0, y = 0, width = 50, height = 40}, geometry("ggsValueCons_front"))
    end)

    it("fills a vertical gauge from the bottom to the value constraint it was given", function()
      track(Geyser.Gauge:new({name = "ggsValueConsV", x = 0, y = 0, width = 40, height = 200, value = 25, orientation = "vertical"}))
      assert.are.same({x = 0, y = 150, width = 40, height = 50}, geometry("ggsValueConsV_front"))
    end)

    it("caps the value constraint of a strict gauge", function()
      local gauge = track(Geyser.Gauge:new({name = "ggsValueConsStrict", x = 0, y = 0, width = 200, height = 40, value = 150, strict = true}))
      assert.are.equal(100, gauge.value)
      assert.are.equal(200, geometry("ggsValueConsStrict_front").width)
    end)

    it("echoes the message constraint onto the text label", function()
      track(Geyser.Gauge:new({name = "ggsMessage", x = 0, y = 0, width = 100, height = 20, message = "50%"}))
      assert.is_truthy(getLabelText("ggsMessage_text"):find("50%%"))
    end)

    it("new2 marks the gauge as using add2", function()
      local gauge = track(Geyser.Gauge:new2({name = "ggsNew2", x = 0, y = 0, width = 100, height = 20}))
      assert.is_true(gauge.useAdd2)
      assert.are.equal("gauge", gauge.type)
    end)

    it("starts out hidden when the constraints ask for it, and shows again", function()
      local gauge = track(Geyser.Gauge:new({name = "ggsHiddenNew", x = 0, y = 0, width = 100, height = 20, hidden = true}))
      assert.is_true(gauge.hidden)
      for _, name in ipairs({"ggsHiddenNew_back", "ggsHiddenNew_front", "ggsHiddenNew_text"}) do
        assert.is_false(windowVisible(name))
      end
      gauge:show()
      for _, name in ipairs({"ggsHiddenNew_back", "ggsHiddenNew_front", "ggsHiddenNew_text"}) do
        assert.is_true(windowVisible(name))
      end
    end)
  end)

  describe("Geyser.Gauge:setValue", function()
    local gauge

    before_each(function()
      gauge = track(Geyser.Gauge:new({name = "ggsValue", x = 0, y = 0, width = 200, height = 40}))
    end)

    it("sizes the front label to the percentage given", function()
      gauge:setValue(25)
      assert.are.equal(25, gauge.value)
      assert.are.same({x = 0, y = 0, width = 50, height = 40}, geometry("ggsValue_front"))
      gauge:setValue(75)
      assert.are.equal(150, geometry("ggsValue_front").width)
    end)

    it("treats a second argument as the maximum", function()
      gauge:setValue(50, 200)
      assert.are.equal(25, gauge.value)
      assert.are.equal(50, geometry("ggsValue_front").width)
    end)

    it("leaves the back label at full size", function()
      gauge:setValue(10)
      assert.are.same({x = 0, y = 0, width = 200, height = 40}, geometry("ggsValue_back"))
      assert.are.same({x = 0, y = 0, width = 200, height = 40}, geometry("ggsValue_text"))
    end)

    it("clamps a negative value to empty", function()
      gauge:setValue(-20)
      assert.are.equal(0, gauge.value)
      assert.are.equal(0, geometry("ggsValue_front").width)
    end)

    it("lets the front overflow past the back unless the gauge is strict", function()
      gauge:setValue(150)
      assert.are.equal(150, gauge.value)
      assert.are.equal(300, geometry("ggsValue_front").width)
    end)

    it("caps a strict gauge at its own width", function()
      local strict = track(Geyser.Gauge:new({name = "ggsStrict", x = 0, y = 0, width = 200, height = 40, strict = true}))
      strict:setValue(150)
      assert.are.equal(100, strict.value)
      assert.are.equal(200, geometry("ggsStrict_front").width)
    end)

    it("gives its back label its value for screen readers, out of the maximum given", function()
      gauge:setValue(50, 200)
      assert.are.same({50, 0, 200}, {getLabelAccessibleValue("ggsValue_back")})
      gauge:setValue(30)
      assert.are.same({30, 0, 100}, {getLabelAccessibleValue("ggsValue_back")})
      -- a gauge that is not strict overflows, but a progress bar stops at its end
      gauge:setValue(150)
      assert.are.same({100, 0, 100}, {getLabelAccessibleValue("ggsValue_back")})
      assert.is_nil(getLabelAccessibleValue("ggsValue_front"))
      assert.is_nil(getLabelAccessibleValue("ggsValue_text"))
    end)

    it("keeps its back label's value out of the maximum given through a new style sheet", function()
      gauge:setValue(30, 200)
      gauge:setStyleSheet("background-color: red;", "background-color: black;")
      assert.are.same({30, 0, 200}, {getLabelAccessibleValue("ggsValue_back")})
      assert.are.equal(30, geometry("ggsValue_front").width)
    end)

    it("lays out a value a script wrote into it itself through a new style sheet", function()
      gauge:setValue(30, 200)
      gauge.value = 50
      gauge:setStyleSheet("background-color: red;", "background-color: black;")
      assert.are.equal(100, geometry("ggsValue_front").width)
    end)

    it("leaves its back label no value for a reading it cannot give, so a reader goes by what it draws", function()
      gauge:setValue(30, 200)
      -- without asking setLabelAccessibleValue(), which would warn of it at every prompt
      local setSpy = spy.on(_G, "setLabelAccessibleValue")
      finally(function() _G.setLabelAccessibleValue:revert() end)
      gauge:setValue(5, math.huge)
      assert.is_nil(getLabelAccessibleValue("ggsValue_back"))
      assert.spy(setSpy).was_not_called()
      -- an infinite value is at the end, as a strict gauge draws it
      local strict = track(Geyser.Gauge:new({name = "ggsStrictValue", x = 0, y = 0, width = 200, height = 40, strict = true}))
      strict:setValue(math.huge)
      assert.are.same({100, 0, 100}, {getLabelAccessibleValue("ggsStrictValue_back")})
    end)

    it("writes the optional third argument onto the text label", function()
      gauge:setValue(40, 100, "40 of 100")
      assert.is_truthy(getLabelText("ggsValue_text"):find("40 of 100", 1, true))
    end)

    it("rejects a value that is not a number", function()
      local ok, message = pcall(function() gauge:setValue("x") end)
      assert.is_false(ok)
      assert.is_truthy(tostring(message):find("currentValue as number expected, got string", 1, true))
    end)

    it("rejects a maximum that is not a number", function()
      local ok, message = pcall(function() gauge:setValue(5, "y") end)
      assert.is_false(ok)
      assert.is_truthy(tostring(message):find("maxValue as number expected, got string", 1, true))
    end)

    it("refuses a maximum that is not positive instead of going infinite", function()
      gauge:setValue(25)
      -- a zero maximum used to leave value at inf, a negative one at a negative
      -- value, and both stuck until the next good call
      for _, bad in ipairs({0, -10, 0 / 0}) do
        local result, message = gauge:setValue(5, bad)
        assert.is_nil(result)
        assert.is_not_nil(message)
        assert.is_truthy(message:find("maxValue must be a positive number", 1, true))
      end
      -- refusing is not fatal, and leaves the gauge on the value it already had
      assert.are.equal(25, gauge.value)
      assert.are.equal(50, geometry("ggsValue_front").width)
      -- a good reading has to be distinguishable from those refusals
      assert.is_true(gauge:setValue(50, 100))
    end)

    -- a gauge only lays its front label out again when something about the fill
    -- moved, so that a UI repainting every gauge on every prompt costs nothing
    -- for the ones sitting still
    it("lays the front label out once per update and not at all for a repeat", function()
      gauge:setValue(50)
      local move = spy.on(_G, "moveWindow")
      local resize = spy.on(_G, "resizeWindow")
      finally(function() move:revert() resize:revert() end)
      gauge:setValue(60)
      assert.spy(move).was_not.called()
      assert.spy(resize).was.called(1)
      gauge:setValue(60)
      gauge:setValue(60)
      assert.spy(move).was_not.called()
      assert.spy(resize).was.called(1)
      -- and the skipped repeats left it where the update put it
      assert.are.equal(120, geometry("ggsValue_front").width)
    end)

    it("moves a fill that starts from the far edge as well as resizing it", function()
      local vertical = track(Geyser.Gauge:new({name = "ggsMovesvertical", x = 0, y = 0, width = 200, height = 200, orientation = "vertical"}))
      local goofy = track(Geyser.Gauge:new({name = "ggsMovesgoofy", x = 0, y = 0, width = 200, height = 200, orientation = "goofy"}))
      vertical:setValue(50)
      goofy:setValue(50)
      local move = spy.on(_G, "moveWindow")
      finally(function() move:revert() end)
      vertical:setValue(25)
      goofy:setValue(25)
      assert.spy(move).was.called(2)
      assert.are.same({x = 0, y = 150, width = 200, height = 50}, geometry("ggsMovesvertical_front"))
      assert.are.same({x = 150, y = 0, width = 50, height = 200}, geometry("ggsMovesgoofy_front"))
    end)

    it("lays out what a script put inside the fill along with it", function()
      gauge:setValue(50)
      local marker = track(Geyser.Label:new({name = "ggsFillMarker", x = "50%", y = 0, width = "50%", height = "100%"}, gauge.front))
      gauge:setValue(80)
      assert.are.same({x = 80, y = 0, width = 80, height = 40}, geometry("ggsFillMarker"))
    end)

    it("still runs a reposition a script put on the fill", function()
      gauge:setValue(50)
      local repositioned = 0
      gauge.front.reposition = function(self, ...)
        repositioned = repositioned + 1
        return Geyser.Container.reposition(self, ...)
      end
      finally(function() gauge.front.reposition = nil end)
      gauge:setValue(70)
      assert.are.equal(1, repositioned)
      assert.are.equal(140, geometry("ggsValue_front").width)
    end)

    it("still runs a reposition a script wrapped around Geyser's own", function()
      gauge:setValue(50)
      local stock = Geyser.Container.reposition
      local repositioned = 0
      Geyser.Container.reposition = function(self, ...)
        if self == gauge.front then
          repositioned = repositioned + 1
        end
        return stock(self, ...)
      end
      finally(function() Geyser.Container.reposition = stock end)
      gauge:setValue(70)
      assert.are.equal(1, repositioned)
    end)

    for earlier = 1, 3 do
      it("sizes the fill by a pixel_geometry a script put on the front label after " .. earlier .. " updates", function()
        for i = 1, earlier do
          gauge:setValue(({30, 40, 45})[i])
        end
        gauge.front.pixel_geometry = function(self)
          local x, y, width, height = Geyser.Container.pixel_geometry(self)
          return x, y, width + 3, height - 2
        end
        for _, value in ipairs({50, 60, 70}) do
          gauge:setValue(value)
          local actual = geometry("ggsValue_front")
          actual.value = value
          assert.are.same({value = value, x = 0, y = 0, width = 2 * value + 3, height = 38}, actual)
        end
      end)
    end

    describe("after it stops recording its layout", function()
      -- a layout broken before it is reused turns recording off for a while
      before_each(function()
        for i = 1, 3 do
          gauge:resize(i % 2 == 0 and 201 or 200, nil)
          gauge:setValue(10 + i)
        end
        gauge:resize(200, nil)
      end)

      it("lays the front label out once per update and not at all for a repeat", function()
        gauge:setValue(50)
        local move = spy.on(_G, "moveWindow")
        local resize = spy.on(_G, "resizeWindow")
        finally(function() move:revert() resize:revert() end)
        gauge:setValue(60)
        gauge:setValue(60)
        gauge:setValue(60)
        assert.spy(move).was_not.called()
        assert.spy(resize).was.called(1)
        assert.are.equal(120, geometry("ggsValue_front").width)
      end)

      it("lays out what a script put inside the fill along with it", function()
        track(Geyser.Label:new({name = "ggsFillMarker", x = "50%", y = 0, width = "50%", height = "100%"}, gauge.front))
        gauge:setValue(80)
        assert.are.same({x = 80, y = 0, width = 80, height = 40}, geometry("ggsFillMarker"))
      end)

      it("moves a fill that starts from the far edge as well as resizing it", function()
        gauge.orientation = "vertical"
        gauge:setValue(50)
        gauge:setValue(25)
        assert.are.same({x = 0, y = 30, width = 200, height = 10}, geometry("ggsValue_front"))
      end)

      it("sizes the fill by a pixel_geometry a script put on the front label", function()
        gauge.front.pixel_geometry = function(self)
          local x, y, width, height = Geyser.Container.pixel_geometry(self)
          return x, y, width + 3, height - 2
        end
        for _, value in ipairs({50, 60, 70}) do
          gauge:setValue(value)
          local actual = geometry("ggsValue_front")
          actual.value = value
          assert.are.same({value = value, x = 0, y = 0, width = 2 * value + 3, height = 38}, actual)
        end
      end)
    end)

    it("follows a front label a script laid out against a container it is not in", function()
      local left = 3.3
      local other = track(Geyser.Container:new({name = "ggsForeign", x = function() return left end, y = 7, width = 251, height = 133}))
      local foreign = track(Geyser.Gauge:new({name = "ggsForeignGauge", x = 20, y = 20, width = 200, height = 30}))
      foreign:setValue(10)
      Geyser.calc_constraints(foreign.front, foreign.front, other)
      for _, answer in ipairs({3.3, 3.8}) do
        left = answer
        for _, value in ipairs({37, 61.5, 12.25}) do
          foreign:setValue(value)
          local _, _, width = Geyser.Container.pixel_geometry(foreign.front)
          assert.are.same({answer, value, width}, {answer, value, geometry("ggsForeignGauge_front").width})
        end
      end
    end)

    it("keeps its layout when a getter it does not read is replaced", function()
      local box = track(Geyser.Container:new({name = "ggsUnreadBox", x = 10, y = 10, width = 300, height = 100}))
      local unread = track(Geyser.Gauge:new({name = "ggsUnread", x = function() return 5 end, y = function() return 6 end, width = 200, height = 20}, box))
      for i = 1, 6 do
        unread:setValue(i * 5)
      end
      local stockHeight = box.get_height
      box.get_height = function() return stockHeight() end
      local stock = Geyser.compiled_from
      local asked = 0
      Geyser.compiled_from = function(...)
        asked = asked + 1
        return stock(...)
      end
      finally(function() Geyser.compiled_from = stock end)
      unread:setValue(40)
      assert.are.equal(0, asked)
    end)

    -- 29% of 50 is 14.499999999999998 in floating point, which pixel_geometry rounds up
    it("rounds a fill that lands a hair under half a pixel the way pixel_geometry does", function()
      local half = track(Geyser.Gauge:new({name = "ggsHalf", x = 0, y = 0, width = 50, height = 10}))
      half:setValue(10)
      half:setValue(20)
      half:setValue(29)
      assert.are.equal(15, geometry("ggsHalf_front").width)
    end)

    for _, depth in ipairs({0, 6}) do
      it("asks the main window its size at most once for an update that only resizes the fill, " .. depth .. " containers down", function()
        local parent
        for i = 1, depth do
          parent = track(Geyser.Container:new({name = "ggsAsksBox" .. i, x = "1%", y = "1%", width = "98%", height = "98%"}, parent))
        end
        local sized = track(Geyser.Gauge:new({name = "ggsAsks", x = "5%", y = "5%", width = "40%", height = "5%"}, parent))
        sized:setValue(10)
        sized:setValue(20)
        local stock = getMainWindowSize
        local asked = 0
        _G.getMainWindowSize = function()
          asked = asked + 1
          return stock()
        end
        finally(function() _G.getMainWindowSize = stock end)
        sized:setValue(30)
        assert.is_true(asked <= 1, "asked " .. asked .. " times")
      end)
    end

    it("goes back to asking the main window its size once an update after what it sits on changes", function()
      local outer = track(Geyser.Container:new({name = "ggsSettleOuter", x = "2%", y = "2%", width = "90%", height = "90%"}))
      local mid = track(Geyser.Container:new({name = "ggsSettleMid", x = "5%", y = "5%", width = "90%", height = "90%"}, outer))
      local settled = track(Geyser.Gauge:new({name = "ggsSettled", x = "5%", y = "5%", width = "40%", height = "5%"}, mid))
      local stock = getMainWindowSize
      local taller, asked = 0, 0
      _G.getMainWindowSize = function()
        asked = asked + 1
        local width, height = stock()
        return width, height + taller
      end
      finally(function() _G.getMainWindowSize = stock end)
      local function asksOnce(why)
        settled:setValue(37)
        asked = 0
        settled:setValue(61.5)
        assert.are.equal(1, asked, why)
      end
      settled:setValue(10)
      asksOnce("two containers down")
      for i = 1, 4 do
        settled:setValue(i * 11)
      end
      mid:resize("91%", nil)
      asksOnce("after its container is resized")
      taller = 37
      asksOnce("after the main window gets taller")
      for i = 1, 4 do
        mid:resize(i % 2 == 0 and "90%" or "91%", nil)
        settled:setValue(i * 10)
      end
      for i = 1, 40 do
        settled:setValue(i % 2 == 0 and 33 or 66)
      end
      asksOnce("once it stops being laid out again before every update")
      for i = 1, 2200 do
        mid:resize(i % 2 == 0 and "90%" or "91%", nil)
        settled:setValue(i % 2 == 0 and 33 or 66)
      end
      for i = 1, 1100 do
        settled:setValue(i % 2 == 0 and 33 or 66)
      end
      asksOnce("once it settles after being laid out again before every update for a long time")
      for i = 1, 4 do
        mid:resize(i % 2 == 0 and "90%" or "91%", nil)
        settled:setValue(i * 10)
      end
      for i = 1, 40 do
        settled:setValue(i % 2 == 0 and 33 or 66)
      end
      asksOnce("as soon after a short burst of layouts as before the long one")
    end)

    it("asks a function it rests on once an update whenever nothing changed since the update before", function()
      local wide, asked, value = 250.5, 0, 10
      local box = track(Geyser.Container:new({name = "ggsLiveBox", x = 10, y = 10, height = 100, width = function()
        asked = asked + 1
        return wide
      end}))
      local live = track(Geyser.Gauge:new({name = "ggsLive", x = "5%", y = "5%", width = "90%", height = "50%"}, box))
      local function update()
        value = value + 7
        live:setValue(value)
      end
      local function asksOnce(why)
        asked = 0
        update()
        assert.are.equal(1, asked, why)
      end
      update()
      update()
      asksOnce("right after it is recorded")
      wide = 171
      update()
      asksOnce("after its answer changes")
      wide = 200
      update()
      asksOnce("after its answer changes a second time")
      live:setStyleSheet("", "padding: 3px;")
      update()
      update()
      asksOnce("after its back label gets padding")
    end)

    it("asks a function that answers differently every update hardly more often than pixel_geometry would", function()
      local wide, asked = 300, 0
      local box = track(Geyser.Container:new({name = "ggsDriftBox", x = 10, y = 10, height = 100, width = function()
        asked = asked + 1
        return wide
      end}))
      local drifting = track(Geyser.Gauge:new({name = "ggsDrifting", x = "5%", y = "5%", width = "90%", height = "50%"}, box))
      drifting:setValue(10)
      drifting:setValue(20)
      drifting:setValue(30)
      asked = 0
      Geyser.Container.pixel_geometry(drifting.front)
      local perLayout = asked
      asked = 0
      for i = 1, 400 do
        wide = 300 + i
        drifting:setValue(i % 2 == 0 and 37 or 61.5)
      end
      -- a few updates now and then record the layout and find it drifting again
      assert.is_true(asked <= 408 * perLayout, string.format("asked %d times, pixel_geometry asks %d", asked, perLayout))
      local _, _, width = Geyser.Container.pixel_geometry(drifting.front)
      assert.are.equal(width, geometry("ggsDrifting_front").width)
    end)

    it("does not ask the main window its size when nothing it sits on is measured against it", function()
      local stock = getMainWindowSize
      local asked = 0
      _G.getMainWindowSize = function()
        asked = asked + 1
        return stock()
      end
      finally(function() _G.getMainWindowSize = stock end)
      local cornered = track(Geyser.Gauge:new({name = "ggsCornered", x = "0%", y = "0%", width = 200, height = 20}))
      asked = 0
      cornered:setValue(10)
      cornered:setValue(20)
      cornered:setValue(30)
      assert.are.equal(0, asked)
    end)

    it("keeps the fill right while it is resized before every update", function()
      local box = track(Geyser.Container:new({name = "ggsChurnBox", x = 20, y = 20, width = 301, height = 157}))
      local churned = track(Geyser.Gauge:new({name = "ggsChurned", x = "5%", y = "5%", width = "90%", height = "20%"}, box))
      for i = 1, 80 do
        if i % 40 < 30 then
          churned:resize(i % 2 == 0 and "90%" or "77.7%", nil)
        end
        churned:setValue(i % 2 == 0 and 37 or 61.5)
        local _, _, width = Geyser.Container.pixel_geometry(churned.front)
        assert.are.same({i, width}, {i, geometry("ggsChurned_front").width})
      end
    end)

    it("stops recording its layout while it is laid out again before every update", function()
      local box = track(Geyser.Container:new({name = "ggsRecordBox", x = 20, y = 20, width = 301, height = 157}))
      local churned = track(Geyser.Gauge:new({name = "ggsRecorded", x = "5%", y = "5%", width = "90%", height = "20%"}, box))
      local stock = Geyser.compiled_from
      local asked = 0
      Geyser.compiled_from = function(...)
        asked = asked + 1
        return stock(...)
      end
      finally(function() Geyser.compiled_from = stock end)
      for i = 1, 400 do
        churned:resize(i % 2 == 0 and "90%" or "77.7%", nil)
        churned:setValue(i % 2 == 0 and 37 or 61.5)
      end
      assert.is_true(asked <= 16, "asked " .. asked .. " times")
    end)

    for _, every in ipairs({2, 3}) do
      it("stops recording its layout while its container is laid out again every " .. every .. " updates", function()
        local box = track(Geyser.Container:new({name = "ggsEveryBox", x = 20, y = 20, width = 301, height = 157}))
        local churned = track(Geyser.Gauge:new({name = "ggsEvery", x = "5%", y = "5%", width = "90%", height = "20%"}, box))
        local stock = Geyser.compiled_from
        local asked = 0
        Geyser.compiled_from = function(...)
          asked = asked + 1
          return stock(...)
        end
        finally(function() Geyser.compiled_from = stock end)
        for i = 1, 400 do
          if i % every == 0 then
            box:resize(i % (2 * every) == 0 and 301 or 287, nil)
          end
          churned:setValue(i % 2 == 0 and 37 or 61.5)
          local _, _, width = Geyser.Container.pixel_geometry(churned.front)
          assert.are.same({i, width}, {i, geometry("ggsEvery_front").width})
        end
        assert.is_true(asked <= 24, "asked " .. asked .. " times")
      end)
    end

    it("does not keep a container it has left alive", function()
      -- sized in characters, so that what the gauge reads of it is asked again rather than followed
      local left = Geyser.Container:new({name = "ggsLeft", x = 10, y = 10, width = "-30c", height = "50%"})
      local leaver = track(Geyser.Gauge:new({name = "ggsLeaver", x = "5%", y = "5%", width = "90%", height = "20%"}, left))
      leaver:setValue(10)
      leaver:setValue(20)
      track(Geyser.Container:new({name = "ggsJoined", x = 20, y = 20, width = 300, height = 100})):add(leaver)
      left:delete()
      local held = setmetatable({left}, {__mode = "v"})
      left = nil
      collectgarbage("collect")
      collectgarbage("collect")
      assert.is_nil(held[1])
    end)

    it("raises when a getter it rests on raises, even if it would answer when asked again", function()
      local raises = 0
      local box = track(Geyser.Container:new({name = "ggsFlaky", x = 10, y = 10, height = 100, width = function()
        if raises > 0 then
          raises = raises - 1
          error("raised on purpose")
        end
        return 300
      end}))
      local flaky = track(Geyser.Gauge:new({name = "ggsFlakyGauge", x = "5%", y = "5%", width = "90%", height = "50%"}, box))
      flaky:setValue(10)
      flaky:setValue(20)
      raises = 1
      assert.has_error(function() flaky:setValue(30) end, "raised on purpose")
    end)

    it("raises rather than hangs when its containers go round in a loop", function()
      local outer = track(Geyser.Container:new({name = "ggsLoopOuter", x = 0, y = 0, width = 300, height = 100}))
      local inner = track(Geyser.Container:new({name = "ggsLoopInner", x = "10%", y = "10%", width = "80%", height = "80%"}, outer))
      local looped = track(Geyser.Gauge:new({name = "ggsLooped", x = "5%", y = "5%", width = "90%", height = "90%"}, inner))
      looped:setValue(10)
      looped:setValue(20)
      looped:setValue(15)
      finally(function()
        debug.sethook()
        outer.container = Geyser
        Geyser.calc_constraints(outer, outer, Geyser)
      end)
      outer.container = inner
      Geyser.calc_constraints(outer, outer, inner)
      debug.sethook(function() error("ran for too long") end, "", 5000000)
      local ok, message = pcall(looped.setValue, looped, 30)
      debug.sethook()
      assert.is_false(ok)
      assert.truthy(tostring(message):find("stack overflow"), tostring(message))
    end)

    it("still redraws a fill that asks to be redrawn", function()
      gauge:setValue(50)
      local redrawn = 0
      gauge.front.redraw = function() redrawn = redrawn + 1 end
      finally(function() gauge.front.redraw = nil end)
      gauge:setValue(70)
      assert.are.equal(1, redrawn)
    end)

    -- the geometry is the gauge's answer, not something a later event-loop turn
    -- makes true, so a script may read it straight back
    it("has the new geometry ready by the time it returns", function()
      for _, value in ipairs({10, 20, 30, 40}) do
        gauge:setValue(value)
        assert.are.equal(value * 2, geometry("ggsValue_front").width)
      end
    end)

    -- the front label's constraints are only rebuilt when they need to be, so a
    -- gauge whose front label was resized out from under it has to notice
    it("takes the front label back after something else resized it", function()
      gauge:setValue(50)
      gauge.front:resize(30, 10)
      assert.are.same({x = 0, y = 0, width = 30, height = 10}, geometry("ggsValue_front"))
      gauge:setValue(50)
      assert.are.same({x = 0, y = 0, width = 100, height = 40}, geometry("ggsValue_front"))
      gauge.front:move(7, 9)
      gauge:setValue(60)
      assert.are.same({x = 0, y = 0, width = 120, height = 40}, geometry("ggsValue_front"))
    end)

    it("keeps a format change made between two identical updates", function()
      gauge:setValue(50, 100, "HP 50")
      gauge:setBold(true)
      gauge:setFontSize(18)
      gauge:setValue(50, 100, "HP 50")
      local shown = getLabelText("ggsValue_text")
      assert.is_truthy(shown:find("<b>HP 50</b>", 1, true))
      assert.is_truthy(shown:find("font%-size: 18pt"))
    end)

    it("puts its own text back after something else wrote to the label", function()
      gauge:setValue(50, 100, "HP 50")
      gauge.text:rawEcho("something else")
      gauge:setValue(50, 100, "HP 50")
      assert.is_truthy(getLabelText("ggsValue_text"):find("HP 50", 1, true))
    end)

    it("stays full over repeated overflow and comes back down", function()
      local strict = track(Geyser.Gauge:new({name = "ggsStrictRepeat", x = 0, y = 0, width = 200, height = 40, strict = true}))
      strict:setValue(150)
      strict:setValue(300)
      assert.are.equal(200, geometry("ggsStrictRepeat_front").width)
      strict:setValue(50)
      assert.are.equal(100, geometry("ggsStrictRepeat_front").width)
    end)

    it("follows a resize that happens between two identical updates", function()
      gauge:setValue(50)
      assert.are.equal(100, geometry("ggsValue_front").width)
      gauge:resize(100, 40)
      gauge:setValue(50)
      assert.are.equal(50, geometry("ggsValue_front").width)
    end)

    it("follows a stylesheet that changes between two identical updates", function()
      gauge:setValue(50)
      gauge:setStyleSheet("margin: 10px;", "margin: 10px;")
      gauge:setValue(50)
      assert.are.same({x = 10, y = 10, width = 90, height = 20}, geometry("ggsValue_front"))
    end)

    it("keeps one gauge's spacing out of another's", function()
      local plain = track(Geyser.Gauge:new({name = "ggsPlain", x = 0, y = 0, width = 200, height = 40}))
      local inset = track(Geyser.Gauge:new({name = "ggsInset", x = 0, y = 0, width = 200, height = 40}))
      inset:setStyleSheet("padding: 5px;", "padding: 5px;")
      for _ = 1, 3 do
        plain:setValue(50)
        inset:setValue(50)
      end
      assert.are.same({x = 0, y = 0, width = 100, height = 40}, geometry("ggsPlain_front"))
      assert.are.same({x = 5, y = 5, width = 95, height = 30}, geometry("ggsInset_front"))
    end)

    it("updates a gauge that is hidden, so showing it again is right", function()
      gauge:hide()
      gauge:setValue(25)
      gauge:show()
      assert.are.same({x = 0, y = 0, width = 50, height = 40}, geometry("ggsValue_front"))
      assert.is_true(windowVisible("ggsValue_front"))
    end)

    -- the front label's constraints outlive the update that installed them, so
    -- everything that lays a gauge out without going through setValue has to
    -- keep working: the container cascade, and the reposition every window
    -- resize runs
    it("follows its container being moved, resized and repositioned", function()
      local box = track(Geyser.Container:new({name = "ggsBoxMove", x = 100, y = 100, width = 400, height = 100}))
      local gauge = track(Geyser.Gauge:new({name = "ggsInMove", x = 0, y = 0, width = "50%", height = "100%"}, box))
      gauge:setValue(50)
      assert.are.same({x = 100, y = 100, width = 100, height = 100}, geometry("ggsInMove_front"))
      box:move(300, 200)
      box:resize(200, 50)
      assert.are.same({x = 300, y = 200, width = 50, height = 50}, geometry("ggsInMove_front"))
      -- the value it already sits on must not undo that
      gauge:setValue(50)
      assert.are.same({x = 300, y = 200, width = 50, height = 50}, geometry("ggsInMove_front"))
      box:reposition()
      assert.are.same({x = 300, y = 200, width = 50, height = 50}, geometry("ggsInMove_front"))
    end)

    it("lays a whole row of gauges out in one go", function()
      local row = {}
      for i = 1, 5 do
        row[i] = track(Geyser.Gauge:new({name = "ggsRow" .. i, x = 0, y = 0, width = 200, height = 40}))
      end
      for i = 1, 5 do
        row[i]:setValue(i * 10, 100, "row " .. i)
      end
      for i = 1, 5 do
        assert.are.equal(i * 20, geometry("ggsRow" .. i .. "_front").width)
        assert.is_truthy(getLabelText("ggsRow" .. i .. "_text"):find("row " .. i, 1, true))
      end
    end)

    -- each orientation wires the offsets into its own branch, so a gauge with
    -- back spacing has to come out right in every one of them and on the way back
    it("changes orientation on the next update, spacing and all", function()
      local gauge = track(Geyser.Gauge:new({name = "ggsTurn", x = 0, y = 0, width = 200, height = 100}))
      gauge:setStyleSheet("margin: 5px;", "margin: 5px;")
      gauge:setValue(25)
      assert.are.same({x = 5, y = 5, width = 48, height = 90}, geometry("ggsTurn_front"))
      gauge.orientation = "vertical"
      gauge:setValue(25)
      -- 72.5 down to 95, where the bottom margin starts
      assert.are.same({x = 5, y = 73, width = 190, height = 22}, geometry("ggsTurn_front"))
      gauge.orientation = "goofy"
      gauge:setValue(25)
      -- 147.5 across to 195, where the right margin starts
      assert.are.same({x = 148, y = 5, width = 47, height = 90}, geometry("ggsTurn_front"))
      gauge.orientation = "batty"
      gauge:setValue(25)
      assert.are.same({x = 5, y = 5, width = 190, height = 23}, geometry("ggsTurn_front"))
      gauge.orientation = "horizontal"
      gauge:setValue(25)
      assert.are.same({x = 5, y = 5, width = 48, height = 90}, geometry("ggsTurn_front"))
    end)

    -- pixel offsets against a container-relative size are where a memoised
    -- spacing would drift, because the size is a fraction and the offsets are not
    it("combines a percentage size with a pixel spacing", function()
      local box = track(Geyser.Container:new({name = "ggsPctBox", x = 0, y = 0, width = 400, height = 100}))
      local gauge = track(Geyser.Gauge:new({name = "ggsPct", x = 0, y = 0, width = "33%", height = "100%"}, box))
      gauge:setStyleSheet("margin: 3px;", "margin: 3px;")
      gauge:setValue(50)
      assert.are.same({x = 3, y = 3, width = 63, height = 94}, geometry("ggsPct_front"))
      box:resize(800, 100)
      assert.are.same({x = 3, y = 3, width = 129, height = 94}, geometry("ggsPct_front"))
    end)
  end)

  -- an update that only resizes the fill reuses what it measured the time before, so
  -- each case changes the gauge's surroundings between updates and checks pixel_geometry()
  describe("Geyser.Gauge:setValue after its surroundings change", function()
    local function nested(parts)
      parts.outer = track(Geyser.Container:new({name = "ggsStaleOuter", x = 31, y = 17, width = 401, height = 203}))
      parts.inner = track(Geyser.Container:new({name = "ggsStaleInner", x = "10%", y = "25%", width = "75%", height = "50%"}, parts.outer))
      return parts.inner
    end

    local cases = {
      {"its container is resized", disturb = function(parts) parts.inner:resize("61%", "70%") end},
      {"its container is moved to a fraction of a pixel", disturb = function(parts) parts.inner:move("33.3%", "11.1%") end},
      {"an outer container is resized", disturb = function(parts) parts.outer:resize(333, 177) end},
      {"an outer container is resized while hidden", disturb = function(parts)
        parts.outer:hide()
        parts.outer:resize(222, 111)
        parts.outer:show()
      end},
      {"it is moved into another container", disturb = function(parts)
        track(Geyser.Container:new({name = "ggsStaleOther", x = 5, y = 5, width = 157, height = 93})):add(parts.gauge)
      end},
      {"a function constraint on its container gives another size", setup = function(parts)
        parts.size = 250.5
        parts.inner:resize(function() return parts.size end, nil)
      end, disturb = function(parts) parts.size = 171 end},
      {"the main window changes size", setup = function(parts)
        parts.outer:resize("40%", "30%")
      end, disturb = function(parts)
        local width, height = getMainWindowSize()
        parts.mainWindowSize = getMainWindowSize
        _G.getMainWindowSize = function() return width + 37, height + 23 end
      end, cleanup = function(parts)
        if parts.mainWindowSize then
          _G.getMainWindowSize = parts.mainWindowSize
        end
      end},
      {"its container is placed from the far edge of one a function sizes", build = function(parts)
        parts.size = 250.5
        parts.outer = track(Geyser.Container:new({name = "ggsStaleOuter", x = 31, y = 17,
          width = function() return parts.size end, height = function() return parts.size / 2 end}))
        return track(Geyser.Container:new({name = "ggsStaleInner", x = "-150px", y = "-80px", width = 120, height = 60}, parts.outer))
      end, disturb = function(parts) parts.size = 171.3 end},
      {"its container is sized to the far edge of one a function sizes", build = function(parts)
        parts.size = 250.5
        parts.outer = track(Geyser.Container:new({name = "ggsStaleOuter", x = 31, y = 17,
          width = function() return parts.size end, height = function() return parts.size / 2 end}))
        return track(Geyser.Container:new({name = "ggsStaleInner", x = 10, y = 10, width = "-40px", height = "-30px"}, parts.outer))
      end, disturb = function(parts) parts.size = 171.3 end},
      {"its position getters are replaced and its container's far-edge width rests on an x a function gives", build = function(parts)
        parts.left, parts.top = 20.5, 20.5
        parts.outer = track(Geyser.Container:new({name = "ggsStaleOuter", x = 31, y = 17, width = 401, height = 203}))
        return track(Geyser.Container:new({name = "ggsStaleInner", x = function() return parts.left end, y = function() return parts.top end,
          width = "-20px", height = "-30px"}, parts.outer))
      end, setup = function(parts)
        parts.gauge.get_x = function() return 3 end
        parts.gauge.get_y = function() return 4 end
      end, disturb = function(parts) parts.left = 57.3 end},
      {"its position getters are replaced and its container's far-edge height rests on a y a function gives", build = function(parts)
        parts.left, parts.top = 20.5, 20.5
        parts.outer = track(Geyser.Container:new({name = "ggsStaleOuter", x = 31, y = 17, width = 401, height = 203}))
        return track(Geyser.Container:new({name = "ggsStaleInner", x = function() return parts.left end, y = function() return parts.top end,
          width = "-20px", height = "-30px"}, parts.outer))
      end, setup = function(parts)
        parts.gauge.get_x = function() return 3 end
        parts.gauge.get_y = function() return 4 end
      end, disturb = function(parts) parts.top = 57.3 end},
      {"its container's x getter is replaced and its far-edge width rests on where a function places the one it is in", build = function(parts)
        parts.left = 31.5
        parts.outer = track(Geyser.Container:new({name = "ggsStaleOuter", x = function() return parts.left end, y = 17, width = 401, height = 203}))
        parts.inner = track(Geyser.Container:new({name = "ggsStaleInner", x = 20, y = 20, width = "-20px", height = "-30px"}, parts.outer))
        parts.inner.get_x = function() return 60.5 end
        return parts.inner
      end, disturb = function(parts) parts.left = 57.3 end},
      {"its container's y getter is replaced and its far-edge height rests on where a function places the one it is in", build = function(parts)
        parts.top = 17.5
        parts.outer = track(Geyser.Container:new({name = "ggsStaleOuter", x = 31, y = function() return parts.top end, width = 401, height = 203}))
        parts.inner = track(Geyser.Container:new({name = "ggsStaleInner", x = 20, y = 20, width = "-20px", height = "-30px"}, parts.outer))
        parts.inner.get_y = function() return 50.5 end
        return parts.inner
      end, disturb = function(parts) parts.top = 33.9 end},
      {"its container is placed at 0% of one a function places", build = function(parts)
        parts.left = 31.5
        parts.outer = track(Geyser.Container:new({name = "ggsStaleOuter", x = function() return parts.left end, y = 17, width = 401, height = 203}))
        return track(Geyser.Container:new({name = "ggsStaleInner", x = "0%", y = "-80px", width = 120, height = 60}, parts.outer))
      end, disturb = function(parts) parts.left = 57.3 end},
      {"its container is placed from the far edge of one a function places", build = function(parts)
        parts.left = 31.5
        parts.outer = track(Geyser.Container:new({name = "ggsStaleOuter", x = function() return parts.left end, y = 17, width = 401, height = 203}))
        return track(Geyser.Container:new({name = "ggsStaleInner", x = "-150px", y = 50, width = 120, height = 60}, parts.outer))
      end, disturb = function(parts) parts.left = 57.3 end},
      {"its container is placed at 0%-0 of one a function places", build = function(parts)
        parts.top = 17.5
        parts.outer = track(Geyser.Container:new({name = "ggsStaleOuter", x = 31, y = function() return parts.top end, width = 401, height = 203}))
        return track(Geyser.Container:new({name = "ggsStaleInner", x = 40, y = "0%-0", width = 120, height = 60}, parts.outer))
      end, disturb = function(parts) parts.top = 57.3 end},
      {"its container is placed at 0% of one whose width getter starts to raise", build = function(parts)
        parts.outer = track(Geyser.Container:new({name = "ggsStaleOuter", x = 31, y = 17, width = 401, height = 203}))
        parts.outer.get_width = function()
          if parts.raise then
            error("raised on purpose")
          end
          return 401
        end
        return track(Geyser.Container:new({name = "ggsStaleInner", x = "0%", y = 50, width = 301, height = 121}, parts.outer))
      end, disturb = function(parts)
        parts.raise = true
        parts.gauge:setValue(44)
        parts.gauge:move("6%", "11%")
      end, cleanup = function(parts) parts.raise = false end},
      {"the main window's size could not be read for a moment", setup = function(parts)
        parts.outer:resize("40%", "30%")
      end, disturb = function(parts)
        local width, height = getMainWindowSize()
        parts.mainWindowSize = getMainWindowSize
        local asked = 0
        _G.getMainWindowSize = function()
          asked = asked + 1
          if asked > 1 then
            error("raised on purpose")
          end
          return width + 37, height + 23
        end
        assert.has_error(function() parts.gauge:setValue(55) end)
        _G.getMainWindowSize = function() return width + 37, height + 23 end
      end, cleanup = function(parts)
        if parts.mainWindowSize then
          _G.getMainWindowSize = parts.mainWindowSize
        end
      end},
      {"its container is sized in characters and gets another font size", setup = function(parts)
        parts.inner:resize("30c", "4c")
      end, disturb = function(parts) parts.inner:setFontSize(13) end},
      {"its container is sized in characters and its own container is resized", setup = function(parts)
        parts.inner:resize("30c", nil)
      end, disturb = function(parts) parts.outer:resize(355, 189) end},
      {"its front label is swapped for one elsewhere", disturb = function(parts)
        local elsewhere = track(Geyser.Container:new({name = "ggsStaleElsewhere", x = "50%", y = "50%", width = 77, height = 33}, parts.outer))
        parts.gauge.front = track(Geyser.Label:new({name = "ggsStaleFront", x = 0, y = 0, width = 10, height = 10}, elsewhere))
      end},
      {"its back label is swapped for one of another size", disturb = function(parts)
        parts.gauge.back = track(Geyser.Label:new({name = "ggsStaleBack", x = 0, y = 0, width = "50.5%", height = "70%"}, parts.gauge))
      end},
      {"its front label is moved into a container that then moves", disturb = function(parts)
        local holder = track(Geyser.Container:new({name = "ggsStaleFrontHolder", x = 3, y = 4, width = 120, height = 60}, parts.outer))
        holder:add(parts.gauge.front)
        parts.gauge:setValue(20)
        parts.gauge:setValue(25)
        holder:move("50%", "50%")
      end},
      {"its back label is moved into another container and the gauge then moves", disturb = function(parts)
        local holder = track(Geyser.Container:new({name = "ggsStaleBackHolder", x = 3, y = 4, width = 120, height = 60}, parts.outer))
        holder:add(parts.gauge.back)
        parts.gauge:setValue(20)
        parts.gauge:setValue(25)
        parts.gauge:move("7.12%", "13.3%")
      end},
      {"its back label gets padding", disturb = function(parts)
        parts.gauge:setStyleSheet("padding: 3px;", "padding: 3px;")
      end},
      {"its back label gets padding on the left", disturb = function(parts)
        parts.gauge:setStyleSheet("", "padding-left: 7px;")
      end},
      {"its back label gets padding on the right", disturb = function(parts)
        parts.gauge:setStyleSheet("", "padding-right: 7px;")
      end},
      {"its back label gets padding on the top", disturb = function(parts)
        parts.gauge:setStyleSheet("", "padding-top: 7px;")
      end},
      {"its back label gets padding on the bottom", disturb = function(parts)
        parts.gauge:setStyleSheet("", "padding-bottom: 7px;")
      end},
      {"the function giving its container's width changes and it is sized in pixels", gauge = {x = "50%", y = "50%", width = 40, height = 30}, setup = function(parts)
        parts.wide, parts.tall = 250.5, 125.5
        parts.inner:resize(function() return parts.wide end, function() return parts.tall end)
      end, disturb = function(parts) parts.wide = 171 end},
      {"the function giving its container's height changes and it is sized in pixels", gauge = {x = "50%", y = "50%", width = 40, height = 30}, setup = function(parts)
        parts.wide, parts.tall = 250.5, 125.5
        parts.inner:resize(function() return parts.wide end, function() return parts.tall end)
      end, disturb = function(parts) parts.tall = 86.25 end},
      {"its container is laid out against a container it is not in", setup = function(parts)
        parts.other = track(Geyser.Container:new({name = "ggsStaleOffChain", x = 3, y = 7, width = 251, height = 133}))
        Geyser.set_constraints(parts.inner, parts.inner, parts.other)
      end, disturb = function(parts) parts.other:resize(199, 101) end},
      {"the main window gets taller and nothing else", gauge = {x = 10, y = "20%", width = 200, height = "10.3%"}, build = function() end,
        disturb = function(parts)
          local width, height = getMainWindowSize()
          parts.mainWindowSize = getMainWindowSize
          _G.getMainWindowSize = function() return width, height + 37 end
        end, cleanup = function(parts)
          if parts.mainWindowSize then
            _G.getMainWindowSize = parts.mainWindowSize
          end
        end},
      {"the main window gets wider and nothing else", gauge = {x = "20%", y = 10, width = "10.3%", height = 20}, build = function() end,
        disturb = function(parts)
          local width, height = getMainWindowSize()
          parts.mainWindowSize = getMainWindowSize
          _G.getMainWindowSize = function() return width + 37, height end
        end, cleanup = function(parts)
          if parts.mainWindowSize then
            _G.getMainWindowSize = parts.mainWindowSize
          end
        end},
      {"it is sized in pixels and its container moves across", gauge = {x = 5, y = function() return 7 end, width = 100, height = 20},
        disturb = function(parts) parts.inner:move("33.3%", nil) end},
      {"it is sized in pixels and its container moves down", gauge = {x = function() return 7 end, y = 5, width = 100, height = 20},
        disturb = function(parts) parts.inner:move(nil, "11.3%") end},
      {"its width alone is a share of its container, which gets wider", gauge = {x = function() return 7 end, y = function() return 5 end, width = "50.5%", height = 20},
        disturb = function(parts) parts.inner:resize("61.3%", nil) end},
      {"its height alone is a share of its container, which gets taller", gauge = {x = function() return 7 end, y = function() return 5 end, width = 100, height = "50.5%"},
        disturb = function(parts) parts.inner:resize(nil, "70.3%") end},
      {"its front label is laid out again from other constraints", disturb = function(parts)
        Geyser.calc_constraints(parts.gauge.front, {x = 3, y = 4, width = 50, height = 10}, parts.gauge)
      end},
      {"the root's width getter answers differently", setup = function(parts)
        parts.outer:resize("40%", "30%")
        parts.rootWidth, parts.rootGetWidth = 900, Geyser.get_width
        Geyser.get_width = function() return parts.rootWidth end
      end, disturb = function(parts) parts.rootWidth = 777 end, cleanup = function(parts)
        if parts.rootGetWidth then
          Geyser.get_width = parts.rootGetWidth
        end
      end},
      {"the root's height getter answers differently", setup = function(parts)
        parts.outer:resize("40%", "30%")
        parts.rootHeight, parts.rootGetHeight = 500, Geyser.get_height
        Geyser.get_height = function() return parts.rootHeight end
      end, disturb = function(parts) parts.rootHeight = 433 end, cleanup = function(parts)
        if parts.rootGetHeight then
          Geyser.get_height = parts.rootGetHeight
        end
      end},
      {"the root's x getter answers differently", setup = function(parts)
        parts.rootX, parts.rootGetX = 0, Geyser.get_x
        Geyser.get_x = function() return parts.rootX end
      end, disturb = function(parts) parts.rootX = 0.4 end, cleanup = function(parts)
        if parts.rootGetX then
          Geyser.get_x = parts.rootGetX
        end
      end},
      {"the root's y getter answers differently", setup = function(parts)
        parts.rootY, parts.rootGetY = 0, Geyser.get_y
        Geyser.get_y = function() return parts.rootY end
      end, disturb = function(parts) parts.rootY = 0.6 end, cleanup = function(parts)
        if parts.rootGetY then
          Geyser.get_y = parts.rootGetY
        end
      end},
      {"the main window gets taller while its width cannot be read", gauge = {x = 10, y = "20%", width = 200, height = "10.3%"}, build = function() end,
        setup = function(parts)
          local _, height = getMainWindowSize()
          parts.mainWindowSize, parts.mainHeight = getMainWindowSize, height
          _G.getMainWindowSize = function() return nil, parts.mainHeight end
        end, disturb = function(parts) parts.mainHeight = parts.mainHeight + 37 end, cleanup = function(parts)
          if parts.mainWindowSize then
            _G.getMainWindowSize = parts.mainWindowSize
          end
        end},
      {"an outer container gets a getter nothing reads that raises", build = function(parts)
        parts.outer = track(Geyser.Container:new({name = "ggsStaleOuter", x = 31, y = 17, width = 401, height = 203}))
        return track(Geyser.Container:new({name = "ggsStaleInner", x = 40, y = 50, width = 301, height = 121}, parts.outer))
      end, disturb = function(parts)
        parts.outer.get_width = function(self) return self.width end
        parts.outer.get_height = function(self) return self.height end
      end},
      {"a getter raised during an update", disturb = function(parts)
        local trap = track(Geyser.Container:new({name = "ggsStaleTrap", x = 9, y = 11, height = 97, width = function()
          if parts.raise then
            error("raised on purpose")
          end
          return 211
        end}))
        trap:add(parts.gauge)
        parts.raise = true
        assert.has_error(function() parts.gauge:setValue(55) end)
        parts.raise = false
      end},
      {"it is turned the other way", disturb = function(parts)
        parts.gauge.orientation = parts.gauge.orientation == "horizontal" and "batty" or "horizontal"
      end},
      {"it sits in a user window that is resized", build = function(parts)
        parts.window = track(Geyser.UserWindow:new({name = "ggsStaleWindow", x = 10, y = 20, width = 300, height = 200}))
        return parts.window
      end, disturb = function(parts) parts.window:resize(347, 231) end},
      {"it sits in a user window the player resizes", build = function(parts)
        parts.window = track(Geyser.UserWindow:new({name = "ggsStaleDrag", x = 10, y = 20, width = 300, height = 200}))
        return parts.window
      end, disturb = function(parts)
        parts.userWindowSize = getUserWindowSize
        _G.getUserWindowSize = function(name)
          if name == "ggsStaleDrag" then
            return 347, 231
          end
          return parts.userWindowSize(name)
        end
        GeyserReposition("sysUserWindowResizeEvent", 347, 231, "ggsStaleDrag")
      end, cleanup = function(parts)
        if parts.userWindowSize then
          _G.getUserWindowSize = parts.userWindowSize
        end
      end},
      {"it sits in an adjustable container that is resized", build = function(parts)
        parts.adjustable = track(Adjustable.Container:new({name = "ggsStaleAdjustable", x = 20, y = 30, width = 300, height = 200, autoLoad = false, autoSave = false}))
        return parts.adjustable.Inside or parts.adjustable
      end, disturb = function(parts) parts.adjustable:resize(377, 151) end},
      {"it sits in a scroll box that is resized", build = function(parts)
        parts.box = track(Geyser.ScrollBox:new({name = "ggsStaleScroll", x = 15, y = 25, width = 301, height = 157}))
        return parts.box
      end, disturb = function(parts) parts.box:resize(203, 99) end},
    }
    for _, share in ipairs({"90%", "90%-0"}) do
      cases[#cases + 1] = {"a function gives its container another width, which only the gauge's " .. share .. " width depends on",
        build = function(parts)
          parts.size = 250.5
          return track(Geyser.Container:new({name = "ggsStaleInner", x = 10, y = 10, width = function() return parts.size end, height = 100}))
        end, gauge = {x = 5, y = 5, width = share, height = 30}, disturb = function(parts) parts.size = 171.3 end}
      cases[#cases + 1] = {"a function gives its container another height, which only the gauge's " .. share .. " height depends on",
        build = function(parts)
          parts.size = 150.5
          return track(Geyser.Container:new({name = "ggsStaleInner", x = 10, y = 10, width = 300, height = function() return parts.size end}))
        end, gauge = {x = 5, y = 5, width = 200, height = share}, disturb = function(parts) parts.size = 91.3 end}
    end
    for _, dimension in ipairs({"x", "y", "width", "height"}) do
      local getter = "get_" .. dimension
      cases[#cases + 1] = {"its container's " .. dimension .. " getter is replaced", disturb = function(parts)
        parts.inner[getter] = function() return 43.6 end
      end}
      cases[#cases + 1] = {"its container's " .. dimension .. " getter is one a script put there, whose answer changes", setup = function(parts)
        parts.answer = 40.2
        parts.inner[getter] = function() return parts.answer end
      end, disturb = function(parts) parts.answer = 57.7 end}
      cases[#cases + 1] = {"its front label's " .. dimension .. " getter is replaced", disturb = function(parts)
        parts.gauge.front[getter] = function() return 33.3 end
      end}
      -- put there after the first update, which lays the front label out again from its constraints
      cases[#cases + 1] = {"its front label's " .. dimension .. " getter is one a script put there, whose answer changes", disturb = function(parts)
        parts.answer = 40.2
        parts.gauge.front[getter] = function() return parts.answer end
        parts.gauge:setValue(50)
        parts.gauge:setValue(60)
        parts.answer = 57.7
      end}
    end

    local function assertFollows(gauge)
      for _, value in ipairs({37, 61.5, 88, 12.25}) do
        gauge:setValue(value)
        local _, _, width, height = Geyser.Container.pixel_geometry(gauge.front)
        local actual = geometry(gauge.front.name)
        assert.are.same({value = value, width = width, height = height}, {value = value, width = actual.width, height = actual.height})
      end
    end

    for _, orientation in ipairs({"horizontal", "batty"}) do
      for _, case in ipairs(cases) do
        it("keeps a " .. orientation .. " fill the right size when " .. case[1], function()
          local parts = {}
          if case.cleanup then
            finally(function() case.cleanup(parts) end)
          end
          local parent = (case.build or nested)(parts)
          local at = case.gauge or {x = "5%", y = "10%", width = "90%", height = "60%"}
          parts.gauge = track(Geyser.Gauge:new({name = "ggsStale", x = at.x, y = at.y, width = at.width, height = at.height, orientation = orientation}, parent))
          if case.setup then
            case.setup(parts)
          end
          assertFollows(parts.gauge)
          case.disturb(parts)
          assertFollows(parts.gauge)
        end)
      end
    end
  end)

  describe("Geyser.Gauge orientations", function()
    it("fills a vertical gauge from the bottom", function()
      local gauge = track(Geyser.Gauge:new({name = "ggsVertical", x = 0, y = 0, width = 100, height = 200, orientation = "vertical"}))
      gauge:setValue(25)
      assert.are.same({x = 0, y = 150, width = 100, height = 50}, geometry("ggsVertical_front"))
      assert.are.same({x = 0, y = 0, width = 100, height = 200}, geometry("ggsVertical_back"))
    end)

    it("fills a goofy gauge from the right", function()
      local gauge = track(Geyser.Gauge:new({name = "ggsGoofy", x = 0, y = 0, width = 200, height = 40, orientation = "goofy"}))
      gauge:setValue(25)
      assert.are.same({x = 150, y = 0, width = 50, height = 40}, geometry("ggsGoofy_front"))
    end)

    it("fills a batty gauge from the top", function()
      local gauge = track(Geyser.Gauge:new({name = "ggsBatty", x = 0, y = 0, width = 100, height = 200, orientation = "batty"}))
      gauge:setValue(25)
      assert.are.same({x = 0, y = 0, width = 100, height = 50}, geometry("ggsBatty_front"))
    end)

    -- the middle third of a 100px box runs from 33.33 to 66.67, whose edges round
    -- to a 34px back, which a full front has to cover to the pixel
    for _, orientation in ipairs({"horizontal", "vertical", "goofy", "batty"}) do
      it("covers the whole back when a " .. orientation .. " gauge sits at a fractional position", function()
        local box = track(Geyser.HBox:new({name = "ggsThirds", x = 0, y = 0, width = 100, height = 100}))
        local gauges = {}
        for index = 1, 3 do
          gauges[index] = Geyser.Gauge:new({name = "ggsThird" .. index, orientation = orientation}, box)
        end
        gauges[2]:setValue(100)
        assert.are.same({x = 33, y = 0, width = 34, height = 100}, geometry("ggsThird2_back"))
        assert.are.same(geometry("ggsThird2_back"), geometry("ggsThird2_front"))
        gauges[2]:setValue(50)
        gauges[2]:setValue(100)
        assert.are.same(geometry("ggsThird2_back"), geometry("ggsThird2_front"))
      end)
    end

    it("covers the whole back of a gauge stacked at a fractional height", function()
      local box = track(Geyser.VBox:new({name = "ggsRows", x = 0, y = 0, width = 100, height = 100}))
      local gauges = {}
      for index = 1, 3 do
        gauges[index] = Geyser.Gauge:new({name = "ggsRow" .. index}, box)
      end
      gauges[2]:setValue(100)
      assert.are.same({x = 0, y = 33, width = 100, height = 34}, geometry("ggsRow2_back"))
      assert.are.same(geometry("ggsRow2_back"), geometry("ggsRow2_front"))
    end)

    it("keeps a full front inside its back when the gauge ends on a half pixel", function()
      local box = track(Geyser.HBox:new({name = "ggsHalves", x = 0, y = 0, width = 301, height = 20}))
      Geyser.Gauge:new({name = "ggsHalf1"}, box)
      local second = Geyser.Gauge:new({name = "ggsHalf2"}, box)
      second:setValue(100)
      assert.are.same(geometry("ggsHalf2_back"), geometry("ggsHalf2_front"))
    end)
  end)

  describe("Geyser.Gauge:setStyleSheet", function()
    it("keeps the front label inside the back label's margins", function()
      local gauge = track(Geyser.Gauge:new({name = "ggsMargin", x = 0, y = 0, width = 200, height = 40}))
      gauge:setStyleSheet("margin: 5px; background-color: red;", "margin: 5px; background-color: blue;")
      assert.are.same({x = 0, y = 0, width = 200, height = 40}, geometry("ggsMargin_back"))
      assert.are.same({x = 5, y = 5, width = 190, height = 30}, geometry("ggsMargin_front"))
    end)

    it("reads a two value margin as vertical then horizontal", function()
      local gauge = track(Geyser.Gauge:new({name = "ggsTwoValue", x = 0, y = 0, width = 200, height = 100}))
      gauge:setStyleSheet("margin: 10px 30px;", "margin: 10px 30px;")
      assert.are.same({x = 30, y = 10, width = 140, height = 80}, geometry("ggsTwoValue_front"))
    end)

    it("reads a three value margin as top, horizontal, bottom", function()
      local gauge = track(Geyser.Gauge:new({name = "ggsThreeValue", x = 0, y = 0, width = 200, height = 100}))
      gauge:setStyleSheet("margin: 10px 20px 30px;", "margin: 10px 20px 30px;")
      assert.are.same({x = 20, y = 10, width = 160, height = 60}, geometry("ggsThreeValue_front"))
    end)

    it("reads a three value padding the same way as a margin", function()
      local gauge = track(Geyser.Gauge:new({name = "ggsThreePadding", x = 0, y = 0, width = 200, height = 100}))
      gauge:setStyleSheet("padding: 4px 6px 8px;", "padding: 4px 6px 8px;")
      assert.are.same({x = 6, y = 4, width = 188, height = 88}, geometry("ggsThreePadding_front"))
    end)

    -- A unitless zero is the ordinary way to write "no margin on this axis".
    -- Counting only the px tokens dropped it, so what is left reads as a
    -- shorter shorthand and every component shifts.
    it("counts a unitless zero as a margin value", function()
      local gauge = track(Geyser.Gauge:new({name = "ggsZero", x = 0, y = 0, width = 200, height = 100}))
      gauge:setStyleSheet("margin: 0 10px;", "margin: 0 10px;")
      assert.are.same({x = 10, y = 0, width = 180, height = 100}, geometry("ggsZero_front"))
    end)

    it("counts a unitless zero in a four value margin", function()
      local gauge = track(Geyser.Gauge:new({name = "ggsZeroFour", x = 0, y = 0, width = 200, height = 100}))
      gauge:setStyleSheet("margin: 10px 0 10px 0;", "margin: 10px 0 10px 0;")
      assert.are.same({x = 0, y = 10, width = 200, height = 80}, geometry("ggsZeroFour_front"))
    end)

    it("keeps the sign of a negative margin", function()
      local gauge = track(Geyser.Gauge:new({name = "ggsNegative", x = 20, y = 20, width = 200, height = 100}))
      gauge:setStyleSheet("margin: -5px;", "margin: -5px;")
      assert.are.same({x = 15, y = 15, width = 210, height = 110}, geometry("ggsNegative_front"))
    end)

    it("reads a margin longhand", function()
      local gauge = track(Geyser.Gauge:new({name = "ggsLonghand", x = 0, y = 0, width = 200, height = 100}))
      gauge:setStyleSheet("margin-left: 10px;", "margin-left: 10px;")
      assert.are.same({x = 10, y = 0, width = 190, height = 100}, geometry("ggsLonghand_front"))
    end)

    it("lets a margin longhand override the shorthand it follows", function()
      local gauge = track(Geyser.Gauge:new({name = "ggsOverride", x = 0, y = 0, width = 200, height = 100}))
      gauge:setStyleSheet("margin: 5px; margin-left: 20px;", "margin: 5px; margin-left: 20px;")
      assert.are.same({x = 20, y = 5, width = 175, height = 90}, geometry("ggsOverride_front"))
    end)

    it("reads a border-width longhand", function()
      local gauge = track(Geyser.Gauge:new({name = "ggsBorderWidth", x = 0, y = 0, width = 200, height = 100}))
      gauge:setStyleSheet("border-width: 2px;", "border-width: 2px;")
      assert.are.same({x = 2, y = 2, width = 196, height = 96}, geometry("ggsBorderWidth_front"))
    end)

    it("reads an upper case px unit", function()
      local gauge = track(Geyser.Gauge:new({name = "ggsUpperCase", x = 0, y = 0, width = 200, height = 100}))
      gauge:setStyleSheet("margin: 10PX;", "margin: 10PX;")
      assert.are.same({x = 10, y = 10, width = 180, height = 80}, geometry("ggsUpperCase_front"))
    end)

    -- em and % cannot be turned into pixels here, so the whole declaration is
    -- left alone rather than half of it being read as zero
    it("leaves a margin it cannot measure in pixels alone", function()
      local gauge = track(Geyser.Gauge:new({name = "ggsEm", x = 0, y = 0, width = 200, height = 100}))
      gauge:setStyleSheet("margin: 1em;", "margin: 1em;")
      assert.are.same({x = 0, y = 0, width = 200, height = 100}, geometry("ggsEm_front"))
      gauge:setStyleSheet("margin: 5% 10px;", "margin: 5% 10px;")
      assert.are.same({x = 0, y = 0, width = 200, height = 100}, geometry("ggsEm_front"))
    end)

    -- qproperty-margin is a Qt property, not a margin, and used to be picked up
    -- by the unanchored property pattern - both when working out the offset and
    -- when stripping margins off the front label, where it left "qproperty-"
    -- behind and Qt threw the whole sheet out
    it("does not read qproperty-margin as a margin", function()
      local gauge = track(Geyser.Gauge:new({name = "ggsQProperty", x = 0, y = 0, width = 200, height = 100}))
      gauge:setStyleSheet("qproperty-margin: 5px; color: red;", "qproperty-margin: 5px;")
      assert.are.same({x = 0, y = 0, width = 200, height = 100}, geometry("ggsQProperty_front"))
      assert.is_truthy(getLabelStyleSheet("ggsQProperty_front"):find("qproperty-margin: 5px;", 1, true))
    end)

    -- Qt takes !important on a declaration; it marks priority and is not one of
    -- the box's sides
    it("reads a margin that carries !important", function()
      local gauge = track(Geyser.Gauge:new({name = "ggsImportant", x = 0, y = 0, width = 200, height = 100}))
      gauge:setStyleSheet("margin: 10px !important;", "margin: 10px !important;")
      assert.are.same({x = 10, y = 10, width = 180, height = 80}, geometry("ggsImportant_front"))
      gauge:setStyleSheet("margin-left: 10px !important;", "margin-left: 10px !important;")
      assert.are.same({x = 10, y = 0, width = 190, height = 100}, geometry("ggsImportant_front"))
    end)

    -- a declaration written inside a selector block usually carries no
    -- semicolon, and the closing brace is neither part of the value nor
    -- something the front label's margin strip may swallow
    it("reads a margin inside a selector block without wrecking the sheet", function()
      local gauge = track(Geyser.Gauge:new({name = "ggsBlock", x = 0, y = 0, width = 200, height = 100}))
      gauge:setStyleSheet("QLabel { background-color: red; margin: 4px }", "QLabel { background-color: blue; margin: 4px }")
      assert.are.same({x = 4, y = 4, width = 192, height = 92}, geometry("ggsBlock_front"))
      local front = getLabelStyleSheet("ggsBlock_front")
      assert.is_nil(front:find("margin", 1, true))
      assert.is_truthy(front:find("background-color: red;", 1, true))
      assert.is_truthy(front:find("}", 1, true))
    end)

    it("does not read a commented out margin, and leaves the comment whole", function()
      local gauge = track(Geyser.Gauge:new({name = "ggsComment", x = 0, y = 0, width = 200, height = 100}))
      gauge:setStyleSheet("background-color: red; /* margin: 20px */ padding: 3px;", "background-color: blue; /* margin: 20px */ padding: 3px;")
      assert.are.same({x = 3, y = 3, width = 194, height = 94}, geometry("ggsComment_front"))
      local front = getLabelStyleSheet("ggsComment_front")
      assert.is_truthy(front:find("background-color: red;", 1, true))
      assert.is_nil(front:find("20px", 1, true))
      -- whatever is left of the comment, it must still be closed
      assert.are.equal(select(2, front:gsub("/%*", "")), select(2, front:gsub("%*/", "")))
    end)

    it("reads a length written without a leading digit", function()
      local gauge = track(Geyser.Gauge:new({name = "ggsLeadingDot", x = 0, y = 0, width = 200, height = 100}))
      gauge:setStyleSheet("margin: .5px;", "margin: .5px;")
      -- .5px, not the "5px" inside it: each edge moves in half a pixel and a half
      -- rounds up, so the front is inset a pixel at the top left and flush at the
      -- bottom right
      assert.are.same({x = 1, y = 1, width = 199, height = 99}, geometry("ggsLeadingDot_front"))
    end)

    it("reads border longhands", function()
      local gauge = track(Geyser.Gauge:new({name = "ggsBorderLong", x = 0, y = 0, width = 200, height = 100}))
      gauge:setStyleSheet("border-top: 3px solid red;", "border-top: 3px solid red;")
      assert.are.same({x = 0, y = 3, width = 200, height = 97}, geometry("ggsBorderLong_front"))
      gauge:setStyleSheet("border-left-width: 4px;", "border-left-width: 4px;")
      assert.are.same({x = 4, y = 0, width = 196, height = 100}, geometry("ggsBorderLong_front"))
      gauge:setStyleSheet("border-width: 1px 2px 3px 4px;", "border-width: 1px 2px 3px 4px;")
      assert.are.same({x = 4, y = 1, width = 194, height = 96}, geometry("ggsBorderLong_front"))
    end)

    it("reads a padding longhand", function()
      local gauge = track(Geyser.Gauge:new({name = "ggsPaddingLong", x = 0, y = 0, width = 200, height = 100}))
      gauge:setStyleSheet("padding-bottom: 7px;", "padding-bottom: 7px;")
      assert.are.same({x = 0, y = 0, width = 200, height = 93}, geometry("ggsPaddingLong_front"))
    end)

    -- the offsets reach the front label through a different branch per
    -- orientation, and a negative one has to stay negative in each
    it("keeps a negative margin in every orientation", function()
      local expected = {
        vertical = {x = 15, y = 15, width = 210, height = 110},
        goofy = {x = 15, y = 15, width = 210, height = 110},
        batty = {x = 15, y = 15, width = 210, height = 110},
      }
      for orientation, geometryWanted in pairs(expected) do
        local name = "ggsNegative" .. orientation
        local gauge = track(Geyser.Gauge:new({name = name, x = 20, y = 20, width = 200, height = 100, orientation = orientation}))
        gauge:setStyleSheet("margin: -5px;", "margin: -5px;")
        gauge:setValue(100)
        assert.are.same(geometryWanted, geometry(name .. "_front"), orientation .. " gauge")
      end
    end)

    -- Qt applies a spacing Geyser cannot measure, so the fill bar is laid out
    -- against the wrong box: that has to be said rather than left looking like
    -- a Geyser bug
    it("says so when it cannot measure a spacing in pixels", function()
      local debugMessage = spy.on(_G, "debugc")
      finally(function() debugMessage:revert() end)
      local gauge = track(Geyser.Gauge:new({name = "ggsUnreadable", x = 0, y = 0, width = 200, height = 100}))
      gauge:setStyleSheet("margin: 1em;", "margin: 1em;")
      assert.spy(debugMessage).was.called()
      local said = debugMessage.calls[#debugMessage.calls].vals[1]
      assert.is_truthy(said:find("ggsUnreadable", 1, true))
      assert.is_truthy(said:find("margin: 1em", 1, true))
      -- and it is latched, so a gauge updated every prompt does not flood
      local saidOnce = #debugMessage.calls
      gauge:setValue(50)
      gauge:setValue(75)
      assert.are.equal(saidOnce, #debugMessage.calls)
    end)

    it("says nothing about an ordinary borderless stylesheet", function()
      local debugMessage = spy.on(_G, "debugc")
      finally(function() debugMessage:revert() end)
      local gauge = track(Geyser.Gauge:new({name = "ggsQuiet", x = 0, y = 0, width = 200, height = 100}))
      gauge:setStyleSheet("border: none; background-color: red; margin: 0;", "border: none; background-color: blue; margin: 0;")
      assert.spy(debugMessage).was_not.called()
      assert.are.same({x = 0, y = 0, width = 200, height = 100}, geometry("ggsQuiet_front"))
    end)

    it("reads a four value margin as top, right, bottom, left", function()
      local gauge = track(Geyser.Gauge:new({name = "ggsFourValue", x = 0, y = 0, width = 200, height = 100}))
      gauge:setStyleSheet("margin: 1px 2px 3px 4px;", "margin: 1px 2px 3px 4px;")
      assert.are.same({x = 4, y = 1, width = 194, height = 96}, geometry("ggsFourValue_front"))
    end)

    it("makes room for a border on the back label", function()
      local gauge = track(Geyser.Gauge:new({name = "ggsBorder", x = 0, y = 0, width = 200, height = 100}))
      gauge:setStyleSheet("border: 2px solid red;", "border: 2px solid red;")
      assert.are.same({x = 2, y = 2, width = 196, height = 96}, geometry("ggsBorder_front"))
    end)

    it("makes room for padding on the back label", function()
      local gauge = track(Geyser.Gauge:new({name = "ggsPadding", x = 0, y = 0, width = 200, height = 100}))
      gauge:setStyleSheet("padding: 3px;", "padding: 3px;")
      assert.are.same({x = 3, y = 3, width = 194, height = 94}, geometry("ggsPadding_front"))
    end)

    it("adds margin, border and padding together", function()
      local gauge = track(Geyser.Gauge:new({name = "ggsCombined", x = 0, y = 0, width = 200, height = 100}))
      local css = "margin: 2px; border: 1px solid red; padding: 3px;"
      gauge:setStyleSheet(css, css)
      assert.are.same({x = 6, y = 6, width = 188, height = 88}, geometry("ggsCombined_front"))
    end)

    it("strips the margin from the front stylesheet but not the back", function()
      local gauge = track(Geyser.Gauge:new({name = "ggsCss", x = 0, y = 0, width = 200, height = 40}))
      gauge:setStyleSheet("margin: 5px; background-color: red;", "margin: 5px; background-color: blue;")
      assert.is_nil(getLabelStyleSheet("ggsCss_front"):find("margin", 1, true))
      assert.is_truthy(getLabelStyleSheet("ggsCss_front"):find("background-color: red;", 1, true))
      assert.is_truthy(getLabelStyleSheet("ggsCss_back"):find("margin: 5px;", 1, true))
      assert.are.equal("margin: 5px; background-color: blue;", gauge.backCSS)
    end)

    -- the last declaration in a stylesheet carries no semicolon, and a margin
    -- left on the front label is applied on top of the offset computed from the
    -- back label, doubling it
    it("strips a margin that carries no trailing semicolon", function()
      local gauge = track(Geyser.Gauge:new({name = "ggsNoSemicolon", x = 0, y = 0, width = 200, height = 40}))
      gauge:setStyleSheet("background-color: red; margin: 5px", "margin: 5px;")
      assert.is_nil(getLabelStyleSheet("ggsNoSemicolon_front"):find("margin", 1, true))
      assert.are.same({x = 5, y = 5, width = 190, height = 30}, geometry("ggsNoSemicolon_front"))
    end)

    it("uses the front stylesheet for the back when only one is given", function()
      local gauge = track(Geyser.Gauge:new({name = "ggsOneCss", x = 0, y = 0, width = 100, height = 20}))
      gauge:setStyleSheet("background-color: green;")
      assert.are.equal("background-color: green;", gauge.backCSS)
      assert.are.equal("background-color: green;", getLabelStyleSheet("ggsOneCss_back"))
    end)

    it("applies a text stylesheet when one is given", function()
      local gauge = track(Geyser.Gauge:new({name = "ggsTextCss", x = 0, y = 0, width = 100, height = 20}))
      gauge:setStyleSheet("background-color: green;", nil, "color: white;")
      assert.are.equal("color: white;", getLabelStyleSheet("ggsTextCss_text"))
    end)

    it("keeps the current value when the stylesheet changes", function()
      local gauge = track(Geyser.Gauge:new({name = "ggsCssValue", x = 0, y = 0, width = 200, height = 40}))
      gauge:setValue(50)
      gauge:setStyleSheet("background-color: red;")
      assert.are.equal(50, gauge.value)
      assert.are.equal(100, geometry("ggsCssValue_front").width)
    end)
  end)

  -- issue #4595
  describe("Geyser.Gauge rounded front label", function()
    local rounded = "background-color: red; border-radius: 10px;"

    local function fitted(horizontal, vertical)
      local declarations = {}
      for i, corner in ipairs({"top-left", "top-right", "bottom-right", "bottom-left"}) do
        declarations[i] = string.format("border-%s-radius: %dpx %dpx;", corner, horizontal, vertical)
      end
      return table.concat(declarations, " ")
    end

    it("fits the radii into a front label narrower than its rounding", function()
      local gauge = track(Geyser.Gauge:new({name = "ggsRound", x = 0, y = 0, width = 200, height = 40}))
      gauge.front:setStyleSheet(rounded)
      gauge:setValue(1)
      assert.are.equal(2, geometry("ggsRound_front").width)
      assert.are.equal(rounded .. ";\n" .. fitted(1, 10), getLabelStyleSheet("ggsRound_front"))
      -- what a script reads back is the stylesheet it wrote
      assert.are.equal(rounded, gauge.front.stylesheet)
    end)

    it("puts the stylesheet back as written once the radii fit again", function()
      local gauge = track(Geyser.Gauge:new({name = "ggsRoundBack", x = 0, y = 0, width = 200, height = 40}))
      gauge.front:setStyleSheet(rounded)
      gauge:setValue(5)
      assert.are_not.equal(rounded, getLabelStyleSheet("ggsRoundBack_front"))
      gauge:setValue(50)
      assert.are.equal(rounded, getLabelStyleSheet("ggsRoundBack_front"))
    end)

    it("leaves a front label wide enough for its rounding alone", function()
      local gauge = track(Geyser.Gauge:new({name = "ggsRoundWide", x = 0, y = 0, width = 200, height = 40}))
      gauge.front:setStyleSheet(rounded)
      gauge:setValue(10)
      assert.are.equal(20, geometry("ggsRoundWide_front").width)
      assert.are.equal(rounded, getLabelStyleSheet("ggsRoundWide_front"))
    end)

    it("fits rounding given through the gauge's own setStyleSheet", function()
      local gauge = track(Geyser.Gauge:new({name = "ggsRoundGauge", x = 0, y = 0, width = 200, height = 40}))
      gauge:setValue(5)
      gauge:setStyleSheet(rounded, "background-color: black; border-radius: 10px;")
      assert.are.equal(rounded .. ";\n" .. fitted(5, 10), getLabelStyleSheet("ggsRoundGauge_front"))
    end)

    it("fits rounding too tall for the gauge, which Qt otherwise squares at every value", function()
      local css = "background-color: red; border-radius: 45px;"
      local gauge = track(Geyser.Gauge:new({name = "ggsRoundTall", x = 0, y = 0, width = 300, height = 40}))
      gauge.front:setStyleSheet(css)
      gauge:setValue(50)
      assert.are.equal(css .. ";\n" .. fitted(45, 20), getLabelStyleSheet("ggsRoundTall_front"))
    end)

    it("fits a vertical gauge's rounding to its height", function()
      local gauge = track(Geyser.Gauge:new({name = "ggsRoundV", x = 0, y = 0, width = 40, height = 200, orientation = "vertical"}))
      gauge.front:setStyleSheet(rounded)
      gauge:setValue(5)
      assert.are.equal(rounded .. ";\n" .. fitted(10, 5), getLabelStyleSheet("ggsRoundV_front"))
    end)

    it("fits each corner's own radii", function()
      local css = "border-top-left-radius: 10px 6px; border-bottom-left-radius: 10px;"
      local gauge = track(Geyser.Gauge:new({name = "ggsRoundCorners", x = 0, y = 0, width = 200, height = 40}))
      gauge.front:setStyleSheet(css)
      -- only the left corners are rounded, so 10px is room enough
      gauge:setValue(5)
      assert.are.equal(css, getLabelStyleSheet("ggsRoundCorners_front"))
      gauge:setValue(2.5)
      assert.are.equal(css .. ";\n" .. "border-top-left-radius: 5px 6px; border-top-right-radius: 0px 0px; "
        .. "border-bottom-right-radius: 0px 0px; border-bottom-left-radius: 5px 10px;", getLabelStyleSheet("ggsRoundCorners_front"))
    end)

    it("lets a later radius override an earlier one", function()
      local gauge = track(Geyser.Gauge:new({name = "ggsRoundOrder", x = 0, y = 0, width = 200, height = 40}))
      local fits = "border-radius: 20px; border-radius: 2px;"
      gauge.front:setStyleSheet(fits)
      gauge:setValue(5)
      assert.are.equal(fits, getLabelStyleSheet("ggsRoundOrder_front"))
      local shorthandLast = "border-top-left-radius: 2px; border-radius: 10px;"
      gauge.front:setStyleSheet(shorthandLast)
      gauge:setValue(4)
      assert.are.equal(shorthandLast .. ";\n" .. fitted(4, 10), getLabelStyleSheet("ggsRoundOrder_front"))
    end)

    it("refits the rounding when the gauge is resized", function()
      local gauge = track(Geyser.Gauge:new({name = "ggsRoundResize", x = 0, y = 0, width = 200, height = 40}))
      gauge.front:setStyleSheet(rounded)
      gauge:setValue(10)
      assert.are.equal(rounded, getLabelStyleSheet("ggsRoundResize_front"))
      gauge:resize(100, 40)
      assert.are.equal(10, geometry("ggsRoundResize_front").width)
      assert.are.equal(rounded .. ";\n" .. fitted(5, 10), getLabelStyleSheet("ggsRoundResize_front"))
      gauge:resize(200, 40)
      assert.are.equal(rounded, getLabelStyleSheet("ggsRoundResize_front"))
    end)

    it("refits the rounding when the gauge's container is resized", function()
      local box = track(Geyser.Container:new({name = "ggsRoundBox", x = 0, y = 0, width = 200, height = 40}))
      track(Geyser.Gauge:new({name = "ggsRoundInBox", x = 0, y = 0, width = "100%", height = "100%"}, box))
      local gauge = box.windowList.ggsRoundInBox
      gauge.front:setStyleSheet(rounded)
      gauge:setValue(10)
      assert.are.equal(rounded, getLabelStyleSheet("ggsRoundInBox_front"))
      box:resize(100, 40)
      assert.are.equal(rounded .. ";\n" .. fitted(5, 10), getLabelStyleSheet("ggsRoundInBox_front"))
    end)

    it("leaves alone a stylesheet that was put on the front label from outside Geyser", function()
      local gauge = track(Geyser.Gauge:new({name = "ggsRoundForeign", x = 0, y = 0, width = 200, height = 40}))
      gauge.front:setStyleSheet(rounded)
      setLabelStyleSheet("ggsRoundForeign_front", "background-color: blue;")
      gauge:setValue(1)
      assert.are.equal("background-color: blue;", getLabelStyleSheet("ggsRoundForeign_front"))
    end)

    it("refits the rounding when the same stylesheet is given again while fitted", function()
      local gauge = track(Geyser.Gauge:new({name = "ggsRoundAgain", x = 0, y = 0, width = 200, height = 40}))
      gauge:setValue(1)
      gauge:setStyleSheet(rounded)
      gauge:setStyleSheet(rounded)
      assert.are.equal(rounded .. ";\n" .. fitted(1, 10), getLabelStyleSheet("ggsRoundAgain_front"))
      -- a front label restyled directly is refitted on the next setValue, even one that changes nothing
      gauge.front:setStyleSheet(rounded)
      gauge:setValue(1)
      assert.are.equal(rounded .. ";\n" .. fitted(1, 10), getLabelStyleSheet("ggsRoundAgain_front"))
    end)

    it("keeps fitting the rounding after setColor restyles the front label", function()
      local gauge = track(Geyser.Gauge:new({name = "ggsRoundColor", x = 0, y = 0, width = 200, height = 40}))
      gauge:setStyleSheet(rounded)
      gauge:setValue(1)
      gauge:setColor("green")
      gauge:setValue(100)
      local shown = getLabelStyleSheet("ggsRoundColor_front")
      assert.is_nil(shown:find("border-top-left-radius", 1, true))
      assert.is_truthy(shown:find("border-radius: 10px;", 1, true))
      gauge:setValue(1)
      assert.are.equal(1, select(2, getLabelStyleSheet("ggsRoundColor_front"):gsub("border%-top%-left%-radius: 1px 10px;", "")))
    end)

    it("keeps fitting the rounding after setColor adds a colour to a stylesheet that had none", function()
      local gauge = track(Geyser.Gauge:new({name = "ggsRoundAddColor", x = 0, y = 0, width = 200, height = 40}))
      gauge.front:setStyleSheet("border-radius: 10px;")
      gauge:setValue(1)
      gauge:setColor("green")
      gauge:setValue(100)
      assert.is_nil(getLabelStyleSheet("ggsRoundAddColor_front"):find("border-top-left-radius", 1, true))
    end)

    it("takes an empty radius declaration without raising", function()
      local gauge = track(Geyser.Gauge:new({name = "ggsRoundEmpty", x = 0, y = 0, width = 200, height = 40}))
      for _, css in ipairs({"background-color: red; border-radius: ;", "border-radius: !important;", "border-top-left-radius: ;"}) do
        gauge.front:setStyleSheet(css)
        assert.has_no.errors(function() gauge:setValue(1) end)
        assert.are.equal(css, getLabelStyleSheet("ggsRoundEmpty_front"))
      end
    end)

    it("leaves rounding it cannot measure in pixels, or inside a block, as it is", function()
      local gauge = track(Geyser.Gauge:new({name = "ggsRoundEm", x = 0, y = 0, width = 200, height = 40}))
      local em = "background-color: red; border-radius: 1em;"
      gauge.front:setStyleSheet(em)
      gauge:setValue(1)
      assert.are.equal(em, getLabelStyleSheet("ggsRoundEm_front"))
      local block = "QLabel { background-color: red; border-radius: 10px; }"
      gauge.front:setStyleSheet(block)
      gauge:setValue(2)
      assert.are.equal(block, getLabelStyleSheet("ggsRoundEm_front"))
    end)
  end)

  describe("Geyser.Gauge text", function()
    local gauge

    before_each(function()
      gauge = track(Geyser.Gauge:new({name = "ggsText", x = 0, y = 0, width = 200, height = 40}))
    end)

    it("writes setText onto the text label", function()
      gauge:setText("hello gauge")
      assert.is_truthy(getLabelText("ggsText_text"):find("hello gauge", 1, true))
    end)

    it("echoes with a colour", function()
      gauge:echo("colored", "red")
      local text = getLabelText("ggsText_text")
      assert.is_truthy(text:find("colored", 1, true))
      assert.is_truthy(text:find("color: #ff0000", 1, true))
    end)

    it("mirrors the text label's format state back onto the gauge", function()
      gauge:setBold(true)
      gauge:setItalics(true)
      gauge:setUnderline(true)
      gauge:setStrikethrough(true)
      gauge:setText("styled")
      local text = getLabelText("ggsText_text")
      assert.is_truthy(text:find("<b>", 1, true))
      assert.is_truthy(text:find("<i>", 1, true))
      assert.is_truthy(text:find("<u>", 1, true))
      assert.is_truthy(text:find("<s>", 1, true))
      assert.are.equal("8bius", gauge.format)
      assert.is_true(gauge.formatTable.bold)
      assert.is_true(gauge.formatTable.strikethrough)
    end)

    it("sets the font size of the text label", function()
      gauge:setFontSize(18)
      gauge:setText("bigger")
      assert.is_truthy(getLabelText("ggsText_text"):find("font%-size: 18pt"))
    end)

    it("aligns the text label", function()
      gauge:setAlignment("center")
      gauge:setText("middle")
      assert.is_truthy(getLabelText("ggsText_text"):find('align="center"', 1, true))
    end)

    it("sets the text colour", function()
      gauge:setFgColor("#00ff00")
      gauge:setText("green")
      assert.is_truthy(getLabelText("ggsText_text"):find("color: #00ff00", 1, true))
    end)

    it("setFormat replaces the whole text format at once", function()
      gauge:setBold(true)
      gauge:setFormat("ci18")
      gauge:setText("reformatted")
      local text = getLabelText("ggsText_text")
      assert.is_truthy(text:find('align="center"', 1, true))
      assert.is_truthy(text:find("<i>reformatted</i>", 1, true))
      assert.is_truthy(text:find("font%-size: 18pt"))
      assert.is_nil(text:find("<b>", 1, true))
      -- the gauge mirrors the text label's format state, so both copies move
      assert.are.equal("ci18", gauge.format)
      assert.is_false(gauge.formatTable.bold)
      assert.is_true(gauge.formatTable.italics)
    end)
  end)

  -- setColor paints the fill bar at full alpha and the backdrop in the same
  -- colour at a fixed alpha of 100, which is what makes the unfilled part read
  -- as the same gauge rather than as a hole.
  describe("Geyser.Gauge:setColor", function()
    local function backgroundColor(name)
      local red, green, blue, alpha = getBackgroundColor(name)
      return {red, green, blue, alpha}
    end

    it("paints the front at full alpha and the back at a fraction of it", function()
      local gauge = track(Geyser.Gauge:new({name = "ggsColour", x = 0, y = 0, width = 200, height = 40}))
      gauge:setColor(10, 20, 30)
      assert.are.same({10, 20, 30, 255}, backgroundColor("ggsColour_front"))
      assert.are.same({10, 20, 30, 100}, backgroundColor("ggsColour_back"))
      -- the caption label stays transparent so the fill shows through it
      assert.are.equal(0, select(4, getBackgroundColor("ggsColour_text")))
    end)

    it("takes a colour name and a hex code", function()
      local gauge = track(Geyser.Gauge:new({name = "ggsColourName", x = 0, y = 0, width = 200, height = 40}))
      gauge:setColor("green")
      assert.are.same({0, 255, 0, 255}, backgroundColor("ggsColourName_front"))
      gauge:setColor("#0000ff")
      assert.are.same({0, 0, 255, 255}, backgroundColor("ggsColourName_front"))
    end)

    it("writes the optional fourth argument onto the text label", function()
      local gauge = track(Geyser.Gauge:new({name = "ggsColourText", x = 0, y = 0, width = 200, height = 40}))
      gauge:setColor("red", nil, nil, "HP")
      assert.is_truthy(getLabelText("ggsColourText_text"):find("HP", 1, true))
    end)
  end)

  describe("Geyser.Gauge geometry and visibility", function()
    it("moves and resizes all three labels", function()
      local gauge = track(Geyser.Gauge:new({name = "ggsMove", x = 0, y = 0, width = 200, height = 40}))
      gauge:setValue(50)
      gauge:move(60, 70)
      gauge:resize(100, 20)
      assert.are.same({x = 60, y = 70, width = 100, height = 20}, geometry("ggsMove_back"))
      assert.are.same({x = 60, y = 70, width = 100, height = 20}, geometry("ggsMove_text"))
      -- the front label keeps its share of the new size
      assert.are.same({x = 60, y = 70, width = 50, height = 20}, geometry("ggsMove_front"))
    end)

    it("hides and shows all three labels", function()
      local gauge = track(Geyser.Gauge:new({name = "ggsHide", x = 0, y = 0, width = 100, height = 20}))
      gauge:hide()
      for _, name in ipairs({"ggsHide_back", "ggsHide_front", "ggsHide_text"}) do
        assert.is_false(windowVisible(name))
      end
      gauge:show()
      for _, name in ipairs({"ggsHide_back", "ggsHide_front", "ggsHide_text"}) do
        assert.is_true(windowVisible(name))
      end
    end)

    it("sizes a percentage gauge against its container", function()
      local container = track(Geyser.Container:new({name = "ggsBox", x = 100, y = 100, width = 400, height = 100}))
      local gauge = track(Geyser.Gauge:new({name = "ggsInBox", x = 0, y = 0, width = "50%", height = "100%"}, container))
      gauge:setValue(50)
      assert.are.same({x = 100, y = 100, width = 200, height = 100}, geometry("ggsInBox_back"))
      assert.are.same({x = 100, y = 100, width = 100, height = 100}, geometry("ggsInBox_front"))
    end)
  end)

  describe("Geyser.Gauge:type_delete", function()
    it("deletes the back, front and text labels with the gauge", function()
      local gauge = track(Geyser.Gauge:new({name = "ggsDelete", x = 0, y = 0, width = 100, height = 20}))
      gauge:delete()
      for _, name in ipairs({"ggsDelete_back", "ggsDelete_front", "ggsDelete_text"}) do
        assert.is_nil(getWindowGeometry(name))
      end
      assert.is_nil(Geyser.windowList.ggsDelete)
    end)
  end)

  describe("Geyser.Gauge clickthrough and tooltip", function()
    it("enableClickthrough and disableClickthrough reach all three labels", function()
      local gauge = track(Geyser.Gauge:new({name = "ggsClick", x = 0, y = 0, width = 100, height = 20}))
      -- there is no getter for the clickthrough flag, so the delegation to the
      -- three labels is what can be checked
      -- finally() only holds one function, so both spies are reverted from the
      -- same one: a second call would drop the first, leaving a spy on a Mudlet
      -- global that every later spy.on picks up as the real function
      local enable = spy.on(_G, "enableClickthrough")
      local disable = spy.on(_G, "disableClickthrough")
      finally(function() enable:revert() disable:revert() end)

      gauge:enableClickthrough()
      assert.spy(enable).was.called(3)
      assert.spy(enable).was.called_with("ggsClick_front")
      assert.spy(enable).was.called_with("ggsClick_back")
      assert.spy(enable).was.called_with("ggsClick_text")

      gauge:disableClickthrough()
      assert.spy(disable).was.called(3)
      assert.spy(disable).was.called_with("ggsClick_text")
    end)

    it("setToolTip and resetToolTip go to the text label and are remembered", function()
      local gauge = track(Geyser.Gauge:new({name = "ggsToolTip", x = 0, y = 0, width = 100, height = 20}))
      gauge:setToolTip("how much is left", 5)
      assert.are.equal("how much is left", gauge.text.toolTip)
      assert.are.equal(5, gauge.text.toolTipDuration)
      gauge:resetToolTip()
      assert.is_nil(gauge.text.toolTip)
    end)
  end)
end)

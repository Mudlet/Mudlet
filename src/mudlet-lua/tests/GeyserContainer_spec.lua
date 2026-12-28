-- Geyser resolves its constraints against the live main window, whose size
-- differs between machines, so expectations are computed from
-- getMainWindowSize() at assert time rather than hardcoded. Geyser places a
-- widget at its edges rounded to whole pixels, so a position is
-- math.floor(x + 0.5) and a size is the difference between its two rounded edges.
--
-- Containers themselves have no Mudlet widget, so geometry is read back from a
-- child label - the widget Geyser actually moves and resizes.
local function geometry(name)
  local x, y, width, height = getWindowGeometry(name)
  return {x = x, y = y, width = width, height = height}
end

local function upvalue(fn, name)
  if type(fn) ~= "function" then
    return nil
  end
  local index = 1
  while true do
    local upvalueName, value = debug.getupvalue(fn, index)
    if not upvalueName then
      return nil
    end
    if upvalueName == name then
      return value, index
    end
    index = index + 1
  end
end

local function pixelSpan(start, length)
  local first = math.floor(start + 0.5)
  return first, math.floor(start + length + 0.5) - first
end

describe("Tests functionality of Geyser.Container", function()
  local created

  local function track(object)
    created[#created + 1] = object
    return object
  end

  -- A cascading parent delete unlinks its children from its windowList, which
  -- is how we tell an object has already been deleted and must not be deleted
  -- again.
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

  describe("Geyser.Container:new/new2", function()
    it("generates a name and defaults the type to container", function()
      local container = track(Geyser.Container:new())
      assert.are.equal("container", container.type)
      assert.is_truthy(container.name:find("^anon_window_%d+$"))
      assert.are.same({}, container.windows)
    end)

    -- edges at 33.4 and 66.8 round to 33 and 67, and at 10.4 and 31 to 10 and 31
    for _, kind in ipairs({"Label", "MiniConsole", "CommandLine", "TextEdit", "ScrollBox"}) do
      it("creates a " .. kind .. " at the pixels its fractional geometry rounds to", function()
        local name = "gcsCreate" .. kind
        track(Geyser[kind]:new({name = name, x = "33.4px", y = "10.4px", width = "33.4px", height = "20.6px"}))
        assert.are.same({x = 33, y = 10, width = 34, height = 21}, geometry(name))
      end)
    end

    it("registers a top level container with the root Geyser window list", function()
      local container = track(Geyser.Container:new({name = "gcsRegistered"}))
      assert.are.equal(container, Geyser.windowList.gcsRegistered)
      assert.is_truthy(table.index_of(Geyser.windows, "gcsRegistered"))
      assert.are.equal(Geyser, container.container)
      assert.are.equal("main", container.windowname)
    end)

    it("has no Mudlet widget of its own", function()
      track(Geyser.Container:new({name = "gcsNoWidget", x = 0, y = 0, width = 100, height = 100}))
      local result, message = getWindowGeometry("gcsNoWidget")
      assert.is_nil(result)
      assert.is_truthy(message:find("gcsNoWidget", 1, true))
      assert.is_nil(windowType("gcsNoWidget"))
    end)

    it("adds a child to the container given as the second argument", function()
      local parent = track(Geyser.Container:new({name = "gcsParent", x = 0, y = 0, width = 100, height = 100}))
      local child = track(Geyser.Container:new({name = "gcsChild"}, parent))
      assert.are.equal(parent, child.container)
      assert.are.equal(child, parent.windowList.gcsChild)
      assert.are.same({"gcsChild"}, parent.windows)
      assert.is_nil(Geyser.windowList.gcsChild)
    end)

    it("new2 marks the container as using add2", function()
      local container = track(Geyser.Container:new2({name = "gcsAdd2", x = 0, y = 0, width = 50, height = 50}))
      assert.is_true(container.useAdd2)
      assert.is_false(container.hidden)
      assert.is_false(container.auto_hidden)
    end)

    it("keeps a hidden constraint and passes it on to a child", function()
      local container = track(Geyser.Container:new({name = "gcsHiddenNew", x = 0, y = 0, width = 100, height = 100, hidden = true}))
      assert.is_true(container.hidden)
      local label = track(Geyser.Label:new({name = "gcsHiddenNewChild", x = 0, y = 0, width = "100%", height = "100%"}, container))
      -- hidden by its container rather than in its own right, so it comes back with it
      assert.is_false(label.hidden)
      assert.is_true(label.auto_hidden)
      assert.is_false(windowVisible("gcsHiddenNewChild"))
      container:show()
      assert.is_false(container.hidden)
      assert.is_true(windowVisible("gcsHiddenNewChild"))
    end)

    it("keeps a hidden child hidden across its container being shown", function()
      local container = track(Geyser.Container:new({name = "gcsHiddenKeep", x = 0, y = 0, width = 100, height = 100}))
      track(Geyser.Label:new({name = "gcsHiddenKeepShy", x = 0, y = 0, width = "100%", height = "50%", hidden = true}, container))
      track(Geyser.Label:new({name = "gcsHiddenKeepSeen", x = 0, y = "50%", width = "100%", height = "50%"}, container))
      assert.is_false(windowVisible("gcsHiddenKeepShy"))
      container:hide()
      container:show()
      assert.is_false(windowVisible("gcsHiddenKeepShy"))
      assert.is_true(windowVisible("gcsHiddenKeepSeen"))
    end)

    it("raises an error when the container argument is not a container", function()
      local ok, message = pcall(function()
        return Geyser.Container:new({name = "gcsBadParent"}, "notacontainer")
      end)
      assert.is_false(ok)
      assert.is_truthy(tostring(message):find("add", 1, true))
    end)
  end)

  describe("Geyser.calc_constraints/set_constraints", function()
    it("places a child at the pixel position it was given", function()
      track(Geyser.Label:new({name = "gcsPixels", x = 12, y = 34, width = 120, height = 56}))
      assert.are.same({x = 12, y = 34, width = 120, height = 56}, geometry("gcsPixels"))
    end)

    it("uses Geyser's defaults when no constraints are given", function()
      track(Geyser.Label:new({name = "gcsDefaults"}))
      assert.are.same({x = 10, y = 10, width = 300, height = 200}, geometry("gcsDefaults"))
    end)

    it("resolves percentages against the main window", function()
      local mainWidth, mainHeight = getMainWindowSize()
      track(Geyser.Label:new({name = "gcsPercent", x = "10%", y = "20%", width = "50%", height = "25%"}))
      local x, width = pixelSpan(0.1 * mainWidth, 0.5 * mainWidth)
      local y, height = pixelSpan(0.2 * mainHeight, 0.25 * mainHeight)
      assert.are.same({x = x, y = y, width = width, height = height}, geometry("gcsPercent"))
    end)

    it("adds a pixel offset to a percentage constraint", function()
      local mainWidth = getMainWindowSize()
      track(Geyser.Label:new({name = "gcsOffset", x = "50%+10", y = 0, width = "10%-5", height = 20}))
      local actual = geometry("gcsOffset")
      local x, width = pixelSpan(0.5 * mainWidth + 10, 0.1 * mainWidth - 5)
      assert.are.equal(x, actual.x)
      assert.are.equal(width, actual.width)
    end)

    it("measures negative pixel constraints from the far edge", function()
      local mainWidth, mainHeight = getMainWindowSize()
      track(Geyser.Label:new({name = "gcsNegative", x = "-100px", y = "-50px", width = "100px", height = "50px"}))
      assert.are.same({x = mainWidth - 100, y = mainHeight - 50, width = 100, height = 50}, geometry("gcsNegative"))
    end)

    it("scales character constraints with the font size", function()
      local charWidth, charHeight = calcFontSize(9)
      track(Geyser.Label:new({name = "gcsChars", x = 0, y = 0, width = "10c", height = "2c", fontSize = 9}))
      local actual = geometry("gcsChars")
      assert.are.equal(10 * charWidth, actual.width)
      assert.are.equal(2 * charHeight, actual.height)
    end)

    it("resolves a child's percentages against its container, not the main window", function()
      local container = track(Geyser.Container:new({name = "gcsBox", x = 100, y = 50, width = 400, height = 200}))
      track(Geyser.Label:new({name = "gcsBoxChild", x = "50%", y = "50%", width = "50%", height = "50%"}, container))
      assert.are.same({x = 300, y = 150, width = 200, height = 100}, geometry("gcsBoxChild"))
    end)

    it("treats a negative percentage as the remainder of the container", function()
      local container = track(Geyser.Container:new({name = "gcsNegBox", x = 0, y = 0, width = 200, height = 100}))
      track(Geyser.Label:new({name = "gcsNegPercent", x = "-25%", y = 0, width = "-50%", height = "100%"}, container))
      -- -25% means 75% along, -50% means half the container wide
      assert.are.same({x = 150, y = 0, width = 100, height = 100}, geometry("gcsNegPercent"))
    end)

    it("stretches a negative width to the far edge of the container", function()
      local container = track(Geyser.Container:new({name = "gcsNegWidthBox", x = 0, y = 0, width = 200, height = 100}))
      track(Geyser.Label:new({name = "gcsNegWidth", x = 10, y = 0, width = "-10px", height = 20}, container))
      -- from x 10 to ten pixels short of the container's right edge
      assert.are.same({x = 10, y = 0, width = 180, height = 20}, geometry("gcsNegWidth"))
    end)

    it("measures a bare negative number from the far edge too", function()
      local container = track(Geyser.Container:new({name = "gcsBareBox", x = 0, y = 0, width = 200, height = 100}))
      track(Geyser.Label:new({name = "gcsBareNegative", x = -5, y = 0, width = 20, height = 20}, container))
      assert.are.equal(195, geometry("gcsBareNegative").x)
    end)

    it("calls a constraint that is a function", function()
      local container = track(Geyser.Container:new({name = "gcsFuncBox", x = 0, y = 0, width = 200, height = 100}))
      track(Geyser.Label:new({
        name = "gcsFunctionConstraint",
        x = function() return 25 end,
        y = 0,
        width = function() return 50 end,
        height = 20,
      }, container))
      assert.are.same({x = 25, y = 0, width = 50, height = 20}, geometry("gcsFunctionConstraint"))
    end)

    it("offsets a function constraint by its container's position", function()
      local container = track(Geyser.Container:new({name = "gcsFuncOffsetBox", x = 100, y = 50, width = 200, height = 100}))
      local label = track(Geyser.Label:new({
        name = "gcsFunctionOffset",
        x = function() return 25 end,
        y = function() return 5 end,
        width = function() return 50 end,
        -- a number in a string is coerced, as Lua arithmetic does
        height = function() return "20" end,
      }, container))
      assert.are.same({x = 125, y = 55, width = 50, height = 20}, geometry("gcsFunctionOffset"))
      assert.are.equal(20, label:get_height())
    end)

    it("raises an error on a constraint it cannot parse", function()
      -- swept only if a regression left the refused element registered
      finally(function()
        local zombie = Geyser.windowList.gcsBadConstraint
        if zombie then
          zombie:delete()
        end
      end)
      local ok, message = pcall(function()
        return Geyser.Label:new({name = "gcsBadConstraint", x = 0, y = 0, width = true, height = 20})
      end)
      assert.is_false(ok)
      assert.is_truthy(tostring(message):find("element 'gcsBadConstraint' has an invalid width constraint", 1, true))
      assert.is_nil(Geyser.windowList.gcsBadConstraint)
      assert.is_nil(getWindowGeometry("gcsBadConstraint"))
    end)

    it("names the element, dimension and value of every constraint it cannot parse", function()
      local names = {}
      finally(function()
        for _, name in ipairs(names) do
          if Geyser.windowList[name] then
            Geyser.windowList[name]:delete()
          end
        end
      end)
      -- a value that is neither text nor a number is shown by its type, so true is told apart from "true"
      local cases = {
        {"nonsense", '"nonsense"'}, {"", '""'}, {"50 %", '"50 %"'}, {"50%%", '"50%%"'}, {"true", '"true"'},
        {{}, "(table)"}, {true, "(boolean)"}, {0 / 0, tostring(0 / 0)}, {math.huge, tostring(math.huge)},
        {-math.huge, tostring(-math.huge)}, {1e20, tostring(1e20)}, {-1e20, tostring(-1e20)}, {3e9, tostring(3e9)},
      }
      for _, dimension in ipairs({"x", "y", "width", "height"}) do
        for index, case in ipairs(cases) do
          local name = "gcsBadConstraint" .. dimension .. index
          names[#names + 1] = name
          local cons = {name = name, x = 0, y = 0, width = 20, height = 20}
          cons[dimension] = case[1]
          local ok, message = pcall(function()
            return Geyser.Container:new(cons)
          end)
          assert.is_false(ok)
          local expected = string.format("element '%s' has an invalid %s constraint %s", name, dimension, case[2])
          assert.is_truthy(tostring(message):find(expected, 1, true), tostring(message))
          assert.is_nil(Geyser.windowList[name], "the element it refused is still registered")
        end
      end
    end)

    it("names a constraint that was left out when an element is added", function()
      local box = track(Geyser.Container:new({name = "gcsMissingConstraintBox", x = 0, y = 0, width = 100, height = 100}))
      local window = track(Geyser.Container:new({name = "gcsMissingConstraint", x = 0, y = 0, width = 10, height = 10}))
      local ok, message = pcall(function()
        box:add(window, {x = 0, y = 0, height = 20})
      end)
      assert.is_false(ok)
      assert.is_truthy(tostring(message):find("element 'gcsMissingConstraint' has an invalid width constraint (nil)", 1, true), tostring(message))
    end)

    it("refuses a character constraint when it cannot read the element's font size", function()
      local before = os.setlocale(nil, "numeric")
      finally(function()
        os.setlocale(before, "numeric")
        for _, name in ipairs({"gcsBadFontSize", "gcsBadFontSizetable", "gcsBadFontSizeboolean"}) do
          if Geyser.windowList[name] then
            Geyser.windowList[name]:delete()
          end
        end
      end)
      local other = os.setlocale("C.UTF-8", "numeric") or os.setlocale("C.utf8", "numeric") or before
      -- with only "C" there is no telling whether the parser put the locale back
      local checksLocale = other ~= "C"
      -- a font size that is text is read as the name of a window, and there is none;
      -- and one that is neither text nor a number is no font size at all
      for _, case in ipairs({{"gcsBadFontSize", "gcsNoSuchWindow", '"gcsNoSuchWindow"'},
          {"gcsBadFontSizetable", {}, "(table)"}, {"gcsBadFontSizeboolean", true, "(boolean)"}}) do
        local name, fontSize, shown = case[1], case[2], case[3]
        local ok, message = pcall(function()
          return Geyser.Label:new({name = name, x = 0, y = 0, width = "10c", height = 20, fontSize = fontSize})
        end)
        assert.is_false(ok)
        local expected = string.format("element '%s' has a character width constraint, but no font size could be read from fontSize %s", name, shown)
        assert.is_truthy(tostring(message):find(expected, 1, true), tostring(message))
        if checksLocale then
          assert.are.equal(other, os.setlocale(nil, "numeric"))
        end
        assert.is_nil(Geyser.windowList[name])
      end

      local label = track(Geyser.Label:new({name = "gcsBadFontSizeResize", x = 10, y = 10, width = 50, height = 20}))
      local getX = label.get_x
      label.fontSize = "gcsNoSuchWindow"
      assert.is_false(pcall(function() label:resize("10c", nil) end))
      assert.are.equal(getX, label.get_x)
      if checksLocale then
        assert.are.equal(other, os.setlocale(nil, "numeric"))
      else
        pending("no numeric locale other than C to switch from on this platform")
      end
    end)

    it("reads the font size once to lay out a character constraint", function()
      local box = track(Geyser.Container:new({name = "gcsFontReadBox", x = 0, y = 0, width = 300, height = 100}))
      local other = track(Geyser.Container:new({name = "gcsFontReadOther", x = 0, y = 0, width = 300, height = 100}))
      local real = _G.calcFontSize
      local reads = 0
      finally(function() _G.calcFontSize = real end)
      _G.calcFontSize = function(...)
        reads = reads + 1
        return real(...)
      end
      local label = track(Geyser.Label:new({name = "gcsFontRead", x = 0, y = 0, width = "10c", height = 20, fontSize = 10}, box))
      reads = 0
      other:add(label)
      assert.are.equal(1, reads)
      reads = 0
      label:move(10, 20)
      assert.are.equal(1, reads)
    end)

    it("compiles the constraints of a numeric move once", function()
      local label = track(Geyser.Label:new({name = "gcsMoveCompiles", x = 0, y = 0, width = 50, height = 20}))
      local real = Geyser.calc_constraints
      local compiles = 0
      finally(function() Geyser.calc_constraints = real end)
      Geyser.calc_constraints = function(...)
        compiles = compiles + 1
        return real(...)
      end
      label:move(10, 20)
      label:resize(60, 30)
      Geyser.calc_constraints = real
      assert.are.equal(2, compiles)
      assert.are.same({x = 10, y = 20, width = 60, height = 30}, geometry("gcsMoveCompiles"))
    end)

    it("leaves a box it refused an element for to its other children", function()
      local box = track(Geyser.HBox:new({name = "gcsBadConstraintBox", x = 0, y = 0, width = 300, height = 50}))
      local ok = pcall(function()
        return Geyser.Label:new({name = "gcsBadConstraintChild", height = "50 %"}, box)
      end)
      assert.is_false(ok)
      assert.is_nil(box.windowList.gcsBadConstraintChild)
      assert.is_nil(table.index_of(box.windows, "gcsBadConstraintChild"))
      track(Geyser.Label:new({name = "gcsBadConstraintSibling"}, box))
      assert.are.equal(300, box.windowList.gcsBadConstraintSibling:get_width())
    end)

    it("leaves an element in its old container when a new one refuses its constraints", function()
      local source = track(Geyser.Container:new({name = "gcsRefusedAddSource", x = 10, y = 10, width = 200, height = 100}))
      local destination = track(Geyser.Container:new({name = "gcsRefusedAddDestination", x = 300, y = 200, width = 200, height = 100}))
      local label = track(Geyser.Label:new({name = "gcsRefusedAddLabel", x = 0, y = 0, width = "100%", height = "100%"}, source))
      local ok = pcall(function()
        destination:add(label, {x = 0, y = 0, width = "nonsense", height = 20})
      end)
      assert.is_false(ok)
      assert.are.equal(source, label.container)
      assert.are.equal(label, source.windowList.gcsRefusedAddLabel)
      assert.is_truthy(table.index_of(source.windows, "gcsRefusedAddLabel"))
      assert.is_nil(destination.windowList.gcsRefusedAddLabel)
      assert.are.same({x = 10, y = 10, width = 200, height = 100}, geometry("gcsRefusedAddLabel"))
      source:resize(150, nil)
      assert.are.equal(150, label:get_width())
    end)

    it("puts the numeric locale back when it raises on a constraint", function()
      local before = os.setlocale(nil, "numeric")
      finally(function() os.setlocale(before, "numeric") end)
      -- any locale but "C" will do, as the parser switches to "C" while it works
      local other = os.setlocale("C.UTF-8", "numeric") or os.setlocale("C.utf8", "numeric") or before
      if other == "C" then
        pending("no numeric locale other than C to switch from on this platform")
        return
      end
      local ok = pcall(function()
        return Geyser.Container:new({name = "gcsBadConstraintLocale", x = 0, y = 0, width = "nonsense", height = 20})
      end)
      assert.is_false(ok)
      assert.are.equal(other, os.setlocale(nil, "numeric"))
    end)

    it("reads a decimal point in a constraint under a locale that writes a comma", function()
      local before = os.setlocale(nil, "numeric")
      finally(function() os.setlocale(before, "numeric") end)
      local comma
      for _, name in ipairs({"de_DE.UTF-8", "de_DE.utf8", "de_DE", "fr_FR.UTF-8", "fr_FR.utf8", "German"}) do
        if os.setlocale(name, "numeric") and tonumber("0.5") == nil then
          comma = name
          break
        end
      end
      if not comma then
        os.setlocale(before, "numeric")
        pending("no numeric locale that writes a decimal comma on this machine")
        return
      end
      local box = track(Geyser.Container:new({name = "gcsCommaLocale", x = 0, y = 0, width = 200, height = 100}))
      track(Geyser.Container:new({name = "gcsCommaLocaleChild", x = 0, y = 0, width = "50.5%", height = 10}, box))
      assert.are.equal(101, box.windowList.gcsCommaLocaleChild:get_width())
    end)

    it("leaves the widget where it was when a move is given a bad constraint", function()
      local label = track(Geyser.Label:new({name = "gcsBadMove", x = 10, y = 10, width = 50, height = 50}))
      local ok = pcall(function() label:move("nonsense", 20) end)
      assert.is_false(ok)
      assert.are.same({x = 10, y = 10, width = 50, height = 50}, geometry("gcsBadMove"))
    end)

    it("keeps a constraint a move or resize refused out of the element", function()
      local box = track(Geyser.Container:new({name = "gcsRefusedMoveBox", x = 0, y = 0, width = 300, height = 100}))
      local label = track(Geyser.Label:new({name = "gcsRefusedMove", x = 10, y = 10, width = 50, height = 50}, box))
      local sibling = track(Geyser.Label:new({name = "gcsRefusedMoveSibling", x = 0, y = 60, width = "100%", height = 20}, box))
      assert.is_false(pcall(function() label:move("nonsense", 20) end))
      assert.is_false(pcall(function() label:resize(nil, "50 %") end))
      assert.are.same({"10px", "10px", "50px", "50px"}, {label.x, label.y, label.width, label.height})
      box:resize(150, nil)
      assert.are.equal(150, geometry("gcsRefusedMoveSibling").width)
      label:move(20, nil)
      assert.are.same({x = 20, y = 10, width = 50, height = 50}, geometry("gcsRefusedMove"))
    end)

    it("leaves an element in its old container when changeContainer cannot lay it out in the new one", function()
      local source = track(Geyser.Container:new({name = "gcsRefusedChangeSource", x = 0, y = 0, width = 200, height = 100}))
      local destination = track(Geyser.Container:new({name = "gcsRefusedChangeDestination", x = 0, y = 200, width = 200, height = 100}))
      local label = track(Geyser.Label:new({name = "gcsRefusedChange", x = 0, y = 0, width = 50, height = 50}, source))
      -- set straight on the element, which no setter checks
      label.x = "nonsense"
      assert.is_false(pcall(function() label:changeContainer(destination) end))
      assert.are.equal(source, label.container)
      assert.are.equal(label, source.windowList.gcsRefusedChange)
      assert.is_truthy(table.index_of(source.windows, "gcsRefusedChange"))
      assert.is_nil(destination.windowList.gcsRefusedChange)
    end)

    it("moves an element with changeContainer by its own constraints, whatever a script left in cons", function()
      local source = track(Geyser.Container:new({name = "gcsChangeConsSource", x = 0, y = 0, width = 200, height = 100}))
      local destination = track(Geyser.Container:new({name = "gcsChangeConsDestination", x = 0, y = 200, width = 200, height = 100}))
      local label = track(Geyser.Label:new({name = "gcsChangeCons", x = 0, y = 0, width = 50, height = 50}, source))
      local saved = _G.cons
      finally(function() _G.cons = saved end)
      _G.cons = {x = 0, y = 0, width = 77, height = 10}
      label:changeContainer(destination)
      assert.are.equal(label, destination.windowList.gcsChangeCons)
      assert.are.same({x = 0, y = 200, width = 50, height = 50}, geometry("gcsChangeCons"))
      _G.cons = {x = 0, y = 0, width = "nonsense", height = 10}
      label:changeContainer(source)
      assert.are.equal(label, source.windowList.gcsChangeCons)
      assert.is_nil(destination.windowList.gcsChangeCons)
    end)

    it("leaves the window name of an element a container refused alone", function()
      local destination = track(Geyser.Container:new({name = "gcsRefusedWindowName", x = 0, y = 0, width = 100, height = 100}))
      destination.windowname = "gcsRefusedWindowNameWindow"
      finally(function() destination.windowname = "main" end)
      local window = {name = "gcsRefusedWindowNameChild"}
      assert.is_false(pcall(function()
        destination:add(window, {x = 0, y = 0, width = "nonsense", height = 10})
      end))
      assert.is_nil(window.windowname)
    end)

    it("lays an added element out through Geyser.set_constraints", function()
      local box = track(Geyser.Container:new({name = "gcsSetConstraintsHook", x = 0, y = 0, width = 100, height = 100}))
      local original = Geyser.set_constraints
      local calls = 0
      finally(function() Geyser.set_constraints = original end)
      Geyser.set_constraints = function(...)
        calls = calls + 1
        return original(...)
      end
      track(Geyser.Container:new({name = "gcsSetConstraintsHookChild", x = 0, y = 0, width = 10, height = 10}, box))
      Geyser.set_constraints = original
      assert.are.equal(1, calls)
    end)

    it("resolves percentages through two levels of nesting", function()
      local outer = track(Geyser.Container:new({name = "gcsOuter", x = 100, y = 50, width = 400, height = 200}))
      local middle = track(Geyser.Container:new({name = "gcsMiddle", x = "50%", y = 0, width = "50%", height = "100%"}, outer))
      track(Geyser.Label:new({name = "gcsLeaf", x = "50%", y = "50%", width = "50%", height = "50%"}, middle))
      -- middle spans x 300..500, y 50..250, so the leaf starts halfway into it
      assert.are.same({x = 400, y = 150, width = 100, height = 100}, geometry("gcsLeaf"))
    end)

    it("resolves a percentage that takes no share of its container", function()
      local container = track(Geyser.Container:new({name = "gcsNoShareBox", x = 100, y = 50, width = 400, height = 200}))
      track(Geyser.Label:new({name = "gcsNoShare", x = "0%+7", y = "-100%+3", width = "-100%+40", height = "0%+20"}, container))
      -- -100% takes the whole container away again, the same as 0%
      assert.are.same({x = 107, y = 53, width = 40, height = 20}, geometry("gcsNoShare"))
    end)

    it("gives a size of 0%-0 as 0, not -0", function()
      local container = track(Geyser.Container:new({name = "gcsNegZeroBox", x = 0, y = 0, width = 400, height = 200}))
      local label = track(Geyser.Label:new({name = "gcsNegZero", x = 0, y = 0, width = "0%-0", height = "-100%-0"}, container))
      -- Adjustable.Container formats sizes as percentages, where -0 prints as "-0.00000%"
      assert.are.equal(math.huge, 1 / label:get_width())
      assert.are.equal(math.huge, 1 / label:get_height())
    end)

    -- a window laid out again with the constraints it already had keeps the
    -- getters they compiled to, so these pin each way the constraints or the
    -- getters can have changed in between. Each window is laid out a second
    -- time before the change, so that it has getters to keep.
    describe("when a window is laid out again", function()
      local box

      local function laidOut(cons)
        local made = track(Geyser.Label:new(cons, box))
        made:set_constraints()
        return made
      end

      before_each(function()
        box = track(Geyser.Container:new({name = "gcsAgainBox", x = 100, y = 50, width = 400, height = 200}))
      end)

      it("keeps the getters of a window whose constraints have not changed", function()
        local label = laidOut({name = "gcsAgainSame", x = "50%", y = 0, width = "50%", height = "20px"})
        local getters = {label.get_x, label.get_y, label.get_width, label.get_height}
        label:set_constraints()
        box:move(110, 60)
        assert.are.same(getters, {label.get_x, label.get_y, label.get_width, label.get_height})
        assert.are.same({x = 310, y = 60, width = 200, height = 20}, geometry("gcsAgainSame"))
      end)

      it("re-resolves a constraint assigned to the window directly", function()
        local label = laidOut({name = "gcsAgainField", x = "50%", y = 0, width = "50%", height = 20})
        assert.are.same({x = 300, y = 50, width = 200, height = 20}, geometry("gcsAgainField"))
        label.x = "25%"
        label.width = "-10px"
        label:set_constraints()
        assert.are.same({x = 200, y = 50, width = 290, height = 20}, geometry("gcsAgainField"))
      end)

      it("rewrites a number constraint as pixels every time", function()
        local label = laidOut({name = "gcsAgainNumber", x = 10, y = 0, width = 50, height = 20})
        label.x = 30
        label:set_constraints()
        assert.are.equal("30px", label.x)
        assert.are.same({x = 130, y = 50, width = 50, height = 20}, geometry("gcsAgainNumber"))
      end)

      it("calls a function constraint that replaced another", function()
        local label = laidOut({name = "gcsAgainFunction", x = function() return 25 end, y = 0, width = 50, height = 20})
        assert.are.equal(125, geometry("gcsAgainFunction").x)
        label.x = function() return 40 end
        label:set_constraints()
        assert.are.equal(140, geometry("gcsAgainFunction").x)
      end)

      it("puts back a getter that was replaced", function()
        local label = laidOut({name = "gcsAgainGetter", x = "50%", y = 0, width = "50%", height = 20})
        label.get_width = function() return 1 end
        label.get_x = nil
        label:set_constraints()
        assert.are.equal(200, label:get_width())
        assert.are.equal(300, label:get_x())
        assert.are.same({x = 300, y = 50, width = 200, height = 20}, geometry("gcsAgainGetter"))
      end)

      it("follows the font size of a character constraint", function()
        local label = laidOut({name = "gcsAgainChars", x = 0, y = 0, width = "10c", height = 20, fontSize = 8})
        label.fontSize = 16
        label:set_constraints()
        assert.are.equal(10 * calcFontSize(16), geometry("gcsAgainChars").width)
      end)

      it("follows its container when that is moved and resized", function()
        laidOut({name = "gcsAgainFollow", x = "50%", y = "50%", width = "50%", height = "50%"})
        box:move(0, 0)
        box:resize(200, 100)
        assert.are.same({x = 100, y = 50, width = 100, height = 50}, geometry("gcsAgainFollow"))
      end)

      it("leaves the numeric locale as it found it", function()
        local before = os.setlocale(nil, "numeric")
        finally(function() os.setlocale(before, "numeric") end)
        -- a locale other than the "C" Geyser parses in, where the platform has one
        local other = os.setlocale("C.UTF-8", "numeric") or os.setlocale("C.utf8", "numeric") or os.setlocale("POSIX", "numeric") or before
        local label = laidOut({name = "gcsAgainLocale", x = "12.5%", y = 0, width = "50%", height = 20})
        label:move("12.5%", 0)
        label:move("12.5%", 0)
        assert.are.equal(other, os.setlocale(nil, "numeric"))
        assert.are.equal(150, geometry("gcsAgainLocale").x)
      end)

      it("builds a getter again for a window that has lost it", function()
        local window = {}
        local cons = {x = "10px", y = "20px", width = "30px", height = "40px"}
        Geyser.calc_constraints(window, cons)
        window.get_x = nil
        collectgarbage("collect")
        collectgarbage("collect")
        Geyser.calc_constraints(window, cons)
        assert.is_function(window.get_x)
        assert.are.equal(10, window:get_x())
      end)

      it("does not keep a deleted window alive", function()
        local refs = setmetatable({}, {__mode = "v"})
        refs.child = Geyser.Container:new({name = "gcsAgainGone", x = "10%", y = function() return 5 end, width = "50%", height = "50%"}, box)
        refs.child:move("20%", nil)
        refs.child:delete()
        collectgarbage("collect")
        collectgarbage("collect")
        assert.is_nil(refs.child)
      end)
    end)

    -- set_constraints walks every descendant itself, and reposition() walks them
    -- again, so each window used to be placed once per ancestor it had. The three
    -- specs below pin the single pass and the two kinds of child that only the
    -- walk reaches, which a top-down reposition on its own would leave behind.
    -- the counter is installed through the function's own environment so that
    -- it holds whether or not that environment is the globals table the spec
    -- sees, and so that the real moveWindow can be put back exactly
    local function countPlacements(work)
      local geyser = getfenv(Geyser.Container.reposition)
      local placements = 0
      local realMoveWindow = geyser.moveWindow
      geyser.moveWindow = function(...)
        placements = placements + 1
        return realMoveWindow(...)
      end
      local ok, err = pcall(work)
      geyser.moveWindow = realMoveWindow
      assert.is_true(ok, tostring(err))
      -- a count of zero would make every comparison below trivially true
      assert.is_true(placements > 0, "nothing was placed, so the counter is not hooked up")
      return placements
    end

    -- every class that overrides reposition has to hand skipChildren on, or its
    -- subtree keeps being placed once per ancestor. Boxes inside an adjustable
    -- container is what a real layout is built from, so each class is covered
    -- rather than only the plain container the base implementation serves.
    for _, class in ipairs({"Container", "HBox", "VBox", "ScrollBox"}) do
      it(("places each window once for one set_constraints, for a %s"):format(class), function()
        local constructor = Geyser[class]
        local root = track(constructor:new({name = "gcsOnce" .. class, x = 0, y = 0, width = "60%", height = "60%"}))
        local parents = {root}
        for depth = 1, 3 do
          local nextParents = {}
          for index, parent in ipairs(parents) do
            for child = 1, 2 do
              nextParents[#nextParents + 1] = track(constructor:new({
                name = ("gcsOnce%s_%d_%d_%d"):format(class, depth, index, child),
                x = 0, y = 0, width = "100%", height = "100%"}, parent))
            end
          end
          parents = nextParents
        end

        -- reposition() reaches every window in the tree exactly once, so it is the
        -- count set_constraints has to match rather than a hardcoded total
        local onePass = countPlacements(function() root:reposition() end)
        local viaConstraints = countPlacements(function() root:set_constraints(root) end)
        assert.are.equal(onePass, viaConstraints)
      end)
    end

    it("places each window once for one set_constraints, for an adjustable container", function()
      local root = Adjustable.Container:new({name = "gcsOnceAdj", x = 20, y = 20,
        width = 300, height = 200, autoLoad = false, autoSave = false})
      finally(function()
        if Adjustable.Container.all[root.name] == root then
          root:deleteSaveFile()
          root:delete()
        end
      end)
      local box = track(Geyser.VBox:new({name = "gcsOnceAdjBox", x = 0, y = 0,
        width = "100%", height = "100%"}, root.Inside or root))
      track(Geyser.MiniConsole:new({name = "gcsOnceAdjConsole", autoWrap = true}, box))
      track(Geyser.Label:new({name = "gcsOnceAdjLabel"}, box))

      local onePass = countPlacements(function() root:reposition() end)
      local viaConstraints = countPlacements(function() root:set_constraints(root) end)
      assert.are.equal(onePass, viaConstraints)
    end)

    it("lays out a child of a container whose reposition does not recurse", function()
      -- the session's first mapper raises mapOpenEvent, which leaves the generic mapper
      -- waiting, with no time limit, to learn a later spec's GA/EOR prompt as the game's
      local grabLine = type(map) == "table" and upvalue(map.eventHandler, "grab_line")
      local _, awaitPromptIndex = upvalue(grabLine, "await_prompt")
      if awaitPromptIndex then
        local awaiting = select(2, debug.getupvalue(grabLine, awaitPromptIndex))
        finally(function() debug.setupvalue(grabLine, awaitPromptIndex, awaiting) end)
      end
      local root = track(Geyser.Container:new({name = "gcsMapRoot", x = 0, y = 0, width = "60%", height = "60%"}))
      -- Geyser.Mapper:reposition places the map widget and stops, so its children
      -- are laid out only because set_constraints visits them
      local mapper = track(Geyser.Mapper:new({name = "gcsMapper", x = 0, y = 0,
        width = "100%", height = "50%", embedded = false}, root))
      track(Geyser.Label:new({name = "gcsMapLabel", x = 0, y = 0, width = "50%", height = "50%"}, mapper))

      local before = geometry("gcsMapLabel")
      root:move(root:get_x() + 40, root:get_y() + 30)
      local after = geometry("gcsMapLabel")
      assert.are.equal(before.x + 40, after.x)
      assert.are.equal(before.y + 30, after.y)
    end)

    it("lays out the children of a container that nests its labels", function()
      local root = track(Geyser.Container:new({name = "gcsNestRoot", x = 0, y = 0, width = "60%", height = "60%"}))
      local nester = track(Geyser.Container:new({name = "gcsNester", x = 0, y = 0, width = "100%", height = "100%"}, root))
      -- reposition() skips a child that nests its labels, so again only the
      -- set_constraints walk reaches what is under it
      nester.nestLabels = true
      track(Geyser.Label:new({name = "gcsNestLabel", x = 0, y = 0, width = "50%", height = "50%"}, nester))

      local before = geometry("gcsNestLabel")
      root:move(root:get_x() + 40, root:get_y() + 30)
      local after = geometry("gcsNestLabel")
      assert.are.equal(before.x + 40, after.x)
      assert.are.equal(before.y + 30, after.y)
    end)
  end)

  describe("Geyser.Container:move/resize", function()
    local container

    before_each(function()
      container = track(Geyser.Container:new({name = "gcsMover", x = 100, y = 50, width = 400, height = 200}))
      track(Geyser.Label:new({name = "gcsMoverChild", x = "50%", y = "50%", width = "50%", height = "50%"}, container))
    end)

    it("drags the children of the container along", function()
      container:move(200, 60)
      assert.are.same({x = 400, y = 160, width = 200, height = 100}, geometry("gcsMoverChild"))
    end)

    it("re-resolves the size of percentage children", function()
      container:resize(200, 100)
      assert.are.same({x = 200, y = 100, width = 100, height = 50}, geometry("gcsMoverChild"))
    end)

    it("keeps the constraint that was passed as nil", function()
      container:move(nil, 150)
      -- numeric constraints are normalised to a pixel string as they are applied
      assert.are.equal("100px", container.x)
      assert.are.equal("150px", container.y)
      container:resize(nil, 100)
      assert.are.equal("400px", container.width)
      assert.are.equal("100px", container.height)
      assert.are.same({x = 300, y = 200, width = 200, height = 50}, geometry("gcsMoverChild"))
    end)

    it("moves a label to the pixels it was given", function()
      local label = track(Geyser.Label:new({name = "gcsMoveLabel", x = 0, y = 0, width = 40, height = 20}))
      label:move(70, 80)
      label:resize(90, 30)
      assert.are.same({x = 70, y = 80, width = 90, height = 30}, geometry("gcsMoveLabel"))
    end)
  end)

  describe("Geyser.Container:hide/show/hide_impl/show_impl", function()
    local container

    before_each(function()
      container = track(Geyser.Container:new({name = "gcsVisible", x = 0, y = 0, width = 100, height = 100}))
      track(Geyser.Label:new({name = "gcsVisibleChild"}, container))
    end)

    it("hides and shows the widgets of its children", function()
      assert.is_true(windowVisible("gcsVisibleChild"))
      container:hide()
      assert.is_false(windowVisible("gcsVisibleChild"))
      container:show()
      assert.is_true(windowVisible("gcsVisibleChild"))
    end)

    it("marks children hidden by their container as auto_hidden", function()
      local child = container.windowList.gcsVisibleChild
      container:hide()
      assert.is_true(container.hidden)
      assert.is_false(child.hidden)
      assert.is_true(child.auto_hidden)
      container:show()
      assert.is_false(child.auto_hidden)
    end)

    it("refuses to show a child while its container is hidden", function()
      local child = container.windowList.gcsVisibleChild
      container:hide()
      assert.is_false(child:show())
      assert.is_false(windowVisible("gcsVisibleChild"))
      -- the request is remembered, so the child reappears with its container
      assert.is_false(child.hidden)
      container:show()
      assert.is_true(windowVisible("gcsVisibleChild"))
    end)

    it("hides and shows a label directly", function()
      local label = track(Geyser.Label:new({name = "gcsSelfHide", x = 0, y = 0, width = 30, height = 30}))
      label:hide()
      assert.is_true(label.hidden)
      assert.is_false(windowVisible("gcsSelfHide"))
      label:show()
      assert.is_false(label.hidden)
      assert.is_true(windowVisible("gcsSelfHide"))
    end)
  end)

  describe("Geyser.Container:raise/lower/raiseAll/lowerAll", function()
    -- Mudlet exposes no z-order readback, so these assert the ordering Geyser
    -- keeps in container.windows - the order it replays z-order changes from.
    local container

    before_each(function()
      container = track(Geyser.Container:new({name = "gcsStack", x = 0, y = 0, width = 100, height = 100}))
      track(Geyser.Label:new({name = "gcsStack1"}, container))
      track(Geyser.Label:new({name = "gcsStack2"}, container))
    end)

    it("moves a raised window to the end of its container's ordering", function()
      assert.are.same({"gcsStack1", "gcsStack2"}, container.windows)
      container.windowList.gcsStack1:raise()
      assert.are.same({"gcsStack2", "gcsStack1"}, container.windows)
    end)

    it("leaves the ordering alone when the topmost window is raised", function()
      container.windowList.gcsStack2:raise()
      assert.are.same({"gcsStack1", "gcsStack2"}, container.windows)
    end)

    it("moves a lowered window to the front of the ordering", function()
      container.windowList.gcsStack2:lower()
      assert.are.same({"gcsStack2", "gcsStack1"}, container.windows)
    end)

    it("leaves the ordering alone when the bottom window is lowered", function()
      container.windowList.gcsStack1:lower()
      assert.are.same({"gcsStack1", "gcsStack2"}, container.windows)
    end)

    -- raiseAll and lowerAll leave container.windows untouched by design (they
    -- raise children with changeWindowIndex false), and Mudlet has no z-order
    -- readback, so the only observable is which windows they hand to
    -- raiseWindow/lowerWindow and in what order. busted's spy calls the real
    -- function through, so this still exercises Mudlet itself.
    it("raises itself and then every child, top down", function()
      local raised = spy.on(_G, "raiseWindow")
      finally(function() _G.raiseWindow:revert() end)
      container:raiseAll()
      assert.spy(raised).was.called(3)
      local order = {}
      for index, call in ipairs(raised.calls) do
        order[index] = call.vals[1]
      end
      assert.are.same({"gcsStack", "gcsStack1", "gcsStack2"}, order)
      assert.are.same({"gcsStack1", "gcsStack2"}, container.windows)
    end)

    it("lowers the deepest child first and itself last", function()
      local lowered = spy.on(_G, "lowerWindow")
      finally(function() _G.lowerWindow:revert() end)
      container:lowerAll()
      assert.spy(lowered).was.called(3)
      local order = {}
      for index, call in ipairs(lowered.calls) do
        order[index] = call.vals[1]
      end
      -- reverse order, so the children keep their stacking relative to each other
      assert.are.same({"gcsStack2", "gcsStack1", "gcsStack"}, order)
      assert.are.same({"gcsStack1", "gcsStack2"}, container.windows)
      -- lowerAll walks the tree through a scratch table it must clean up again
      assert.is_nil(Geyser.Container.windowTable)
    end)
  end)

  describe("Geyser.Container:delete", function()
    -- the objects here are tracked as well as deleted by hand, so a failing
    -- assertion before the delete cannot strand a widget
    it("deletes the widgets of its children", function()
      local container = track(Geyser.Container:new({name = "gcsDelete", x = 0, y = 0, width = 100, height = 100}))
      track(Geyser.Label:new({name = "gcsDeleteChild"}, container))
      assert.is_not_nil(getWindowGeometry("gcsDeleteChild"))
      container:delete()
      assert.is_nil(getWindowGeometry("gcsDeleteChild"))
      assert.are.same({}, container.windowList)
      assert.are.same({}, container.windows)
    end)

    it("unregisters a top level container from the root Geyser lists", function()
      local container = track(Geyser.Container:new({name = "gcsDeleteRoot", x = 0, y = 0, width = 10, height = 10}))
      container:delete()
      assert.is_nil(Geyser.windowList.gcsDeleteRoot)
      assert.is_nil(table.index_of(Geyser.windows, "gcsDeleteRoot"))
    end)

    -- the deferral is per container rather than per cascade, so a box nested
    -- inside the container being deleted has to go quiet on its own account
    it("holds the layout of a box it is deleting back", function()
      local container = track(Geyser.Container:new({name = "gcsDeleteCost", x = 0, y = 0, width = 400, height = 100}))
      local box = track(Geyser.HBox:new({name = "gcsDeleteCostBox", width = 400, height = 100}, container))
      for i = 1, 5 do
        track(Geyser.Label:new({name = "gcsDeleteCostChild" .. i}, box))
      end
      local organizes = 0
      local organize = box.organize
      box.organize = function(...)
        organizes = organizes + 1
        return organize(...)
      end
      container:delete()
      assert.are.equal(0, organizes)
      assert.is_nil(getWindowGeometry("gcsDeleteCostChild1"))
    end)

    it("unregisters a child from its parent", function()
      local container = track(Geyser.Container:new({name = "gcsDeleteParent", x = 0, y = 0, width = 100, height = 100}))
      local child = track(Geyser.Label:new({name = "gcsDeleteMe"}, container))
      child:delete()
      assert.is_nil(container.windowList.gcsDeleteMe)
      assert.are.same({}, container.windows)
      assert.is_nil(getWindowGeometry("gcsDeleteMe"))
    end)
  end)

  describe("Geyser.Container:setFontSize", function()
    it("rejects a font size that is not a number", function()
      local container = track(Geyser.Container:new({name = "gcsFont", x = 0, y = 0, width = 100, height = 100}))
      local ok, message = pcall(function() container:setFontSize("nope") end)
      assert.is_false(ok)
      assert.is_truthy(tostring(message):find("fontSize must be a number", 1, true))
      assert.are.equal(8, container.fontSize)
    end)

    -- the container's own size is what changes here; a child that carries its
    -- own character constraint keeps its own fontSize and does not follow
    it("re-resolves its own character sized constraints, moving its children with it", function()
      local container = track(Geyser.Container:new({name = "gcsFontBox", x = 0, y = 0, width = "20c", height = "4c", fontSize = 8}))
      track(Geyser.Label:new({name = "gcsFontChild", x = 0, y = 0, width = "100%", height = "100%"}, container))
      local smallWidth, smallHeight = calcFontSize(8)
      assert.are.same({x = 0, y = 0, width = 20 * smallWidth, height = 4 * smallHeight}, geometry("gcsFontChild"))
      container:setFontSize(16)
      local bigWidth, bigHeight = calcFontSize(16)
      assert.are.equal(16, container.fontSize)
      assert.are.same({x = 0, y = 0, width = 20 * bigWidth, height = 4 * bigHeight}, geometry("gcsFontChild"))
    end)
  end)

  describe("Geyser.Container:calculate_dynamic_window_size", function()
    it("returns the full size when the container holds at most one window", function()
      local container = track(Geyser.Container:new({name = "gcsDyn1", x = 0, y = 0, width = 300, height = 200}))
      assert.are.same({width = 300, height = 200}, container:calculate_dynamic_window_size())
      track(Geyser.Label:new({name = "gcsDyn1Child"}, container))
      assert.are.same({width = 300, height = 200}, container:calculate_dynamic_window_size())
    end)

    it("splits the space between dynamic windows", function()
      local container = track(Geyser.Container:new({name = "gcsDyn2", x = 0, y = 0, width = 300, height = 200}))
      track(Geyser.Label:new({name = "gcsDyn2A"}, container))
      track(Geyser.Label:new({name = "gcsDyn2B"}, container))
      assert.are.same({width = 150, height = 100}, container:calculate_dynamic_window_size())
    end)

    it("leaves fixed windows out of the split", function()
      local container = track(Geyser.Container:new({name = "gcsDyn3", x = 0, y = 0, width = 300, height = 200}))
      track(Geyser.Label:new({
        name = "gcsDyn3Fixed",
        width = 100,
        height = 50,
        h_policy = Geyser.Fixed,
        v_policy = Geyser.Fixed,
      }, container))
      track(Geyser.Label:new({name = "gcsDyn3Dynamic"}, container))
      assert.are.same({width = 200, height = 150}, container:calculate_dynamic_window_size())
    end)

    it("reports no share at all when every window is fixed", function()
      local container = track(Geyser.Container:new({name = "gcsDyn5", x = 0, y = 0, width = 200, height = 100}))
      for index = 1, 2 do
        track(Geyser.Label:new({
          name = "gcsDyn5Fixed" .. index,
          width = 100,
          height = 50,
          h_policy = Geyser.Fixed,
          v_policy = Geyser.Fixed,
        }, container))
      end
      assert.are.same({width = 0, height = 0}, container:calculate_dynamic_window_size())
    end)

    it("accounts for a stretch factor", function()
      local container = track(Geyser.Container:new({name = "gcsDyn4", x = 0, y = 0, width = 400, height = 400}))
      track(Geyser.Label:new({name = "gcsDyn4A", v_stretch_factor = 3}, container))
      track(Geyser.Label:new({name = "gcsDyn4B"}, container))
      -- the stretch factor counts as three shares against one, so a share is a quarter
      assert.are.equal(100, container:calculate_dynamic_window_size().height)
    end)

    it("divides by the stretch factor of a lone window", function()
      local container = track(Geyser.Container:new({name = "gcsDyn6", x = 0, y = 0, width = 400, height = 300}))
      track(Geyser.Label:new({name = "gcsDyn6A", h_stretch_factor = 2, v_stretch_factor = 3}, container))
      assert.are.same({width = 200, height = 100}, container:calculate_dynamic_window_size())
    end)
  end)

  describe("Geyser.Container:flash", function()
    it("puts a flash label over the container's geometry", function()
      local container = track(Geyser.Container:new({name = "gcsFlash", x = 20, y = 30, width = 80, height = 40}))
      -- the flash label belongs to no Geyser container, so remove it by hand
      finally(function() deleteLabel("gcsFlash_dimensions_flash") end)
      container:flash(0.1)
      assert.are.same({x = 20, y = 30, width = 80, height = 40}, geometry("gcsFlash_dimensions_flash"))
      assert.is_true(windowVisible("gcsFlash_dimensions_flash"))
    end)

    it("puts a flash label over the pixels a fractional geometry rounds to", function()
      local label = track(Geyser.Label:new({name = "gcsFlashFraction", x = "33.4px", y = "10.4px", width = "33.4px", height = "20.6px"}))
      finally(function() deleteLabel("gcsFlashFraction_dimensions_flash") end)
      label:flash(0.1)
      assert.are.same({x = 33, y = 10, width = 34, height = 21}, geometry("gcsFlashFraction"))
      assert.are.same(geometry("gcsFlashFraction"), geometry("gcsFlashFraction_dimensions_flash"))
    end)

    it("creates nothing for a hidden container when told not to flash hidden ones", function()
      local container = track(Geyser.Container:new({name = "gcsNoFlash", x = 20, y = 30, width = 80, height = 40}))
      finally(function() deleteLabel("gcsNoFlash_dimensions_flash") end)
      container:hide()
      container:flash(0.1, false)
      assert.is_nil(getWindowGeometry("gcsNoFlash_dimensions_flash"))
    end)

    it("creates nothing for a container hidden with its parent when told not to flash hidden ones", function()
      local parent = track(Geyser.Container:new({name = "gcsNoFlashParent", x = 0, y = 0, width = 200, height = 200}))
      local container = track(Geyser.Container:new({name = "gcsNoFlashChild", x = 20, y = 30, width = 80, height = 40}, parent))
      finally(function() deleteLabel("gcsNoFlashChild_dimensions_flash") end)
      parent:hide()
      container:flash(0.1, false)
      assert.is_nil(getWindowGeometry("gcsNoFlashChild_dimensions_flash"))
    end)

    it("creates nothing for a container created hidden when told not to flash hidden ones", function()
      local container = track(Geyser.Container:new({name = "gcsNoFlashCtor", x = 20, y = 30, width = 80, height = 40, hidden = true}))
      finally(function() deleteLabel("gcsNoFlashCtor_dimensions_flash") end)
      container:flash(0.1, false)
      assert.is_nil(getWindowGeometry("gcsNoFlashCtor_dimensions_flash"))
    end)

    it("flashes a container whose parent was hidden and shown again when told not to flash hidden ones", function()
      local parent = track(Geyser.Container:new({name = "gcsFlashReshownParent", x = 0, y = 0, width = 200, height = 200}))
      local container = track(Geyser.Container:new({name = "gcsFlashReshown", x = 20, y = 30, width = 80, height = 40}, parent))
      finally(function() deleteLabel("gcsFlashReshown_dimensions_flash") end)
      parent:hide()
      parent:show()
      container:flash(0.1, false)
      assert.is_true(windowVisible("gcsFlashReshown_dimensions_flash"))
    end)

    it("still flashes a visible container when told not to flash hidden ones", function()
      local container = track(Geyser.Container:new({name = "gcsFlashVisible", x = 20, y = 30, width = 80, height = 40}))
      finally(function() deleteLabel("gcsFlashVisible_dimensions_flash") end)
      container:flash(0.1, false)
      assert.is_true(windowVisible("gcsFlashVisible_dimensions_flash"))
    end)

    it("flashes a hidden container by default, to show where it is", function()
      local container = track(Geyser.Container:new({name = "gcsFlashHidden", x = 20, y = 30, width = 80, height = 40}))
      finally(function() deleteLabel("gcsFlashHidden_dimensions_flash") end)
      container:hide()
      container:flash(0.1)
      assert.is_true(windowVisible("gcsFlashHidden_dimensions_flash"))
    end)
  end)

  describe("Geyser:base_add/add/add2", function()
    it("tracks an added window once, even when it is added twice", function()
      local container = track(Geyser.Container:new({name = "gcsAdd", x = 0, y = 0, width = 100, height = 100}))
      local label = track(Geyser.Label:new({name = "gcsAdded"}, container))
      container:add(label)
      assert.are.same({"gcsAdded"}, container.windows)
      assert.are.equal(label, container.windowList.gcsAdded)
    end)

    it("takes a window away from its previous container", function()
      local first = track(Geyser.Container:new({name = "gcsAddFrom", x = 0, y = 0, width = 100, height = 100}))
      local second = track(Geyser.Container:new({name = "gcsAddTo", x = 200, y = 0, width = 100, height = 100}))
      local label = track(Geyser.Label:new({name = "gcsAddMoved", x = 0, y = 0, width = "100%", height = "100%"}, first))
      second:add(label)
      assert.is_nil(first.windowList.gcsAddMoved)
      assert.are.same({}, first.windows)
      assert.are.equal(label, second.windowList.gcsAddMoved)
      assert.are.equal(200, geometry("gcsAddMoved").x)
    end)

    it("keeps a new child of a hidden container hidden", function()
      local container = track(Geyser.Container:new({name = "gcsAddHiddenBox", x = 0, y = 0, width = 100, height = 100}))
      container:hide()
      local label = track(Geyser.Label:new({name = "gcsAddHiddenChild"}, container))
      assert.is_true(label.auto_hidden)
      assert.is_false(windowVisible("gcsAddHiddenChild"))
      container:show()
      assert.is_false(label.auto_hidden)
      assert.is_true(windowVisible("gcsAddHiddenChild"))
    end)

    it("keeps a new child of a hidden add2 container hidden", function()
      local container = track(Geyser.Container:new2({name = "gcsAdd2Box", x = 0, y = 0, width = 100, height = 100}))
      container:hide()
      local label = track(Geyser.Label:new2({name = "gcsAdd2Child"}, container))
      assert.is_true(label.auto_hidden)
      assert.is_false(windowVisible("gcsAdd2Child"))
      container:show()
      assert.is_true(windowVisible("gcsAdd2Child"))
    end)
  end)

  describe("Geyser:remove", function()
    it("drops the window from both of the container's lists", function()
      local container = track(Geyser.Container:new({name = "gcsRemove", x = 0, y = 0, width = 100, height = 100}))
      local label = track(Geyser.Label:new({name = "gcsRemoved"}, container))
      -- a removed window is no longer anyone's child, so nothing else will
      -- clean its widget up
      finally(function() deleteLabel("gcsRemoved") end)
      container:remove(label)
      assert.is_nil(container.windowList.gcsRemoved)
      assert.are.same({}, container.windows)
      -- removing only unhooks the bookkeeping, the widget stays alive
      assert.is_not_nil(getWindowGeometry("gcsRemoved"))
    end)
  end)

  describe("Geyser:changeContainer", function()
    local from, to

    before_each(function()
      from = track(Geyser.Container:new({name = "gcsFrom", x = 0, y = 0, width = 200, height = 200}))
      to = track(Geyser.Container:new({name = "gcsTo", x = 300, y = 100, width = 200, height = 200}))
    end)

    it("re-resolves the window's constraints against its new container", function()
      local label = track(Geyser.Label:new({name = "gcsChanging", x = "50%", y = "50%", width = "50%", height = "50%"}, from))
      assert.are.same({x = 100, y = 100, width = 100, height = 100}, geometry("gcsChanging"))
      label:changeContainer(to)
      assert.are.equal(to, label.container)
      assert.is_nil(from.windowList.gcsChanging)
      assert.are.same({x = 400, y = 200, width = 100, height = 100}, geometry("gcsChanging"))
    end)

    it("returns nil and a message when the window is already in that container", function()
      local label = track(Geyser.Label:new({name = "gcsSameContainer"}, from))
      local result, message = label:changeContainer(from)
      assert.is_nil(result)
      assert.is_truthy(message:find("already in this container", 1, true))
    end)

    it("returns nil and a message for something that is not a container", function()
      local label = track(Geyser.Label:new({name = "gcsBadContainer"}, from))
      local result, message = label:changeContainer("notacontainer")
      assert.is_nil(result)
      assert.are.equal("didn't get a valid container", message)
      assert.are.equal(from, label.container)
      local nilResult, nilMessage = label:changeContainer(nil)
      assert.is_nil(nilResult)
      assert.are.equal("didn't get a valid container", nilMessage)
    end)

    it("refuses to put a container inside itself", function()
      local result, message = from:changeContainer(from)
      assert.is_nil(result)
      assert.are.equal("didn't get a valid container", message)
    end)

    it("refuses to put a container inside one of its own descendants", function()
      local child = track(Geyser.Container:new({name = "gcsChild"}, from))
      local grandchild = track(Geyser.Container:new({name = "gcsGrandchild"}, child))
      for _, destination in ipairs({child, grandchild}) do
        local result, message = from:changeContainer(destination)
        assert.is_nil(result)
        assert.are.equal("can't move gcsFrom into one of its own children", message)
        assert.are.equal(Geyser, from.container)
      end
    end)

    it("moves a window back to the root window when passed \"main\"", function()
      local label = track(Geyser.Label:new({name = "gcsBackToMain", x = "50%", y = 0, width = 10, height = 10}, from))
      label:changeContainer("main")
      assert.are.equal(Geyser, label.container)
      assert.are.equal(math.floor(0.5 * getMainWindowSize() + 0.5), geometry("gcsBackToMain").x)
    end)
  end)

  describe("Geyser:begin_update/end_update/reposition", function()
    it("toggles the deferred update flag", function()
      -- leaving the flag set would stop every later spec repositioning
      finally(function() Geyser.defer_updates = false end)
      Geyser:begin_update()
      assert.is_true(Geyser.defer_updates)
      Geyser:end_update()
      assert.is_false(Geyser.defer_updates)
    end)

    it("holds back the layout of a box while its updates are deferred", function()
      local box = track(Geyser.VBox:new({name = "gcsDeferred", x = 0, y = 0, width = 200, height = 200}))
      box:begin_update()
      finally(function() box.defer_updates = false end)
      track(Geyser.Label:new({name = "gcsDeferredA"}, box))
      track(Geyser.Label:new({name = "gcsDeferredB"}, box))
      -- the children keep their own constraints instead of being stacked
      assert.are.same({x = 10, y = 10, width = 300, height = 200}, geometry("gcsDeferredA"))
      assert.are.same({x = 10, y = 10, width = 300, height = 200}, geometry("gcsDeferredB"))
      -- end_update applies the layout that was held back, without the caller
      -- having to organize the box itself
      box:end_update()
      assert.is_false(box.defer_updates)
      assert.are.same({x = 0, y = 0, width = 200, height = 100}, geometry("gcsDeferredA"))
      assert.are.same({x = 0, y = 100, width = 200, height = 100}, geometry("gcsDeferredB"))
    end)

    it("holds back the layout of an hbox while its updates are deferred", function()
      local box = track(Geyser.HBox:new({name = "gcsDeferredH", x = 0, y = 0, width = 200, height = 200}))
      box:begin_update()
      finally(function() box.defer_updates = false end)
      track(Geyser.Label:new({name = "gcsDeferredHA"}, box))
      track(Geyser.Label:new({name = "gcsDeferredHB"}, box))
      assert.are.same({x = 10, y = 10, width = 300, height = 200}, geometry("gcsDeferredHA"))
      box:end_update()
      assert.are.same({x = 0, y = 0, width = 100, height = 200}, geometry("gcsDeferredHA"))
      assert.are.same({x = 100, y = 0, width = 100, height = 200}, geometry("gcsDeferredHB"))
    end)

    it("holds back the layout of a new2 box, which fills through add2", function()
      local box = track(Geyser.VBox:new2({name = "gcsDeferred2", x = 0, y = 0, width = 200, height = 200}))
      box:begin_update()
      finally(function() box.defer_updates = false end)
      track(Geyser.Label:new2({name = "gcsDeferred2A"}, box))
      track(Geyser.Label:new2({name = "gcsDeferred2B"}, box))
      assert.are.same({x = 10, y = 10, width = 300, height = 200}, geometry("gcsDeferred2A"))
      box:end_update()
      assert.are.same({x = 0, y = 0, width = 200, height = 100}, geometry("gcsDeferred2A"))
      assert.are.same({x = 0, y = 100, width = 200, height = 100}, geometry("gcsDeferred2B"))
    end)

    it("keeps holding the layout back when the box itself is moved", function()
      -- move() repositions, and reposition is what flushes the deferred layout,
      -- so it must not undo the deferral it was asked for
      local box = track(Geyser.VBox:new({name = "gcsDeferredMove", x = 0, y = 0, width = 200, height = 200}))
      box:begin_update()
      finally(function() box.defer_updates = false end)
      track(Geyser.Label:new({name = "gcsDeferredMoveA"}, box))
      track(Geyser.Label:new({name = "gcsDeferredMoveB"}, box))
      box:move(0, 0)
      assert.are.same({x = 10, y = 10, width = 300, height = 200}, geometry("gcsDeferredMoveA"))
      box:end_update()
      assert.are.same({x = 0, y = 0, width = 200, height = 100}, geometry("gcsDeferredMoveA"))
    end)

    it("lays a box out that was filled during a deferral of the root window", function()
      -- leaving the flag set would stop every later spec repositioning
      finally(function() Geyser.defer_updates = false end)
      local box = track(Geyser.VBox:new({name = "gcsRootDeferred", x = 0, y = 0, width = 200, height = 200}))
      Geyser:begin_update()
      track(Geyser.Label:new({name = "gcsRootDeferredA"}, box))
      track(Geyser.Label:new({name = "gcsRootDeferredB"}, box))
      Geyser:end_update()
      assert.are.same({x = 0, y = 0, width = 200, height = 100}, geometry("gcsRootDeferredA"))
      assert.are.same({x = 0, y = 100, width = 200, height = 100}, geometry("gcsRootDeferredB"))
    end)

    -- delete() defers the box it is emptying, and that borrowed deferral must
    -- not end a deferral the caller asked for: the box has to stay held back
    -- until end_update, and then still catch up on the layout it skipped
    it("leaves a root deferral running when a box loses a child to delete", function()
      -- leaving the flag set would stop every later spec repositioning
      finally(function() Geyser.defer_updates = false end)
      local box = track(Geyser.HBox:new({name = "gcsRootDelete", x = 0, y = 0, width = 400, height = 100}))
      track(Geyser.Label:new({name = "gcsRootDeleteKeep"}, box))
      local doomed = track(Geyser.Container:new({name = "gcsRootDeleteGone"}, box))
      Geyser:begin_update()
      doomed:delete()
      assert.is_true(Geyser.defer_updates)
      assert.are.equal(200, geometry("gcsRootDeleteKeep").width)
      Geyser:end_update()
      assert.are.equal(400, geometry("gcsRootDeleteKeep").width)
    end)

    it("repositions every window when Geyser:reposition is called directly", function()
      -- Geyser:reposition hands GeyserReposition no event, which is how
      -- end_update flushes what was deferred, so it applies to everything
      -- a leaked deferral would make this a no-op for a reason of its own
      assert.is_false(Geyser.defer_updates)
      track(Geyser.Label:new({name = "gcsRepositionDirect", x = 10, y = 10, width = 100, height = 50}))
      moveWindow("gcsRepositionDirect", 300, 300)
      Geyser:reposition()
      assert.are.same({x = 10, y = 10, width = 100, height = 50}, geometry("gcsRepositionDirect"))
    end)

    it("lays a box out as its children arrive when updates are not deferred", function()
      local box = track(Geyser.VBox:new({name = "gcsUndeferred", x = 0, y = 0, width = 200, height = 200}))
      track(Geyser.Label:new({name = "gcsUndeferredA"}, box))
      track(Geyser.Label:new({name = "gcsUndeferredB"}, box))
      assert.are.same({x = 0, y = 0, width = 200, height = 100}, geometry("gcsUndeferredA"))
      assert.are.same({x = 0, y = 100, width = 200, height = 100}, geometry("gcsUndeferredB"))
    end)
  end)

  describe("GeyserReposition", function()
    -- GeyserReposition works on every top level Geyser object, including any
    -- another spec file left behind; that is harmless, as it only restores
    -- each object to the geometry its own constraints ask for.
    it("restores geometry that was changed behind Geyser's back", function()
      local mainWidth, mainHeight = getMainWindowSize()
      track(Geyser.Label:new({name = "gcsReposition", x = 10, y = 10, width = 100, height = 50}))
      moveWindow("gcsReposition", 400, 400)
      resizeWindow("gcsReposition", 20, 20)
      assert.are.same({x = 400, y = 400, width = 20, height = 20}, geometry("gcsReposition"))
      GeyserReposition("sysWindowResizeEvent", mainWidth, mainHeight)
      assert.are.same({x = 10, y = 10, width = 100, height = 50}, geometry("gcsReposition"))
    end)

    -- the main window's size is pinned by hand here, so that the layout comes
    -- out the same on every machine; boxes holding a fixed size child are laid
    -- out by organize() on every resize, nested ones several times over
    it("lays nested boxes with fixed and stretching children out for the new size", function()
      local realWidth, realHeight = Geyser.get_width, Geyser.get_height
      local function mainWindow(width, height)
        Geyser.get_width = function() return width end
        Geyser.get_height = function() return height end
      end
      finally(function()
        Geyser.get_width, Geyser.get_height = realWidth, realHeight
        GeyserReposition("sysWindowResizeEvent")
      end)
      mainWindow(1000, 800)
      local outer = track(Geyser.Container:new({name = "gcsNested", x = "10%", y = "10%", width = "50%", height = "50%"}))
      local column = Geyser.VBox:new({name = "gcsNestedColumn", x = 0, y = 0, width = "100%", height = "100%"}, outer)
      Geyser.Label:new({name = "gcsNestedHeader", height = 40, v_policy = Geyser.Fixed}, column)
      local row = Geyser.HBox:new({name = "gcsNestedRow"}, column)
      Geyser.Label:new({name = "gcsNestedFooter", height = 60, v_policy = Geyser.Fixed}, column)
      Geyser.Label:new({name = "gcsNestedTag", width = 100, h_policy = Geyser.Fixed}, row)
      local inner = Geyser.VBox:new({name = "gcsNestedInner"}, row)
      Geyser.Label:new({name = "gcsNestedWide", h_stretch_factor = 2}, row)
      Geyser.Label:new({name = "gcsNestedTop", height = 50, v_policy = Geyser.Fixed}, inner)
      Geyser.Label:new({name = "gcsNestedRest"}, inner)

      local function layout()
        local result = {}
        for _, name in ipairs({"Header", "Footer", "Tag", "Wide", "Top", "Rest"}) do
          result[name] = geometry("gcsNested" .. name)
        end
        return result
      end
      local big = {
        Header = {x = 100, y = 80, width = 500, height = 40},
        Footer = {x = 100, y = 420, width = 500, height = 60},
        Tag = {x = 100, y = 120, width = 100, height = 300},
        -- the inner column and Wide split 400px a third to two thirds, so each
        -- edge is rounded and between them they still fill the row
        Wide = {x = 333, y = 120, width = 267, height = 300},
        Top = {x = 200, y = 120, width = 133, height = 50},
        -- the share is handed on as a percentage string and comes back a hair
        -- under 250, which rounds back to it
        Rest = {x = 200, y = 170, width = 133, height = 250},
      }
      local small = {
        Header = {x = 80, y = 60, width = 400, height = 40},
        Footer = {x = 80, y = 300, width = 400, height = 60},
        -- the row starts 40/300ths of the way down, which comes back a hair
        -- under 100 the same way
        Tag = {x = 80, y = 100, width = 100, height = 200},
        Wide = {x = 280, y = 100, width = 200, height = 200},
        Top = {x = 180, y = 100, width = 100, height = 50},
        Rest = {x = 180, y = 150, width = 100, height = 150},
      }
      assert.are.same(big, layout())
      mainWindow(800, 600)
      GeyserReposition("sysWindowResizeEvent")
      assert.are.same(small, layout())
      local constraints = {}
      for _, window in ipairs({column, row, inner}) do
        for _, name in ipairs(window.windows) do
          local child = window.windowList[name]
          constraints[name] = {child.x, child.y, child.width, child.height}
        end
      end
      mainWindow(1000, 800)
      GeyserReposition("sysWindowResizeEvent")
      assert.are.same(big, layout())
      mainWindow(800, 600)
      GeyserReposition("sysWindowResizeEvent")
      assert.are.same(small, layout())
      for _, window in ipairs({column, row, inner}) do
        for _, name in ipairs(window.windows) do
          local child = window.windowList[name]
          assert.are.same(constraints[name], {child.x, child.y, child.width, child.height})
        end
      end
    end)

    it("ignores events that are not window resizes", function()
      track(Geyser.Label:new({name = "gcsNoReposition", x = 10, y = 10, width = 100, height = 50}))
      moveWindow("gcsNoReposition", 300, 300)
      GeyserReposition("sysSomeOtherEvent", 100, 100)
      assert.are.equal(300, geometry("gcsNoReposition").x)
    end)
  end)

  describe("Geyser.nameGen", function()
    it("hands out a new name every time", function()
      local first = Geyser.nameGen()
      local second = Geyser.nameGen()
      assert.are_not.equal(first, second)
      assert.is_truthy(first:find("^anon_window_%d+$"))
    end)

    it("uses the type it is given in the name", function()
      assert.is_truthy(Geyser.nameGen("gauge"):find("^anon_gauge_%d+$"))
    end)
  end)

  -- Each warning is latched to the line that made the element, so every
  -- element here is made on a line of its own
  describe("an element created without a name", function()
    local warnings, realDebugc

    before_each(function()
      warnings = {}
      -- forgotten, so the suite can run again in the same session
      local warnedLocations = upvalue(Geyser.anonymousName, "warnedLocations")
      for location in pairs(warnedLocations) do
        warnedLocations[location] = nil
      end
      realDebugc = _G.debugc
      _G.debugc = function(message)
        if tostring(message):find("without a name", 1, true) then
          warnings[#warnings + 1] = message
        end
      end
    end)

    after_each(function()
      _G.debugc = realDebugc
    end)

    it("warns in the debug console, naming the element and its kind", function()
      local label = track(Geyser.Label:new({x = 0, y = 0, width = 10, height = 10}))
      assert.are.equal(1, #warnings)
      assert.is_truthy(warnings[1]:find(label.name, 1, true))
      assert.is_truthy(warnings[1]:find("'label'", 1, true))
      -- the code that made it, not the Geyser constructors in between
      assert.is_truthy(warnings[1]:find("GeyserContainer_spec.lua:%d+"))
    end)

    it("warns once for a line of code that makes many", function()
      for _ = 1, 3 do
        track(Geyser.Label:new({x = 0, y = 0, width = 10, height = 10}))
      end
      assert.are.equal(1, #warnings)
    end)

    it("tells apart scripts whose names differ only past where Lua cuts them short", function()
      local shared = "Script: " .. string.rep("a long script name both share ", 3)
      for _, suffix in ipairs({"one", "two"}) do
        local chunk = assert(loadstring("local label = Geyser.Label:new({x = 0, y = 0, width = 10, height = 10}) return label", shared .. suffix))
        track(chunk())
      end
      assert.are.equal(2, #warnings)
    end)

    it("warns once for each kind of element, whatever its constructor chain", function()
      track(Geyser.Container:new({x = 0, y = 0, width = 10, height = 10}))
      track(Geyser.Gauge:new({x = 0, y = 0, width = 10, height = 10}))
      track(Geyser.Button:new({x = 0, y = 0, width = 10, height = 10}))
      track(Geyser.UserWindow:new({x = 10, y = 10, width = 100, height = 100}))
      track(Geyser.MiniConsole:new({x = 0, y = 0, width = 10, height = 10}))
      track(Geyser.HBox:new({x = 0, y = 0, width = 10, height = 10}))
      track(Adjustable.Container:new({x = 0, y = 0, width = 100, height = 100, autoLoad = false, autoSave = false}))
      -- new2 hands over to new in a tail call
      track(Geyser.Label:new2({x = 0, y = 0, width = 10, height = 10}))
      local kinds = {"container", "gauge", "button", "userwindow", "miniConsole", "hbox", "adjustablecontainer", "label"}
      assert.are.equal(#kinds, #warnings)
      for i, kind in ipairs(kinds) do
        assert.is_truthy(warnings[i]:find("'" .. kind .. "'", 1, true), warnings[i])
        assert.is_truthy(warnings[i]:find("GeyserContainer_spec.lua:%d+"), warnings[i])
      end
    end)

    it("says nothing for named elements or the children Geyser makes for them", function()
      track(Geyser.Label:new({name = "gcsUnnamedLabel", x = 0, y = 0, width = 10, height = 10}))
      track(Geyser.Container:new({name = "gcsUnnamedContainer", x = 0, y = 0, width = 10, height = 10}))
      track(Geyser.Gauge:new({name = "gcsUnnamedGauge", x = 0, y = 0, width = 10, height = 10}))
      track(Geyser.Button:new({name = "gcsUnnamedButton", x = 0, y = 0, width = 10, height = 10}))
      track(Geyser.UserWindow:new({name = "gcsUnnamedUserWindow", x = 10, y = 10, width = 100, height = 100}))
      track(Adjustable.Container:new({name = "gcsUnnamedAdjustable", x = 0, y = 0, width = 100, height = 100, autoLoad = false, autoSave = false}))
      local menu = track(Geyser.Label:new({name = "gcsUnnamedMenu", x = 0, y = 0, width = 10, height = 10}))
      menu:createRightClickMenu({MenuItems = {"one", "two"}})
      assert.are.same({}, warnings)
    end)

    -- the console functions read "" as the main console, so a label of that name echoed into it
    it("names a widget given an empty name as if it had none", function()
      -- each with the widget Mudlet made for it, which a refused creation would leave missing
      local kinds = {
        {Geyser.Label, "label"},
        {Geyser.MiniConsole, "miniconsole"},
        {Geyser.ScrollBox, "scrollbox"},
        {Geyser.CommandLine, "commandline"},
        {Geyser.TextEdit, "textedit"},
        {Geyser.Button, "label"},
        {Geyser.List, "scrollbox", ".ScrollBox"},
      }
      for _, kind in ipairs(kinds) do
        local element = track(kind[1]:new({name = "", x = 0, y = 0, width = 10, height = 10}))
        assert.is_table(element, kind[2])
        assert.is_string(element.name, kind[2])
        assert.are_not.equal("", element.name, kind[2])
        assert.are.equal(kind[2], windowType(element.name .. (kind[3] or "")), element.name)
      end
      local window = track(Geyser.UserWindow:new({name = "", x = 10, y = 10, width = 100, height = 100}))
      assert.are_not.equal("", window.name)
      assert.are.equal(window.name, window.windowname)
      assert.are.equal("userwindow", windowType(window.name))
    end)

    it("keeps an empty name on an element with no widget of its own", function()
      local container = track(Geyser.Container:new({name = "", x = 0, y = 0, width = 10, height = 10}))
      assert.are.equal("", container.name)
    end)

    it("does not echo a label given an empty name into the main console", function()
      local label = track(Geyser.Label:new({name = "", x = 0, y = 0, width = 10, height = 10}))
      local before = getLastLineNumber("main")
      label:echo("gcsEmptyNameLabelText")
      assert.is_truthy(tostring(getLabelText(label.name)):find("gcsEmptyNameLabelText", 1, true))
      local tail = table.concat(getLines("main", math.max(0, before - 1), getLastLineNumber("main") + 1), "\n")
      assert.is_falsy(tail:find("gcsEmptyNameLabelText", 1, true))
    end)
  end)

  -- Geyser.display writes to the main console, so echo is swapped for a
  -- capture rather than spied on: spy.on calls through, and letting it through
  -- would put a screenful of debug output into the suite's own console. The
  -- swap goes through the function's own environment so that it holds whether
  -- or not that environment is the globals table the spec sees.
  describe("Geyser.display", function()
    local function displayed(...)
      local environment = getfenv(Geyser.display)
      local realEcho = environment.echo
      local written = {}
      environment.echo = function(text) written[#written + 1] = text end
      local ok, err = pcall(Geyser.display, ...)
      environment.echo = realEcho
      assert.is_true(ok, tostring(err))
      return table.concat(written)
    end

    it("heads the output with the type it was given", function()
      assert.is_truthy(displayed({}):find("------ table ------", 1, true))
      assert.is_truthy(displayed("text"):find("------ string ------", 1, true))
      assert.is_truthy(displayed(42):find("------ number ------", 1, true))
    end)

    it("writes one line per entry of a table", function()
      local text = displayed({alpha = 1, beta = "two"})
      assert.is_truthy(text:find("'alpha' - 1\n", 1, true))
      assert.is_truthy(text:find("'beta' - two\n", 1, true))
    end)

    it("writes anything that is not a table on a line of its own", function()
      assert.is_truthy(displayed("hello"):find("hello\n", 1, true))
      assert.is_truthy(displayed(nil):find("nil\n", 1, true))
    end)

    -- the whole point of it over display() is that it does not recurse, so a
    -- table inside a table is printed as itself rather than walked into
    it("does not walk into a nested table", function()
      local nested = {"inner"}
      local text = displayed({outer = nested})
      assert.is_truthy(text:find("'outer' - " .. tostring(nested), 1, true))
      assert.is_nil(text:find("inner", 1, true))
    end)
  end)

  describe("Geyser.copyTable", function()
    it("copies the entries of a table", function()
      local source = {name = "x", width = "10px"}
      local copy = Geyser.copyTable(source)
      assert.are.same(source, copy)
      copy.name = "y"
      assert.are.equal("x", source.name)
    end)

    it("shares nested tables that do not ask to be cloned", function()
      local nested = {1, 2}
      local copy = Geyser.copyTable({nested = nested})
      assert.are.equal(nested, copy.nested)
    end)

    it("clones a nested table that provides __clone", function()
      local nested = {__clone = function() return {cloned = true} end}
      local copy = Geyser.copyTable({nested = nested})
      assert.are_not.equal(nested, copy.nested)
      assert.is_true(copy.nested.cloned)
    end)

    it("returns an empty table for nil", function()
      assert.are.same({}, Geyser.copyTable(nil))
    end)
  end)

  describe("Geyser.hideAll/showAll", function()
    -- calling either without a type would sweep every Geyser widget in the
    -- profile, including the ones other spec files own, so only the filtered
    -- form is exercised here
    it("only touches windows of the type it is given", function()
      -- a private type keeps the sweep away from widgets other specs own
      local mine = track(Geyser.Container:new({name = "gcsSweep", type = "gcsprobe", x = 0, y = 0, width = 50, height = 50}))
      track(Geyser.Label:new({name = "gcsSweepChild"}, mine))
      track(Geyser.Label:new({name = "gcsUnswept", x = 0, y = 0, width = 20, height = 20}))
      Geyser.hideAll("gcsprobe")
      assert.is_false(windowVisible("gcsSweepChild"))
      assert.is_true(windowVisible("gcsUnswept"))
      Geyser.showAll("gcsprobe")
      assert.is_true(windowVisible("gcsSweepChild"))
      assert.is_true(windowVisible("gcsUnswept"))
      assert.is_false(mine.hidden)
    end)
  end)

  describe("Geyser reuses a name that is already taken", function()
    it("replaces the tracked window without duplicating the ordering entry", function()
      local first = track(Geyser.Label:new({name = "gcsDuplicate", x = 0, y = 0, width = 30, height = 30}))
      local windowCount = #Geyser.windows
      local second = track(Geyser.Label:new({name = "gcsDuplicate", x = 5, y = 5, width = 60, height = 60}))
      assert.are.equal(windowCount, #Geyser.windows)
      assert.are.equal(second, Geyser.windowList.gcsDuplicate)
      assert.are.same({x = 5, y = 5, width = 60, height = 60}, geometry("gcsDuplicate"))
      -- both objects drive the same widget, which is why reusing a name is a trap
      first:move(11, 12)
      assert.are.same({x = 11, y = 12, width = 30, height = 30}, geometry("gcsDuplicate"))
    end)
  end)
end)

-- GeyserTests.lua is Geyser's own hand-driven demo set, not a test suite. Every
-- one of these builds a screenful of widgets under a fixed global name and
-- leaves them there for a person to look at and click, so running them here
-- would leak a hundred labels and two globals into every spec file that follows
-- and still assert nothing. They are recorded rather than covered.
describe("Tests Geyser's built-in demos", function()
  pending("Geyser.testLabels builds 101 labels for a person to look at - leaves labelTestContainer behind")

  pending("Geyser.testGauges builds 100 gauges for a person to look at - leaves gaugeTestContainer behind")

  pending("Geyser.demo1 builds a demo UI for a person to resize and click - leaves geyserDemoContainer behind")

  pending("demoCallback1 only runs from Geyser.demo1's label, off that demo's own gauges and consoles")

  pending("demoCallback2 only runs from Geyser.demo1's label, and moves that demo's own container")
end)

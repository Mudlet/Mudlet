for _, variant in ipairs({
  {name = "silentCecho", first = "<red:blue>", second = "<green>", reset = "<reset>", fg = color_table.red, bg = color_table.blue},
  {name = "silentDecho", first = "<255,0,0:0,0,255>", second = "<0,255,0>", reset = "<r>", fg = {255, 0, 0}, bg = {0, 0, 255}},
}) do
  describe("Tests " .. variant.name, function()
    local function write(...)
      return _G[variant.name](...)
    end

    local function assertSingleTrue(...)
      assert.equals(1, select("#", ...))
      assert.is_true((...))
    end

    local function lastLines(count)
      local last = getLastLineNumber("main")
      return getLines("main", last - count + 1, last + 1)
    end

    local function assertArgError(fn, needle)
      local ok, err = pcall(fn)
      assert.is_false(ok)
      assert.is_truthy(tostring(err):find(variant.name .. ":", 1, true), tostring(err))
      assert.is_truthy(tostring(err):find(needle, 1, true), tostring(err))
    end

    before_each(function()
      echo("\n")
      moveCursorEnd("main")
      resetFormat("main")
    end)

    after_each(function()
      deselect("main")
      resetFormat("main")
      moveCursorEnd("main")
    end)

    it("returns only true and strips colour and formatting tags", function()
      assertSingleTrue(write(variant.first .. "<b>AB</b>" .. variant.second .. "CD" .. variant.reset .. "\n"))
      assert.are.same({"ABCD", ""}, lastLines(2))
      moveCursor("main", 0, getLastLineNumber("main") - 1)
      selectSection("main", 0, 2)
      local format = getTextFormat("main")
      assert.are.same(variant.fg, format.foreground)
      assert.are.same(variant.bg, format.background)
      assert.is_true(format.bold)
      selectSection("main", 2, 2)
      format = getTextFormat("main")
      assert.are.same({0, 255, 0}, format.foreground)
      assert.is_false(format.bold)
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
      moveCursor("main", 0, getLastLineNumber("main") - 1)
      selectSection("main", 0, 1)
      local default = getTextFormat("main")
      deselect("main")
      moveCursorEnd("main")
      write(variant.first .. "<b>hidden")
      echo("following\n")
      assert.are.same({"hiddenfollowing", ""}, lastLines(2))
      moveCursor("main", 6, getLastLineNumber("main") - 1)
      selectSection("main", 6, 1)
      assert.are.same(default, getTextFormat("main"))
    end)

    it("writes coloured fragments on the triggering line", function()
      local result
      local id = tempExactMatchTrigger("SpecSilentColorSource", function()
        result = {write(variant.first .. "AB" .. variant.second .. "CD" .. variant.reset)}
      end)
      finally(function() killTrigger(id) end)
      feedTriggers("SpecSilentColorSource\n")
      assert.are.same({true}, result)
      assert.are.same({"SpecSilentColorSourceABCD", ""}, lastLines(2))
    end)
  end)
end

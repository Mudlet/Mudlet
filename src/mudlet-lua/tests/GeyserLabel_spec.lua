-- deleteLabel() leaves the widget to a deferred delete that cannot run until the
-- whole suite is over, so its callbacks, and the labels they hold, are let go here.
-- The setters are taken before any spec spies on them.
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

describe("Tests functionality of Geyser.Label", function()
  describe('Tests that decho/hecho/cecho preserve font size', function()
    local label
    local globalEchoSpy

    before_each(function()
      -- Spy on the global echo function to inspect what HTML is generated
      globalEchoSpy = spy.on(_G, "echo")

      -- Create a label with a specific font size
      label = Geyser.Label:new({
        name = "testLabel",
        x = 0, y = 0,
        width = 100, height = 100,
      })

      -- Set font size to 50
      label:setFontSize(50)
    end)

    after_each(function()
      _G.echo:revert()
      if label then
        label:hide()
      end
    end)

    teardown(function()
      if label then
        label:delete()
      end
    end)

    it('preserves font size when using echo()', function()
      label:echo("test message")

      -- Verify echo was called
      assert.spy(globalEchoSpy).was.called()

      -- Get the HTML that was passed to echo
      local callArgs = globalEchoSpy.calls[#globalEchoSpy.calls]
      local html = callArgs.vals[2] -- second argument is the message

      -- Verify the HTML contains font-size: 50pt
      assert.is_truthy(html:find("font%-size: 50pt"))
    end)

    it('preserves font size when using decho()', function()
      label:decho("<255,0,0>red text")

      -- Verify echo was called (decho ultimately calls echo)
      assert.spy(globalEchoSpy).was.called()

      -- Get the HTML that was passed to echo
      local callArgs = globalEchoSpy.calls[#globalEchoSpy.calls]
      local html = callArgs.vals[2]

      -- Verify the HTML contains font-size: 50pt
      assert.is_truthy(html:find("font%-size: 50pt"), "decho did not preserve font size")
    end)

    it('preserves font size when using hecho()', function()
      label:hecho("|cff0000red text")

      -- Verify echo was called (hecho ultimately calls echo)
      assert.spy(globalEchoSpy).was.called()

      -- Get the HTML that was passed to echo
      local callArgs = globalEchoSpy.calls[#globalEchoSpy.calls]
      local html = callArgs.vals[2]

      -- Verify the HTML contains font-size: 50pt
      assert.is_truthy(html:find("font%-size: 50pt"), "hecho did not preserve font size")
    end)

    it('preserves font size when using cecho()', function()
      label:cecho("<red>red text")

      -- Verify echo was called (cecho ultimately calls echo)
      assert.spy(globalEchoSpy).was.called()

      -- Get the HTML that was passed to echo
      local callArgs = globalEchoSpy.calls[#globalEchoSpy.calls]
      local html = callArgs.vals[2]

      -- Verify the HTML contains font-size: 50pt
      assert.is_truthy(html:find("font%-size: 50pt"), "cecho did not preserve font size")
    end)

    it('preserves bold formatting when using decho()', function()
      label:setBold(true)
      label:decho("<255,0,0>bold red text")

      local callArgs = globalEchoSpy.calls[#globalEchoSpy.calls]
      local html = callArgs.vals[2]

      -- Verify the HTML contains both font-size and bold tags
      assert.is_truthy(html:find("font%-size: 50pt"))
      assert.is_truthy(html:find("<b>"))
    end)

    it('preserves alignment when using hecho()', function()
      label:setAlignment("center")
      label:hecho("|cff0000centered text")

      local callArgs = globalEchoSpy.calls[#globalEchoSpy.calls]
      local html = callArgs.vals[2]

      -- Verify the HTML contains alignment
      assert.is_truthy(html:find('align="center"'))
      assert.is_truthy(html:find("font%-size: 50pt"))
    end)

    -- echo() keeps the markup it puts around a message between calls, so every
    -- way of changing the format has to show up in the very next echo
    it('wraps each echo in the markup the current format asks for', function()
      local function assertEchoes(expected, ...)
        for _ = 1, 2 do
          label:echo(...)
          assert.are.equal(expected, globalEchoSpy.calls[#globalEchoSpy.calls].vals[2])
        end
      end
      assertEchoes('<div  style="color: #102030; font-size: 50pt; ">HP</div>', "HP", "#102030")
      label:setFormat("cb18")
      assertEchoes('<div align="center"  style="color: #102030; font-size: 18pt; "><b>HP</b></div>', "HP")
      label:setItalics(true)
      assertEchoes('<div align="center"  style="color: #102030; font-size: 18pt; "><i><b>MP</b></i></div>', "MP")
      label.formatTable.underline = true
      assertEchoes('<div align="center"  style="color: #102030; font-size: 18pt; "><u><i><b>MP</b></i></u></div>')
      label:setStrikethrough(true)
      assertEchoes('<div align="center"  style="color: #102030; font-size: 18pt; "><s><u><i><b>MP</b></i></u></s></div>')
      label:setBold(false)
      assertEchoes('<div align="center"  style="color: #102030; font-size: 18pt; "><s><u><i>MP</i></u></s></div>')
      label:setFont("Bitstream Vera Sans Mono")
      local face = '<font face ="' .. label.font .. '">'
      assertEchoes('<div align="center"  style="color: #102030; font-size: 18pt; ">' .. face .. '<s><u><i>MP</i></u></s></font></div>')
      assertEchoes('<div align="center"  style="color: #405060; font-size: 18pt; ">' .. face .. '<s><u><i>MP</i></u></s></font></div>', "MP", "#405060")
      label:setAlignment("right")
      assertEchoes('<div align="right"  style="color: #405060; font-size: 18pt; ">' .. face .. '<s><u><i>MP</i></u></s></font></div>')
      label:setFontSize(12)
      assertEchoes('<div align="right"  style="color: #405060; font-size: 12pt; ">' .. face .. '<s><u><i>MP</i></u></s></font></div>')
      label:setFont("")
      assertEchoes('<div align="right"  style="color: #405060; font-size: 12pt; "><s><u><i>MP</i></u></s></div>')
      assertEchoes('<div align="right"  style=" font-size: 12pt; "><s><u><i>MP</i></u></s></div>', "MP", "nocolor")
      label:setFontSize(14)
      assertEchoes('<div align="right"  style=" font-size: 14pt; "><s><u><i>MP</i></u></s></div>')
      assertEchoes('<div align="right"  style="color: #405060; font-size: 14pt; "><s><u><i>MP</i></u></s></div>', "MP", "#405060")
    end)
  end)

  describe("Tests SVG transform functions", function()
    local testLabel = "testSvgLabel"
    local svgPath
    local bigSvgPath

    setup(function()
      createLabel(testLabel, 0, 0, 100, 100, 1)
      -- every case below runs against a label that really has an SVG on it, so
      -- the render path runs rather than only the argument checks
      svgPath = getMudletHomeDir() .. "/svg_spec_square.svg"
      local file = io.open(svgPath, "w")
      file:write([[<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 10 10" width="10" height="10"><rect width="10" height="10" fill="#ff0000"/></svg>]])
      file:close()
      bigSvgPath = getMudletHomeDir() .. "/svg_spec_big.svg"
      local bigFile = io.open(bigSvgPath, "w")
      bigFile:write([[<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 200 200" width="200" height="200"><rect width="200" height="200" fill="#00ff00"/></svg>]])
      bigFile:close()
      assert.is_true(setBackgroundImage(testLabel, svgPath))
    end)

    teardown(function()
      hideWindow(testLabel)
      os.remove(svgPath)
      os.remove(bigSvgPath)
    end)

    describe("Tests getLabelSizeHint with an SVG background", function()
      it("should report the document size of the SVG", function()
        local width, height = getLabelSizeHint(testLabel)
        assert.are.equal(10, width)
        assert.are.equal(10, height)
      end)

      it("should add the border and the padding a stylesheet asks for", function()
        setLabelStyleSheet(testLabel, [[border: 10px solid rgb(0, 0, 255); padding: 4px;]])
        local width, height = getLabelSizeHint(testLabel)
        setLabelStyleSheet(testLabel, "")
        assert.are.equal(38, width)
        assert.are.equal(38, height)
      end)

      it("should leave the hint of a label with text to that text", function()
        echo(testLabel, "Hello")
        local textWidth, textHeight = getLabelSizeHint(testLabel)
        assert.is_true(setBackgroundImage(testLabel, bigSvgPath))
        local width, height = getLabelSizeHint(testLabel)
        echo(testLabel, "")
        assert.is_true(setBackgroundImage(testLabel, svgPath))
        assert.are.equal(textWidth, width)
        assert.are.equal(textHeight, height)
      end)
    end)

    describe("Tests setSvgTint", function()
      it("should accept RGB values", function()
        local result = setSvgTint(testLabel, 255, 0, 0)
        assert.is_true(result)
      end)

      it("should accept color string", function()
        local result = setSvgTint(testLabel, "#ff0000")
        assert.is_true(result)
      end)

      it("should accept a Mudlet color name", function()
        local result = setSvgTint(testLabel, "alice_blue")
        assert.is_true(result)
      end)

      it("should accept an SVG color name", function()
        local result = setSvgTint(testLabel, "aliceblue")
        assert.is_true(result)
      end)

      it("should accept a Mudlet color name regardless of case", function()
        local result = setSvgTint(testLabel, "Alice_Blue")
        assert.is_true(result)
      end)

      it("should accept a CamelCase Mudlet color name QColor does not know", function()
        local result = setSvgTint(testLabel, "LightGoldenrod")
        assert.is_true(result)
      end)

      it("should return nil for invalid color string", function()
        local result, err = setSvgTint(testLabel, "notacolor")
        assert.is_nil(result)
        assert.is_string(err)
      end)

      it("should return nil for out-of-range RGB", function()
        local result, err = setSvgTint(testLabel, 256, 0, 0)
        assert.is_nil(result)
        assert.is_string(err)
      end)

      it("should return nil for non-existent label", function()
        local result, err = setSvgTint("noSuchLabel", 255, 0, 0)
        assert.is_nil(result)
        assert.is_string(err)
      end)

      -- the tint belongs to the label, so nothing done to the image clears it;
      -- that it is still on the pixels is LabelSvgBackgroundTest's job
      it("should stay set across a reset and a new image", function()
        assert.is_true(setSvgTint(testLabel, 0, 0, 255))
        assert.is_true(resetBackgroundImage(testLabel))
        assert.is_true(setBackgroundImage(testLabel, svgPath))
      end)
    end)

    describe("Tests resetSvgTint", function()
      it("should succeed on existing label", function()
        local result = resetSvgTint(testLabel)
        assert.is_true(result)
      end)

      it("should return nil for non-existent label", function()
        local result, err = resetSvgTint("noSuchLabel")
        assert.is_nil(result)
        assert.is_string(err)
      end)
    end)

    describe("Tests setSvgRotation", function()
      it("should accept positive angle", function()
        local result = setSvgRotation(testLabel, 45)
        assert.is_true(result)
      end)

      it("should accept negative angle", function()
        local result = setSvgRotation(testLabel, -90)
        assert.is_true(result)
      end)

      it("should return nil for non-existent label", function()
        local result, err = setSvgRotation("noSuchLabel", 45)
        assert.is_nil(result)
        assert.is_string(err)
      end)

      it("should return nil for a non-finite angle", function()
        local result, err = setSvgRotation(testLabel, 0/0)
        assert.is_nil(result)
        assert.is_string(err)
      end)
    end)

    describe("Tests resetSvgRotation", function()
      it("should succeed on existing label", function()
        local result = resetSvgRotation(testLabel)
        assert.is_true(result)
      end)

      it("should return nil for non-existent label", function()
        local result, err = resetSvgRotation("noSuchLabel")
        assert.is_nil(result)
        assert.is_string(err)
      end)
    end)

    describe("Tests setSvgShear", function()
      it("should accept shear values", function()
        local result = setSvgShear(testLabel, 0.3, 0.1)
        assert.is_true(result)
      end)

      it("should return nil for non-existent label", function()
        local result, err = setSvgShear("noSuchLabel", 0.3, 0.1)
        assert.is_nil(result)
        assert.is_string(err)
      end)

      it("should return nil for a non-finite shear factor", function()
        local result, err = setSvgShear(testLabel, 0/0, 0)
        assert.is_nil(result)
        assert.is_string(err)
      end)
    end)

    describe("Tests resetSvgShear", function()
      it("should succeed on existing label", function()
        local result = resetSvgShear(testLabel)
        assert.is_true(result)
      end)

      it("should return nil for non-existent label", function()
        local result, err = resetSvgShear("noSuchLabel")
        assert.is_nil(result)
        assert.is_string(err)
      end)
    end)

    describe("Tests resetSvgTransform", function()
      it("should succeed on existing label", function()
        local result = resetSvgTransform(testLabel)
        assert.is_true(result)
      end)

      it("should return nil for non-existent label", function()
        local result, err = resetSvgTransform("noSuchLabel")
        assert.is_nil(result)
        assert.is_string(err)
      end)
    end)

    describe("Tests the Geyser.Label SVG wrappers", function()
      local label

      setup(function()
        label = Geyser.Label:new({name = "svgSpecGeyser", x = 0, y = 0, width = 50, height = 50})
        assert.is_true(label:setBackgroundImage(svgPath))
      end)

      teardown(function()
        label:delete()
      end)

      -- Geyser.Label:new always echoes an empty rich-text div, so the hint has to
      -- read the text as the document renders it rather than as a string
      it("should report the document size through the empty div a Geyser label carries", function()
        local width, height = getLabelSizeHint("svgSpecGeyser")
        assert.are.equal(10, width)
        assert.are.equal(10, height)
      end)

      it("should hand back what the global setSvgTint returned", function()
        assert.is_true(label:setSvgTint("alice_blue"))
      end)

      it("should hand back what the global setSvgRotation returned", function()
        assert.is_true(label:setSvgRotation(45))
      end)

      it("should hand back what the global setLabelCanvas returned", function()
        assert.is_true(label:setLabelCanvas(16, 16))
        assert.is_true(label:setLabelCanvasView(8, 8, 2))
        local cx, cy = label:getLabelCanvasCoord(0, 0)
        assert.is_number(cx)
        assert.is_number(cy)
      end)

      it("should hand back what the global setSvgShear returned", function()
        assert.is_true(label:setSvgShear(0.3, 0.1))
      end)

      it("should report an unknown colour name rather than raising", function()
        local ok, result, err = pcall(function()
          return label:setSvgTint("not_a_colour")
        end)
        assert.is_true(ok)
        assert.is_nil(result)
        assert.is_string(err)
      end)

      -- Geyser.Color.parse reads only part of a hex string this short
      it("should report a half-parsed hex colour rather than raising", function()
        local ok, result, err = pcall(function()
          return label:setSvgTint("#ff")
        end)
        assert.is_true(ok)
        assert.is_nil(result)
        assert.is_string(err)
      end)
    end)
  end)
end)

-- Geometry, visibility and text readback for Geyser.Label, asserted against
-- the widget itself through getWindowGeometry/windowVisible/getLabelText
-- rather than by spying on the echo call.
describe("Tests functionality of Geyser.Label widget state", function()
  local created

  local function geometry(name)
    local x, y, width, height = getWindowGeometry(name)
    return {x = x, y = y, width = width, height = height}
  end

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

  describe("Geyser.Label:new/new2", function()
    it("creates a visible label widget at the constrained geometry", function()
      local label = track(Geyser.Label:new({name = "glsNew", x = 15, y = 25, width = 120, height = 40}))
      assert.are.equal("label", label.type)
      assert.are.equal("label", windowType("glsNew"))
      assert.are.same({x = 15, y = 25, width = 120, height = 40}, geometry("glsNew"))
      assert.is_true(windowVisible("glsNew"))
      assert.are.equal("main", label.windowname)
    end)

    it("resolves percentages against its container", function()
      local container = track(Geyser.Container:new({name = "glsBox", x = 100, y = 50, width = 400, height = 200}))
      track(Geyser.Label:new({name = "glsInBox", x = "25%", y = "50%", width = "50%", height = "25%"}, container))
      assert.are.same({x = 200, y = 150, width = 200, height = 50}, geometry("glsInBox"))
    end)

    it("new2 marks the label as using add2", function()
      local label = track(Geyser.Label:new2({name = "glsNew2", x = 0, y = 0, width = 40, height = 20}))
      assert.is_true(label.useAdd2)
      assert.are.equal("label", windowType("glsNew2"))
    end)

    it("starts out hidden when the constraints ask for it", function()
      local label = track(Geyser.Label:new({name = "glsHiddenNew", x = 0, y = 0, width = 40, height = 20, hidden = true}))
      assert.is_true(label.hidden)
      assert.is_false(windowVisible("glsHiddenNew"))
      label:show()
      assert.is_false(label.hidden)
      assert.is_true(windowVisible("glsHiddenNew"))
    end)

    it("starts out hidden when new2 constraints ask for it", function()
      local label = track(Geyser.Label:new2({name = "glsHiddenNew2", x = 0, y = 0, width = 40, height = 20, hidden = true}))
      assert.is_true(label.hidden)
      assert.is_false(windowVisible("glsHiddenNew2"))
      label:show()
      assert.is_true(windowVisible("glsHiddenNew2"))
    end)

    it("starts out hidden when the constraints ask for auto_hidden", function()
      local label = track(Geyser.Label:new({name = "glsAutoHiddenNew", x = 0, y = 0, width = 40, height = 20, auto_hidden = true}))
      assert.is_true(label.auto_hidden)
      assert.is_false(windowVisible("glsAutoHiddenNew"))
    end)
  end)

  describe("Geyser.Label geometry and visibility", function()
    local label

    before_each(function()
      label = track(Geyser.Label:new({name = "glsMove", x = 10, y = 20, width = 100, height = 50}))
    end)

    it("moves and resizes the widget", function()
      label:move(70, 80)
      label:resize(90, 30)
      assert.are.same({x = 70, y = 80, width = 90, height = 30}, geometry("glsMove"))
    end)

    it("hides and shows the widget", function()
      label:hide()
      assert.is_false(windowVisible("glsMove"))
      assert.is_true(label.hidden)
      label:show()
      assert.is_true(windowVisible("glsMove"))
      assert.is_false(label.hidden)
    end)
  end)

  describe("Geyser.Label:echo/rawEcho/decho/hecho/cecho and Geyser.Label:clear", function()
    local label

    before_each(function()
      label = track(Geyser.Label:new({name = "glsText", x = 0, y = 0, width = 200, height = 50}))
    end)

    it("wraps the message in a styled div", function()
      label:echo("hello label")
      local text = getLabelText("glsText")
      assert.is_truthy(text:find("hello label", 1, true))
      assert.is_truthy(text:find("font%-size: 8pt"))
      assert.are.equal("hello label", label.message)
    end)

    it("reuses the last message when echoed with no arguments", function()
      label:echo("sticky")
      label:echo()
      assert.is_truthy(getLabelText("glsText"):find("sticky", 1, true))
    end)

    it("colours the text with the colour it is given", function()
      label:echo("red text", "red")
      assert.is_truthy(getLabelText("glsText"):find("color: #ff0000", 1, true))
      assert.are.equal("red", label.fgColor)
    end)

    it("leaves the colour to the stylesheet when told nocolor", function()
      label:echo("plain", "nocolor")
      assert.is_nil(getLabelText("glsText"):find("color: #", 1, true))
    end)

    it("applies a format string given to echo", function()
      label:echo("formatted", nil, "cb14")
      local text = getLabelText("glsText")
      assert.is_truthy(text:find('align="center"', 1, true))
      assert.is_truthy(text:find("<b>formatted</b>", 1, true))
      assert.is_truthy(text:find("font%-size: 14pt"))
    end)

    it("rawEcho writes the markup through untouched", function()
      label:rawEcho("<b>raw</b>")
      assert.are.equal("<b>raw</b>", getLabelText("glsText"))
    end)

    it("clear empties the label", function()
      label:echo("something")
      label:clear()
      assert.are.equal("", getLabelText("glsText"))
      assert.are.equal("", label.message)
    end)

    it("decho, hecho and cecho put their colours into the markup", function()
      assert.is_true(label:decho("<0,0,255>blue"))
      local blue = getLabelText("glsText")
      assert.is_truthy(blue:find("blue", 1, true))
      assert.is_truthy(blue:find("color: rgb(0, 0, 255)", 1, true))
      assert.is_true(label:hecho("|cff0000red"))
      local red = getLabelText("glsText")
      assert.is_truthy(red:find("red", 1, true))
      assert.is_truthy(red:find("color: rgb(255, 0, 0)", 1, true))
      assert.is_true(label:cecho("<green>green"))
      local green = getLabelText("glsText")
      assert.is_truthy(green:find("green", 1, true))
      assert.is_truthy(green:find("color: rgb(0, 255, 0)", 1, true))
    end)

    it("decho, hecho and cecho refuse a label whose widget is gone, and keep the message it showed", function()
      label:decho("<0,255,0>shown")
      deleteLabel("glsText")
      for _, call in ipairs({ { "decho", "<255,0,0>x" }, { "hecho", "|cff0000x" }, { "cecho", "<red>x" } }) do
        local ok, err = label[call[1]](label, call[2])
        assert.is_nil(ok, call[1])
        assert.are.equal("label 'glsText' does not exist", err, call[1])
        assert.are.equal("<0,255,0>shown", label.message, call[1])
      end
    end)
  end)

  describe("Geyser.Label format setters", function()
    local label

    before_each(function()
      label = track(Geyser.Label:new({name = "glsFormat", x = 0, y = 0, width = 200, height = 50}))
      label:echo("styled")
    end)

    it("turns bold, italics, underline and strikethrough into markup", function()
      label:setBold(true)
      assert.is_truthy(getLabelText("glsFormat"):find("<b>styled</b>", 1, true))
      label:setItalics(true)
      label:setUnderline(true)
      label:setStrikethrough(true)
      local text = getLabelText("glsFormat")
      assert.is_truthy(text:find("<i>", 1, true))
      assert.is_truthy(text:find("<u>", 1, true))
      assert.is_truthy(text:find("<s>", 1, true))
      -- the font size was put into the format string first, the flags append
      assert.are.equal("8bius", label.format)
    end)

    it("takes the markup away again", function()
      label:setBold(true)
      label:setBold(false)
      assert.is_nil(getLabelText("glsFormat"):find("<b>", 1, true))
      assert.is_nil(label.format:find("b"))
    end)

    it("sets the font size in the markup", function()
      label:setFontSize(20)
      assert.is_truthy(getLabelText("glsFormat"):find("font%-size: 20pt"))
      assert.are.equal(20, label.fontSize)
    end)

    it("sets the alignment in the markup", function()
      label:setAlignment("center")
      assert.is_truthy(getLabelText("glsFormat"):find('align="center"', 1, true))
      label:setAlignment("right")
      assert.is_truthy(getLabelText("glsFormat"):find('align="right"', 1, true))
      label:setAlignment("")
      assert.is_nil(getLabelText("glsFormat"):find("align=", 1, true))
    end)

    it("sets the text colour", function()
      label:setFgColor("#00ff00")
      assert.is_truthy(getLabelText("glsFormat"):find("color: #00ff00", 1, true))
    end)

    it("setFormat replaces the whole format at once", function()
      label:setFormat("ci18")
      local text = getLabelText("glsFormat")
      assert.is_truthy(text:find('align="center"', 1, true))
      assert.is_truthy(text:find("<i>styled</i>", 1, true))
      assert.is_truthy(text:find("font%-size: 18pt"))
      assert.is_nil(text:find("<b>", 1, true))
    end)

    it("processFormatString fills in the format table", function()
      label:processFormatString("bu12")
      assert.are.equal(true, label.formatTable.bold)
      assert.are.equal(true, label.formatTable.underline)
      assert.are.equal(false, label.formatTable.italics)
      assert.are.equal("12", label.formatTable.fontSize)
      assert.are.equal("", label.formatTable.alignment)
    end)

    it("keeps the label's own font size when the format string has no number", function()
      label:setFontSize(11)
      label:processFormatString("b")
      assert.are.equal(11, label.formatTable.fontSize)
      assert.are.equal("b11", label.format)
    end)

    it("rejects an alignment it does not know", function()
      local ok, message = pcall(function() label:setAlignment("nonsense") end)
      assert.is_false(ok)
      assert.is_truthy(tostring(message):find("invalid alignment sent", 1, true))
    end)

    it("rejects a font size that is not a number", function()
      local ok, message = pcall(function() label:setFontSize("big") end)
      assert.is_false(ok)
      assert.is_truthy(tostring(message):find("fontSize as number expected, got string", 1, true))
    end)

    it("rejects a format that is not a string", function()
      local ok, message = pcall(function() label:processFormatString(42) end)
      assert.is_false(ok)
      assert.is_truthy(tostring(message):find("format as string expected, got number", 1, true))
    end)
  end)

  describe("Geyser.Label format setters on a decho, hecho or cecho message", function()
    local label
    local flavours = {
      { name = "decho", message = "<255,0,0>red<r> plain" },
      { name = "hecho", message = "#ff0000red#r plain" },
      { name = "cecho", message = "<red>red<reset> plain" },
    }
    local setters = {
      { name = "setFontSize", args = { 20 }, shows = "font%-size: 20pt" },
      { name = "setBold", args = { true }, shows = "font%-weight: bold", hides = "font%-weight: normal" },
      { name = "setItalics", args = { true }, shows = "font%-style: italic", hides = "font%-style: normal" },
      { name = "setUnderline", args = { true }, shows = "text%-decoration: underline", hides = "text%-decoration: none" },
      { name = "setStrikethrough", args = { true }, shows = "text%-decoration: line%-through", hides = "text%-decoration: none" },
      { name = "setAlignment", args = { "center" }, shows = 'align="center"' },
      { name = "setFormat", args = { "b18" }, shows = "font%-size: 18pt" },
      { name = "setFont", args = { "Bitstream Vera Sans Mono" }, shows = "<font face=" },
      { name = "setFgColor", args = { "blue" }, shows = "color: #0000ff" },
    }

    before_each(function()
      label = track(Geyser.Label:new({name = "glsFlavour", x = 0, y = 0, width = 300, height = 50}))
    end)

    for _, flavour in ipairs(flavours) do
      for _, setter in ipairs(setters) do
        it(string.format("%s keeps the colours of a %s message", setter.name, flavour.name), function()
          assert.is_true(label[flavour.name](label, flavour.message))
          label[setter.name](label, unpack(setter.args))
          local text = getLabelText("glsFlavour")
          assert.is_truthy(text:find(setter.shows), text)
          if setter.hides then
            assert.is_nil(text:find(setter.hides), text)
          end
          assert.is_truthy(text:find("color: rgb(255, 0, 0)", 1, true), text)
          assert.is_nil(text:find("#ff0000red", 1, true), text)
          assert.is_nil(text:find("<255,0,0>", 1, true), text)
          assert.is_nil(text:find("<red>", 1, true), text)
          assert.are.equal(flavour.message, label.message)
        end)
      end
    end

    for _, flavour in ipairs(flavours) do
      it(string.format("draws a %s message bold when setBold comes before or after it", flavour.name), function()
        local text = "WWWWWWWWWWWWWWWWWWWW"
        label:echo(text)
        local plainWidth = getLabelSizeHint("glsFlavour")
        label:setBold(true)
        local boldWidth = getLabelSizeHint("glsFlavour")
        if boldWidth <= plainWidth then
          -- seen on the Windows CI runner, where the label font measures bold no wider
          pending("this platform's label font draws plain bold text no wider")
          return
        end
        label:setBold(false)
        label[flavour.name](label, (flavour.message:gsub("red", text, 1)))
        local colouredWidth = getLabelSizeHint("glsFlavour")
        label:setBold(true)
        local after = getLabelSizeHint("glsFlavour")
        assert.is_true(after > colouredWidth)
        label[flavour.name](label, (flavour.message:gsub("red", text, 1)))
        assert.are.equal(after, getLabelSizeHint("glsFlavour"))
      end)
    end

    it("shows a plain echo after hecho as it was given", function()
      label:hecho("#ff0000red")
      label:echo("#ff0000 is a colour code")
      label:setFontSize(20)
      local text = getLabelText("glsFlavour")
      assert.is_truthy(text:find("#ff0000 is a colour code", 1, true), text)
      assert.is_truthy(text:find("font%-size: 20pt"), text)
    end)

    it("echo with no message shows a hecho message again with its colours", function()
      label:hecho("#ff0000red")
      label:echo(nil, nil, "c")
      local text = getLabelText("glsFlavour")
      assert.is_truthy(text:find('align="center"', 1, true), text)
      assert.is_truthy(text:find("color: rgb(255, 0, 0)", 1, true), text)
      assert.is_nil(text:find("#ff0000red", 1, true), text)
    end)

    it("shows a plain echo on a label made from a hecho'd prototype as it was given", function()
      label:hecho("#ff0000red")
      local child = track(label:new({name = "glsFlavourChild", x = 0, y = 60, width = 300, height = 50}))
      assert.is_truthy(getLabelText("glsFlavourChild"):find("color: rgb(255, 0, 0)", 1, true))
      child:echo("#00ff00 stays text")
      child:setFontSize(20)
      assert.is_truthy(getLabelText("glsFlavourChild"):find("#00ff00 stays text", 1, true))
    end)

    it("gives a label made from a cecho'd prototype its own message as plain text", function()
      label:cecho("<red>hp")
      track(label:new({name = "glsFlavourOwn", x = 0, y = 60, width = 300, height = 50, message = "<red> stays text"}))
      assert.is_truthy(getLabelText("glsFlavourOwn"):find("<red> stays text", 1, true))
    end)

    it("replays a cecho message put up after a plain echo", function()
      label:echo("Offline")
      label:cecho("<red>HP 10")
      label:setFontSize(14)
      local text = getLabelText("glsFlavour")
      assert.is_truthy(text:find("color: rgb(255, 0, 0)", 1, true), text)
      assert.is_nil(text:find("<red>", 1, true), text)
    end)

    it("replays through the flavour that put the message up last", function()
      label:decho("<255,0,0>a")
      label:hecho("#00ff00b")
      label:setBold(true)
      local text = getLabelText("glsFlavour")
      assert.is_truthy(text:find("color: rgb(0, 255, 0)", 1, true), text)
      assert.is_nil(text:find("#00ff00", 1, true), text)
    end)

    it("stays empty when a setter follows clear", function()
      label:hecho("#ff0000HP")
      label:clear()
      label:setFontSize(14)
      local text = getLabelText("glsFlavour")
      assert.is_nil(text:find("HP", 1, true), text)
      assert.is_nil(text:find("rgb(255, 0, 0)", 1, true), text)
    end)

    it("shows the same string given to echo explicitly as plain text", function()
      label:hecho("#ff0000red")
      label:echo(label.message, "blue")
      assert.is_truthy(getLabelText("glsFlavour"):find("#ff0000red", 1, true))
      label:setFontSize(14)
      local text = getLabelText("glsFlavour")
      assert.is_truthy(text:find("#ff0000red", 1, true), text)
      assert.is_truthy(text:find("font%-size: 14pt"), text)
    end)

    it("reports through debugc when a setter cannot show a hecho message again", function()
      label:hecho("#ff0000HP")
      deleteLabel("glsFlavour")
      local debugcSpy = spy.on(_G, "debugc")
      local ok, err = pcall(label.setFontSize, label, 14)
      _G.debugc:revert()
      assert.is_true(ok, err)
      assert.spy(debugcSpy).was.called()
      local reported = debugcSpy.calls[#debugcSpy.calls].vals[1]
      assert.is_truthy(reported:find("label 'glsFlavour' does not exist", 1, true), reported)
    end)

    it("does not replay the flavour before a call that raised on the same string", function()
      label:cecho("<red>HP")
      label.fgColor = "notacolour"
      assert.is_false((pcall(label.decho, label, "<red>HP")))
      label:setFgColor("white")
      local text = getLabelText("glsFlavour")
      assert.is_nil(text:find("rgb(255, 0, 0)", 1, true), text)
      assert.is_truthy(text:find("<red>HP", 1, true), text)
    end)

    it("records the message echo was given when its format raises", function()
      label:hecho("#ff0000red")
      assert.is_false((pcall(label.echo, label, "new text", nil, 5)))
      assert.are.equal("new text", label.message)
    end)

    it("shows a message a script put on the label itself as it was given", function()
      label:cecho("<red>HP")
      label.message = "<b>Status</b>"
      label:setFontSize(14)
      assert.is_truthy(getLabelText("glsFlavour"):find("<b>Status</b>", 1, true))
    end)

    it("echo given false after hecho shows the hecho message with its colours", function()
      label:hecho("#ff0000red")
      label:echo(false, "blue")
      local text = getLabelText("glsFlavour")
      assert.is_nil(text:find("#ff0000red", 1, true), text)
      assert.is_truthy(text:find("color: rgb(255, 0, 0)", 1, true), text)
    end)

    for _, flavour in ipairs(flavours) do
      it(string.format("takes nocolor after %s without an error", flavour.name), function()
        assert.is_true(label[flavour.name](label, flavour.message))
        label:setFgColor("nocolor")
        local text = getLabelText("glsFlavour")
        assert.is_truthy(text:find("color: rgb(255, 0, 0)", 1, true), text)
        assert.are.equal("nocolor", label.fgColor)
      end)

      it(string.format("keeps the setters working after %s refuses a message that is not a string", flavour.name), function()
        assert.is_true(label[flavour.name](label, flavour.message))
        assert.is_false((pcall(label[flavour.name], label, 42)))
        assert.are.equal(42, label.message)
        assert.is_true((pcall(label.setFontSize, label, 12)))
        local text = getLabelText("glsFlavour")
        assert.is_truthy(text:find("font%-size: 12pt"), text)
        assert.is_truthy(text:find(">42</div>", 1, true), text)
      end)

      it(string.format("records the message %s was given when the label's colour raises", flavour.name), function()
        label.fgColor = "notacolour"
        assert.is_false((pcall(label[flavour.name], label, flavour.message)))
        assert.are.equal(flavour.message, label.message)
        label:setFgColor("white")
        assert.is_truthy(getLabelText("glsFlavour"):find(flavour.message, 1, true))
      end)

      it(string.format("does not recurse when an overridden %s calls a setter", flavour.name), function()
        label[flavour.name] = function(self, message)
          Geyser.Label[flavour.name](self, message)
          self:setAlignment("center")
        end
        assert.is_true((pcall(label[flavour.name], label, flavour.message)))
        assert.is_truthy(getLabelText("glsFlavour"):find('align="center"', 1, true))
      end)

      it(string.format("keeps the %s flavour after a setter is given a colour it cannot use", flavour.name), function()
        assert.is_true(label[flavour.name](label, flavour.message))
        assert.is_false((pcall(label.setFgColor, label, "notacolour")))
        label:setFgColor("white")
        local text = getLabelText("glsFlavour")
        assert.is_truthy(text:find("color: rgb(255, 0, 0)", 1, true), text)
        assert.is_nil(text:find(flavour.message, 1, true), text)
      end)

      it(string.format("raises at the setter for an empty colour on a %s message, as plain echo does", flavour.name), function()
        assert.is_true(label[flavour.name](label, flavour.message))
        assert.is_false((pcall(label.setFgColor, label, "")))
      end)

      it(string.format("does not raise when a replaced Geyser.Label.%s returns nothing", flavour.name), function()
        local original = Geyser.Label[flavour.name]
        Geyser.Label[flavour.name] = function(self, message)
          original(self, message)
        end
        label[flavour.name](label, flavour.message)
        local ok, err = pcall(label.setFontSize, label, 14)
        Geyser.Label[flavour.name] = original
        assert.is_true(ok, err)
        assert.is_truthy(getLabelText("glsFlavour"):find("font%-size: 14pt"))
      end)
    end
  end)

  describe("Geyser.Label:getSizeHint and Geyser.Label auto-size adjustSize/adjustHeight/adjustWidth/autoAdjustSize/enableAutoAdjustSize/disableAutoAdjustSize", function()
    local label

    before_each(function()
      label = track(Geyser.Label:new({name = "glsHint", x = 0, y = 0, width = 400, height = 200}))
      label:echo("some text in a label")
    end)

    it("reports a size hint big enough for the content", function()
      local width, height = label:getSizeHint()
      assert.is_true(width > 0)
      assert.is_true(height > 0)
      -- the hint comes from the font metrics, so it is only bounded loosely
      assert.is_true(width < 400, "size hint width was " .. tostring(width))
    end)

    it("adjustSize resizes the widget to the hint", function()
      local width, height = label:getSizeHint()
      label:adjustSize()
      assert.are.same({x = 0, y = 0, width = width, height = height}, geometry("glsHint"))
    end)

    it("adjustWidth only touches the width", function()
      local width = label:getSizeHint()
      label:adjustWidth()
      assert.are.same({x = 0, y = 0, width = width, height = 200}, geometry("glsHint"))
    end)

    it("adjustHeight only touches the height", function()
      local _, height = label:getSizeHint()
      label:adjustHeight()
      assert.are.same({x = 0, y = 0, width = 400, height = height}, geometry("glsHint"))
    end)

    it("enableAutoAdjustSize makes every echo fit the content", function()
      assert.is_true(label:enableAutoAdjustSize())
      label:echo("tiny")
      local width, height = label:getSizeHint()
      assert.are.same({x = 0, y = 0, width = width, height = height}, geometry("glsHint"))
    end)

    it("enableAutoAdjustSize can be limited to one dimension", function()
      label:enableAutoAdjustSize(false)
      assert.is_false(label.autoWidth)
      assert.is_true(label.autoHeight)
      label:echo("tiny")
      local _, height = label:getSizeHint()
      assert.are.same({x = 0, y = 0, width = 400, height = height}, geometry("glsHint"))
    end)

    -- autoAdjustSize is what every echo calls; called by hand it has to be a
    -- no-op unless one of the two flags is set, or a label that never asked to
    -- be auto sized would shrink to its text the first time anything ran it
    it("autoAdjustSize does nothing while neither dimension is auto sized", function()
      assert.is_nil(label.autoWidth)
      assert.is_nil(label.autoHeight)
      label:autoAdjustSize()
      assert.are.same({x = 0, y = 0, width = 400, height = 200}, geometry("glsHint"))
    end)

    it("autoAdjustSize fits the dimensions that are auto sized", function()
      label.autoHeight = true
      local _, height = label:getSizeHint()
      label:autoAdjustSize()
      assert.are.same({x = 0, y = 0, width = 400, height = height}, geometry("glsHint"))
      -- the hint is re-read, because the height it just took can move the width
      -- Qt suggests for the same text
      label.autoWidth = true
      local width, secondHeight = label:getSizeHint()
      label:autoAdjustSize()
      assert.are.same({x = 0, y = 0, width = width, height = secondHeight}, geometry("glsHint"))
    end)

    it("disableAutoAdjustSize leaves the size alone again", function()
      label:enableAutoAdjustSize()
      label:echo("tiny")
      assert.is_true(label:disableAutoAdjustSize())
      label:resize(400, 200)
      label:echo("a much longer piece of text than before")
      assert.are.same({x = 0, y = 0, width = 400, height = 200}, geometry("glsHint"))
    end)
  end)

  describe("Geyser.Label:setStyleSheet and Geyser.Label:getFormat", function()
    local label

    before_each(function()
      label = track(Geyser.Label:new({name = "glsStyle", x = 0, y = 0, width = 100, height = 50}))
    end)

    it("round-trips a stylesheet through Mudlet", function()
      label:setStyleSheet("background-color: red; border: 1px solid white;")
      assert.are.equal("background-color: red; border: 1px solid white;", getLabelStyleSheet("glsStyle"))
      assert.are.equal("background-color: red; border: 1px solid white;", label.stylesheet)
    end)

    it("reuses the stored stylesheet when called with no argument", function()
      label.stylesheet = "background-color: blue;"
      label:setStyleSheet()
      assert.are.equal("background-color: blue;", getLabelStyleSheet("glsStyle"))
    end)

    it("setTiledBackgroundImage puts the image into the stylesheet", function()
      label:setTiledBackgroundImage("/tmp/nosuchimage.png")
      assert.are.equal("background-image: url(/tmp/nosuchimage.png);", getLabelStyleSheet("glsStyle"))
    end)

    it("getFormat reports the label's format defaults", function()
      local format = label:getFormat()
      assert.are.equal("table", type(format))
      assert.is_false(format.bold)
      assert.is_false(format.italic)
      assert.are.equal("table", type(format.foreground))
    end)
  end)

  describe("Geyser.Label:type_delete", function()
    it("deletes the widget with the object", function()
      local label = track(Geyser.Label:new({name = "glsDelete", x = 0, y = 0, width = 40, height = 20}))
      assert.is_not_nil(getWindowGeometry("glsDelete"))
      label:delete()
      assert.is_nil(getWindowGeometry("glsDelete"))
      assert.is_nil(Geyser.windowList.glsDelete)
    end)

    it("deletes its nested labels with it, however deep they go", function()
      local label = track(Geyser.Label:new({name = "glsNested", x = 0, y = 0, width = 40, height = 20}))
      local child = track(label:addChild({name = "glsNestedChild", width = 40, height = 20}))
      track(child:addChild({name = "glsNestedGrandChild", width = 40, height = 20}))
      label:displayNest()
      child:displayNest()
      label:delete()
      assert.are.same({}, label.nestedLabels)
      assert.is_nil(getWindowGeometry("glsNestedChild"))
      assert.is_nil(getWindowGeometry("glsNestedGrandChild"))
      assert.is_nil(Geyser.windowList.glsNestedChild)
      assert.is_nil(Geyser.windowList.glsNestedGrandChild)
    end)

    it("leaves its nest parent's list when deleted on its own", function()
      local label = track(Geyser.Label:new({name = "glsNestedOwner", x = 0, y = 0, width = 40, height = 20}))
      local first = track(label:addChild({name = "glsNestedFirst", width = 40, height = 20}))
      local second = track(label:addChild({name = "glsNestedSecond", width = 40, height = 20}))
      first:delete()
      assert.are.same({second}, label.nestedLabels)
    end)

    it("deletes a hidden right click menu item with it", function()
      local label = track(Geyser.Label:new({name = "glsMenuOwner", x = 0, y = 0, width = 40, height = 20}))
      label:createRightClickMenu({MenuItems = {"First", "Second"}})
      local second = label:findMenuElement("Second").name
      label:hideMenuLabel("Second")
      label:delete()
      assert.is_nil(getWindowGeometry(second))
      assert.is_nil(Geyser.windowList[second])
    end)

    it("leaves a label reusing the name of a hidden menu item deleted on its own", function()
      local label = track(Geyser.Label:new({name = "glsMenuReuseOwner", x = 0, y = 0, width = 40, height = 20}))
      label:createRightClickMenu({MenuItems = {"First", "Second"}})
      local item = label:findMenuElement("Second")
      label:hideMenuLabel("Second")
      item:delete()
      local replacement = track(Geyser.Label:new({name = item.name, x = 0, y = 0, width = 40, height = 20}))
      label:delete()
      assert.is_not_nil(getWindowGeometry(replacement.name))
      assert.are.equal(replacement, Geyser.windowList[replacement.name])
    end)

    it("deletes the scroll labels of a nest too tall to show at once", function()
      local _, mainHeight = getMainWindowSize()
      -- three fit and the fourth does not, which makes room for the scroll labels by taking two off
      local height = math.floor(mainHeight / 4) + 1
      local label = track(Geyser.Label:new({name = "glsScrolled", x = 0, y = 0, width = 40, height = 20}))
      for i = 1, 5 do
        track(label:addChild({name = "glsScrolledChild" .. i, width = 40, height = height, layoutDir = "RV"}))
      end
      label:displayNest()
      local scrolls = Geyser.Label.scrollV[label]
      assert.is_not_nil(scrolls, "the nest fitted, so it has no scroll labels to delete")
      local backward, forward = scrolls[1].name, scrolls[2].name
      label:delete()
      assert.is_nil(Geyser.Label.scrollV[label])
      assert.is_nil(getWindowGeometry(backward))
      assert.is_nil(getWindowGeometry(forward))
      assert.is_nil(Geyser.windowList[backward])
      assert.is_nil(Geyser.windowList[forward])
    end)

    it("leaves a label reusing the name of a scroll label its container already deleted", function()
      local _, mainHeight = getMainWindowSize()
      local height = math.floor(mainHeight / 4) + 1
      local box = track(Geyser.Container:new({name = "glsScrollBox", x = 0, y = 0, width = "100%", height = "100%"}))
      local label = track(Geyser.Label:new({name = "glsScrollOwner", x = 0, y = 0, width = 40, height = 20}))
      for i = 1, 5 do
        label:addChild({name = "glsScrollOwnerChild" .. i, width = 40, height = height, layoutDir = "RV"}, box)
      end
      label:displayNest()
      local scrolls = Geyser.Label.scrollV[label]
      assert.is_not_nil(scrolls, "the nest fitted, so it has no scroll labels to delete")
      box:delete()
      local replacement = track(Geyser.Label:new({name = scrolls[1].name, x = 0, y = 0, width = 40, height = 20}))
      label:delete()
      assert.is_not_nil(getWindowGeometry(replacement.name))
      assert.are.equal(replacement, Geyser.windowList[replacement.name])
    end)

    it("deletes every label of a nest a script deletes from an ipairs loop", function()
      local label = track(Geyser.Label:new({name = "glsLoopOwner", x = 0, y = 0, width = 40, height = 20}))
      for i = 1, 4 do
        track(label:addChild({name = "glsLoopChild" .. i, width = 40, height = 20}))
      end
      for _, child in ipairs(label.nestedLabels) do
        child:delete()
      end
      assert.are.same({}, label.nestedLabels)
      for i = 1, 4 do
        assert.is_nil(getWindowGeometry("glsLoopChild" .. i))
      end
    end)

    it("leaves its nest parent's list when an addChild under its sibling's name left a gap", function()
      local label = track(Geyser.Label:new({name = "glsGapOwner", x = 0, y = 0, width = 40, height = 20}))
      track(label:addChild({name = "glsGapFirst", width = 40, height = 20}))
      local second = track(label:addChild({name = "glsGapSecond", width = 40, height = 20}))
      local again = track(label:addChild({name = "glsGapFirst", width = 40, height = 20}))
      second:delete()
      assert.are.same({again}, label.nestedLabels)
      local replacement = track(Geyser.Label:new({name = "glsGapSecond", x = 0, y = 0, width = 40, height = 20}))
      label:delete()
      assert.is_not_nil(getWindowGeometry(replacement.name))
      assert.are.equal(replacement, Geyser.windowList[replacement.name])
    end)

    it("still deletes itself and its nest when its nest holds something that is not a label", function()
      local label = track(Geyser.Label:new({name = "glsNotALabel", x = 0, y = 0, width = 40, height = 20}))
      track(label:addChild({name = "glsNotALabelChild", width = 40, height = 20}))
      table.insert(label.nestedLabels, 1, "something")
      assert.has_no.errors(function() label:delete() end)
      assert.is_nil(getWindowGeometry("glsNotALabel"))
      assert.is_nil(getWindowGeometry("glsNotALabelChild"))
    end)

    it("shows a hidden right click menu item again after a sibling was deleted", function()
      local label = track(Geyser.Label:new({name = "glsMenuReshow", x = 0, y = 0, width = 40, height = 20}))
      label:createRightClickMenu({MenuItems = {"First", "Second", "Third"}})
      local third = label:findMenuElement("Third")
      label:hideMenuLabel("Third")
      label:findMenuElement("First"):delete()
      label:showMenuLabel("Third")
      assert.is_truthy(table.index_of(label.rightClickMenu.nestedLabels, third))
    end)

    it("hides a label with something that is not a label in its nest along with its container", function()
      local box = track(Geyser.Container:new({name = "glsNotALabelBox", x = 0, y = 0, width = 100, height = 100}))
      local label = track(Geyser.Label:new({name = "glsNotALabelHidden", x = 0, y = 0, width = 40, height = 20}, box))
      label.nestedLabels = {"something"}
      assert.has_no.errors(function() box:hide() end)
      assert.has_no.errors(function() box:show() end)
      label.nestedLabels = nil
    end)

    it("keeps a deleted right click menu item out of the menu when the menu changes", function()
      local label = track(Geyser.Label:new({name = "glsMenuRebuild", x = 0, y = 0, width = 40, height = 20}))
      label:createRightClickMenu({MenuItems = {"First", "Second"}})
      label:findMenuElement("Second"):delete()
      label:addMenuLabel("Third")
      local names = {}
      for _, item in ipairs(label.rightClickMenu.nestedLabels) do
        names[#names + 1] = item.menuName
        assert.is_not_nil(getWindowGeometry(item.name))
      end
      assert.are.same({"First", "Third"}, names)
      assert.is_nil(label:findMenuElement("Second"))
    end)

    it("moves a right click menu item into place after a sibling was deleted", function()
      local label = track(Geyser.Label:new({name = "glsMenuMove", x = 0, y = 0, width = 40, height = 20}))
      label:createRightClickMenu({MenuItems = {"First", "Second", "Third"}})
      label:findMenuElement("First"):delete()
      label:changeMenuIndex("Third", 1)
      local names = {}
      for i = 1, table.maxn(label.rightClickMenu.nestedLabels) do
        names[#names + 1] = label.rightClickMenu.nestedLabels[i].menuName
      end
      assert.are.same({"Third", "Second"}, names)
    end)

    it("adds a right click menu item after the others when one of them is hidden", function()
      local label = track(Geyser.Label:new({name = "glsMenuAddHidden", x = 0, y = 0, width = 40, height = 20}))
      label:createRightClickMenu({MenuItems = {"First", "Second", "Third"}})
      label:hideMenuLabel("First")
      label:addMenuLabel("Fourth")
      local nested = label.rightClickMenu.nestedLabels
      assert.are.equal(#nested, table.maxn(nested))
      local names = {}
      for _, item in ipairs(nested) do
        names[#names + 1] = item.menuName
      end
      assert.are.same({"Second", "Third", "Fourth"}, names)
    end)

    it("forgets the scroll labels its children's container deleted", function()
      local _, mainHeight = getMainWindowSize()
      local height = math.floor(mainHeight / 4) + 1
      local owner = track(Geyser.Container:new({name = "glsScrollForgetOwner", x = 0, y = 0, width = 100, height = 100}))
      local box = track(Geyser.Container:new({name = "glsScrollForgetBox", x = 0, y = 0, width = "100%", height = "100%"}))
      local label = track(Geyser.Label:new({name = "glsScrollForget", x = 0, y = 0, width = 40, height = 20}, owner))
      for i = 1, 5 do
        label:addChild({name = "glsScrollForgetChild" .. i, width = 40, height = height, layoutDir = "RV"}, box)
      end
      label:displayNest()
      local scrolls = Geyser.Label.scrollV[label]
      assert.is_not_nil(scrolls, "the nest fitted, so it has no scroll labels to delete")
      box:delete()
      assert.is_nil(Geyser.Label.scrollV[label])
      local hidden = track(Geyser.Label:new({name = scrolls[1].name, x = 0, y = 0, width = 40, height = 20}))
      local shown = track(Geyser.Label:new({name = scrolls[2].name, x = 0, y = 0, width = 40, height = 20}))
      hidden:hide()
      owner:hide()
      assert.is_true(windowVisible(shown.name))
      owner:show()
      assert.is_false(windowVisible(hidden.name))
    end)
  end)

  describe("Geyser.Label clickthrough and cursor", function()
    it("enableClickthrough and disableClickthrough track the flag on the object", function()
      local label = track(Geyser.Label:new({name = "glsClick", x = 0, y = 0, width = 40, height = 20}))
      label:enableClickthrough()
      assert.is_true(label.clickthrough)
      label:disableClickthrough()
      assert.is_false(label.clickthrough)
    end)

    it("setCursor stores the shape as a name whichever form it was given", function()
      local label = track(Geyser.Label:new({name = "glsCursor", x = 0, y = 0, width = 40, height = 20}))
      label:setCursor("OpenHand")
      assert.are.equal("OpenHand", label.cursorShape)
      label:setCursor(mudlet.cursor.ClosedHand)
      assert.are.equal("ClosedHand", label.cursorShape)
    end)

    it("setCursor refuses a shape name or number that does not exist and keeps the one it had", function()
      local label = track(Geyser.Label:new({name = "glsBadCursor", x = 0, y = 0, width = 40, height = 20}))
      assert.is_true(label:setCursor("OpenHand"))
      local ok, err = label:setCursor("NoSuchCursor")
      assert.is_nil(ok)
      assert.are.equal("cursor shape 'NoSuchCursor' not found. see https://wiki.mudlet.org/w/CursorShapes", err)
      assert.are.equal("OpenHand", label.cursorShape)
      ok, err = label:setCursor(9999)
      assert.is_nil(ok)
      assert.are.equal("cursor shape '9999' not found. see https://doc.qt.io/qt-5/qt.html#CursorShape-enum", err)
      assert.are.equal("OpenHand", label.cursorShape)
    end)

    it("resetCursor puts the shape back to the default", function()
      local label = track(Geyser.Label:new({name = "glsResetCursor", x = 0, y = 0, width = 40, height = 20}))
      label:setCursor("OpenHand")
      label:setCustomCursor(":/icons/mudlet.png")
      label:resetCursor()
      assert.are.equal(0, label.cursorShape)
      assert.are.equal("", label.customCursor)
    end)

    it("setCustomCursor passes the image and hotspot on and remembers it", function()
      -- there is no getter for a label cursor, so spy on the global to see
      -- the hotspot defaults the wrapper fills in; spy.on keeps the real call
      local customCursor = spy.on(_G, "setLabelCustomCursor")
      finally(function() customCursor:revert() end)
      local label = track(Geyser.Label:new({name = "glsCustomCursor", x = 0, y = 0, width = 40, height = 20}))
      label:setCustomCursor(":/icons/mudlet.png", 1, 2)
      assert.spy(customCursor).was.called_with("glsCustomCursor", ":/icons/mudlet.png", 1, 2)
      assert.are.equal(":/icons/mudlet.png", label.customCursor)
      label:setCustomCursor(":/icons/mudlet.png")
      assert.spy(customCursor).was.called_with("glsCustomCursor", ":/icons/mudlet.png", -1, -1)
    end)
  end)

  describe("Geyser.Label:setBackgroundImage", function()
    it("puts the image on the label without touching its stylesheet", function()
      -- there is no getter for a label's background image, so spy on the
      -- global; the stylesheet assertion is what separates this from the
      -- tiled variant below, which works through the stylesheet instead
      local background = spy.on(_G, "setBackgroundImage")
      finally(function() background:revert() end)
      local label = track(Geyser.Label:new({name = "glsBackground", x = 0, y = 0, width = 40, height = 20}))
      label:setStyleSheet("border: 1px solid red;")
      label:setBackgroundImage(":/icons/mudlet.png")
      assert.spy(background).was.called_with("glsBackground", ":/icons/mudlet.png")
      assert.are.equal("border: 1px solid red;", getLabelStyleSheet("glsBackground"))
    end)

    -- packages such as the-two-towers-exits-window clear their images this way
    it("an empty path takes the image away", function()
      local label = track(Geyser.Label:new({name = "glsEmptyPath", x = 0, y = 0, width = 40, height = 20}))
      -- what a label with nothing on it measures depends on its font, which moves to the
      -- application's on the first re-polish, so settle both labels before reading the twin
      createLabel("glsEmptyTwin", 0, 0, 40, 20, 1)
      for _, name in ipairs({"glsEmptyPath", "glsEmptyTwin"}) do
        setLabelStyleSheet(name, getLabelStyleSheet(name))
        setLabelStyleSheet(name, getLabelStyleSheet(name))
      end
      local blank = {getLabelSizeHint("glsEmptyTwin")}
      deleteLabel("glsEmptyTwin")
      local hint = function() return {getLabelSizeHint("glsEmptyPath")} end

      assert.is_true(setBackgroundImage("glsEmptyPath", ":/icons/mudlet.png"))
      assert.are.same({getImageSize(":/icons/mudlet.png")}, hint())
      assert.is_true(setBackgroundImage("glsEmptyPath", ""))
      assert.are.same(blank, hint())

      assert.is_true(label:setBackgroundImage(":/icons/mudlet.png"))
      assert.is_true(label:setBackgroundImage(""))
      assert.are.same(blank, hint())

      -- as setPixmap() did in 5.0.1, the text goes along with the image
      label:echo("words")
      assert.is_true(setBackgroundImage("glsEmptyPath", ""))
      assert.are.equal("", getLabelText("glsEmptyPath"))
      assert.are.same(blank, hint())

      local svgPath = getMudletHomeDir() .. "/empty_path_spec.svg"
      local file = io.open(svgPath, "w")
      file:write([[<svg xmlns="http://www.w3.org/2000/svg" width="30" height="12"><rect width="30" height="12" fill="red"/></svg>]])
      file:close()
      finally(function() os.remove(svgPath) end)
      assert.is_true(setBackgroundImage("glsEmptyPath", svgPath))
      assert.are.same({30, 12}, hint())
      assert.is_true(setBackgroundImage("glsEmptyPath", ""))
      assert.are.same(blank, hint())
    end)

    it("a path that cannot be loaded leaves the image in place", function()
      track(Geyser.Label:new({name = "glsBadPath", x = 0, y = 0, width = 40, height = 20}))
      local imageWidth, imageHeight = getImageSize(":/icons/mudlet.png")
      assert.is_true(setBackgroundImage("glsBadPath", ":/icons/mudlet.png"))
      local ok, err = setBackgroundImage("glsBadPath", getMudletHomeDir() .. "/no-such-image.png")
      assert.is_nil(ok)
      assert.is_string(err)
      assert.are.same({imageWidth, imageHeight}, {getLabelSizeHint("glsBadPath")})
    end)

    it("setTiledBackgroundImage goes through the stylesheet instead", function()
      local label = track(Geyser.Label:new({name = "glsTiled", x = 0, y = 0, width = 40, height = 20}))
      label:setTiledBackgroundImage("/tmp/whatever.png")
      assert.are.equal("background-image: url(/tmp/whatever.png);", getLabelStyleSheet("glsTiled"))
    end)

    it("resetBackgroundImage takes a tiled image away, and only the image", function()
      local label = track(Geyser.Label:new({name = "glsTiledReset", x = 0, y = 0, width = 40, height = 20}))
      setLabelStyleSheet("glsTiledReset", "border: 1px solid red; background-image: url(data:image/png;base64,AAAA); color: blue;")
      assert.is_true(resetBackgroundImage("glsTiledReset"))
      assert.are.equal("border: 1px solid red;  color: blue;", getLabelStyleSheet("glsTiledReset"))

      label:setTiledBackgroundImage(":/icons/mudlet.png")
      assert.is_true(resetBackgroundImage("glsTiledReset"))
      assert.are.equal("", getLabelStyleSheet("glsTiledReset"))
    end)

    it("resetBackgroundImage leaves an image inside a rule of the stylesheet alone", function()
      track(Geyser.Label:new({name = "glsHoverImage", x = 0, y = 0, width = 40, height = 20}))
      local sheet = "QLabel{color: red;} QLabel::hover{background-image: url(hover.png);}"
      setLabelStyleSheet("glsHoverImage", sheet)
      assert.is_true(resetBackgroundImage("glsHoverImage"))
      assert.are.equal(sheet, getLabelStyleSheet("glsHoverImage"))
    end)

    it("resetBackgroundImage passes over comments and quoted text in the stylesheet", function()
      track(Geyser.Label:new({name = "glsCommentedImage", x = 0, y = 0, width = 40, height = 20}))
      setLabelStyleSheet("glsCommentedImage", "/* background-image: url(old.png) */ color: blue; background-image: url(current.png);")
      assert.is_true(resetBackgroundImage("glsCommentedImage"))
      assert.are.equal("/* background-image: url(old.png) */ color: blue; ", getLabelStyleSheet("glsCommentedImage"))

      setLabelStyleSheet("glsCommentedImage", [[background-image: url("image (1); copy.png"); color: blue;]])
      assert.is_true(resetBackgroundImage("glsCommentedImage"))
      assert.are.equal(" color: blue;", getLabelStyleSheet("glsCommentedImage"))

      setLabelStyleSheet("glsCommentedImage", "/* { */ background-image: url(current.png);")
      assert.is_true(resetBackgroundImage("glsCommentedImage"))
      assert.are.equal("/* { */ ", getLabelStyleSheet("glsCommentedImage"))

      -- the '(' in the quotes would otherwise leave the url open
      setLabelStyleSheet("glsCommentedImage", [[background-image: url("a(.png"); color: blue;]])
      assert.is_true(resetBackgroundImage("glsCommentedImage"))
      assert.are.equal(" color: blue;", getLabelStyleSheet("glsCommentedImage"))
    end)

    it("resetBackgroundImage takes the image away whatever case its property is written in", function()
      track(Geyser.Label:new({name = "glsCasedImage", x = 0, y = 0, width = 40, height = 20}))
      setLabelStyleSheet("glsCasedImage", "Background-Image: url(:/icons/mudlet.png); color: blue;")
      assert.is_true(resetBackgroundImage("glsCasedImage"))
      assert.are.equal(" color: blue;", getLabelStyleSheet("glsCasedImage"))

      setLabelStyleSheet("glsCasedImage", "BACKGROUND-IMAGE: url(:/icons/mudlet.png);")
      assert.is_true(resetBackgroundImage("glsCasedImage"))
      assert.are.equal("", getLabelStyleSheet("glsCasedImage"))
    end)

    it("resetBackgroundImage leaves a selector that names background-image alone", function()
      track(Geyser.Label:new({name = "glsImageSelector", x = 0, y = 0, width = 40, height = 20}))
      local sheet = "QLabel#background-image:hover { color: red; }"
      setLabelStyleSheet("glsImageSelector", sheet)
      assert.is_true(resetBackgroundImage("glsImageSelector"))
      assert.are.equal(sheet, getLabelStyleSheet("glsImageSelector"))
    end)

    it("Geyser.Label:resetBackgroundImage takes a tiled image away for good", function()
      local label = track(Geyser.Label:new({name = "glsTiledGeyserReset", x = 0, y = 0, width = 40, height = 20}))
      label:setTiledBackgroundImage(":/icons/mudlet.png")
      assert.is_true(label:resetBackgroundImage())
      -- with no argument, setStyleSheet puts back the sheet the label remembers
      label:setStyleSheet()
      assert.are.equal("", getLabelStyleSheet("glsTiledGeyserReset"))
      assert.are.equal("", label.stylesheet)
    end)

    it("Geyser.Label:resetBackgroundImage keeps the rest of the stylesheet it remembers", function()
      local label = track(Geyser.Label:new({name = "glsRememberedReset", x = 0, y = 0, width = 40, height = 20}))
      label:setStyleSheet("border: 1px solid red; background-image: url(:/icons/mudlet.png);")
      assert.is_true(label:resetBackgroundImage())
      label:setStyleSheet()
      assert.are.equal("border: 1px solid red; ", getLabelStyleSheet("glsRememberedReset"))
    end)

    it("Geyser.Label:resetBackgroundImage does not remember the colour the label's stylesheet was given", function()
      local label = track(Geyser.Label:new({name = "glsColouredReset", x = 0, y = 0, width = 40, height = 20}))
      label:setStyleSheet("border: 1px solid red; background-image: url(:/icons/mudlet.png);")
      setBackgroundColor("glsColouredReset", 255, 0, 0, 255)
      assert.is_true(label:resetBackgroundImage())
      assert.are.equal("border: 1px solid red; ", label.stylesheet)
      assert.are.equal("border: 1px solid red; \nbackground-color: rgba(255, 0, 0, 255);", getLabelStyleSheet("glsColouredReset"))

      label:setStyleSheet("border: 1px solid red;")
      setBackgroundColor("glsColouredReset", 0, 0, 255, 255)
      assert.is_true(label:resetBackgroundImage())
      assert.are.equal("border: 1px solid red;", label.stylesheet)
    end)

    it("Geyser.Label:resetBackgroundImage answers nil and a message for a deleted label", function()
      local label = track(Geyser.Label:new({name = "glsDeletedReset", x = 0, y = 0, width = 40, height = 20}))
      label:delete()
      local ok, err = label:resetBackgroundImage()
      assert.is_nil(ok)
      assert.are.equal("console 'glsDeletedReset' not found", err)
    end)

    it("Geyser.Label:resetBackgroundImage does not apply the stylesheet it remembers to the label", function()
      local label = track(Geyser.Label:new({name = "glsStaleReset", x = 0, y = 0, width = 40, height = 20}))
      label:setStyleSheet("qproperty-text: 'stale'; background-image: url(:/icons/mudlet.png);")
      setLabelStyleSheet("glsStaleReset", "color: red;")
      label:echo("current")
      assert.is_true(label:resetBackgroundImage())
      assert.are.equal("qproperty-text: 'stale'; ", label.stylesheet)
      assert.are.equal("color: red;", getLabelStyleSheet("glsStaleReset"))
      assert.truthy(getLabelText("glsStaleReset"):find("current", 1, true))
    end)

    it("Geyser.Label:resetBackgroundImage takes from the stylesheet it remembers what resetBackgroundImage takes from the label's", function()
      local label = track(Geyser.Label:new({name = "glsResetParity", x = 0, y = 0, width = 40, height = 20}))
      for _, sheet in ipairs({
        "border: 1px solid red; background-image: url(data:image/png;base64,AAAA); color: blue;",
        "QLabel{color: red;} QLabel::hover{background-image: url(hover.png);}",
        "/* background-image: url(old.png) */ color: blue; background-image: url(current.png);",
        [[background-image: url("image (1); copy.png"); color: blue;]],
        "/* { */ background-image: url(current.png);",
        [[background-image: url("a(.png"); color: blue;]],
        [[background-image: url('a\'b.png'); color: blue;]],
        "Background-Image: url(:/icons/mudlet.png); color: blue;",
        "BACKGROUND-IMAGE : url(:/icons/mudlet.png)",
        "QLabel#background-image:hover { color: red; }",
        "background-imagex: foo; color: blue;",
        "color: blue; background-image: url(a.png) /* unterminated",
        "color: blue;background-image:url(a.png);font-size: 12px;",
      }) do
        setLabelStyleSheet("glsResetParity", sheet)
        assert.is_true(resetBackgroundImage("glsResetParity"))
        local expected = getLabelStyleSheet("glsResetParity")
        label.stylesheet = sheet
        assert.is_true(label:resetBackgroundImage())
        assert.are.equal(expected, label.stylesheet, sheet)
      end
    end)
  end)
end)

-- The movie wrappers, the callback registration bookkeeping and the nested
-- label machinery. All three are places where Geyser keeps state of its own
-- alongside the widget's, and the state is what these specs read back: a real
-- mouse is what fires the callbacks and what drives the nest, and Lua cannot
-- make one.
describe("Tests Geyser.Label movies, callbacks and nesting", function()
  local created
  local container
  local gifPath = getMudletHomeDir() .. "/geyser_label_spec.gif"

  local function geometry(name)
    local x, y, width, height = getWindowGeometry(name)
    return {x = x, y = y, width = width, height = height}
  end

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

  -- The smallest animated GIF there is: 1x1 pixels, two frames, a two entry
  -- colour table. Written at run time so that no binary has to be committed.
  local function writeAnimatedGif(path)
    local bytes = {
      0x47, 0x49, 0x46, 0x38, 0x39, 0x61,             -- "GIF89a"
      0x01, 0x00, 0x01, 0x00, 0x80, 0x00, 0x00,       -- 1x1, global colour table of 2
      0x00, 0x00, 0x00, 0xFF, 0xFF, 0xFF,             -- black, white
      0x21, 0xFF, 0x0B,                               -- application extension
      0x4E, 0x45, 0x54, 0x53, 0x43, 0x41, 0x50, 0x45, -- "NETSCAPE"
      0x32, 0x2E, 0x30,                               -- "2.0"
      0x03, 0x01, 0x00, 0x00, 0x00,                   -- loop forever
      0x21, 0xF9, 0x04, 0x00, 0x0A, 0x00, 0x00, 0x00, -- frame 1 control block
      0x2C, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x01, 0x00, 0x00,
      0x02, 0x02, 0x44, 0x01, 0x00,                   -- frame 1: the black pixel
      0x21, 0xF9, 0x04, 0x00, 0x0A, 0x00, 0x00, 0x00, -- frame 2 control block
      0x2C, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x01, 0x00, 0x00,
      0x02, 0x02, 0x4C, 0x01, 0x00,                   -- frame 2: the white pixel
      0x3B,                                           -- trailer
    }
    local characters = {}
    for index, byte in ipairs(bytes) do
      characters[index] = string.char(byte)
    end
    local file = assert(io.open(path, "wb"), "could not write the GIF fixture")
    file:write(table.concat(characters))
    file:close()
  end

  setup(function()
    writeAnimatedGif(gifPath)
  end)

  teardown(function()
    os.remove(gifPath)
  end)

  before_each(function()
    created = {}
    container = track(Geyser.Container:new({name = "glnHost", x = 0, y = 0, width = 600, height = 400}))
  end)

  after_each(function()
    -- doNestShow/doNestLeave arm a timer that closes the nest seconds later,
    -- long after the labels it closes have been deleted
    if Geyser.Label.closeAllTimer then
      killTimer(Geyser.Label.closeAllTimer)
      Geyser.Label.closeAllTimer = nil
    end
    for _, object in ipairs(created) do
      -- the scroll tables are keyed by the label object and outlive it
      Geyser.Label.scrollV[object] = nil
      Geyser.Label.scrollH[object] = nil
      if alive(object) then
        object:delete()
      end
    end
    created = {}
  end)

  describe("Geyser.Label movie wrappers", function()
    local label

    before_each(function()
      label = track(Geyser.Label:new({name = "glnMovie", x = 0, y = 0, width = 60, height = 40}, container))
    end)

    it("setMovie puts the GIF on the label", function()
      assert.is_true(label:setMovie(gifPath))
    end)

    it("setMovie reports a file that is not a movie", function()
      local ok, message = label:setMovie(getMudletHomeDir() .. "/nosuchmovie.gif")
      assert.is_nil(ok)
      assert.is_string(message)
      assert.is_truthy(message:find("no valid movie", 1, true))
    end)

    it("startMovie and pauseMovie drive the movie that was set", function()
      label:setMovie(gifPath)
      assert.is_true(label:startMovie())
      assert.is_true(label:pauseMovie())
      assert.is_true(label:startMovie())
    end)

    it("the movie functions all refuse a label with no movie on it", function()
      local bare = track(Geyser.Label:new({name = "glnNoMovie", x = 0, y = 0, width = 60, height = 40}, container))
      for _, call in ipairs({
        function() return bare:startMovie() end,
        function() return bare:pauseMovie() end,
        function() return bare:setMovieSpeed(200) end,
        function() return bare:setMovieFrame(0) end,
        function() return bare:scaleMovie() end,
      }) do
        local ok, message = call()
        assert.is_nil(ok)
        assert.is_truthy(message:find("no movie found at label 'glnNoMovie'", 1, true))
      end
    end)

    it("setMovieSpeed takes a percentage and refuses anything else", function()
      label:setMovie(gifPath)
      assert.is_true(label:setMovieSpeed(200))
      assert.is_true(label:setMovieSpeed(50))
      assert.has_error(function() label:setMovieSpeed("double") end)
    end)

    it("setMovieFrame reports whether the frame could be reached", function()
      label:setMovie(gifPath)
      assert.is_true(label:setMovieFrame(0))
      -- the fixture has two frames, so this one is out of reach
      assert.is_false(label:setMovieFrame(99))
      assert.has_error(function() label:setMovieFrame("first") end)
    end)

    -- whether the movie is actually being kept at the label's size is not
    -- readable from Lua: the connection scaleMovie(true) makes lives on the
    -- widget and there is no getter for the movie's scaled size
    pending("the movie following the label's size needs a getter for the scaled size")

    it("scaleMovie turns scaling on unless it is explicitly told false", function()
      -- the argument is what carries the meaning and the return value is true
      -- either way, so watch what the wrapper passes on
      local scaling = spy.on(_G, "scaleMovie")
      finally(function() scaling:revert() end)
      label:setMovie(gifPath)

      assert.is_true(label:scaleMovie(false))
      assert.spy(scaling).was.called_with("glnMovie", false)

      assert.is_true(label:scaleMovie(true))
      assert.spy(scaling).was.called_with("glnMovie", true)
    end)

    it("scaleMovie treats anything that is not false as a yes", function()
      local scaling = spy.on(_G, "scaleMovie")
      finally(function() scaling:revert() end)
      label:setMovie(gifPath)

      -- no argument at all, and a nil one, both mean scale
      assert.is_true(label:scaleMovie())
      assert.is_true(label:scaleMovie(nil))
      -- so does something that is not a boolean, rather than raising
      assert.is_true(label:scaleMovie("nonsense"))
      assert.spy(scaling).was.called(3)
      assert.spy(scaling).was_not.called_with("glnMovie", false)
    end)
  end)

  describe("Geyser.Label callback registration", function()
    local label

    before_each(function()
      label = track(Geyser.Label:new({name = "glnCallback", x = 0, y = 0, width = 60, height = 40}, container))
    end)

    -- firing needs a real mouse over a real widget, which the suite has no way
    -- of producing; what is checked here is that the registration reached the
    -- widget and that Geyser remembers it
    pending("the label callbacks firing on a real mouse event needs GUI automation")

    it("remembers the function and the arguments it registered", function()
      local handler = function() end
      label:setClickCallback(handler, "first", 2)
      assert.are.equal(handler, label.clickCallback)
      assert.are.same({"first", 2}, label.clickArgs)
    end)

    it("passes the label name, the function and the arguments straight through", function()
      -- no getter for a registered callback, so spy on the global; spy.on
      -- leaves the real registration in place
      local registration = spy.on(_G, "setLabelClickCallback")
      finally(function() registration:revert() end)
      local handler = function() end
      label:setClickCallback(handler, "first", 2)
      assert.spy(registration).was.called_with("glnCallback", handler, "first", 2)
    end)

    it("registers each kind of callback through its own global", function()
      local handler = function() end
      local globals = {
        setClickCallback = "setLabelClickCallback",
        setDoubleClickCallback = "setLabelDoubleClickCallback",
        setReleaseCallback = "setLabelReleaseCallback",
        setMoveCallback = "setLabelMoveCallback",
        setWheelCallback = "setLabelWheelCallback",
        setOnEnter = "setLabelOnEnter",
        setOnLeave = "setLabelOnLeave",
      }
      -- reverting inside the loop would be skipped by a failing assertion, and
      -- a spy left on a Mudlet global is picked up as the "real" function by
      -- the next spy.on in any later spec file
      local spied = {}
      finally(function()
        for _, global in ipairs(spied) do
          _G[global]:revert()
        end
      end)

      for method, global in pairs(globals) do
        local registration = spy.on(_G, global)
        spied[#spied + 1] = global
        label[method](label, handler, "arg")
        assert.spy(registration).was.called_with("glnCallback", handler, "arg")
      end
    end)

    it("deregisters when it is handed nil instead of a function", function()
      label:setClickCallback(function() end, "first")
      label:setClickCallback(nil)
      assert.is_nil(label.clickCallback)
      assert.are.same({}, label.clickArgs)
    end)

    it("remembers what the other callbacks registered too", function()
      local handler = function() end
      label:setDoubleClickCallback(handler, "d")
      label:setReleaseCallback(handler, "r")
      label:setMoveCallback(handler, "m")
      label:setWheelCallback(handler, "w")
      label:setOnEnter(handler, "e")
      label:setOnLeave(handler, "l")
      assert.are.same({"d"}, label.doubleClickArgs)
      assert.are.same({"r"}, label.releaseArgs)
      assert.are.same({"m"}, label.moveArgs)
      assert.are.same({"w"}, label.wheelArgs)
      assert.are.same({"e"}, label.onEnterArgs)
      assert.are.same({"l"}, label.onLeaveArgs)
      assert.are.equal(handler, label.doubleClickCallback)
      assert.are.equal(handler, label.releaseCallback)
      assert.are.equal(handler, label.moveCallback)
      assert.are.equal(handler, label.wheelCallback)
      assert.are.equal(handler, label.onEnter)
      assert.are.equal(handler, label.onLeave)
    end)

    it("hard-errors on a callback that is neither a function nor nil", function()
      assert.has_error(function() label:setClickCallback(42) end)
      assert.has_error(function() label:setWheelCallback({}) end)
    end)

    it("registers the callbacks the constructor was given", function()
      local built = track(Geyser.Label:new({
        name = "glnConsCallback", x = 0, y = 0, width = 60, height = 40,
        clickCallback = "echo", clickArgs = {"hello"},
        doubleClickCallback = "echo", doubleClickArgs = "hello",
        onEnter = "echo", onEnterArgs = "hello",
      }, container))
      assert.are.equal("echo", built.clickCallback)
      assert.are.same({"hello"}, built.clickArgs)
      assert.are.equal("echo", built.doubleClickCallback)
      assert.are.same({"hello"}, built.doubleClickArgs)
      assert.are.equal("echo", built.onEnter)
      assert.are.same({"hello"}, built.onEnterArgs)
    end)

    it("hands a double-click callback back to the constructor's spelling", function()
      -- the constructor and Geyser.Label:new's re-registration only look at
      -- doubleClickCallback, so a setter that stored any other key would leave
      -- a label that forgets its handler the moment it is rebuilt
      local handler = function() end
      label:setDoubleClickCallback(handler, "a", 2)
      assert.are.equal(handler, label.doubleClickCallback)
      assert.are.same({"a", 2}, label.doubleClickArgs)
      assert.is_nil(label.doubleclickCallback)
      assert.is_nil(label.doubleclickArgs)
    end)
  end)

  describe("Geyser.Label:addChild", function()
    local parent

    before_each(function()
      parent = track(Geyser.Label:new({name = "glnParent", x = 100, y = 100, width = 50, height = 20}, container))
    end)

    it("hands back a hidden nested label that knows its parent", function()
      local child = track(parent:addChild({name = "glnChild", width = 50, height = 20}, container))
      assert.are.equal("nestedLabel", child.type)
      assert.are.equal(parent, child.nestParent)
      assert.is_true(child.hidden)
      assert.is_false(windowVisible("glnChild"))
      assert.are.same({child}, parent.nestedLabels)
    end)

    it("defaults to flying out to the left, laid out vertically", function()
      local child = track(parent:addChild({name = "glnChildDefault", width = 50, height = 20}, container))
      assert.are.equal("L", child.flyDir)
      assert.are.equal("V", child.layoutDir)
    end)

    it("splits layoutDir into a fly direction and a layout axis", function()
      local child = track(parent:addChild({name = "glnChildRH", width = 50, height = 20, layoutDir = "RH"}, container))
      assert.are.equal("R", child.flyDir)
      assert.are.equal("H", child.layoutDir)
    end)

    it("wires the child up so that hovering it opens its own nest", function()
      local child = track(parent:addChild({name = "glnChildHover", width = 50, height = 20}, container))
      assert.are.equal("doNestEnter", child.onEnter)
      assert.are.equal("doNestLeave", child.onLeave)
    end)

    it("keeps the children in the order they were added", function()
      local first = track(parent:addChild({name = "glnChildOne", width = 50, height = 20}, container))
      local second = track(parent:addChild({name = "glnChildTwo", width = 50, height = 20}, container))
      assert.are.same({first, second}, parent.nestedLabels)
    end)

    it("puts a child with an index where the index says", function()
      local first = track(parent:addChild({name = "glnIndexOne", width = 50, height = 20}, container))
      local jumped = track(parent:addChild({name = "glnIndexTwo", width = 50, height = 20, index = 1}, container))
      assert.are.same({jumped, first}, parent.nestedLabels)
    end)

    it("nests a child under a child", function()
      local child = track(parent:addChild({name = "glnGrandParent", width = 50, height = 20}, container))
      local grandChild = track(child:addChild({name = "glnGrandChild", width = 50, height = 20}, container))
      assert.are.equal(child, grandChild.nestParent)
      assert.are.same({grandChild}, child.nestedLabels)
    end)

    it("gives a nestable label the click callback that opens its nest", function()
      local nestable = track(Geyser.Label:new({name = "glnNestable", x = 0, y = 0, width = 50, height = 20, nestable = true}, container))
      assert.are.equal("doNestShow", nestable.clickCallback)
    end)

    it("gives a nestflyout label the hover callback that opens its nest", function()
      local flyout = track(Geyser.Label:new({name = "glnFlyout", x = 0, y = 0, width = 50, height = 20, nestflyout = true}, container))
      assert.are.equal("doNestShow", flyout.onEnter)
    end)
  end)

  describe("Geyser.Label nest display and closing", function()
    local parent, child

    before_each(function()
      parent = track(Geyser.Label:new({name = "glnNestParent", x = 100, y = 100, width = 50, height = 20}, container))
      child = track(parent:addChild({name = "glnNestChild", width = 50, height = 20, layoutDir = "RV"}, container))
    end)

    it("displayNest shows the children and lays them out beside the parent", function()
      parent:displayNest()
      assert.is_true(windowVisible("glnNestChild"))
      -- flyDir R puts the child past the parent's right edge, at its own top
      assert.are.same({x = 150, y = 100, width = 50, height = 20}, geometry("glnNestChild"))
    end)

    it("displayNest stacks a second child below the first", function()
      local second = track(parent:addChild({name = "glnNestChildTwo", width = 50, height = 20, layoutDir = "RV"}, container))
      parent:displayNest()
      assert.is_true(windowVisible("glnNestChildTwo"))
      assert.are.equal(100, geometry("glnNestChild").y)
      assert.are.equal(120, geometry(second.name).y)
    end)

    it("displayNest lays a horizontal nest out sideways instead", function()
      -- two children, because one H child lands on the same pixel as one V
      -- child would: only the second one shows which axis the nest grew along
      local first = track(parent:addChild({name = "glnNestSideways", width = 50, height = 20, layoutDir = "RH"}, container))
      local second = track(parent:addChild({name = "glnNestSidewaysTwo", width = 50, height = 20, layoutDir = "RH"}, container))
      parent:displayNest()

      assert.is_true(windowVisible(first.name))
      assert.is_true(windowVisible(second.name))
      assert.are.same({x = 150, y = 100}, {x = geometry(first.name).x, y = geometry(first.name).y})
      -- along x, where the vertical nest would have gone along y
      assert.are.same({x = 200, y = 100}, {x = geometry(second.name).x, y = geometry(second.name).y})
    end)

    it("closeNestChildren hides the children again", function()
      parent:displayNest()
      closeNestChildren(parent)
      assert.is_false(windowVisible("glnNestChild"))
    end)

    it("closeNestChildren reaches grandchildren too", function()
      local grandChild = track(child:addChild({name = "glnNestGrandChild", width = 50, height = 20}, container))
      parent:displayNest()
      child:displayNest()
      assert.is_true(windowVisible(grandChild.name))

      closeNestChildren(parent)
      assert.is_false(windowVisible("glnNestChild"))
      assert.is_false(windowVisible(grandChild.name))
    end)

    it("hiding the parent closes its open nest", function()
      local grandChild = track(child:addChild({name = "glnHideGrandChild", width = 50, height = 20}, container))
      parent:displayNest()
      child:displayNest()
      parent:hide()
      assert.is_false(windowVisible("glnNestParent"))
      assert.is_false(windowVisible("glnNestChild"))
      assert.is_false(windowVisible(grandChild.name))
    end)

    it("closeNestChildren hides each label of a deep nest once", function()
      local grandChild = track(child:addChild({name = "glnOnceGrandChild", width = 50, height = 20}, container))
      track(grandChild:addChild({name = "glnOnceGreatGrandChild", width = 50, height = 20}, container))
      local hide = spy.on(Geyser.Container, "hide")
      finally(function() hide:revert() end)
      closeNestChildren(parent)
      assert.spy(hide).was.called(3)
    end)

    it("closeNestChildren closes the nest of a label whose hide() is overridden", function()
      local grandChild = track(child:addChild({name = "glnOverrideGrandChild", width = 50, height = 20}, container))
      child.hide = function(self, auto) Geyser.Window.hide(self, auto) end
      parent:displayNest()
      child:displayNest()
      closeNestChildren(parent)
      assert.is_false(windowVisible(grandChild.name))
    end)

    it("a nest hidden along with its container comes back when the container is shown", function()
      parent:displayNest()
      container:hide()
      assert.is_false(windowVisible("glnNestChild"))
      container:show()
      assert.is_true(windowVisible("glnNestParent"))
      assert.is_true(windowVisible("glnNestChild"))
    end)

    it("a nested label outside the container hides and comes back with it", function()
      local outside = track(parent:addChild({name = "glnOutsideChild", width = 50, height = 20}))
      outside:show()
      container:hide()
      assert.is_false(windowVisible(outside.name))
      container:show()
      assert.is_true(windowVisible(outside.name))
    end)

    it("a closed nest stays closed when its container is shown again", function()
      container:hide()
      container:show()
      assert.is_true(windowVisible("glnNestParent"))
      assert.is_false(windowVisible("glnNestChild"))
    end)

    it("a closed nest within a closed nest opens after its container was hidden and shown", function()
      local grandChild = track(child:addChild({name = "glnReopenGrandChild", width = 50, height = 20, layoutDir = "RV"}, container))
      container:hide()
      container:show()
      assert.is_false(windowVisible(grandChild.name))
      parent:displayNest()
      child:displayNest()
      assert.is_true(windowVisible(grandChild.name))
    end)

    it("a nest stays hidden while its parent's container is, when its own container comes back", function()
      local outer = track(Geyser.Container:new({name = "glnOuter", x = 0, y = 0, width = 400, height = 400}))
      local inner = track(Geyser.Container:new({name = "glnInner", x = 0, y = 0, width = 200, height = 200}, outer))
      local owner = track(Geyser.Label:new({name = "glnInnerParent", x = 0, y = 0, width = 50, height = 20}, inner))
      local flyout = track(owner:addChild({name = "glnInnerChild", width = 50, height = 20, layoutDir = "RV"}, outer))
      owner:displayNest()
      inner:hide()
      outer:hide()
      outer:show()
      assert.is_false(windowVisible(flyout.name))
      inner:show()
      assert.is_true(windowVisible(flyout.name))
    end)

    it("hiding a label skips something in its nest that is not a label", function()
      local odd = track(Geyser.Label:new({name = "glnOddNest", x = 0, y = 0, width = 50, height = 20}, container))
      odd.nestedLabels = {"something"}
      assert.has_no.errors(function() odd:hide() end)
      assert.is_false(windowVisible(odd.name))
      odd.nestedLabels = nil
    end)

    it("closeNestChildren does nothing for a label with no nest", function()
      local lonely = track(Geyser.Label:new({name = "glnLonely", x = 0, y = 0, width = 50, height = 20}, container))
      assert.has_no.errors(function() closeNestChildren(lonely) end)
      assert.is_true(windowVisible("glnLonely"))
    end)

    it("closeAllLevels hides every nested label in the container", function()
      local other = track(Geyser.Label:new({name = "glnOtherParent", x = 300, y = 100, width = 50, height = 20}, container))
      local otherChild = track(other:addChild({name = "glnOtherChild", width = 50, height = 20}, container))
      parent:displayNest()
      other:displayNest()

      closeAllLevels(parent)

      assert.is_false(windowVisible("glnNestChild"))
      assert.is_false(windowVisible(otherChild.name))
      -- the parents themselves have no nestParent, so they stay put
      assert.is_true(windowVisible("glnNestParent"))
      assert.is_true(windowVisible(other.name))
    end)

    it("closeNeighbourChildren closes the nests either side of a child", function()
      local sibling = track(parent:addChild({name = "glnSibling", width = 50, height = 20}, container))
      local siblingChild = track(sibling:addChild({name = "glnSiblingChild", width = 50, height = 20}, container))
      parent:displayNest()
      sibling:displayNest()
      assert.is_true(windowVisible(siblingChild.name))

      closeNeighbourChildren(child)

      assert.is_false(windowVisible(siblingChild.name))
    end)

    it("doNestShow opens a closed nest and arms the timer that closes it", function()
      assert.is_false(windowVisible("glnNestChild"))
      doNestShow(parent)
      assert.is_true(windowVisible("glnNestChild"))
      assert.is_number(Geyser.Label.closeAllTimer)
      assert.is_number(remainingTime(Geyser.Label.closeAllTimer))
    end)

    it("doNestShow closes a nest that is already open", function()
      -- it is the click handler of a nestable label, so clicking twice has to
      -- put the nest away again: it always closes everything first and only
      -- reopens when the first child was hidden
      doNestShow(parent)
      assert.is_true(windowVisible("glnNestChild"))
      doNestShow(parent)
      assert.is_false(windowVisible("glnNestChild"))
    end)

    it("doNestShow replaces the timer rather than stacking a second one", function()
      doNestShow(parent)
      local firstTimer = Geyser.Label.closeAllTimer
      doNestShow(parent)
      assert.are_not.equal(firstTimer, Geyser.Label.closeAllTimer)
      assert.is_nil(remainingTime(firstTimer))
    end)

    it("doNestEnter opens the nest of a child that flies out", function()
      local grandChild = track(child:addChild({name = "glnEnterGrandChild", width = 50, height = 20}, container))
      child.flyOut = true
      doNestEnter(child)
      assert.is_true(windowVisible(grandChild.name))
    end)

    it("doNestEnter leaves the nest of a child that does not fly out closed", function()
      local grandChild = track(child:addChild({name = "glnNoFlyGrandChild", width = 50, height = 20}, container))
      child.flyOut = nil
      doNestEnter(child)
      assert.is_false(windowVisible(grandChild.name))
    end)

    it("doNestEnter cancels the timer that would have closed everything", function()
      doNestShow(parent)
      local armed = Geyser.Label.closeAllTimer
      doNestEnter(child)
      assert.is_nil(remainingTime(armed))
    end)

    it("doNestEnter ignores being handed nothing", function()
      assert.has_no.errors(function() doNestEnter(nil) end)
    end)

    it("doNestLeave arms the timer that closes everything", function()
      doNestLeave(child)
      assert.is_number(Geyser.Label.closeAllTimer)
      assert.is_number(remainingTime(Geyser.Label.closeAllTimer))
    end)
  end)

  describe("Geyser.Label:addScrollbars and doNestScroll", function()
    local parent, first, second

    before_each(function()
      parent = track(Geyser.Label:new({name = "glnScrollParent", x = 100, y = 100, width = 50, height = 20}, container))
      first = track(parent:addChild({name = "glnScrollOne", width = 50, height = 20, layoutDir = "RV"}, container))
      second = track(parent:addChild({name = "glnScrollTwo", width = 50, height = 20, layoutDir = "RV"}, container))
    end)

    local function makeScrollbars()
      local bars = Geyser.Label:addScrollbars(parent, "RV")
      track(bars[1])
      track(bars[2])
      Geyser.Label.scrollV[parent] = bars
      finally(function() Geyser.Label.scrollV[parent] = nil end)
      return bars[1], bars[2]
    end

    it("makes a backward and a forward label named after the nest", function()
      local backward, forward = makeScrollbars()
      assert.are.equal("backScrollglnScrollOneRV", backward.name)
      assert.are.equal("forScrollglnScrollOneRV", forward.name)
      assert.are.equal(parent, backward.nestParent)
      assert.are.equal(parent, forward.nestParent)
      assert.are.equal("More...", forward.message)
    end)

    it("sizes the forward scrollbar's reach to the nest it scrolls", function()
      local _, forward = makeScrollbars()
      -- two children in the nest, plus the scroll window's own end marker
      assert.are.equal(3, forward.maxScroll)
    end)

    it("wires both scrollbars up to doNestScroll", function()
      local backward, forward = makeScrollbars()
      assert.are.equal("doNestScroll", backward.clickCallback)
      assert.are.equal("doNestScroll", forward.clickCallback)
      assert.are.equal("doNestEnter", forward.onEnter)
      assert.are.equal("doNestLeave", forward.onLeave)
    end)

    it("doNestScroll moves the window forward when the forward bar is clicked", function()
      local backward, forward = makeScrollbars()
      backward.scroll, forward.scroll, forward.maxScroll = 0, 3, 5

      doNestScroll(forward)

      assert.are.equal(1, backward.scroll)
      assert.are.equal(4, forward.scroll)
    end)

    it("doNestScroll moves the window back when the backward bar is clicked", function()
      local backward, forward = makeScrollbars()
      backward.scroll, forward.scroll, forward.maxScroll = 1, 4, 5

      doNestScroll(backward)

      assert.are.equal(0, backward.scroll)
      assert.are.equal(3, forward.scroll)
    end)

    it("doNestScroll will not scroll back past the first entry", function()
      local backward, forward = makeScrollbars()
      backward.scroll, forward.scroll, forward.maxScroll = 0, 3, 5

      doNestScroll(backward)

      assert.are.equal(0, backward.scroll)
      assert.are.equal(3, forward.scroll, "the window has to keep its size when it hits the top")
    end)

    it("doNestScroll will not scroll on past the last entry", function()
      local backward, forward = makeScrollbars()
      backward.scroll, forward.scroll, forward.maxScroll = 2, 5, 5

      doNestScroll(forward)

      assert.are.equal(2, backward.scroll)
      assert.are.equal(5, forward.scroll)
    end)
  end)
end)

-- The label's font, hyperlink styling and tooltip. Only the tooltip has a
-- getter, so the other two are read back from the object's own bookkeeping and
-- from what the wrapper handed the global - which is where Geyser's own
-- default of an underline unless one is refused lives.
describe("Tests Geyser.Label font, link style and tooltip", function()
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

  describe("Geyser.Label:setFont", function()
    local label

    before_each(function()
      label = track(Geyser.Label:new({name = "glfFont", x = 0, y = 0, width = 200, height = 50}))
      label:echo("some text")
    end)

    it("puts the family into the markup and remembers it", function()
      -- Ubuntu Mono ships with Mudlet, so it is available on every platform
      label:setFont("Ubuntu Mono")
      assert.are.equal("Ubuntu Mono", label.font)
      assert.is_truthy(getLabelText("glfFont"):find('<font face ="Ubuntu Mono">', 1, true))
    end)

    it("takes the family back out again when it is given an empty string", function()
      label:setFont("Ubuntu Mono")
      label:setFont("")
      assert.are.equal("", label.font)
      assert.is_nil(getLabelText("glfFont"):find("<font face", 1, true))
    end)

    it("reports success when the font is installed", function()
      assert.is_true(label:setFont("Ubuntu Mono"))
    end)

    it("takes a \"Family Style\" name the way every other window does", function()
      assert.is_true(label:setFont("Ubuntu Mono Bold"))
      -- the style is the weight the widget is given, not part of the family
      assert.are.equal("Ubuntu Mono", label.font)
      assert.are.equal("Ubuntu Mono", getFont("glfFont"))
    end)

    it("says so rather than raising when the font is not a string", function()
      label:setFont("Ubuntu Mono")
      local ok, err
      assert.has_no.errors(function() ok, err = label:setFont(12) end)
      assert.is_nil(ok)
      assert.is_truthy(tostring(err):find("font must be a string", 1, true))
      assert.are.equal("Ubuntu Mono", label.font)
    end)

    it("matches an installed family ignoring case and remembers its real name", function()
      assert.is_true(label:setFont("ubuntu mono"))
      assert.are.equal("Ubuntu Mono", label.font)
      assert.is_truthy(getLabelText("glfFont"):find('<font face ="Ubuntu Mono">', 1, true))
    end)

    it("warns but still takes a family the font database does not list", function()
      label:setFont("Ubuntu Mono")
      local debugMessage = spy.on(_G, "debugc")
      finally(function() debugMessage:revert() end)
      local ok, err
      assert.has_no.errors(function() ok, err = label:setFont("No Such Font At All") end)
      assert.is_true(ok)
      assert.is_nil(err)
      assert.spy(debugMessage).was.called()
      assert.is_truthy(debugMessage.calls[#debugMessage.calls].vals[1]:find("No Such Font At All", 1, true))
      -- the database leaves out names the platform still resolves, so the name
      -- goes into the <font face> that every echo() wraps the text in and Qt
      -- gets to pick what it draws it with
      assert.are.equal("No Such Font At All", label.font)
      assert.is_truthy(getLabelText("glfFont"):find('<font face ="No Such Font At All">', 1, true))
    end)

    it("does not raise when the constructor is handed a font that is not a string", function()
      local built
      assert.has_no.errors(function() built = track(Geyser.Label:new({name = "glfFontNotAString", x = 0, y = 60, width = 200, height = 50, font = 12})) end)
      assert.is_truthy(built)
      -- the refused constraint must not be left to reach the markup, where
      -- string.format would put the bare number in the <font face>
      assert.are.equal("", built.font)
      assert.is_nil(getLabelText("glfFontNotAString"):find("<font face", 1, true))
    end)

    it("normalises a font constraint that is present but false", function()
      -- false is a font that is not a string like any other, so it has to leave the
      -- same empty string behind - not itself, which no reader of .font expects
      local built = track(Geyser.Label:new({name = "glfFontFalse", x = 0, y = 240, width = 200, height = 50, font = false}))
      assert.are.equal("", built.font)
      assert.is_nil(getLabelText("glfFontFalse"):find("<font face", 1, true))
    end)

    it("takes the font of a label used as a prototype", function()
      local prototype = track(Geyser.Label:new({name = "glfPrototype", x = 0, y = 120, width = 200, height = 50}))
      prototype:setFont("Ubuntu Mono")
      local child = track(prototype:new({name = "glfPrototypeChild", x = 0, y = 180, width = 200, height = 50}))
      -- inherited through the prototype, the font reaches the markup but was never
      -- set on the child's own widget, so getFont() still reports the default
      assert.are.equal("Ubuntu Mono", child.font)
      assert.is_truthy(getLabelText("glfPrototypeChild"):find('<font face ="Ubuntu Mono">', 1, true))
      assert.are_not.equal("Ubuntu Mono", getFont("glfPrototypeChild"))
    end)

    it("keeps a child's own font off the label it was cloned from", function()
      local prototype = track(Geyser.Label:new({name = "glfOwnPrototype", x = 0, y = 300, width = 200, height = 50}))
      prototype:setFont("Ubuntu Mono")
      local child = track(prototype:new({name = "glfOwnChild", x = 0, y = 360, width = 200, height = 50, font = "Bitstream Vera Sans Mono"}))
      -- an own field on the child, so writing it must not reach through to the
      -- prototype and re-font every other label cloned from it
      assert.are.equal("Bitstream Vera Sans Mono", child.font)
      assert.are.equal("Ubuntu Mono", prototype.font)
    end)
  end)

  describe("Geyser.Label:setLinkStyle/resetLinkStyle/clearVisitedLinks", function()
    local label

    before_each(function()
      label = track(Geyser.Label:new({name = "glfLink", x = 0, y = 0, width = 200, height = 50}))
    end)

    -- there is no getter for a label's link styling, so what the wrapper hands
    -- the global is the observable part; spy.on keeps the real call
    it("underlines links unless it is told not to", function()
      local linkStyle = spy.on(_G, "setLinkStyle")
      finally(function() linkStyle:revert() end)

      label:setLinkStyle("cyan", "purple")
      assert.spy(linkStyle).was.called_with("glfLink", "cyan", "purple", true)

      label:setLinkStyle("cyan", "purple", false)
      assert.spy(linkStyle).was.called_with("glfLink", "cyan", "purple", false)
    end)

    it("reaches the label without raising", function()
      assert.has_no.errors(function()
        label:setLinkStyle("#00ffff", "#ff00ff")
        label:clearVisitedLinks()
        label:resetLinkStyle()
      end)
    end)

    it("stays quiet about a label that is no longer there", function()
      -- the globals underneath answer nil and a message for a label they cannot
      -- find, and a wrapper that raised on it would take a script down for a
      -- widget it had already deleted
      local gone = track(Geyser.Label:new({name = "glfLinkGone", x = 0, y = 0, width = 40, height = 20}))
      gone:delete()
      assert.has_no.errors(function()
        gone:setLinkStyle("cyan", "purple")
        gone:resetLinkStyle()
        gone:clearVisitedLinks()
      end)
    end)

    -- getLabelText() answers with the text after the styling pass has rewritten
    -- it, which is the only readable trace the injected colour leaves
    it("colours an anchor whichever whitespace follows its tag name", function()
      label:setLinkStyle("#00ffff", "#ff00ff")

      label:echo([[<a href='https://example.com'>go</a>]])
      assert.is_truthy(getLabelText("glfLink"):find("#00ffff", 1, true))

      label:echo("<a\nhref='https://example.com'>go</a>")
      assert.is_truthy(getLabelText("glfLink"):find("#00ffff", 1, true))
    end)

    it("leaves a Lua command link holding quotes intact, and resetLinkStyle takes the colour away again", function()
      setLinkStyle("glfLink", "#00ffff", "#ff00ff")
      echo("glfLink", [[<a href="myFunction('arg')">go</a>]])
      assert.are.equal([[<a href="myFunction('arg')" style="color: #00ffff;">go</a>]], getLabelText("glfLink"))
      echo("glfLink", [[<a href='myFunction("arg")'>go</a>]])
      assert.are.equal([[<a href='myFunction("arg")' style="color: #00ffff;">go</a>]], getLabelText("glfLink"))

      resetLinkStyle("glfLink")
      assert.are.equal([[<a href='myFunction("arg")'>go</a>]], getLabelText("glfLink"))
    end)

    it("does not grow a text that is styled again", function()
      setLinkStyle("glfLink", "#00ffff", "#ff00ff")
      echo("glfLink", [[<a href="plain()">go</a>]])
      local styled = getLabelText("glfLink")
      for _ = 1, 3 do
        echo("glfLink", getLabelText("glfLink"))
      end
      assert.are.equal(styled, getLabelText("glfLink"))
    end)

    it("takes away the styling of a text that was styled again, even one added to", function()
      setLinkStyle("glfLink", "#00ffff", "#ff00ff")
      echo("glfLink", [[<a href="plain()">go</a>]])
      echo("glfLink", getLabelText("glfLink") .. " and more")
      resetLinkStyle("glfLink")
      assert.are.equal([[<a href="plain()">go</a> and more]], getLabelText("glfLink"))
    end)

    it("styles the links a label already shows", function()
      echo("glfLink", [[<a href="plain()">go</a>]])
      setLinkStyle("glfLink", "#00ffff", "#ff00ff")
      assert.are.equal([[<a href="plain()" style="color: #00ffff;">go</a>]], getLabelText("glfLink"))
    end)

    it("keeps a link color the script wrote itself when resetLinkStyle takes the label's one away", function()
      local own = [[<a href="plain()" style="color: #00ffff;">go</a>]]
      echo("glfLink", own)
      setLinkStyle("glfLink", "#00ffff", "#ff00ff")
      resetLinkStyle("glfLink")
      assert.are.equal(own, getLabelText("glfLink"))
    end)

    it("keeps a link color the script wrote itself that matches a link color the label no longer uses", function()
      setLinkStyle("glfLink", "#00ffff", "#ff00ff")
      echo("glfLink", [[<a href="plain()">go</a>]])
      setLinkStyle("glfLink", "#ffff00", "#ff00ff")
      local own = [[<a href="plain()" style="color: #00ffff;">go</a>]]
      echo("glfLink", own)
      resetLinkStyle("glfLink")
      assert.are.equal(own, getLabelText("glfLink"))
    end)

    it("styles over a link's own style and gives it back on resetLinkStyle", function()
      local own = [[<a href="plain()" style="color: #00ffff;">go</a>]]
      echo("glfLink", own)
      setLinkStyle("glfLink", "#00ffff", "#ff00ff", false)
      assert.are.equal([[<a href="plain()" style="color: #00ffff; text-decoration: none;">go</a>]], getLabelText("glfLink"))
      resetLinkStyle("glfLink")
      assert.are.equal(own, getLabelText("glfLink"))
    end)

    it("replaces a link's own style without leaving a space behind", function()
      setLinkStyle("glfLink", "#00ffff", "#ff00ff")
      echo("glfLink", [[<a href="a()" style="font-weight:bold">x</a>]])
      assert.are.equal([[<a href="a()" style="color: #00ffff;">x</a>]], getLabelText("glfLink"))
    end)

    it("keeps a link color the script wrote itself on a link the label did not style", function()
      setLinkStyle("glfLink", "#00ffff", "#ff00ff")
      echo("glfLink", [[<a href="a()">x</a>]])
      local own = [[<a href="b()" style="color: #00ffff;">y</a>]]
      echo("glfLink", own)
      resetLinkStyle("glfLink")
      assert.are.equal(own, getLabelText("glfLink"))
    end)

    it("keeps a link color the script wrote itself after a picture took the place of the text", function()
      local png = getMudletHomeDir() .. "/glfLink_spec.png"
      local file = io.open(png, "wb")
      file:write("\137\80\78\71\13\10\26\10\0\0\0\13\73\72\68\82\0\0\0\1\0\0\0\1\8\2\0\0\0\144\119\83\222\0\0\0\12\73\68\65\84\120\156\99\248\207\192\0\0\3\1\1\0\201\254\146\239\0\0\0\0\73\69\78\68\174\66\96\130")
      file:close()
      finally(function() os.remove(png) end)
      setLinkStyle("glfLink", "#00ffff", "")
      echo("glfLink", [[<a href="a()">a</a>]])
      assert.is_true(setBackgroundImage("glfLink", png))
      resetLinkStyle("glfLink")
      -- the same tag the label wrote for the text the picture took the place of
      local own = [[<a href="a()" style="color: #00ffff;">a</a>]]
      echo("glfLink", own)
      assert.are.equal(own, getLabelText("glfLink"))
    end)

    it("does not take a data-style attribute for the link's style", function()
      setLinkStyle("glfLink", "#00ffff", "")
      echo("glfLink", [[<a href="x()" data-style="big">x</a>]])
      assert.are.equal([[<a href="x()" style="color: #00ffff;" data-style="big">x</a>]], getLabelText("glfLink"))
      echo("glfLink", [[<a href="a()">a</a>]])
      local own = [[<a href="x()" data-style="color: #00ffff;">x</a>]]
      echo("glfLink", own)
      resetLinkStyle("glfLink")
      assert.are.equal(own, getLabelText("glfLink"))
    end)

    it("gives links read back in another order back as they were written", function()
      setLinkStyle("glfLink", "#00ffff", "")
      echo("glfLink", [[<a href="a()">A</a> <a href="b()">B</a>]])
      echo("glfLink", [[<a href="b()" style="color: #00ffff;">B</a> <a href="a()" style="color: #00ffff;">A</a>]])
      resetLinkStyle("glfLink")
      assert.are.equal([[<a href="b()">B</a> <a href="a()">A</a>]], getLabelText("glfLink"))
    end)

    it("replaces a link's own style written straight after the href", function()
      setLinkStyle("glfLink", "#00ffff", "")
      echo("glfLink", [[<a href="x()"style="color:red">x</a>]])
      assert.are.equal([[<a href="x()" style="color: #00ffff;">x</a>]], getLabelText("glfLink"))
    end)

    it("replaces every style a link has of its own", function()
      setLinkStyle("glfLink", "#00ffff", "")
      echo("glfLink", [[<a href="a()" style="x" style="color:red" title="t">go</a>]])
      assert.are.equal([[<a href="a()" style="color: #00ffff;" title="t">go</a>]], getLabelText("glfLink"))
    end)

    it("does not take a style= inside a value it cannot read for the link's style", function()
      setLinkStyle("glfLink", "#00ffff", "")
      echo("glfLink", [[<a href="a()" title=a"b style=c">go</a>]])
      assert.are.equal([[<a href="a()" style="color: #00ffff;" title=a"b style=c">go</a>]], getLabelText("glfLink"))
    end)

    it("gives a link split by whitespace back as it was written", function()
      setLinkStyle("glfLink", "#00ffff", "#ff00ff")
      echo("glfLink", "<a\nhref='x()'>go</a>")
      echo("glfLink", getLabelText("glfLink"))
      resetLinkStyle("glfLink")
      assert.are.equal("<a\nhref='x()'>go</a>", getLabelText("glfLink"))
    end)

    it("does not let a quote in a link color write attributes into the links", function()
      echo("glfLink", [[<a href="a()">a</a>]])
      setLinkStyle("glfLink", 'red" x="', "")
      assert.is_falsy(getLabelText("glfLink"):find([[" x="]], 1, true))
      echo("glfLink", getLabelText("glfLink"))
      resetLinkStyle("glfLink")
      assert.are.equal([[<a href="a()">a</a>]], getLabelText("glfLink"))
    end)

    pending("Geyser.Label:setLinkStyle reporting whether the styling reached the label - the three wrappers discard the nil and error message their global answers with, and Mudlet has no link style getter")
  end)

  describe("Geyser.Label:setToolTip/resetToolTip", function()
    local label

    before_each(function()
      label = track(Geyser.Label:new({name = "glfToolTip", x = 0, y = 0, width = 200, height = 50}))
    end)

    it("puts the text on the widget and remembers it", function()
      assert.are.equal("", getLabelToolTip("glfToolTip"))
      label:setToolTip("what this does")
      assert.are.equal("what this does", getLabelToolTip("glfToolTip"))
      assert.are.equal("what this does", label.toolTip)
      label:setToolTip("and now this")
      assert.are.equal("and now this", getLabelToolTip("glfToolTip"))
    end)

    it("defaults the duration to ten seconds", function()
      -- the duration is not part of what getLabelToolTip reports, so the
      -- default Geyser fills in is watched on the way to the global
      local toolTip = spy.on(_G, "setLabelToolTip")
      finally(function() toolTip:revert() end)

      label:setToolTip("what this does")
      assert.are.equal(10, label.toolTipDuration)
      assert.spy(toolTip).was.called_with("glfToolTip", "what this does", 10)

      label:setToolTip("and now this", 3)
      assert.are.equal(3, label.toolTipDuration)
      assert.spy(toolTip).was.called_with("glfToolTip", "and now this", 3)
    end)

    it("takes the tooltip off the widget again on reset", function()
      label:setToolTip("temporary", 1)
      assert.are.equal("temporary", getLabelToolTip("glfToolTip"))

      label:resetToolTip()

      assert.are.equal("", getLabelToolTip("glfToolTip"))
      assert.is_nil(label.toolTip)
      assert.is_nil(label.toolTipDuration)
    end)

    it("takes the tooltip the constructor was given", function()
      local built = track(Geyser.Label:new({
        name = "glfToolTipCons", x = 0, y = 0, width = 40, height = 20,
        toolTip = "from the constructor", toolTipDuration = 7,
      }))
      -- the constraint copy alone would leave toolTip looking right, so the
      -- widget is what says the constructor applied it
      assert.are.equal("from the constructor", getLabelToolTip("glfToolTipCons"))
      assert.are.equal("from the constructor", built.toolTip)
      assert.are.equal(7, built.toolTipDuration)
    end)
  end)

  describe("Geyser.Label:setAccessibleName", function()
    it("names the label for screen readers and remembers it", function()
      local label = track(Geyser.Label:new({name = "glfAccessibleName", x = 0, y = 0, width = 200, height = 50, message = "icon"}))
      label:setAccessibleName("Open the map")
      assert.are.equal("Open the map", getLabelAccessibleName("glfAccessibleName"))
      assert.are.equal("Open the map", label.accessibleName)
    end)

    it("says why the label refused a role", function()
      local label = track(Geyser.Label:new({name = "glfAccessibleRoleReason", x = 0, y = 0, width = 200, height = 50}))
      local ok, err = label:setAccessibleRole("slider")
      assert.is_nil(ok)
      assert.is_truthy(err:find("'slider' is not a valid role", 1, true))
      assert.is_true(label:setAccessibleRole("button"))
    end)

    it("keeps the name it had when the label refuses a new one", function()
      local label = track(Geyser.Label:new({name = "glfAccessibleNameRefused", x = 0, y = 0, width = 200, height = 50}))
      label:setAccessibleName("Open the map")
      deleteLabel("glfAccessibleNameRefused")
      local ok, err = label:setAccessibleName("Close the map")
      assert.is_nil(ok)
      assert.is_truthy(err:find("glfAccessibleNameRefused", 1, true))
      assert.are.equal("Open the map", label.accessibleName)
    end)

    it("is given the name when created with one", function()
      track(Geyser.Label:new({name = "glfAccessibleNameAtStart", x = 0, y = 0, width = 200, height = 50, accessibleName = "Close"}))
      assert.are.equal("Close", getLabelAccessibleName("glfAccessibleNameAtStart"))
    end)

    it("is still built in full when the constructor is given a name that is not a string", function()
      local label = track(Geyser.Label:new({name = "glfAccessibleNameNotString", x = 0, y = 0, width = 200, height = 50, message = "icon", accessibleName = {}, stylesheet = "color: red;"}))
      assert.is_nil(label.accessibleName)
      assert.are.equal("icon", getLabelAccessibleName("glfAccessibleNameNotString"))
      assert.are.equal("color: red;", getLabelStyleSheet("glfAccessibleNameNotString"))
    end)

    it("takes a number as the name, as setLabelAccessibleName does", function()
      local label = track(Geyser.Label:new({name = "glfAccessibleNameNumber", x = 0, y = 0, width = 200, height = 50, accessibleName = 42}))
      assert.are.equal("42", getLabelAccessibleName("glfAccessibleNameNumber"))
      assert.are.equal(42, label.accessibleName)
    end)
  end)

  describe("Geyser.Label:setAccessibleRole", function()
    it("sets the role and remembers it", function()
      local label = track(Geyser.Label:new({name = "glfAccessibleRole", x = 0, y = 0, width = 200, height = 50}))
      label:setClickCallback(function() end)
      label:setAccessibleRole("text")
      assert.are.equal("text", getLabelAccessibleRole("glfAccessibleRole"))
      assert.are.equal("text", label.accessibleRole)
      label:setAccessibleRole("")
      assert.are.equal("button", getLabelAccessibleRole("glfAccessibleRole"))
    end)

    it("is given the role when created with one", function()
      track(Geyser.Label:new({name = "glfAccessibleRoleAtStart", x = 0, y = 0, width = 200, height = 50, accessibleRole = "button"}))
      assert.are.equal("button", getLabelAccessibleRole("glfAccessibleRoleAtStart"))
    end)

    it("is still built in full when the constructor is given a role that is not a string", function()
      local label = track(Geyser.Label:new({name = "glfAccessibleRoleNotString", x = 0, y = 0, width = 200, height = 50, accessibleRole = true, stylesheet = "color: red;"}))
      assert.is_nil(label.accessibleRole)
      assert.are.equal("text", getLabelAccessibleRole("glfAccessibleRoleNotString"))
      assert.are.equal("color: red;", getLabelStyleSheet("glfAccessibleRoleNotString"))
    end)
  end)

  describe("Geyser.Label:setLiveRegion", function()
    it("sets the live region and remembers it, keeping it when refused", function()
      local label = track(Geyser.Label:new({name = "glfLiveRegion", x = 0, y = 0, width = 200, height = 50}))
      label:setLiveRegion("assertive")
      assert.are.equal("assertive", getLabelLiveRegion("glfLiveRegion"))
      assert.are.equal("assertive", label.liveRegion)
      local ok, err = label:setLiveRegion("loud")
      assert.is_nil(ok)
      assert.is_truthy(err:find("'loud' is not a valid live region", 1, true))
      assert.are.equal("assertive", label.liveRegion)
    end)

    it("does not keep a live region the constructor was given and the label refused", function()
      local label = track(Geyser.Label:new({name = "glfLiveRegionRefused", x = 0, y = 0, width = 200, height = 50, liveRegion = "loud"}))
      assert.is_nil(label.liveRegion)
      assert.are.equal("off", getLabelLiveRegion("glfLiveRegionRefused"))
    end)

    it("is still built in full when the constructor is given a live region that is not a string", function()
      local label = track(Geyser.Label:new({name = "glfLiveRegionNotString", x = 0, y = 0, width = 200, height = 50, liveRegion = true, stylesheet = "color: red;"}))
      assert.is_nil(label.liveRegion)
      assert.are.equal("off", getLabelLiveRegion("glfLiveRegionNotString"))
      assert.are.equal("color: red;", getLabelStyleSheet("glfLiveRegionNotString"))
    end)

    it("is still built in full when the constructor is given a live region that is a number", function()
      local label = track(Geyser.Label:new({name = "glfLiveRegionNumber", x = 0, y = 0, width = 200, height = 50, liveRegion = 1, stylesheet = "color: red;"}))
      assert.is_nil(label.liveRegion)
      assert.are.equal("off", getLabelLiveRegion("glfLiveRegionNumber"))
      assert.are.equal("color: red;", getLabelStyleSheet("glfLiveRegionNumber"))
    end)

    it("is given the live region when created with one", function()
      track(Geyser.Label:new({name = "glfLiveRegionAtStart", x = 0, y = 0, width = 200, height = 50, liveRegion = "polite"}))
      assert.are.equal("polite", getLabelLiveRegion("glfLiveRegionAtStart"))
    end)
  end)
end)

-- The right click menu. Its items are nested labels registered at the top of
-- Geyser rather than under the label that owns the menu, so the block sweeps
-- everything it added rather than relying on the host label's delete.
describe("Tests Geyser.Label right click menus", function()
  local label
  local topLevelBefore

  local function newTopLevelObjects()
    local new = {}
    for name in pairs(Geyser.windowList) do
      if not topLevelBefore[name] then
        new[#new + 1] = name
      end
    end
    return new
  end

  local function menuItem(name)
    local item = label:findMenuElement(name)
    assert.is_not_nil(item, "there is no menu item called " .. name)
    return item
  end

  local function menuOrder()
    local names = {}
    for index, item in ipairs(label.rightClickMenu.nestedLabels) do
      names[index] = item.menuName
    end
    return names
  end

  before_each(function()
    topLevelBefore = {}
    for name in pairs(Geyser.windowList) do
      topLevelBefore[name] = true
    end
    label = Geyser.Label:new({name = "glmHost", x = 10, y = 10, width = 100, height = 30})
    label:createRightClickMenu({MenuItems = {"First", "Second", "Third"}})
  end)

  after_each(function()
    -- doNestShow arms a timer that closes the nest seconds later, long after
    -- the labels it closes have been deleted
    if Geyser.Label.closeAllTimer then
      killTimer(Geyser.Label.closeAllTimer)
      Geyser.Label.closeAllTimer = nil
    end
    if label and Geyser.windowList.glmHost == label then
      label:delete()
    end
    label = nil
    for _, name in ipairs(newTopLevelObjects()) do
      local object = Geyser.windowList[name]
      if object then
        Geyser.Label.scrollV[object] = nil
        Geyser.Label.scrollH[object] = nil
        object:delete()
      end
    end
  end)

  describe("Geyser.Label:createRightClickMenu/createMenuItems", function()
    it("makes a nestable menu label and hangs it off a right click", function()
      local menu = label.rightClickMenu
      assert.are.equal("glmHostrightClickMenu", menu.name)
      assert.are.equal(label, menu.container)
      assert.are.equal(Geyser.Label.onRightClick, label.clickCallback)
      -- a screen reader's press is a left click, which opens no menu
      assert.are.equal("text", getLabelAccessibleRole(label.name))
      -- the menu itself is a nestable label of no size, so only its items show
      assert.are.equal(0, menu:get_width())
      assert.are.equal(0, menu:get_height())
    end)

    it("still marks a label as text after it refused a role", function()
      local other = Geyser.Label:new({name = "glmRefusedRole", x = 0, y = 0, width = 100, height = 30})
      other:setAccessibleRole("slider")
      assert.is_nil(other.accessibleRole)
      other:createRightClickMenu({MenuItems = {"Only"}})
      assert.are.equal("text", getLabelAccessibleRole("glmRefusedRole"))
    end)

    it("does not keep a role the constructor was given and the label refused", function()
      local debugMessage = spy.on(_G, "debugc")
      finally(function() debugMessage:revert() end)
      local other = Geyser.Label:new({name = "glmConstructorRefusedRole", x = 0, y = 0, width = 100, height = 30, accessibleRole = "slider"})
      assert.is_nil(other.accessibleRole)
      assert.is_truthy(debugMessage.calls[#debugMessage.calls].vals[1]:find("'slider' is not a valid role", 1, true))
      other:createRightClickMenu({MenuItems = {"Only"}})
      assert.are.equal("text", getLabelAccessibleRole("glmConstructorRefusedRole"))
    end)

    it("makes a label text again when its release callback is cleared", function()
      local other = Geyser.Label:new({name = "glmReleaseCleared", x = 0, y = 0, width = 100, height = 30})
      other:createRightClickMenu({MenuItems = {"Only"}})
      other:setReleaseCallback(function() end)
      other:setReleaseCallback(nil)
      assert.are.equal("text", getLabelAccessibleRole("glmReleaseCleared"))
    end)

    it("leaves a label with a release callback from before the menu a button", function()
      local other = Geyser.Label:new({name = "glmReleaseFirst", x = 0, y = 0, width = 100, height = 30})
      other:setReleaseCallback(function() end)
      other:createRightClickMenu({MenuItems = {"Only"}})
      assert.are.equal("button", getLabelAccessibleRole("glmReleaseFirst"))
    end)

    it("makes a label with a release callback as well a button", function()
      local other = Geyser.Label:new({name = "glmReleaseCallback", x = 0, y = 0, width = 100, height = 30})
      other:createRightClickMenu({MenuItems = {"Only"}})
      other:setReleaseCallback(function() end)
      assert.are.equal("button", getLabelAccessibleRole("glmReleaseCallback"))
    end)

    it("leaves a label whose role was set to automatic as text", function()
      local other = Geyser.Label:new({name = "glmAutomaticRole", x = 0, y = 0, width = 100, height = 30, accessibleRole = ""})
      other:createRightClickMenu({MenuItems = {"Only"}})
      assert.are.equal("text", getLabelAccessibleRole("glmAutomaticRole"))
    end)

    it("makes a menu label a button when a script gives it a click callback of its own", function()
      local other = Geyser.Label:new({name = "glmOwnClick", x = 0, y = 0, width = 100, height = 30})
      other:createRightClickMenu({MenuItems = {"Only"}})
      other:setClickCallback(function(event)
        other:onRightClick(event)
      end)
      assert.are.equal("button", getLabelAccessibleRole("glmOwnClick"))
    end)

    it("decides a menu label's role by the menu rule again when the role is set back to automatic", function()
      local other = Geyser.Label:new({name = "glmBackToAutomatic", x = 0, y = 0, width = 100, height = 30})
      other:createRightClickMenu({MenuItems = {"Only"}})
      assert.is_true(other:setAccessibleRole("button"))
      assert.are.equal("button", getLabelAccessibleRole("glmBackToAutomatic"))
      assert.is_true(other:setAccessibleRole(""))
      assert.are.equal("text", getLabelAccessibleRole("glmBackToAutomatic"))
    end)

    it("keeps a role a script chose through the menu and its release callback", function()
      local other = Geyser.Label:new({name = "glmChosenRole", x = 0, y = 0, width = 100, height = 30, accessibleRole = "button"})
      other:createRightClickMenu({MenuItems = {"Only"}})
      assert.are.equal("button", getLabelAccessibleRole("glmChosenRole"))
      other:setReleaseCallback(function() end)
      other:setReleaseCallback(nil)
      assert.are.equal("button", getLabelAccessibleRole("glmChosenRole"))
    end)

    it("makes one hidden item per entry, in order", function()
      assert.are.same({"First", "Second", "Third"}, menuOrder())
      for _, name in ipairs({"First", "Second", "Third"}) do
        local item = menuItem(name)
        assert.are.equal("glmHostrightClickMenu" .. name, item.name)
        assert.is_true(item.hidden)
        assert.is_truthy(getLabelText(item.name):find(name, 1, true))
      end
    end)

    it("takes the default width, height and format from the menu", function()
      local item = menuItem("First")
      assert.are.equal(140, item:get_width())
      assert.are.equal(25, item:get_height())
      assert.is_truthy(getLabelText(item.name):find('align="center"', 1, true))
      assert.is_truthy(getLabelText(item.name):find("font%-size: 10pt"))
    end)

    it("takes the width, height and format it is given instead", function()
      local other = Geyser.Label:new({name = "glmSized", x = 0, y = 0, width = 100, height = 30})
      other:createRightClickMenu({MenuItems = {"Only"}, MenuWidth = 80, MenuHeight = 40, MenuFormat = "l16"})
      local item = other:findMenuElement("Only")
      assert.are.equal(80, item:get_width())
      assert.are.equal(40, item:get_height())
      assert.is_truthy(getLabelText(item.name):find("font%-size: 16pt"))
    end)

    it("nests a submenu under the item before it", function()
      local other = Geyser.Label:new({name = "glmNested", x = 0, y = 0, width = 100, height = 30})
      other:createRightClickMenu({MenuItems = {"Parent", {"Child"}, "Sibling"}})
      local parent = other:findMenuElement("Parent")
      local child = other:findMenuElement("Parent.Child")
      assert.is_not_nil(child)
      assert.is_true(parent.isParent)
      assert.are.equal(parent, child.nestParent)
      -- the child is not one of the top level menu's own entries
      assert.is_nil(other:findMenuElement("Child"))
    end)
  end)

  describe("Geyser.Label:findMenuElement", function()
    it("says what it could not find", function()
      local item, message = label:findMenuElement("Nowhere")
      assert.is_nil(item)
      assert.is_truthy(message:find("Couldn't find menu element Nowhere", 1, true))
    end)

    it("hands back nothing at all when it is given no name", function()
      assert.is_nil(label:findMenuElement())
    end)

    it("hands back a nested item's own submenu when it is asked for a parent", function()
      local other = Geyser.Label:new({name = "glmFindParent", x = 0, y = 0, width = 100, height = 30})
      other:createRightClickMenu({MenuItems = {"A", {"B", {"C"}}}})

      local element, submenu = other:findMenuElement("A.B", other.rightClickMenu, true)

      -- the submenu hanging off B, not the submenu B is itself listed in
      assert.are.same({"C"}, submenu)
      assert.are.equal(other:findMenuElement("A.B"), element)
    end)

    it("names an item for the parent it sits in, not for its whole path", function()
      -- this is what makes an item added under "A.B" answer to "B.D", and it is
      -- why a name with more than one dot in it never resolves
      local other = Geyser.Label:new({name = "glmDeepName", x = 0, y = 0, width = 100, height = 30})
      other:createRightClickMenu({MenuItems = {"A", {"B", {"C"}}}})

      assert.is_not_nil(other:findMenuElement("B.C"))
      assert.is_nil(other:findMenuElement("A.B.C"))
    end)
  end)

  describe("Geyser.Label:setMenuAction", function()
    it("puts a click callback on the item it names", function()
      local handler = function() end
      label:setMenuAction("First", handler, "an argument")
      local item = menuItem("First")
      assert.are.equal(handler, item.clickCallback)
      assert.are.same({"an argument"}, item.clickArgs)
      -- and leaves the other items on the callback the nest gave them
      assert.are.equal("doNestShow", menuItem("Second").clickCallback)
    end)

    it("raises for an item that is not in the menu", function()
      local ok, message = pcall(function() label:setMenuAction("Nowhere", function() end) end)
      assert.is_false(ok)
      assert.is_truthy(tostring(message):find("setMenuAction: Couldn't find menu element Nowhere", 1, true))
    end)
  end)

  describe("Geyser.Label:hideMenuLabel/showMenuLabel", function()
    it("takes an item out of the menu and puts it back where it was", function()
      label:hideMenuLabel("Second")
      assert.is_true(menuItem("Second").ignore)
      assert.are.same({"First", "Third"}, menuOrder())

      label:showMenuLabel("Second")
      assert.is_false(menuItem("Second").ignore)
      assert.are.same({"First", "Second", "Third"}, menuOrder())
    end)

    it("does nothing when the item is already in the state asked for", function()
      label:hideMenuLabel("Second")
      assert.has_no.errors(function() label:hideMenuLabel("Second") end)
      assert.are.same({"First", "Third"}, menuOrder())
      label:showMenuLabel("Second")
      assert.has_no.errors(function() label:showMenuLabel("Second") end)
      assert.are.same({"First", "Second", "Third"}, menuOrder())
    end)

    it("keeps a hidden item off the screen when the menu is opened", function()
      label:hideMenuLabel("Second")
      label.rightClickMenu:displayNest()
      assert.is_true(windowVisible(menuItem("First").name))
      assert.is_false(windowVisible(menuItem("Second").name))
    end)

    it("raises for an item that is not in the menu", function()
      assert.has_error(function() label:hideMenuLabel("Nowhere") end)
      assert.has_error(function() label:showMenuLabel("Nowhere") end)
    end)

    it("shows an item that was hidden while its container was hidden", function()
      local box = Geyser.Container:new({name = "glmMenuBox", x = 10, y = 10, width = 300, height = 200})
      local host = Geyser.Label:new({name = "glmMenuHost", x = 0, y = 0, width = 150, height = 30}, box)
      host:createRightClickMenu({MenuItems = {"First", "Second", "Third"}})
      box:hide()
      host:hideMenuLabel("Second")
      box:show()
      host:showMenuLabel("Second")
      host.rightClickMenu:displayNest()
      assert.is_true(windowVisible(host:findMenuElement("First").name))
      assert.is_true(windowVisible(host:findMenuElement("Second").name))
      assert.is_true(windowVisible(host:findMenuElement("Third").name))
    end)

    it("shows a nested item that was hidden while its container was hidden", function()
      local box = Geyser.Container:new({name = "glmMenuBoxNest", x = 10, y = 10, width = 300, height = 200})
      local host = Geyser.Label:new({name = "glmMenuHostNest", x = 0, y = 0, width = 150, height = 30}, box)
      host:createRightClickMenu({MenuItems = {"Parent", {"Child"}, "Sibling"}})
      box:hide()
      host:hideMenuLabel("Parent")
      box:show()
      host:showMenuLabel("Parent")
      local child = host:findMenuElement("Parent.Child")
      assert.is_false(child.auto_hidden)
      host.rightClickMenu:displayNest()
      child.nestParent:displayNest()
      assert.is_true(windowVisible(host:findMenuElement("Parent").name))
      assert.is_true(windowVisible(child.name))
      assert.is_true(windowVisible(host:findMenuElement("Sibling").name))
    end)
  end)

  describe("Geyser.Label:addMenuLabel", function()
    it("adds an item at the end of the menu", function()
      assert.is_true(label:addMenuLabel("Fourth"))
      assert.are.same({"First", "Second", "Third", "Fourth"}, menuOrder())
      assert.is_not_nil(label:findMenuElement("Fourth"))
    end)

    it("adds an item at the index it is given", function()
      assert.is_true(label:addMenuLabel("Fourth", nil, 2))
      assert.are.same({"First", "Fourth", "Second", "Third"}, menuOrder())
    end)

    it("refuses an index it cannot use without adding the item", function()
      local ok, message = label:addMenuLabel("Fourth", nil, 99)
      assert.is_false(ok)
      assert.are.equal("addMenuLabel: index 99 out of range (1-4)", message)
      ok, message = label:addMenuLabel("Fourth", nil, "2")
      assert.is_false(ok)
      assert.are.equal("addMenuLabel: index must be a whole number, got 2 (string)", message)
      assert.are.same({"First", "Second", "Third"}, menuOrder())
      assert.are.same({"First", "Second", "Third"}, label.rightClickMenu.MenuItems)
      assert.is_nil(label:findMenuElement("Fourth"))
      -- the slot after the last item is one the new item can take
      assert.is_true(label:addMenuLabel("Fourth", nil, 4))
      assert.are.same({"First", "Second", "Third", "Fourth"}, menuOrder())
    end)

    -- the names of the labels a call to addMenuLabel handed a stylesheet to; the
    -- global is swapped in _G because this file runs in an environment of its own
    local function labelsStyledBy(menuLabel, ...)
      local styled = {}
      local original = _G.setLabelStyleSheet
      _G.setLabelStyleSheet = function(name, ...)
        styled[#styled + 1] = name
        return original(name, ...)
      end
      local ok, err = pcall(menuLabel.addMenuLabel, menuLabel, ...)
      _G.setLabelStyleSheet = original
      assert.is_true(ok, err)
      return styled
    end

    it("styles the item it adds and leaves the ones already there alone", function()
      assert.are.same({"glmHostrightClickMenuFourth"}, labelsStyledBy(label, "Fourth"))
      assert.are.equal(getLabelStyleSheet(menuItem("First").name), getLabelStyleSheet(menuItem("Fourth").name))
    end)

    it("styles a child it adds to a submenu in that depth's style and leaves the rest alone", function()
      local other = Geyser.Label:new({name = "glmDepthStyled", x = 0, y = 0, width = 100, height = 30})
      other:createRightClickMenu({MenuItems = {"Parent", {"Old"}, "Sibling"}, Style2 = "dark"})

      local styled = labelsStyledBy(other, "New", "Parent")

      local new = other:findMenuElement("Parent.New")
      assert.are.same({new.name}, styled)
      assert.are.equal(getLabelStyleSheet(other:findMenuElement("Parent.Old").name), getLabelStyleSheet(new.name))
      assert.are_not.equal(getLabelStyleSheet(other:findMenuElement("Parent").name), getLabelStyleSheet(new.name))
    end)

    it("keeps a sheet an item was given of its own when another is added", function()
      menuItem("Second"):setStyleSheet("QLabel{ color: red; }")
      label:addMenuLabel("Fourth")
      assert.are.equal("QLabel{ color: red; }", getLabelStyleSheet(menuItem("Second").name))
      assert.are_not.equal("QLabel{ color: red; }", getLabelStyleSheet(menuItem("Fourth").name))
    end)

    it("adds an item under a parent that was declared with a submenu", function()
      -- a parent is declared by following its name with a table of its
      -- children, and an empty one is how a submenu that is filled in later is
      -- reserved: this is how Adjustable.Container's lockstyle menu is built
      local other = Geyser.Label:new({name = "glmParented", x = 0, y = 0, width = 100, height = 30})
      other:createRightClickMenu({MenuItems = {"Parent", {}}})

      other:addMenuLabel("Child", "Parent")

      local child = other:findMenuElement("Parent.Child")
      assert.is_not_nil(child)
      assert.are.equal(other:findMenuElement("Parent"), child.nestParent)
    end)

    it("brings a hidden item back rather than adding a second one", function()
      label:hideMenuLabel("Second")
      label:addMenuLabel("Second")
      assert.are.same({"First", "Second", "Third"}, menuOrder())
      assert.is_false(menuItem("Second").ignore)
    end)

    it("counts a hidden item it brings back as one more slot for its index", function()
      label:hideMenuLabel("Second")
      assert.is_true(label:addMenuLabel("Second", nil, 3))
      assert.are.same({"First", "Third", "Second"}, menuOrder())
    end)

    it("moves an item already shown to an index among the items there are", function()
      assert.is_true(label:addMenuLabel("Third", nil, 1))
      assert.are.same({"Third", "First", "Second"}, menuOrder())
      local ok, message = label:addMenuLabel("Third", nil, 4)
      assert.is_false(ok)
      assert.are.equal("addMenuLabel: index 4 out of range (1-3)", message)
      assert.are.same({"Third", "First", "Second"}, menuOrder())
    end)

    it("adds an item under a nested parent named by its full path", function()
      local other = Geyser.Label:new({name = "glmDeep", x = 0, y = 0, width = 100, height = 30})
      other:createRightClickMenu({MenuItems = {"A", {"B", {"C"}}}})

      local added = other:addMenuLabel("D", "A.B")

      -- an item is named for the parent it sits in, so D under B is "B.D"
      local child = other:findMenuElement("B.D")
      assert.is_not_nil(child, "D was not put inside B")
      assert.are.equal(other:findMenuElement("A.B"), child.nestParent)
      -- and it is not a second entry beside B, in A's own submenu
      assert.is_nil(other:findMenuElement("A.D"), "D was put beside B instead of inside it")
      assert.is_true(added)
    end)

    it("reports a name it cannot make an item out of", function()
      -- without this the menu takes the value as an entry and answers true, so
      -- the caller is told an item was added that createMenuItems then skips
      local added, message = label:addMenuLabel(5)

      assert.is_false(added)
      assert.is_truthy(message:find("addMenuLabel: needs the name of the item to add", 1, true))
      assert.are.same({"First", "Second", "Third"}, menuOrder())
    end)

    it("reports a parent it cannot find rather than raising", function()
      local added, message = label:addMenuLabel("Child", "Nowhere")

      assert.is_false(added)
      assert.is_truthy(message:find("addMenuLabel: Couldn't find menu parent Nowhere", 1, true))
      assert.are.same({"First", "Second", "Third"}, menuOrder())
    end)

    it("reports a parent that was declared without a submenu", function()
      -- addMenuLabel appends to a submenu, it does not make one, so "Second" -
      -- a plain entry rather than one followed by a table of its children - is
      -- refused
      local added, message = label:addMenuLabel("Child", "Second")

      assert.is_false(added)
      assert.is_truthy(message:find("addMenuLabel: Couldn't find menu parent Second", 1, true))
      assert.are.same({"First", "Second", "Third"}, menuOrder())
      assert.is_nil(label:findMenuElement("Second.Child"))
    end)

    it("reports a nested parent that was declared without a submenu", function()
      local other = Geyser.Label:new({name = "glmDeepLeaf", x = 0, y = 0, width = 100, height = 30})
      other:createRightClickMenu({MenuItems = {"A", {"B"}}})

      local added, message = other:addMenuLabel("D", "A.B")

      assert.is_false(added)
      assert.is_truthy(message:find("addMenuLabel: Couldn't find menu parent A.B", 1, true))
      assert.is_nil(other:findMenuElement("B.D"))
      assert.is_nil(other:findMenuElement("A.D"))
    end)
  end)

  describe("Geyser.Label:changeMenuIndex", function()
    it("moves an item to the index it is given", function()
      label:changeMenuIndex("Third", 1)
      assert.are.same({"Third", "First", "Second"}, menuOrder())
      assert.are.equal(1, menuItem("Third").index)
    end)

    it("moves an item down the menu as well as up it", function()
      label:changeMenuIndex("First", 3)
      assert.are.same({"Second", "Third", "First"}, menuOrder())
    end)

    it("raises for an item that is not in the menu", function()
      assert.has_error(function() label:changeMenuIndex("Nowhere", 1) end)
    end)

    it("raises a readable error for an index past the end, leaving the menu alone", function()
      assert.has_error(function() label:changeMenuIndex("Third", 99) end, "changeMenuIndex: index 99 out of range (1-3)")
      assert.has_error(function() label:changeMenuIndex("Third", 0) end, "changeMenuIndex: index 0 out of range (1-3)")
      assert.are.same({"First", "Second", "Third"}, menuOrder())
      assert.are.same({"First", "Second", "Third"}, label.rightClickMenu.MenuItems)
    end)

    it("raises for a negative index", function()
      assert.has_error(function() label:changeMenuIndex("Third", -1) end, "changeMenuIndex: index -1 out of range (1-3)")
    end)

    it("says an index has to be a whole number rather than calling it out of range", function()
      assert.has_error(function() label:changeMenuIndex("Third", "2") end, "changeMenuIndex: index must be a whole number, got 2 (string)")
      assert.has_error(function() label:changeMenuIndex("Third", 1.5) end, "changeMenuIndex: index must be a whole number, got 1.5 (number)")
      assert.are.same({"First", "Second", "Third"}, menuOrder())
    end)

    it("takes the range from the item's own level of a nested menu", function()
      local other = Geyser.Label:new({name = "glmIndexNest", x = 0, y = 0, width = 100, height = 30})
      other:createRightClickMenu({MenuItems = {"First", {"Sub1", "Sub2"}, "Second", "Third"}})
      assert.has_error(function() other:changeMenuIndex("First.Sub1", 5) end, "changeMenuIndex: index 5 out of range (1-2)")
      assert.has_error(function() other:changeMenuIndex("First", 99) end, "changeMenuIndex: index 99 out of range (1-3)")
      other:changeMenuIndex("First.Sub2", 1)
      assert.are.same({"First", {"Sub2", "Sub1"}, "Second", "Third"}, other.rightClickMenu.MenuItems)
    end)
  end)

  describe("Geyser.Label:styleMenuItems", function()
    it("restyles the items into the mode it is given", function()
      local light = getLabelStyleSheet(menuItem("First").name)
      label:styleMenuItems("dark")
      local dark = getLabelStyleSheet(menuItem("First").name)
      assert.are_not.equal(light, dark)
      assert.are.equal("dark", label.rightClickMenu.Style)
      -- every item follows, not only the first
      assert.are.equal(dark, getLabelStyleSheet(menuItem("Third").name))
      label:styleMenuItems("light")
      assert.are.equal(light, getLabelStyleSheet(menuItem("First").name))
    end)

    it("takes a stylesheet of its own, which wins over the mode", function()
      label:styleMenuItems("dark", "QLabel{ background-color: red; }")
      assert.are.equal("QLabel{ background-color: red; }", getLabelStyleSheet(menuItem("First").name))
    end)

    it("restyles items added later and ones given a sheet of their own", function()
      label:addMenuLabel("Fourth")
      menuItem("Second"):setStyleSheet("QLabel{ color: red; }")
      label:styleMenuItems("dark")
      local dark = getLabelStyleSheet(menuItem("First").name)
      assert.are.equal(dark, getLabelStyleSheet(menuItem("Second").name))
      assert.are.equal(dark, getLabelStyleSheet(menuItem("Fourth").name))
      label:addMenuLabel("Fifth")
      assert.are.equal(dark, getLabelStyleSheet(menuItem("Fifth").name))
    end)

    it("raises for a mode it does not know", function()
      assert.has_error(function() label:styleMenuItems("nosuchmode") end)
    end)
  end)

  describe("Geyser.Label:onRightClick", function()
    -- a real right click is what normally calls this, with the event table
    -- Mudlet builds for a label callback, so the specs hand it that table
    local function mouseEvent(button, x, y)
      x, y = x or 5, y or 5
      return {button = button, buttons = {button}, x = x, y = y, globalX = x, globalY = y}
    end

    it("opens the menu where the click landed", function()
      label:onRightClick(mouseEvent("RightButton", 7, 9))
      assert.is_true(windowVisible(menuItem("First").name))
      -- the click coordinates are local to the label, and the menu is a child
      -- of it, so the menu lands that far into the label
      assert.are.equal(label:get_x() + 7, label.rightClickMenu:get_x())
      assert.are.equal(label:get_y() + 9, label.rightClickMenu:get_y())
    end)

    it("leaves the menu closed for any other button", function()
      label:onRightClick(mouseEvent("LeftButton"))
      assert.is_false(windowVisible(menuItem("First").name))
    end)

    it("flies the menu out to the left when there is no room on the right", function()
      local mainWidth = getMainWindowSize()
      label:move(mainWidth - 20, 10)
      label:onRightClick(mouseEvent("RightButton", 1, 1))
      assert.are.equal("L", menuItem("First").flyDir)
      -- and back out to the right once there is room again
      label:move(10, 10)
      label:onRightClick(mouseEvent("RightButton", 1, 1))
      assert.are.equal("R", menuItem("First").flyDir)
    end)

    describe("with a submenu", function()
      local mainWidth

      before_each(function()
        mainWidth = getMainWindowSize()
        -- wide enough for the first level beside the click, but not the second as well
        label = Geyser.Label:new({name = "glmSubHost", x = mainWidth - 200, y = 10, width = 190, height = 30})
        label:createRightClickMenu({MenuWidth = 140, MenuItems = {"First", {"Sub1", "Sub2"}, "Second"}})
      end)

      local function openSubmenu()
        doNestEnter(menuItem("First"))
        return menuItem("First.Sub1"), menuItem("First.Sub2")
      end

      it("flies out to the left when only the first level fits on the right", function()
        label:onRightClick(mouseEvent("RightButton", 1, 1))
        assert.are.equal("R", menuItem("First").flyDir)
        local sub1, sub2 = openSubmenu()
        assert.is_true(windowVisible(sub1.name))
        assert.are.equal("L", sub1.flyDir)
        assert.are.equal("L", sub2.flyDir)
        assert.are.equal(menuItem("First"):get_x() - sub1:get_width(), sub1:get_x())
        assert.is_true(sub1:get_x() >= 0)
      end)

      it("flies back out to the right once there is room for it", function()
        label:onRightClick(mouseEvent("RightButton", 1, 1))
        openSubmenu()
        label:move(10, 10)
        label:onRightClick(mouseEvent("RightButton", 1, 1))
        local sub1 = openSubmenu()
        assert.are.equal("R", sub1.flyDir)
        assert.are.equal(menuItem("First"):get_x() + menuItem("First"):get_width(), sub1:get_x())
      end)

      it("follows the first level out to the left", function()
        label:move(mainWidth - 20, 10)
        label:onRightClick(mouseEvent("RightButton", 1, 1))
        assert.are.equal("L", menuItem("First").flyDir)
        assert.are.equal("L", openSubmenu().flyDir)
      end)

      it("takes the scroll buttons of a submenu too tall to show along with its rows", function()
        local _, mainHeight = getMainWindowSize()
        local subItems = {}
        for i = 1, math.floor(mainHeight / 25) + 3 do
          subItems[i] = "Sub" .. i
        end
        label = Geyser.Label:new({name = "glmTallSubHost", x = 10, y = 10, width = 190, height = 30})
        label:createRightClickMenu({MenuWidth = 140, MenuItems = {"First", subItems}})
        label:onRightClick(mouseEvent("RightButton", 1, 1))
        openSubmenu()
        local scrolls = Geyser.Label.scrollV[menuItem("First")]
        assert.is_not_nil(scrolls, "the submenu fitted, so it has no scroll buttons")
        assert.are.equal("R", scrolls[1].flyDir)

        label:move(mainWidth - 200, 10)
        label:onRightClick(mouseEvent("RightButton", 1, 1))
        local sub1 = openSubmenu()
        assert.are.equal("L", sub1.flyDir)
        for _, scroll in ipairs(scrolls) do
          assert.are.equal("L", scroll.flyDir)
          assert.are.equal(sub1:get_x(), scroll:get_x())
        end
      end)
    end)

    -- unlike clicking a nestable label, which puts its nest away again, a
    -- second right click moves the menu to where the second click was: it
    -- closes every level before opening, so the nest it then opens was shut
    it("reopens the menu at the second click rather than putting it away", function()
      label:onRightClick(mouseEvent("RightButton", 3, 4))
      assert.is_true(windowVisible(menuItem("First").name))
      label:onRightClick(mouseEvent("RightButton", 8, 12))
      assert.is_true(windowVisible(menuItem("First").name))
      assert.are.equal(label:get_x() + 8, label.rightClickMenu:get_x())
      assert.are.equal(label:get_y() + 12, label.rightClickMenu:get_y())
    end)
  end)
end)

-- a label inside a scroll box carries the scroll box's name as its windowname,
-- which getUserWindowSize refuses as no user window
describe("Tests Geyser.Label nests and menus inside a Geyser.ScrollBox", function()
  local scrollBox
  local topLevelBefore

  before_each(function()
    topLevelBefore = {}
    for name in pairs(Geyser.windowList) do
      topLevelBefore[name] = true
    end
    scrollBox = Geyser.ScrollBox:new({name = "glsbBox", x = 0, y = 0, width = 300, height = 300})
  end)

  after_each(function()
    if Geyser.Label.closeAllTimer then
      killTimer(Geyser.Label.closeAllTimer)
      Geyser.Label.closeAllTimer = nil
    end
    scrollBox:delete()
    for name, object in pairs(Geyser.windowList) do
      if not topLevelBefore[name] then
        Geyser.Label.scrollV[object] = nil
        Geyser.Label.scrollH[object] = nil
        object:delete()
      end
    end
  end)

  it("opens a right click menu", function()
    local label = Geyser.Label:new({name = "glsbMenuHost", x = 10, y = 10, width = 100, height = 30}, scrollBox)
    label:createRightClickMenu({MenuItems = {"First"}})
    label:onRightClick({button = "RightButton", buttons = {"RightButton"}, x = 1, y = 1, globalX = 1, globalY = 1})
    assert.is_true(windowVisible(label:findMenuElement("First").name))
  end)

  it("displays a nest", function()
    local parent = Geyser.Label:new({name = "glsbNestParent", x = 10, y = 10, width = 50, height = 20}, scrollBox)
    local child = parent:addChild({name = "glsbNestChild", width = 50, height = 20, layoutDir = "RV"}, scrollBox)
    parent:displayNest()
    assert.is_true(windowVisible(child.name))
  end)

  -- every refusal is a warning in the Central Debug Console
  it("does not ask getUserWindowSize about the scroll box", function()
    local label = Geyser.Label:new({name = "glsbAskMenu", x = 10, y = 10, width = 100, height = 30}, scrollBox)
    label:createRightClickMenu({MenuItems = {"First"}})
    local parent = Geyser.Label:new({name = "glsbAskNest", x = 10, y = 50, width = 50, height = 20}, scrollBox)
    parent:addChild({name = "glsbAskNestChild", width = 50, height = 20, layoutDir = "RV"}, scrollBox)
    local sizeSpy = spy.on(_G, "getUserWindowSize")
    finally(function() sizeSpy:revert() end)
    label:onRightClick({button = "RightButton", buttons = {"RightButton"}, x = 1, y = 1, globalX = 1, globalY = 1})
    parent:displayNest()
    assert.spy(sizeSpy).was_not_called()
  end)
end)

describe("Tests a Geyser.Label right click menu in a user window deleted behind Geyser's back", function()
  it("does not ask getUserWindowSize about the window that is gone", function()
    local userWindow = Geyser.UserWindow:new({name = "glGoneUW", x = 10, y = 20, width = 200, height = 150})
    local sizeSpy
    -- one finally() only: a second one replaces the first
    finally(function()
      if sizeSpy then
        sizeSpy:revert()
      end
      if Geyser.Label.closeAllTimer then
        killTimer(Geyser.Label.closeAllTimer)
        Geyser.Label.closeAllTimer = nil
      end
      userWindow:delete()
    end)
    local label = Geyser.Label:new({name = "glGoneUWLabel", x = 0, y = 0, width = 50, height = 20}, userWindow)
    label:createRightClickMenu({MenuItems = {"First"}})
    deleteMiniConsole("glGoneUW")
    sizeSpy = spy.on(_G, "getUserWindowSize")
    label:onRightClick({button = "RightButton", buttons = {"RightButton"}, x = 1, y = 1, globalX = 1, globalY = 1})
    assert.spy(sizeSpy).was_not_called()
  end)
end)

describe("Tests the typeface a label's colour leaves it with", function()
  local geyserLabel

  after_each(function()
    if geyserLabel then
      geyserLabel:delete()
      geyserLabel = nil
    end
    deleteLabel("gltfDefault")
    deleteLabel("gltfOther")
  end)

  local function otherColourFont()
    createLabel("gltfOther", 0, 140, 300, 50, 1)
    setBackgroundColor("gltfOther", 0, 0, 0, 255)
    return getFont("gltfOther")
  end

  it("is the same for a Geyser.Label with no colour of its own as for one with a colour", function()
    geyserLabel = Geyser.Label:new({name = "gltfOwn", x = 0, y = 0, width = 300, height = 50})
    assert.are.equal(otherColourFont(), getFont("gltfOwn"))
  end)

  it("is the same for a label set to the default colour as for one set to another", function()
    createLabel("gltfDefault", 0, 70, 300, 50, 1)
    setBackgroundColor("gltfDefault", 32, 32, 32, 255)
    assert.are.equal(otherColourFont(), getFont("gltfDefault"))
  end)
end)

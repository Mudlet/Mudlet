--- Label class to use CSS and images.
-- <br/>See also: <a href="https://wiki.mudlet.org/w/Manual:Geyser#Geyser.Label">Mudlet Manual</a>
-- @author guy
-- @module Geyser.Label

--- Represents a label like we all know and love.
-- @field fillBg 1 if the background is to be filled, 0 for no background.
Geyser.Label = Geyser.Window:new({
  name = "LabelClass",
  format = "",
  font = "",
  args = "",
  fillBg = 1, })
Geyser.Label.scrollV = {}
Geyser.Label.scrollH = {}

-- every span the converters write sets font-weight, font-style and text-decoration,
-- which overrides a <b>, <i>, <u> or <s> wrapped around them
local function addLabelTextStyle(resetFormat, ft)
  resetFormat.bold = resetFormat.bold or ft.bold
  resetFormat.italic = resetFormat.italic or ft.italics
  resetFormat.underline = resetFormat.underline or ft.underline
  resetFormat.strikeout = resetFormat.strikeout or ft.strikethrough
end
--- Prints a message to the window.  All parameters are optional and if not
-- specified will use the last set value. Left out, the message is shown again
-- the way it was last put up, so one set by decho, hecho or cecho keeps its colours.
-- @param message The message to print. Can contain html formatting.
-- @param color The color to use. Accepts color names like "red", decho codes like "<255,0,0>", and hex codes like "#ff0000". If no color formatting is needed it is possible to use 'nocolor' which allows color formatting by using :setStyleSheet
-- @param format A format list to use. 'c' - center, 'l' - left, 'r' - right,  'b' - bold, 'i' - italics, 'u' - underline, 's' - strikethrough,  '##' - font size.  For example, "cb18" specifies center bold 18pt font be used.  Order doesn't matter.
function Geyser.Label:echo(message, color, format)
  -- the setters re-render through here, so a message put up by decho, hecho or
  -- cecho is shown again through that function rather than as raw markup
  local replay = not message and self.echoType and self.message == self.echoMessage
  if not replay then
    -- false, not nil, so a flavour inherited from a prototype label is shadowed
    self.echoType = false
    message = message or self.message
    self.message = message
  end
  color = color or self.fgColor
  self.fgColor = color
  if format then self:processFormatString(format) end
  if replay then
    -- a colour the plain path would raise on raises here too, before the flavour
    -- function has a chance to drop the flavour
    if color ~= "nocolor" then
      Geyser.Color.hex(color)
    end
    local ok, err = Geyser.Label[self.echoType](self)
    if ok == nil and err ~= nil then
      debugc(string.format("Geyser.Label:echo(): could not show '%s' again through %s: %s", self.name, self.echoType, tostring(err)))
    end
    return
  end

  local ft = self.formatTable
  local fs = ft.fontSize or tostring(self.fontSize)
  local hex = color ~= "nocolor" and Geyser.Color.hex(color) or nil
  -- the markup around the message is built from exactly these fields, so a
  -- label echoed on every prompt builds it once rather than once per line
  local wrap = self.echoWrap
  if not (wrap and wrap.alignment == ft.alignment and wrap.bold == ft.bold and wrap.italics == ft.italics
      and wrap.underline == ft.underline and wrap.strikethrough == ft.strikethrough
      and wrap.font == self.font and wrap.fontSize == fs) then
    wrap = {alignment = ft.alignment, bold = ft.bold, italics = ft.italics, underline = ft.underline,
            strikethrough = ft.strikethrough, font = self.font, fontSize = fs}
    local open, close = "", ""
    if ft.bold then
      open, close = "<b>", "</b>"
    end
    if ft.italics then
      open, close = "<i>" .. open, close .. "</i>"
    end
    if ft.underline then
      open, close = "<u>" .. open, close .. "</u>"
    end
    if ft.strikethrough then
      open, close = "<s>" .. open, close .. "</s>"
    end
    if self.font and self.font ~= "" then
      open, close = string.format('<font face ="%s">', self.font) .. open, close .. "</font>"
    end
    local alignment = ft.alignment
    if alignment ~= "" then
      alignment = string.format([[align="%s" ]], alignment)
    end
    local sized = "font-size: " .. fs .. [[pt; ">]] .. open
    wrap.colored = [[<div ]] .. alignment .. [[ style="color: ]]
    wrap.sized = "; " .. sized
    wrap.uncolored = [[<div ]] .. alignment .. [[ style=" ]] .. sized
    wrap.close = close .. [[</div>]]
    self.echoWrap = wrap
  end
  -- the colour is spliced in on its own, as a script cycling through colours
  -- changes it on every echo
  if wrap.open == nil or wrap.hex ~= hex then
    wrap.open = hex and wrap.colored .. hex .. wrap.sized or wrap.uncolored
    wrap.hex = hex
  end
  echo(self.name, wrap.open .. message .. wrap.close)
  self:autoAdjustSize()
end

--- raw Echo without formatting/handholding stuff that Geyser.Label:echo() does
-- @param message The message to print. Can contain html formatting.
function Geyser.Label:rawEcho(message)
  echo(self.name, message)
  self:autoAdjustSize()
end

--- Prints a message to the label with decho color formatting, preserving label's font size and formatting.
-- @param message The message to print. Uses decho color codes like "<255,0,0>text" for colors.
-- @return true, or nil and an error message if the label no longer exists
function Geyser.Label:decho(message)
  message = message or self.message

  -- Build resetFormat table using label's actual fgColor, not just stylesheet
  local resetFormat, err = getLabelFormat(self.name)
  if not resetFormat then
    return nil, err
  end
  self.message = message
  -- the flavour is only set once the message has converted, so a message that
  -- raises is shown plain by the next setter rather than replayed
  self.echoType = false
  -- Override foreground with label's fgColor property if set
  if self.fgColor and self.fgColor ~= "" and self.fgColor ~= "nocolor" then
    resetFormat.foreground = Geyser.Color.hex(self.fgColor)
  end
  addLabelTextStyle(resetFormat, self.formatTable)

  -- Convert decho formatted text to HTML, preserving label's colors
  local htmlContent = decho2html(message, resetFormat)
  self.echoType = "decho"
  self.echoMessage = message

  -- Apply label's formatting settings
  local ft = self.formatTable
  local fs = ft.fontSize
  local alignment = ft.alignment
  if alignment ~= "" then
    alignment = string.format([[align="%s" ]], alignment)
  end
  if ft.bold then
    htmlContent = "<b>" .. htmlContent .. "</b>"
  end
  if ft.italics then
    htmlContent = "<i>" .. htmlContent .. "</i>"
  end
  if ft.underline then
    htmlContent = "<u>" .. htmlContent .. "</u>"
  end
  if ft.strikethrough then
    htmlContent = "<s>" .. htmlContent .. "</s>"
  end
  if self.font and self.font ~= "" then
    htmlContent = string.format('<font face="%s">%s</font>', self.font, htmlContent)
  end
  if not fs then
    fs = tostring(self.fontSize)
  end
  fs = "font-size: " .. fs .. "pt; "
  htmlContent = [[<div ]] .. alignment .. [[style="]] .. fs ..
  [[">]] .. htmlContent .. [[</div>]]
  echo(self.name, htmlContent)
  self:autoAdjustSize()
  return true
end

--- Prints a message to the label with hecho color formatting, preserving label's font size and formatting.
-- @param message The message to print. Uses hecho color codes like "|cff0000text" for colors.
-- @return true, or nil and an error message if the label no longer exists
function Geyser.Label:hecho(message)
  message = message or self.message

  -- Build resetFormat table using label's actual fgColor, not just stylesheet
  local resetFormat, err = getLabelFormat(self.name)
  if not resetFormat then
    return nil, err
  end
  self.message = message
  -- the flavour is only set once the message has converted, so a message that
  -- raises is shown plain by the next setter rather than replayed
  self.echoType = false
  -- Override foreground with label's fgColor property if set
  if self.fgColor and self.fgColor ~= "" and self.fgColor ~= "nocolor" then
    resetFormat.foreground = Geyser.Color.hex(self.fgColor)
  end
  addLabelTextStyle(resetFormat, self.formatTable)

  -- Convert hecho formatted text to HTML, preserving label's colors
  local htmlContent = hecho2html(message, resetFormat)
  self.echoType = "hecho"
  self.echoMessage = message

  -- Apply label's formatting settings
  local ft = self.formatTable
  local fs = ft.fontSize
  local alignment = ft.alignment
  if alignment ~= "" then
    alignment = string.format([[align="%s" ]], alignment)
  end
  if ft.bold then
    htmlContent = "<b>" .. htmlContent .. "</b>"
  end
  if ft.italics then
    htmlContent = "<i>" .. htmlContent .. "</i>"
  end
  if ft.underline then
    htmlContent = "<u>" .. htmlContent .. "</u>"
  end
  if ft.strikethrough then
    htmlContent = "<s>" .. htmlContent .. "</s>"
  end
  if self.font and self.font ~= "" then
    htmlContent = string.format('<font face="%s">%s</font>', self.font, htmlContent)
  end
  if not fs then
    fs = tostring(self.fontSize)
  end
  fs = "font-size: " .. fs .. "pt; "
  htmlContent = [[<div ]] .. alignment .. [[style="]] .. fs ..
  [[">]] .. htmlContent .. [[</div>]]
  echo(self.name, htmlContent)
  self:autoAdjustSize()
  return true
end

--- Prints a message to the label with cecho color formatting, preserving label's font size and formatting.
-- @param message The message to print. Uses cecho color codes like "<red>text" for colors.
-- @return true, or nil and an error message if the label no longer exists
function Geyser.Label:cecho(message)
  message = message or self.message

  -- Build resetFormat table using label's actual fgColor, not just stylesheet
  local resetFormat, err = getLabelFormat(self.name)
  if not resetFormat then
    return nil, err
  end
  self.message = message
  -- the flavour is only set once the message has converted, so a message that
  -- raises is shown plain by the next setter rather than replayed
  self.echoType = false
  -- Override foreground with label's fgColor property if set
  if self.fgColor and self.fgColor ~= "" and self.fgColor ~= "nocolor" then
    resetFormat.foreground = Geyser.Color.hex(self.fgColor)
  end
  addLabelTextStyle(resetFormat, self.formatTable)

  -- Convert cecho formatted text to HTML, preserving label's colors
  local htmlContent = cecho2html(message, resetFormat)
  self.echoType = "cecho"
  self.echoMessage = message

  -- Apply label's formatting settings
  local ft = self.formatTable
  local fs = ft.fontSize
  local alignment = ft.alignment
  if alignment ~= "" then
    alignment = string.format([[align="%s" ]], alignment)
  end
  if ft.bold then
    htmlContent = "<b>" .. htmlContent .. "</b>"
  end
  if ft.italics then
    htmlContent = "<i>" .. htmlContent .. "</i>"
  end
  if ft.underline then
    htmlContent = "<u>" .. htmlContent .. "</u>"
  end
  if ft.strikethrough then
    htmlContent = "<s>" .. htmlContent .. "</s>"
  end
  if self.font and self.font ~= "" then
    htmlContent = string.format('<font face="%s">%s</font>', self.font, htmlContent)
  end
  if not fs then
    fs = tostring(self.fontSize)
  end
  fs = "font-size: " .. fs .. "pt; "
  htmlContent = [[<div ]] .. alignment .. [[style="]] .. fs ..
  [[">]] .. htmlContent .. [[</div>]]
  echo(self.name, htmlContent)
  self:autoAdjustSize()
  return true
end

--- sets the color of the text on the label
-- @param color the color you want the text to be. Can use color names such as "red", decho codes such as "<255,0,0>" and hex codes such as "#ff0000"
function Geyser.Label:setFgColor(color)
  self:echo(nil, color, nil)
end

--- sets the formatting options for text on the label using a formatting string
-- @param format A format list to use. 'c' - center, 'l' - left, 'r' - right,  'b' - bold, 'i' - italics, 'u' - underline, 's' - strikethrough,  '##' - font size.  For example, "cb18" specifies center bold 18pt font be used.  Order doesn't matter.
function Geyser.Label:setFormat(format)
  self:echo(nil, nil, format)
end


-- Internal function used for processing format strings.
function Geyser.Label:processFormatString(format)
  local formatType = type(format)
  assert(formatType == "string", "format as string expected, got " .. formatType)
  self.format = format
  self.formatTable = {}
  self.formatTable.bold = format:find("b") and true or false
  self.formatTable.italics = format:find("i") and true or false
  self.formatTable.underline = format:find("u") and true or false
  self.formatTable.strikethrough = format:find("s") and true or false
  local fs = format:gmatch("%d+")()
  if not fs then
    fs = self.fontSize
    self.format = self.format .. self.fontSize
  end
  self.formatTable.fontSize = fs
  self.fontSize = fs
  if format:find("c") then
    self.formatTable.alignment = "center"
  elseif format:find("l") then
    self.formatTable.alignment = "left"
  elseif format:find("r") then
    self.formatTable.alignment = "right"
  else
    self.formatTable.alignment = ""
  end
end

--- Sets the font face for the label, use empty string to clear the font and use css/default.
-- Returns true whenever it was given a string: an installed family, or a "Family Style"
-- name, is applied to the label's widget font and remembered as the font database spells
-- it, while a name the database does not list is passed on to the markup for Qt to
-- substitute for, with a warning through debugc(). Only a font that is not a string is
-- refused, with nil+error, and leaves the current font alone. A font inherited from
-- a label used as a prototype was never set on this label's widget, so it reaches the
-- markup only - self.font and getFont(self.name) can differ for that one case.
-- @param font font face to use
function Geyser.Label:setFont(font)
  if type(font) ~= "string" then
    local err = "font must be a string, got " .. type(font)
    debugc("Geyser.Label:setFont(): " .. err .. "; the label keeps its current font")
    return nil, err
  end
  if font ~= "" then
    -- setFont() resolves the name the way it does for every other window (an
    -- installed family, or a "Family Style" name split into base family and
    -- weight) and applies it to the label's own widget font
    local ok, err = setFont(self.name, font)
    if ok then
      -- the family as the font database spells it, so what is remembered here and
      -- what the widget was given cannot drift apart
      font = getFont(self.name)
    else
      debugc("Geyser.Label:setFont(): " .. err .. " - see getAvailableFonts() for valid options. Letting Qt pick the closest match it has")
    end
  end
  self.font = font
  self:echo()
  return true
end

--- return the size hint (the suggested size) of the label
function Geyser.Label:getSizeHint()
  return getLabelSizeHint(self.name)
end

--- adjust size of the Label to the suggested size (probably the content size)
function Geyser.Label:adjustSize()
  local width, height = self:getSizeHint()
  self:resize(width, height)
  return true
end

--- adjust size of the Label to the suggested height (probably the content height)
function Geyser.Label:adjustHeight()
  local width, height = self:getSizeHint()
  self:resize(nil, height)
  return true
end

--- adjust size of the Label to the suggested width (probably the content width)
function Geyser.Label:adjustWidth()
  local width, height = self:getSizeHint()
  self:resize(width, nil)
  return true
end

--internal function to auto adjust label size to content
function Geyser.Label:autoAdjustSize()
  local width = self.autoWidth
  local height = self.autoHeight
  if not width and not height then
    return
  end

  if height then
    self:adjustHeight()
  end

  if width then
    self:adjustWidth()
  end
end

---Enable autoAdjustSize
-- @param width set width to false if just autoAdjust height
-- @param height set height to false if just autoAdjust width
function Geyser.Label:enableAutoAdjustSize(width, height)
  self.autoHeight = true
  self.autoWidth = true
  if width == false then
    self.autoWidth = false
  end

  if height == false then
    self.autoHeight = false
  end
  return true
end

--- Disable autoAdjustSize
function Geyser.Label:disableAutoAdjustSize()
  self.autoHeight = false
  self.autoWidth = false
  return true
end

---setMovie allows to set a gif animation on a label
-- @param fileName the path to the gif file
function Geyser.Label:setMovie(fileName)
  local result, error = setMovie(self.name, fileName)
  self:autoAdjustSize()
  return result, error
end

---startMovie starts animation on a label
function Geyser.Label:startMovie()
  return startMovie(self.name)
end

---pauseMovie pauses animation on a label
function Geyser.Label:pauseMovie()
  return pauseMovie(self.name)
end

---setMovieSpeed change the speed of the animation
--@param speed is the speed in percent for example 200 for 200% which means double the animation speed
function Geyser.Label:setMovieSpeed(speed)
  return setMovieSpeed(self.name, speed)
end

---setMovieFrame jumps to the given frame of the animation
--@param frameNr is the number of the frame to jump
function Geyser.Label:setMovieFrame(frameNr)
  return setMovieFrame(self.name, frameNr)
end

---scaleMovie resizes the movie to the label size
--@param autoScale optional parameter to stop scaling movie if false
function Geyser.Label:scaleMovie(autoScale)
  if autoScale ~= false then
    autoScale = true
  end
  return scaleMovie(self.name, autoScale)
end


--- Set whether or not the text in the label should be bold
-- @param bool True for bold
function Geyser.Label:setBold(bool)
  if bool then
    self.formatTable.bold = true
    if not self.format:find("b") then self.format = self.format .. "b" end
  else
    self.formatTable.bold = false
    if self.format:find("b") then self.format = self.format:gsub("b", "") end
  end
  self:echo()
end

--- Set whether or not the text in the label should be underline
-- @param bool True for underline
function Geyser.Label:setUnderline(bool)
  if bool then
    self.formatTable.underline = true
    if not self.format:find("u") then self.format = self.format .. "u" end
  else
    self.formatTable.underline = false
    if self.format:find("u") then self.format = self.format:gsub("u", "") end
  end
  self:echo()
end

--- Set whether or not the text in the label should be italics
-- @param bool True for italics
function Geyser.Label:setItalics(bool)
  if bool then
    self.formatTable.italics = true
    if not self.format:find("i") then self.format = self.format .. "i" end
  else
    self.formatTable.italics = false
    if self.format:find("i") then self.format = self.format:gsub("i", "") end
  end
  self:echo()
end

--- Set whether or not the text in the label should be strikethrough
-- @param bool True for strikethrough
function Geyser.Label:setStrikethrough(bool)
  if bool then
    self.formatTable.strikethrough = true
    if not self.format:find("s") then self.format = self.format .. "s" end
  else
    self.formatTable.strikethrough = false
    if self.format:find("s") then self.format = self.format:gsub("s", "") end
  end
  self:echo()
end

--- Set the font size for the label to use
-- @param fontSize the font size to use for the label. Should be a number
function Geyser.Label:setFontSize(fontSize)
  local fontSizeType = type(fontSize)
  fontSize = tonumber(fontSize)
  assert(fontSize, "fontSize as number expected, got " .. fontSizeType)
  self.fontSize = fontSize
  self.formatTable.fontSize = fontSize
  self.format = self.format:gsub("%d", "")
  self.format = self.format .. fontSize
  self:echo()
end

--- Sets the alignment for the label
-- @param alignment Valid alignments are 'c', 'center', 'l', 'left', 'r', 'right', or '' to not include the alignment as part of the echo
function Geyser.Label:setAlignment(alignment)
  local alignmentType = type(alignment)
  assert(alignmentType == "string", "alignment as string expected, got " .. alignmentType)
  local acceptedAlignments = {"c", "center", "l", "left", "r", "right", ""}
  assert(table.contains(acceptedAlignments, alignment), "invalid alignment sent. Valid alignments are 'c', 'center', 'l', 'left', 'r', 'right', or ''")
  if alignment:find('c') then
    self.formatTable.alignment = 'center'
    self.format = self.format .. "c"
    self.format = self.format:gsub("l", "")
    self.format = self.format:gsub("r", "")
  elseif alignment:find('l') then
    self.formatTable.alignment = 'left'
    self.format = self.format:gsub("c", "")
    self.format = self.format .. "l"
    self.format = self.format:gsub("r", "")
  elseif alignment:find('r') then
    self.formatTable.alignment = 'right'
    self.format = self.format:gsub("c", "")
    self.format = self.format:gsub("l", "")
    self.format = self.format .. "r"
  else
    self.formatTable.alignment = ""
    self.format = self.format:gsub("c", "")
    self.format = self.format:gsub("l", "")
    self.format = self.format:gsub("r", "")
  end
  self:echo()
end

function Geyser.Label:clear()
  self.message = ""
  echo(self.name, "")
end

--- Sets a background image for this label.
-- An SVG file is drawn as a layer behind the label's text or movie, scaled to fit
-- the label while keeping its proportions and re-rendered crisply on every resize
-- - see setSvgTint, setSvgRotation and setSvgShear.
-- It fills the area inside the label's border, and is not clipped to a
-- border-radius, so a rounded label shows the SVG square in its corners.
-- Any other image type is drawn at its own size as the label's content, in place
-- of any text the label is showing. Which of the two it is comes from the file's
-- content rather than from its name.
-- resetBackgroundImage takes off the SVG layer, a raster image and a movie in one
-- call, and leaves the label's text where it is. It also takes the stylesheet's
-- background-image declarations that are not inside a {...} rule out, see
-- Geyser.Label:resetBackgroundImage.
-- An empty imageFileName takes off the SVG layer, a raster image, a movie and any
-- text, and leaves the stylesheet alone.
-- Returns true, or nil and an error message when the file cannot be read.
-- @param imageFileName The image to use for a background image.
function Geyser.Label:setBackgroundImage (imageFileName)
  local ok, err = setBackgroundImage(self.name, imageFileName)
  self:autoAdjustSize()
  return ok, err
end

--- Sets a tint color on the label's SVG background image.
-- Every visible pixel of the SVG takes the given color and keeps its own
-- transparency, so a multi-color SVG becomes a single-color silhouette.
-- The tint is a property of the label, not of the document: it can be set before
-- any SVG is there and applies as soon as one arrives, and no image operation
-- changes it - it is kept until resetSvgTint is called.
-- Accepts any color format supported by Geyser.Color.parse:
-- RGB integers (r, g, b), hex string ("#ff0000"), or named color ("red").
-- Returns true, or nil and an error message when the color cannot be read.
-- @param r The red component (0-255), or a color string (e.g. "#ff0000", "red").
-- @param g The green component (0-255). Omit when using a color string.
-- @param b The blue component (0-255). Omit when using a color string.
function Geyser.Label:setSvgTint (r, g, b)
  -- Geyser.Color.parse returns nil for a component a short hex string like "#ff"
  -- has no digits for, and raises rather than returning it for the one after that
  local parsed, red, green, blue = pcall(Geyser.Color.parse, r, g, b)
  if not (parsed and red and green and blue) then
    if type(r) == "string" then
      -- the global resolves colour names itself and explains what it cannot
      return setSvgTint(self.name, r)
    end
    return nil, "setSvgTint: could not parse the colour given"
  end
  return setSvgTint(self.name, red, green, blue)
end

--- Resets the tint color on the label's SVG background image,
-- restoring the original SVG colors.
function Geyser.Label:resetSvgTint ()
  return resetSvgTint(self.name)
end

--- Sets the rotation angle for the label's SVG background image.
-- The SVG is rotated around its center; label text and background are unaffected.
-- Content rotated beyond the label's edges is clipped, so a square image loses
-- its corners at 45 degrees - a circular design, or padding inside the SVG,
-- avoids that.
-- Like the tint, the angle is a property of the label: it can be set before any
-- SVG is there and applies as soon as one arrives, and no image operation changes
-- it - it is kept until resetSvgRotation or resetSvgTransform is called.
-- @param angle Rotation angle in degrees (positive = clockwise).
function Geyser.Label:setSvgRotation (angle)
  return setSvgRotation(self.name, angle)
end

--- Resets the SVG background image rotation to 0 degrees.
function Geyser.Label:resetSvgRotation ()
  return resetSvgRotation(self.name)
end

--- Sets the shear (skew) for the label's SVG background image.
-- The SVG is sheared around its center; label text and background are unaffected.
-- As with rotation, content sheared outside the label is clipped.
-- Like the tint, the shear is a property of the label: it can be set before any
-- SVG is there and applies as soon as one arrives, and no image operation changes
-- it - it is kept until resetSvgShear or resetSvgTransform is called.
-- @param shearX Horizontal shear factor.
-- @param shearY Vertical shear factor.
function Geyser.Label:setSvgShear (shearX, shearY)
  return setSvgShear(self.name, shearX, shearY)
end

--- Resets the SVG background image shear to (0, 0).
function Geyser.Label:resetSvgShear ()
  return resetSvgShear(self.name)
end

--- Resets all SVG transforms (rotation and shear) but preserves tint.
function Geyser.Label:resetSvgTransform ()
  return resetSvgTransform(self.name)
end

--- Allocates an in-RAM pixel canvas on this label or loads an image into it.
-- Clears any existing SVG, movie, or raster pixmap layer while keeping label text.
-- @param widthOrPath Canvas width in pixels (number), or path to an image file (string).
-- @param height Canvas height in pixels (required when widthOrPath is a number).
function Geyser.Label:setLabelCanvas (widthOrPath, height)
  return setLabelCanvas(self.name, widthOrPath, height)
end

--- Blits a tile rectangle from a tileset image onto this label's canvas.
-- @param destX Destination X coordinate on the canvas in pixels.
-- @param destY Destination Y coordinate on the canvas in pixels.
-- @param tilesetPath File path to the tileset image.
-- @param srcX Source X coordinate in the tileset in pixels.
-- @param srcY Source Y coordinate in the tileset in pixels.
-- @param width Tile width in pixels.
-- @param height Tile height in pixels.
function Geyser.Label:blitLabelTile (destX, destY, tilesetPath, srcX, srcY, width, height)
  return blitLabelTile(self.name, destX, destY, tilesetPath, srcX, srcY, width, height)
end

--- Sets the camera center and zoom level for rendering this label's canvas.
-- Uses nearest-neighbor scaling with no smoothing blur.
-- @param centerX Camera center X coordinate in canvas pixels.
-- @param centerY Camera center Y coordinate in canvas pixels.
-- @param zoom Optional zoom multiplier (defaults to 1.0).
function Geyser.Label:setLabelCanvasView (centerX, centerY, zoom)
  return setLabelCanvasView(self.name, centerX, centerY, zoom)
end

--- Converts widget-local label coordinates into canvas pixel coordinates.
-- Accounts for stylesheet borders/padding and any active camera pan/zoom view.
-- @param labelX Local X coordinate on the label.
-- @param labelY Local Y coordinate on the label.
-- @return canvasX, canvasY coordinates on the canvas, or nil and an error message.
function Geyser.Label:getLabelCanvasCoord (labelX, labelY)
  return getLabelCanvasCoord(self.name, labelX, labelY)
end

--- Saves this label's in-RAM canvas to a PNG file.
-- @param filePath Destination file path.
function Geyser.Label:saveLabelCanvas (filePath)
  return saveLabelCanvas(self.name, filePath)
end

--- Sets a tiled background image for this label.
-- It replaces the label's stylesheet with a background-image declaration, which
-- Geyser.Label:resetBackgroundImage takes away again.
-- @param imageFileName The image to use for a background image.
function Geyser.Label:setTiledBackgroundImage (imageFileName)
  self:setStyleSheet("background-image: url(" .. imageFileName .. ");")
end

-- Index just past the quoted string or comment starting at i, or i when none starts there.
local function pastQuoteOrComment(sheet, i)
  local c = sheet:sub(i, i)
  if c == '"' or c == "'" then
    local j = i + 1
    while j <= #sheet and sheet:sub(j, j) ~= c do
      j = j + (sheet:sub(j, j) == "\\" and 2 or 1)
    end
    return math.min(j + 1, #sheet + 1)
  end
  if c == "/" and sheet:sub(i + 1, i + 1) == "*" then
    local finish = sheet:find("*/", i + 2, true)
    return finish and finish + 2 or #sheet + 1
  end
  return i
end

-- The end of the background-image declaration starting at i, or i when none starts there.
local function pastBackgroundImageDeclaration(sheet, i)
  if sheet:sub(i, i + 15):lower() ~= "background-image" then
    return i
  end
  local j = i + 16
  while sheet:sub(j, j):match("^%s$") do
    j = j + 1
  end
  if sheet:sub(j, j) ~= ":" then
    return i
  end
  local parentheses = 0
  j = j + 1
  while j <= #sheet do
    local skipped = pastQuoteOrComment(sheet, j)
    if skipped ~= j then
      j = skipped
    else
      local c = sheet:sub(j, j)
      if c == "(" then
        parentheses = parentheses + 1
      elseif c == ")" and parentheses > 0 then
        parentheses = parentheses - 1
      elseif parentheses == 0 and c == ";" then
        return j + 1
      elseif parentheses == 0 and c == "}" then
        return j
      end
      j = j + 1
    end
  end
  return j
end

-- TLabelModel::styleSheetWithoutBackgroundImage() for a sheet that is not on the label: putting it
-- there to reset it would apply its min-width, qproperty-* and the like to the label.
local function styleSheetWithoutBackgroundImage(sheet)
  local result = {}
  local copiedUpTo = 1
  local braces = 0
  local parentheses = 0
  local declarationCanStart = true
  local i = 1
  while i <= #sheet do
    local skipped = pastQuoteOrComment(sheet, i)
    if skipped ~= i then
      if sheet:sub(i, i) ~= "/" then
        declarationCanStart = false
      end
      i = skipped
    else
      local c = sheet:sub(i, i)
      if c == "(" then
        parentheses = parentheses + 1
      elseif c == ")" and parentheses > 0 then
        parentheses = parentheses - 1
      end
      local finish = i
      if parentheses == 0 and braces == 0 and declarationCanStart then
        finish = pastBackgroundImageDeclaration(sheet, i)
      end
      if finish ~= i then
        result[#result + 1] = sheet:sub(copiedUpTo, i - 1)
        copiedUpTo = finish
        i = finish
      else
        if parentheses == 0 then
          if c == "{" then
            braces = braces + 1
          elseif c == "}" and braces > 0 then
            braces = braces - 1
          end
          if not c:match("^%s$") then
            declarationCanStart = c == ";" or c == "}"
          end
        end
        i = i + 1
      end
    end
  end
  result[#result + 1] = sheet:sub(copiedUpTo)
  return table.concat(result)
end

--- Takes away the label's background image: what setBackgroundImage put there, and every
-- background-image declaration of its stylesheet that is not inside a {...} rule, such as the one
-- setTiledBackgroundImage writes - whoever wrote it. An image in a rule, such as a :hover one, the
-- background shorthand and border-image stay.
-- Unlike the resetBackgroundImage function, this also takes the image out of the stylesheet the
-- label remembers, which setStyleSheet() with no argument puts back.
-- @return true, or nil and a message
function Geyser.Label:resetBackgroundImage()
  local ok, err = resetBackgroundImage(self.name)
  if not ok then
    return nil, err
  end
  -- not a copy of the label's own sheet, which holds the colour setBackgroundColor() adds to it
  if self.stylesheet then
    self.stylesheet = styleSheetWithoutBackgroundImage(self.stylesheet)
  end
  self:autoAdjustSize()
  return true
end

--- Sets a callback to be used when this label is clicked. When this
-- function is called by the event system, details of the event will be
-- appended as the final argument (see @{mouseClickEvent})
-- @param func The function to use.
-- @param ... Parameters to pass to the function. Must be strings or numbers.
-- A right-click menu's own click callback ignores a left click, which is all a screen reader's press is,
-- so its label is a button only when a release callback or a click callback of the script's own can be pressed
local function menuLabelAutomaticRole(label)
  return (label.clickCallback == Geyser.Label.onRightClick and not label.releaseCallback) and "text" or ""
end

-- Applies that role to a menu's label, unless a script chose its role itself
local function settleMenuLabelRole(label)
  if label.rightClickMenu and (not label.accessibleRole or label.accessibleRole == "") then
    setLabelAccessibleRole(label.name, menuLabelAutomaticRole(label))
  end
end

function Geyser.Label:setClickCallback (func, ...)
  setLabelClickCallback(self.name, func, ...)
  self.clickCallback = func
  self.clickArgs = { ... }
  settleMenuLabelRole(self)
end

--- Sets a callback to be used when this label is double clicked. When this
-- function is called by the event system, details of the event will be
-- appended as the final argument (see @{mouseClickEvent})
-- @param func The function to use.
-- @param ... Parameters to pass to the function. Must be strings or numbers.
function Geyser.Label:setDoubleClickCallback (func, ...)
  setLabelDoubleClickCallback(self.name, func, ...)
  self.doubleClickCallback = func
  self.doubleClickArgs = { ... }
end

--- Sets a callback to be used when a mouse click is released over this label. When this
-- function is called by the event system, details of the event will be
-- appended as the final argument (see @{mouseClickEvent})
-- @param func The function to use.
-- @param ... Parameters to pass to the function. Must be strings or numbers.
function Geyser.Label:setReleaseCallback (func, ...)
  setLabelReleaseCallback(self.name, func, ...)
  self.releaseCallback = func
  self.releaseArgs = { ... }
  settleMenuLabelRole(self)
end

--- Sets a callback to be used when the mouse cursor is moved over this label. When this
-- function is called by the event system, details of the event will be
-- appended as the final argument (see @{mouseClickEvent})
-- @param func The function to use.
-- @param ... Parameters to pass to the function. Must be strings or numbers.
function Geyser.Label:setMoveCallback (func, ...)
  setLabelMoveCallback(self.name, func, ...)
  self.moveCallback = func
  self.moveArgs = { ... }
end

--- Sets a callback to be used when the user scrolls over this label. When this
-- function is called by the event system, details of the event will be
-- appended as the final argument (see @{mouseWheelEvent})
-- @param func The function to use.
-- @param ... Parameters to pass to the function. Must be strings or numbers.
function Geyser.Label:setWheelCallback (func, ...)
  setLabelWheelCallback(self.name, func, ...)
  self.wheelCallback = func
  self.wheelArgs = { ... }
end

--- Sets a callback to be used when the mouse passes over this label.
-- @param func The function to use.
-- @param ... Parameters to pass to the function. Must be strings or numbers.
function Geyser.Label:setOnEnter (func, ...)
  setLabelOnEnter(self.name, func, ...)
  self.onEnter = func
  self.onEnterArgs = { ... }
end

--- Sets a callback to be used when the mouse leaves this label.
-- @param func The function to use.
-- @param ... Parameters to pass to the function. Must be strings or numbers.
function Geyser.Label:setOnLeave (func, ...)
  setLabelOnLeave(self.name, func, ...)
  self.onLeave = func
  self.onLeaveArgs = { ... }
end


--- Sets the style sheet of the label
-- @param css The style sheet string
function Geyser.Label:setStyleSheet(css)
  css = css or self.stylesheet
  setLabelStyleSheet(self.name, css)
  self.stylesheet = css
  self:autoAdjustSize()
end

--- Sets the hyperlink styling for the label
-- @param linkColor Color for normal links (e.g., "cyan", "#00ffff")
-- @param visitedColor Color for visited links (e.g., "purple", "#ff00ff")
-- @param underline Whether links should be underlined (default: true)
function Geyser.Label:setLinkStyle(linkColor, visitedColor, underline)
  if underline == nil then
    underline = true
  end
  setLinkStyle(self.name, linkColor, visitedColor, underline)
end

--- Resets the hyperlink styling to Qt defaults
function Geyser.Label:resetLinkStyle()
  resetLinkStyle(self.name)
end

--- Clears the visited links history for this label
function Geyser.Label:clearVisitedLinks()
  clearVisitedLinks(self.name)
end

--- Sets the tooltip of the label
-- @param txt the tooltip txt
-- @param duration the duration of the tooltip
function Geyser.Label:setToolTip(txt, duration)
  duration = duration or 10
  setLabelToolTip(self.name, txt, duration)
  self.toolTip = txt
  self.toolTipDuration = duration
end

--- Sets the name a screen reader announces for the label, in place of its text.
-- Needed for a label that shows only an image or icon. Pass "" to announce its text again.
-- @param name the name to announce
-- @return true, or nil and why the label refused it
function Geyser.Label:setAccessibleName(name)
  local ok, err = setLabelAccessibleName(self.name, name)
  if ok then
    self.accessibleName = name
  end
  return ok, err
end

--- Sets whether a screen reader announces the label as a button or as text.
-- By default it is a button when it has a click or release callback; use "text" for one whose
-- callbacks are not a button's, such as a drag handle. Pass "" to decide by its callbacks again.
-- @param role "button", "text" or ""
-- @return true, or nil and why the label refused it
function Geyser.Label:setAccessibleRole(role)
  local ok, err = setLabelAccessibleRole(self.name, role)
  if ok then
    self.accessibleRole = role
    settleMenuLabelRole(self)
  end
  return ok, err
end

--- Sets whether a screen reader announces the label's new text when it changes, for a label
-- showing something the player should hear about, such as a status or an alert. Only heard
-- with the profile's accessibleLabels setting on; text that hasn't changed is not repeated, and
-- text that changes more than once a second is heard as its latest value, once a second.
-- @param mode "polite" waits for the screen reader to finish, "assertive" interrupts it, "off" stops announcing
-- @return true, or nil and why the label refused it
function Geyser.Label:setLiveRegion(mode)
  local ok, err = setLabelLiveRegion(self.name, mode)
  if ok then
    self.liveRegion = mode
  end
  return ok, err
end

--- Resets the tooltip of the label
function Geyser.Label:resetToolTip()
  resetLabelToolTip(self.name)
  self.toolTip = nil
  self.toolTipDuration = nil
end

--- Set a predefined mouse cursor shape for this label
-- @param cursorShape the name of a predefined cursor shape, or its number in mudlet.cursor
-- See: <a href="https://wiki.mudlet.org/w/CursorShapes">https://wiki.mudlet.org/w/CursorShapes</a>
-- @return true, or nil and a message when the label or the shape is refused, leaving cursorShape as it was
function Geyser.Label:setCursor(cursorShape)
  local ok, err = setLabelCursor(self.name, cursorShape)
  if not ok then
    return nil, err
  end
  -- Get cursorShape as string
  for k,v in pairs(mudlet.cursor) do
    if cursorShape == v then
      cursorShape = k
    end
  end

  self.cursorShape = cursorShape
  return true
end

--- Set a custom mouse cursor shape for this label.
-- See: <a href=https://doc.qt.io/qt-5/qcursor.html#shape>https://doc.qt.io/qt-5/qcursor.html#shape</a>
-- @param customCursor location of your custom cursor. It's suggested to use a png with size of 32x32 which is supported on all platforms
-- @param hotX the X position of the cursor hotspot
-- @param hotY the Y position of the cursor hotspot
function Geyser.Label:setCustomCursor(customCursor, hotX, hotY)
  hotX = hotX or -1
  hotY = hotY or -1
  setLabelCustomCursor(self.name, customCursor, hotX, hotY)
  self.customCursor = customCursor
end

--- Resets the to the default Mouse Cursor Shape for this label
function Geyser.Label:resetCursor()
  resetLabelCursor(self.name)
  self.cursorShape = 0
  self.customCursor = ""
end

--- closes all nested labels
function closeAllLevels(label)
  if label.nestedLabels and label.nestedLabels[1] then
    label = label.nestedLabels[1]
  end
  for i, v in pairs(label.container.Label.scrollV) do
    v[1]:hide()
    v[2]:hide()
  end
  for i, v in pairs(label.container.Label.scrollH) do
    v[1]:hide()
    v[2]:hide()
  end
  for i, v in pairs(label.container.windowList) do
    if v.nestParent then
      v:hide()
    end
  end
end

--- Closes all nested labels under the given label, including any
-- nested children those children might possess
-- @param label The name of the label to use
function closeNestChildren(label)
  local nLabels = label.nestedLabels
  if nLabels then
    for i, v in pairs(nLabels) do
      if type(v) == "table" and v.hide then
        v:hide()
        -- a Geyser.Label's hide() closes its own nest, an override of hide() may not
        if v.nestedLabels and v.hide ~= Geyser.Label.hide then
          closeNestChildren(v)
        end
        if Geyser.Label.scrollV[v.nestParent] then
          Geyser.Label.scrollV[v.nestParent][1]:hide()
          Geyser.Label.scrollV[v.nestParent][2]:hide()
        end
        if Geyser.Label.scrollH[v.nestParent] then
          Geyser.Label.scrollH[v.nestParent][1]:hide()
          Geyser.Label.scrollH[v.nestParent][2]:hide()
        end
      end
    end
  end
end

--- Internal function.  This is a callback from a nested
-- labels scrollbar.
-- @param label The name of the scrollbar
function doNestScroll(label)
  local scrollDir = 0
  if string.find(label.name, "forScroll") then
    scrollDir = 1
  else
    scrollDir = -1
  end
  local bothScrolls
  if (string.sub(label.name, -1, -1) == "V") then
    bothScrolls = Geyser.Label.scrollV[label.nestParent]
  else
    bothScrolls = Geyser.Label.scrollH[label.nestParent]
  end
  local bscroll = bothScrolls[1]
  local fscroll = bothScrolls[2]
  local scrollDiff = fscroll.scroll - bscroll.scroll
  fscroll.scroll = fscroll.scroll + scrollDir
  bscroll.scroll = bscroll.scroll + scrollDir
  if bscroll.scroll < 0 then
    bscroll.scroll = 0
    fscroll.scroll = scrollDiff
  end
  if fscroll.scroll >= fscroll.maxScroll then
    fscroll.scroll = fscroll.maxScroll
    bscroll.scroll = fscroll.scroll - scrollDiff
  end
  bscroll.nestParent:displayNest()
end

-- getUserWindowSize warns in the Central Debug Console about any other name,
-- such as a scroll box's or a user window deleted behind Geyser's back
local function labelWindowSize(windowname)
  if windowType(windowname) == "userwindow" then
    local width, height = getUserWindowSize(windowname)
    if width then
      return width, height
    end
  end
  return getMainWindowSize()
end

-- a right click menu level flies out the way its parent item did, unless only
-- the other side of that item has room for it
local function fitMenuLevel(parent, windowWidth)
  local items = parent.nestedLabels
  local first = items and items[1]
  if not first or not first.menuName then
    return
  end
  local flyDir = parent.flyDir or first.flyDir
  if flyDir ~= "R" and flyDir ~= "L" then
    return
  end
  local width = first.get_width()
  local x = parent.get_x()
  local fitsRight = x + parent.get_width() + width <= windowWidth
  local fitsLeft = x - width >= 0
  if flyDir == "R" and not fitsRight and fitsLeft then
    flyDir = "L"
  elseif flyDir == "L" and not fitsLeft and fitsRight then
    flyDir = "R"
  end
  for _, item in ipairs(items) do
    item.flyDir = flyDir
  end
  -- the scroll buttons outlive the menu being closed, so they would keep the side they were made on
  for _, scrolls in pairs({Geyser.Label.scrollV[parent] or {}, Geyser.Label.scrollH[parent] or {}}) do
    for _, scroll in ipairs(scrolls) do
      scroll.flyDir = flyDir
    end
  end
end

--- Displays the nested elements within label, and orients them
-- appropriately
-- @param label The name of the label to use
function Geyser.Label:displayNest()
  local maxDim = {}
  local flyMap = { R = { 1, 0 }, L = { -1, 0 }, T = { 0, -1 }, B = { 0, 1 } }
  maxDim["H"], maxDim["V"] = labelWindowSize(self.windowname)
  fitMenuLevel(self, maxDim["H"])
  local parent = self
  --build a list of the labels we can use until we hit the max
  local nestedLabels = {}
  nestedLabels["V"] = {}
  nestedLabels["H"] = {}
  local layout = {}
  layout["V"] = 0
  layout["H"] = 0
  local scrollStartV, scrollEndV, scrollStartH, scrollEndH = nil, nil, nil, nil
  local scrollV, scrollH = nil, nil
  if Geyser.Label.scrollV[parent] then
    scrollStartV = Geyser.Label.scrollV[parent][1].scroll
    scrollEndV = Geyser.Label.scrollV[parent][2].scroll
  end
  if Geyser.Label.scrollH[parent] then
    scrollStartH = Geyser.Label.scrollH[parent][1].scroll
    scrollEndH = Geyser.Label.scrollH[parent][2].scroll
  end
  local entryCount = { V = 0, H = 0 }
  parent.nestedLabels = parent.nestedLabels or {}
  for i, v in pairs(parent.nestedLabels) do
    entryCount[v.layoutDir] = entryCount[v.layoutDir] + 1
    if v.layoutDir == "V" and not scrollV then
      if layout[v.layoutDir] + v.get_height() <= maxDim[v.layoutDir] then
        if not scrollStartV or (entryCount[v.layoutDir] > scrollStartV and entryCount[v.layoutDir] < scrollEndV) then
          table.insert(nestedLabels[v.layoutDir], v)
          layout[v.layoutDir] = layout[v.layoutDir] + v.get_height()
        end
      else
        scrollV = true
        table.remove(nestedLabels[v.layoutDir])
        table.remove(nestedLabels[v.layoutDir])
        v:hide()
      end
    elseif v.layoutDir == "H" and not scrollH then
      if layout[v.layoutDir] + v.get_height() <= maxDim[v.layoutDir] then
        if not scrollStartH or (entryCount[v.layoutDir] > scrollStartH and entryCount[v.layoutDir] < scrollEndH) then
          table.insert(nestedLabels[v.layoutDir], v)
          layout[v.layoutDir] = layout[v.layoutDir] + v.get_width()
        end
      else
        scrollH = true
        table.remove(nestedLabels[v.layoutDir])
        table.remove(nestedLabels[v.layoutDir])
        v:hide()
      end
    end
  end
  --see how far we need to offset to the top or to the left to fit what we're displaying
  local parX = parent.get_x()
  local parY = parent.get_y()
  local parH = parent.get_height()
  local parW = parent.get_width()
  local xOffset, yOffset = 0, 0
  if scrollV or (Geyser.Label.scrollV and Geyser.Label.scrollV[parent]) then
    if not Geyser.Label.scrollV[parent] then
      Geyser.Label.scrollV[parent] = Geyser.Label:addScrollbars(nestedLabels["V"][1].nestParent, nestedLabels["V"][1].flyDir .. nestedLabels["V"][1].layoutDir)
      local numLabels = #nestedLabels["V"]
      Geyser.Label.scrollV[parent][1].scroll = 0
      Geyser.Label.scrollV[parent][2].scroll = numLabels + 1
    end
    table.insert(nestedLabels["V"], 1, Geyser.Label.scrollV[parent][1])
    table.insert(nestedLabels["V"], Geyser.Label.scrollV[parent][2])
    layout["V"] = layout["V"] + Geyser.Label.scrollV[parent][1].get_height() + Geyser.Label.scrollV[parent][2].get_height()
  end
  if scrollH or (Geyser.Label.scrollH and Geyser.Label.scrollH[parent]) then
    if not Geyser.Label.scrollH[parent] then
      Geyser.Label.scrollH[parent] = Geyser.Label:addScrollbars(nestedLabels["H"][1].nestParent, nestedLabels["H"][1].flyDir .. nestedLabels["H"][1].layoutDir)
      local numLabels = #nestedLabels["H"]
      Geyser.Label.scrollH[parent][1].scroll = 0
      Geyser.Label.scrollH[parent][2].scroll = numLabels + 1
    end
    table.insert(nestedLabels["H"], 1, Geyser.Label.scrollH[parent][1])
    table.insert(nestedLabels["H"], Geyser.Label.scrollH[parent][2])
    layout["H"] = layout["H"] + Geyser.Label.scrollH[parent][1].get_width() + Geyser.Label.scrollH[parent][2].get_width()
  end
  if layout["H"] > maxDim["H"] then
    xOffset = parX
  elseif layout["H"] > (maxDim["H"] - parX) then
    xOffset = parX - (maxDim["H"] - layout["H"])
  end
  if layout["V"] > maxDim["V"] then
    yOffset = parY
  elseif layout["V"] > (maxDim["V"] - parY) then
    yOffset = parY - (maxDim["V"] - layout["V"])
  end
  local flyIndex = { R = 0, L = 0, T = 0, B = 0 }
  local yOffsetT = 0
  for i, v in pairs(nestedLabels["V"]) do
    local width = v.get_width()
    local height = v.get_height()
    local number = #nestedLabels["V"]

    if v.flyDir == "L" then
      v.x = parX + flyMap[v.flyDir][1] * width
    else
      v.x = parX + flyMap[v.flyDir][1] * parW
    end

    -- T and B use their own offset values
    if v.flyDir == "T" then
      v.y = parY + flyMap[v.flyDir][2] * height * (number - flyIndex[v.flyDir]) + yOffsetT
      if v.y < 0 then
        yOffsetT = v.y * -1
        v.y = 0
      end
    else

      local edge = parY + parH + (number * height)
      if edge > maxDim["V"]  and v.flyDir == "B" then
        yOffsetT = edge - maxDim["V"]
      else
        yOffsetT = yOffset
      end

      v.y = parY + flyMap[v.flyDir][2] * parH - yOffsetT + height * flyIndex[v.flyDir]
    end

    v:show()
    v:raise()
    moveWindow(v.name, v.x, v.y)
    v:set_constraints()
    flyIndex[v.flyDir] = flyIndex[v.flyDir] + 1
  end
  local flyIndex = { R = 0, L = 0, T = 0, B = 0 }
  local xOffsetL = 0
  for i, v in pairs(nestedLabels["H"]) do
    local width = v.get_width()
    local height = v.get_height()
    local number = #nestedLabels["H"]
    -- L and H use their own offset values
    if v.flyDir == "L" then
      v.x = parX + flyMap[v.flyDir][1] * width * (number - flyIndex[v.flyDir]) + xOffsetL
      if v.x < 0 then
        xOffsetL = v.x * -1
        v.x = 0
      end
    else
      local edge = parX + parW + (number * width)
      if edge > maxDim["H"]  and v.flyDir == "R" then
        xOffsetL = edge - maxDim["H"]
      else
        xOffsetL = xOffset
      end
      v.x = parX + flyMap[v.flyDir][1] * parW - xOffsetL + width * flyIndex[v.flyDir]
    end

    if v.flyDir == "T" then
      v.y = parY + flyMap[v.flyDir][2] * height
    else
      v.y = parY + flyMap[v.flyDir][2] * parH
    end

    v:show()
    v:raise()
    moveWindow(v.name, v.x, v.y)
    v:set_constraints()
    flyIndex[v.flyDir] = flyIndex[v.flyDir] + 1
  end
end

--- Internal function when a parent nest element is clicked
--- to lay out the nested elements within
-- @param label The name of the label to use
function doNestShow(label)
  --Check if children are visible
  local lhidden = true
  if Geyser.Label.closeAllTimer then
    killTimer(Geyser.Label.closeAllTimer)
  end

  Geyser.Label.closeAllTimer = tempTimer(5, function() closeAllLevels(label) end)

  if label.nestedLabels and #label.nestedLabels > 0 then
    lhidden = label.nestedLabels[1].hidden
  end
  if not label.nestParent then
    closeAllLevels(label)
  else
    closeNeighbourChildren(label)
  end
  -- if Children are visible hide them
  if lhidden then
    label:displayNest()
  end
end

function closeNeighbourChildren(label)
 for i,v in ipairs(label.nestParent.nestedLabels) do
  closeNestChildren(v)
 end
end

--- Internal function when a nested element is moused over
--- to lay out the nested elements within that nested element
-- @param label The name of the label to use
function doNestEnter(label)
  if not label then
    return
  end

  if Geyser.Label.closeAllTimer then
    killTimer(Geyser.Label.closeAllTimer)
  end

  if not label.nestParent then
    closeAllLevels(label)
  else
    closeNeighbourChildren(label)
  end

  if label.flyOut and label.nestedLabels then
    label:displayNest()
  end
  --echo("entering label"..label.name.."\n")
  --Geyser.display(label)

end

--- Internal function when a nested element is left
--- to renest elements and restore order
-- @param label The name of the label to use
function doNestLeave(label)
  if Geyser.Label.closeAllTimer then
    killTimer(Geyser.Label.closeAllTimer)
  end
  Geyser.Label.closeAllTimer = tempTimer(.5, function() closeAllLevels(label) end)
end

-- Save a reference to our parent constructor
Geyser.Label.parent = Geyser.Window

-- Overridden constructor
function Geyser.Label:new (cons, container)
  -- Initiate and set label specific things
  cons = cons or {}
  cons.type = cons.type or "label"
  -- the console functions read "" as the main console, so it is no name for a widget
  if cons.name == "" then
    cons.name = nil
  end
  cons.nestParent = cons.nestParent or nil
  cons.format = cons.format or ""
  local taken = mudlet.nameTakenByOtherKind(cons.name, "label", cons.windowname or (container or Geyser).windowname)
  if taken then
    printError(string.format("Geyser.Label '%s' was not created: %s", cons.name, taken), false, false)
    return nil, taken
  end

  -- Call parent's constructor
  local me = self.parent:new(cons, container)

  -- Set the metatable.
  setmetatable(me, self)
  self.__index = self
  me.windowname = me.windowname or me.container.windowname or "main"

  -- workaround for createLabel possibly being overwritten and not understanding the new parent argument
  -- see https://github.com/Mudlet/Mudlet/issues/3393
  local ok, err
  local x, y, width, height = me:pixel_geometry()
  if me.windowname == "main" then
    ok, err = createLabel(me.name, x, y, width, height, me.fillBg)
  else
    ok, err = createLabel(me.windowname, me.name, x, y, width, height, me.fillBg)
  end
  if not mudlet.elementCreated(me.windowname, me.name, ok, err, "label") then
    printError(string.format("Geyser.Label '%s' was not created: %s", me.name, err or "unknown error"), false, false)
  end
-- Geyser.Container:new() settles the hidden constraint before there is a widget to hide, so the hide is made good here
  if me.hidden or me.auto_hidden then
    hideWindow(me.name)
  end
  -- parse any given format string and set sensible defaults
  me:processFormatString(cons.format)

  -- Set any defined colors
  Geyser.Color.applyColors(me)
  -- the constraints table is copied wholesale, so a font entry lands in me.font
  -- without ever reaching the label; clear it first and put it back through
  -- setFont(), which echoes for itself when it takes the font, and does not when
  -- it refuses a font that is not a string. Nothing is written to me.font when
  -- the constraints carry no font: an own field would shadow a prototype's.
  if cons.font ~= nil then
    me.font = ""
    if not me:setFont(cons.font) then
      me:echo()
    end
  else
    me:echo()
  end

  -- Set up mouse hover as the callback if we have one
  if cons.nestflyout then
    me:setOnEnter("doNestShow", me)
  end
  -- Set up the callback if we have one
  if cons.nestable then
    me:setClickCallback("doNestShow", me)
  end
  if me.clickCallback then
    if type(me.clickArgs) == "string" or type(me.clickArgs) == "number" then
      me:setClickCallback(me.clickCallback, me.clickArgs)
    elseif type(me.clickArgs) == "table" then
      me:setClickCallback(me.clickCallback, unpack(me.clickArgs))
    else
      me:setClickCallback(me.clickCallback)
    end
  end

  if me.doubleClickCallback then
    if type(me.doubleClickArgs) == "string" or type(me.doubleClickArgs) == "number" then
      me:setDoubleClickCallback(me.doubleClickCallback, me.doubleClickArgs)
    elseif type(me.doubleClickArgs) == "table" then
      me:setDoubleClickCallback(me.doubleClickCallback, unpack(me.doubleClickArgs))
    else
      me:setDoubleClickCallback(me.doubleClickCallback)
    end
  end

  if me.releaseCallback then
    if type(me.releaseArgs) == "string" or type(me.releaseArgs) == "number" then
      me:setReleaseCallback(me.releaseCallback, me.releaseArgs)
    elseif type(me.releaseArgs) == "table" then
      me:setReleaseCallback(me.releaseCallback, unpack(me.releaseArgs))
    else
      me:setReleaseCallback(me.releaseCallback)
    end
  end

  if me.moveCallback then
    if type(me.moveArgs) == "string" or type(me.moveArgs) == "number" then
      me:setMoveCallback(me.moveCallback, me.moveArgs)
    elseif type(me.moveArgs) == "table" then
      me:setMoveCallback(me.moveCallback, unpack(me.moveArgs))
    else
      me:setMoveCallback(me.moveCallback)
    end
  end

  if me.wheelCallback then
    if type(me.wheelArgs) == "string" or type(me.wheelArgs) == "number" then
      me:setWheelCallback(me.wheelCallback, me.wheelArgs)
    elseif type(me.wheelArgs) == "table" then
      me:setWheelCallback(me.wheelCallback, unpack(me.wheelArgs))
    else
      me:setWheelCallback(me.wheelCallback)
    end
  end


  if me.onEnter then
    if type(me.onEnterArgs) == "string" or type(me.onEnterArgs) == "number" then
      me:setOnEnter(me.onEnter, me.onEnterArgs)
    elseif type(me.onEnterArgs) == "table" then
      me:setOnEnter(me.onEnter, unpack(me.onEnterArgs))
    else
      me:setOnEnter(me.onEnter)
    end
  end

  if me.onLeave then
    if type(me.onLeaveArgs) == "string" or type(me.onLeaveArgs) == "number" then
      me:setOnLeave(me.onLeave, me.onLeaveArgs)
    elseif type(me.onLeaveArgs) == "table" then
      me:setOnLeave(me.onLeave, unpack(me.onLeaveArgs))
    else
      me:setOnLeave(me.onLeave)
    end
  end

  if me.toolTip then
    me.toolTipDuration = me.toolTipDuration or 10
    me:setToolTip(me.toolTip, me.toolTipDuration)
  end

  -- The constraints were copied onto the label already, so each is cleared before its setter
  -- applies it, or a value the label refused would stay on the object
  local accessibleName, accessibleRole, liveRegion = me.accessibleName, me.accessibleRole, me.liveRegion
  me.accessibleName, me.accessibleRole, me.liveRegion = nil, nil, nil
  for _, setting in ipairs({
    {"accessibleName", accessibleName, me.setAccessibleName},
    {"accessibleRole", accessibleRole, me.setAccessibleRole},
    {"liveRegion", liveRegion, me.setLiveRegion},
  }) do
    local key, value, setter = setting[1], setting[2], setting[3]
    if value then
      -- The setter raises on anything Lua cannot read as a string, which would leave this label half built
      local ok, err
      if type(value) == "string" or type(value) == "number" then
        ok, err = setter(me, value)
      else
        err = string.format("%s must be a string, got %s", key, type(value))
      end
      if not ok then
        debugc(string.format("Geyser.Label:new(): %s refused for '%s': %s", key, me.name, tostring(err)))
      end
    end
  end

  -- Set clickthrough if included in constructor
  if cons.clickthrough then me:enableClickthrough() end

  if me.stylesheet then me:setStyleSheet() end
  me:autoAdjustSize()
  --print("  New in " .. self.name .. " : " .. me.name)
  return me
end

-- internal function: hides or shows a label's nested labels and its "More..."
-- scroll labels along with the label itself, when its container hides or shows it
local function cascadeToNest(label, method)
  for _, v in pairs(label.nestedLabels or {}) do
    if type(v) == "table" and v[method] then
      v[method](v, true)
    end
  end
  for _, scrolls in ipairs({Geyser.Label.scrollV, Geyser.Label.scrollH}) do
    if scrolls[label] then
      scrolls[label][1][method](scrolls[label][1], true)
      scrolls[label][2][method](scrolls[label][2], true)
    end
  end
end

--- Hides the label and closes its open nest. Hidden because its container was,
-- the nest is hidden along with it instead, and comes back when the container is shown.
-- @param auto true when the label is hidden because its container was hidden
function Geyser.Label:hide(auto)
  if auto then
    cascadeToNest(self, "hide")
  elseif self.nestedLabels then
    closeNestChildren(self)
  end
  Geyser.Container.hide(self, auto)
end

--- Shows the label. Shown because its container was, it also brings back the
-- nested labels that were hidden along with it.
-- @param auto true when the label is shown because its container was shown
function Geyser.Label:show(auto)
  -- the nest parent's container may still be hidden when this label's own one comes
  -- back; showing the parent again brings this label back with it. A parent that is
  -- only closed is not waited on: its nest is closed too and stays hidden, but must
  -- drop auto_hidden, or opening the parent later could never show it
  local parent = self.nestParent
  if auto and parent and parent.auto_hidden then
    return false
  end
  if Geyser.Container.show(self, auto) == false then
    return false
  end
  if auto then
    cascadeToNest(self, "show")
  end
end

-- internal function: a label deleted on its own may share its name with a newer
-- label by now, and deleting it again would take that label with it
local function stillRegistered(label)
  return type(label) == "table" and label.delete and label.container
    and label.container.windowList[label.name] == label
end

-- internal function: forgets the "More..." scroll labels a nest keeps in scrolls
-- (Geyser.Label.scrollV or scrollH) and deletes the ones still registered
local function deleteScrollLabels(scrolls, owner)
  local scrollLabels = scrolls[owner]
  if scrollLabels then
    scrolls[owner] = nil
    for _, scrollLabel in ipairs(scrollLabels) do
      if stillRegistered(scrollLabel) then
        scrollLabel:delete()
      end
    end
  end
end

-- internal function: takes a deleted item out of its menu's MenuItems, so that the
-- next rebuild does not bring it back as a new label without its action or style
local function forgetMenuItem(menu, item)
  local items = menu.MenuItems
  local at = type(items) == "table" and table.index_of(items, item.menuName)
  if not at then
    return
  end
  table.remove(items, at)
  if type(items[at]) == "table" then
    table.remove(items, at)
  end
  -- changeMenuIndex goes by these without rebuilding the menu first
  for i, name in ipairs(items) do
    if type(name) == "string" and menu.MenuLabels[name] then
      menu.MenuLabels[name].tblIndex = i
    end
  end
  for i, label in ipairs(menu.nestedLabels) do
    label.index = i
  end
end

--- Deletes the label using the C++ deleteLabel function, along with its nested
-- labels, its own "More..." scroll labels and its right click menu items.
-- Nested labels sit in the container addChild was given (by default this label's
-- user window, or the Geyser root for a label in the main window), so the
-- cascading delete of this label's container may not reach them.
function Geyser.Label:type_delete()
  local parent = self.nestParent
  local siblings = parent and parent.nestedLabels
  if siblings then
    -- a new list rather than table.remove(), so that a script deleting a nest from
    -- an ipairs() loop over it does not skip every other label
    local kept, found = {}, false
    for i = 1, table.maxn(siblings) do
      if siblings[i] == self then
        found = true
      elseif siblings[i] ~= nil then
        kept[#kept + 1] = siblings[i]
      end
    end
    if found then
      parent.nestedLabels = kept
    end
    if parent.MenuLabels and parent.MenuLabels[self.menuName] == self then
      parent.MenuLabels[self.menuName] = nil
      forgetMenuItem(parent, self)
    end
  end
  -- a scroll label deleted on its own, or by the cascade of the container it was
  -- made in, must not stay cached: the nest would reuse it, and hiding or showing
  -- the nest parent would act on whichever label has its name now
  for _, scrolls in ipairs({Geyser.Label.scrollV, Geyser.Label.scrollH}) do
    local pair = parent and scrolls[parent]
    if pair and (pair[1] == self or pair[2] == self) then
      deleteScrollLabels(scrolls, parent)
    end
  end
  if self.nestedLabels then
    local nested = self.nestedLabels
    self.nestedLabels = {}
    -- a menu item can leave nestedLabels and still be a label of this menu: a
    -- hidden one, or an attach label Adjustable.Container:onEnterAtt left out.
    -- Emptied first so that its items, going with the whole menu, leave the
    -- MenuItems list the script handed in as it was.
    local menuLabels = self.MenuLabels
    if menuLabels then
      self.MenuLabels = {}
    end
    for _, item in pairs(menuLabels or {}) do
      nested[#nested + 1] = item
    end
    for _, child in pairs(nested) do
      if stillRegistered(child) then
        child:delete()
      end
    end
  end
  deleteScrollLabels(Geyser.Label.scrollV, self)
  deleteScrollLabels(Geyser.Label.scrollH, self)
  deleteLabel(self.name)
end

--- Overridden constructor to use add2
function Geyser.Label:new2 (cons, container)
  cons = cons or {}
  cons.useAdd2 = true
  return self:new(cons, container)
end

--- internal function that adds the "More..." scrollbars
function Geyser.Label:addScrollbars(parent, layout)
  local label = parent.nestedLabels[1]
  local flyDir, layoutDir

  flyDir = string.sub(layout, 1, 1)
  layoutDir = string.sub(layout, 2, 2)

  local cons = { name = "forScroll" .. label.name .. layout, x = label:get_x(), y = label:get_y(),
    width = label:get_width(), layoutDir = layoutDir, flyDir = flyDir, height = label:get_height(), message = "More..." }

  local forward = Geyser.Label:new(cons, label.container)

  forward.nestParent = parent
  forward.maxScroll = #parent.nestedLabels + 1
  forward:setOnEnter("doNestEnter", forward)
  forward:setOnLeave("doNestLeave", forward)
  forward:setClickCallback("doNestScroll", forward)
  cons.name = "backScroll" .. label.name .. layout

  local backward = Geyser.Label:new(cons, label.container)
  backward.nestParent = parent
  backward:setOnEnter("doNestEnter", backward)
  backward:setOnLeave("doNestLeave", backward)
  backward:setClickCallback("doNestScroll", backward)

  return { backward, forward }
end

--- Add a child to this label.
-- @param cons table of Geyser window options such as name, width, and height
-- @param cons.name a unique name for the label
-- @param cons.height height of the label - specify it as the defaults are huge
-- @param cons.width width of the label - specify it as the defaults are huge
-- @param[opt='LV'] cons.layoutDir specifies in which direction and axis should the labels align, where 2 letters combine into the option: first letter R for right, L for left, T for top, B for bottom, followed by the orientation: V for vertical or H for horizontal. So options are: layoutDir="RV", layoutDir="RH", layoutDir="LV", layoutDir="LH", and so on
-- @param[opt=false] cons.flyOut allows labels to show up when mouse is hovered over
-- @param[opt=''] cons.message initial message to show on the label
-- @param[opt='white'] cons.fgColor optional foreground colour - colour to use for text on the label
-- @param[opt='dark grey'] cons.color optional background colour - colour of the whole label
-- @param[opt=1] cons.fillBg 1 if the background is to be filled, 0 for no background
-- @param container the container to add as a child
function Geyser.Label:addChild(cons, container)
  cons = cons or {}
  cons.type = cons.type or "nestedLabel"
  if self.windowname ~= "main" and not container then
    container = Geyser.parentWindows[self.windowname]
  end
  local flyOut = false
  local flyDir, layoutDir
  if cons.layoutDir then
    flyDir = string.sub(cons.layoutDir, 1, 1)
    layoutDir = string.sub(cons.layoutDir, 2, 2)
  else
    flyDir = "L"
    layoutDir = "V"
  end
  local me, taken = Geyser.Label:new(cons, container)
  if not me then
    return nil, taken
  end
  --this is our parent
  me.nestParent = self
  me:setOnEnter("doNestEnter", me)
  me:setOnLeave("doNestLeave", me)

  me.flyDir = flyDir
  me.layoutDir = layoutDir
  self.nestedLabels = self.nestedLabels or {}
  for i, v in pairs(self.nestedLabels) do
    if v.name == me.name then
      self.nestedLabels[i] = nil
      break
    end
  end
  if me.index then
    table.insert(self.nestedLabels, me.index, me)
  else
    self.nestedLabels[#self.nestedLabels + 1] = me
  end
  me:hide()
  return me
end

--- Sets label to no longer intercept mouse events
--- @return true, or nil and an error message if the label no longer exists
function Geyser.Label:enableClickthrough()
  self.clickthrough = true
  return enableClickthrough(self.name)
end

--- Sets label to once again intercept mouse events
--- @return true, or nil and an error message if the label no longer exists
function Geyser.Label:disableClickthrough()
  self.clickthrough = false
  return disableClickthrough(self.name)
end

-- internal function to change the layout of the rightClick menu if we are at the right edge
-- @param labelNest Nested Labels
-- @param fdir flying direction of the label
local function changeMenuLayout(labelNest, fdir)
  if not labelNest then
    return
  end
  for k, v in pairs(labelNest) do
    v.flyDir = fdir
    changeMenuLayout(v.nestedLabels, fdir)
  end
end

-- internal function to add or restyle an element
local function addElement(self, name, configLabel, myMenu, depth, index, restyle)
  myMenu.MenuLabels[name] = myMenu.MenuLabels[name] or
  myMenu:addChild(
  {
    index = index,
    depth = depth,
    menuName = name,
    width = configLabel["MenuWidth"..depth] or configLabel["MenuWidth"],
    height = configLabel["MenuHeight"..depth] or configLabel["MenuHeight"],
    name = myMenu.name..name,
    format = configLabel["MenuFormat"..depth] or configLabel["MenuFormat"],
    font = configLabel["MenuFont"..depth] or configLabel["MenuFont"],
    fgColor = "nocolor",
    message = name,
    color = "red",
    layoutDir = "RV",
    flyOut = true,
    nestable = true,
  }
)
if not myMenu.MenuLabels[name] then
  return false
end
-- ensure Labels are on the same parent window
if self.windowname ~= myMenu.MenuLabels[name].windowname then
  if self.windowname == "main" then
    myMenu.MenuLabels[name]:changeContainer(Geyser)
  else
    myMenu.MenuLabels[name]:changeContainer(Geyser.parentWindows[self.windowname])
  end
end

if restyle then
  myMenu.MenuLabels[name].stylesheet = nil
end

-- every addMenuLabel walks the whole menu again, and Qt restyles a label even
-- when it is handed the sheet it already has, so only unstyled items get one
if not myMenu.MenuLabels[name].stylesheet then
  local Style = configLabel["Style"..depth] or configLabel["Style"]
  local MenuStyle = configLabel["MenuStyle"..depth] or configLabel["MenuStyle"]
  MenuStyle = MenuStyle or configLabel.MenuStyleMode[string.lower(Style)]
  myMenu.MenuLabels[name]:setStyleSheet(MenuStyle)
end
return true
end

-- internal function to create the right click Menu Labels
function Geyser.Label:createMenuItems(restyle, MenuItems, configLabel, myMenu, depth)

  depth = depth or 1
  MenuItems = MenuItems or self.MenuItems
  self.MenuItems = MenuItems
  myMenu = myMenu or self.rightClickMenu
  configLabel = configLabel or myMenu
  myMenu.MenuLabels = myMenu.MenuLabels or {}
  local index = 1

  for i = 1, #MenuItems do
    -- an item another kind of element holds the name of is left out, Geyser.Label:new having said why
    if type(MenuItems[i]) == "string"
      and addElement(self, MenuItems[i], configLabel, myMenu, depth, index, restyle) then
      local item = myMenu.MenuLabels[MenuItems[i]]
      item.index = index
      item.tblIndex = i
      -- a hidden item is out of nestedLabels, so the items after it move up
      if not item.ignore then
        index = index + 1
      end
    end
    --Ignore all children if parent is hidden
    if type(MenuItems[i]) == "table" and not MenuItems[i - 1].ignore and myMenu.MenuLabels[MenuItems[i - 1]] then
      myMenu.MenuLabels[MenuItems[i - 1]]:createMenuItems(restyle, MenuItems[i], configLabel, myMenu.MenuLabels[MenuItems[i - 1]], depth + 1)
      myMenu.MenuLabels[MenuItems[i - 1]].isParent = true
    end
  end
end

function Geyser.Label:styleMenuItems(mode, css)
  local menu = self.rightClickMenu
  mode = mode or menu.Style
  menu.Style = mode
  css = css or menu.MenuStyle
  menu.MenuStyle = css
  self:createMenuItems(true)
end

-- internal function to handle the onRightClick event
-- @param oldClickCallBack previous clickcallback function
-- @param oldClickArgs previous clickcallback args
-- @param event the onClick event
function Geyser.Label:onRightClick(event)
  closeAllLevels(self.rightClickMenu)
  if event.button == "RightButton" then
    local winw = labelWindowSize(self.windowname)
    local mousepos = self:get_x() + event.x
    local maxdiff = tonumber(self.rightClickMenu.MenuWidth)
    local diff = winw - mousepos
    local flyDir = self.rightClickMenu.nestedLabels[1].flyDir
    if diff <= maxdiff and flyDir == "R" then
      changeMenuLayout(self.rightClickMenu.nestedLabels, "L")
    elseif diff > maxdiff and flyDir == "L" then
      changeMenuLayout(self.rightClickMenu.nestedLabels, "R")
    end
    self.rightClickMenu:move(event.x, event.y)
    doNestShow(self.rightClickMenu)
  end
end

--- Finds and returns a right click menu item.
-- @param name name of the menu item. If the menu item has a parent name needs to be given as "Parent.MenuItemName"
-- @param parent only used internally the right click menu [optional]
-- @param findParent only used internally to return a Parent [optional]
function Geyser.Label:findMenuElement(name, parent, findParent)
  if not name then
    return
  end
  local parent = parent or self.rightClickMenu
  local menu = parent.MenuItems
  local parentName = parent.menuName
  for i = 1, #menu do
    local item = menu[i]
    if type(item) == "string" then
      item = parentName and parentName.."."..item or item
      if item == name and not findParent then
        return parent.MenuLabels[menu[i]], menu
      end
      if findParent and item == name and type(menu[i + 1]) == "table" then
        return parent.MenuLabels[menu[i]], menu[i + 1]
      end
    end
    if type(item) == "table" then
      local itemParent = menu[i-1]
      local element, menuTable = self:findMenuElement(name, parent.MenuLabels[itemParent], findParent)
      if element then
        return element, menuTable
      end
    end
  end
  return nil, "findMenuElement: Couldn't find menu element "..name
end

--- Sets a action to be used when this label from the right click menu is clicked
-- @param name Name of the menu item. If the menu item has a parent name needs to be given as "Parent.MenuItemName"
-- @param ... Parameters to pass to the function. Will be passed directly to the setClickCallback function.
-- @see Geyser.Label:setClickCallback
function Geyser.Label:setMenuAction(name, ...)
  local menuElement = self:findMenuElement(name)
  if not menuElement then
    error ("setMenuAction: Couldn't find menu element "..name)
  end
  menuElement:setClickCallback(...)
end

--- hides a right click menu item
-- @param name Name of the menu item. If the menu item has a parent name needs to be given as "Parent.MenuItemName"
function Geyser.Label:hideMenuLabel(name)
  local menuElement = self:findMenuElement(name)
  if not menuElement then
    error ("hideMenuLabel: Couldn't find menu element "..name)
  end
  local nestTable = menuElement.nestParent.nestedLabels
  local index = table.index_of(menuElement.nestParent.nestedLabels, menuElement)
  -- If it's already hidden do nothing
  if menuElement.ignore then
    return
  end
  menuElement.MenuIndex = index
  menuElement.MenuNestTable = nestTable
  menuElement.ignore = true
  menuElement:hide()
  table.remove(nestTable, index)
  self:createMenuItems()
end

--- shows a previously hidden right click menu item
-- @param name Name of the menu item. If the menu item has a parent name needs to be given as "Parent.MenuItemName"
function Geyser.Label:showMenuLabel(name)
  local menuElement = self:findMenuElement(name)
  if not menuElement then
    error ("showMenuLabel: Couldn't find menu element "..name)
  end
  -- If it's already shown do nothing
  if not menuElement.ignore then
    return
  end
  menuElement.ignore = false
  -- hide() while a parent container is hidden also sets auto_hidden, including
  -- on a child in a nested submenu. The menu window stays hidden, so that
  -- parent's later show never clears those flags, and opening the submenu
  -- skips the child. show(true) clears auto_hidden on this item and its nest
  -- and leaves hidden set: displayNest shows the windows.
  menuElement:show(true)
  -- the parent's list, not the one it was hidden from: deleting a sibling replaces it
  local nestTable = menuElement.nestParent.nestedLabels
  table.insert(nestTable, math.min(menuElement.MenuIndex, #nestTable + 1), menuElement)
  self:createMenuItems()
end

local function menuIndexProblem(index, count)
  if type(index) ~= "number" or index ~= math.floor(index) then
    return string.format("index must be a whole number, got %s (%s)", tostring(index), type(index))
  end
  if index < 1 or index > count then
    return string.format("index %s out of range (1-%d)", tostring(index), count)
  end
end

--- adds a new item to the right click menu
-- @param name Name of the new menu item.
-- @param parent name of the parent where the new item will be created in (optional)
-- @param index of the new menu item (optional), a whole number from 1 to the number of
--        items at that level once it is added; any other index adds nothing and returns
--        false plus a message. Not usable together with a nested
--        parent: an item is named for the parent it sits in, so the index lookup
--        misses and raises.
-- @return true, or false plus a message when the item cannot be added
function Geyser.Label:addMenuLabel(name, parent, index)
  if type(name) ~= "string" then
    return false, "addMenuLabel: needs the name of the item to add as a string, got "..type(name)
  end

  local menuElement, menuParent = self:findMenuElement(parent, self.rightClickMenu, true)

  -- findMenuElement reports failure as nil plus a message, so the second return
  -- is a string rather than nil when it fails and cannot be tested for absence -
  -- the element is what has to be checked. With findParent set it only answers
  -- for a parent that is followed by a submenu table, so a parent declared
  -- without one lands here as well: appending to it has nowhere to go.
  if parent and not menuElement then
    return false, "addMenuLabel: Couldn't find menu parent "..parent
  end

  menuElement = menuElement or self.rightClickMenu
  menuParent = menuParent or self.rightClickMenu.MenuItems

  if index then
    local count = #(menuElement.nestedLabels or {})
    local existing = menuElement.MenuLabels[name]
    if not existing or existing.ignore then
      count = count + 1
    end
    local problem = menuIndexProblem(index, count)
    if problem then
      return false, "addMenuLabel: "..problem
    end
  end

  if parent then
    parent = parent.."."
  else
    parent = ""
  end

  if not menuElement.MenuLabels[name] then
    menuParent[#menuParent + 1] = name
  elseif menuElement.MenuLabels[name].ignore then
    self:showMenuLabel(parent..name)
  end

  self:createMenuItems()

  if index then
    self:changeMenuIndex(parent..name, index)
  end

  return true
end

--- changes a right click menu items index
-- @param name Name of the menu item. If the menu item has a parent name needs to be given as "Parent.MenuItemName"
-- @param index the new position among the item's siblings, a whole number from 1 to the
--        number of items at that level; any other index raises an error and leaves the menu as it was
function Geyser.Label:changeMenuIndex(name, index)
  local menuElement, menuTable = self:findMenuElement(name, self.rightClickMenu)

  if not menuElement then
    error ("changeMenuIndex: Couldn't find menu element "..name)
  end

  local nestTable = menuElement.nestParent.nestedLabels
  local problem = menuIndexProblem(index, #nestTable)
  if problem then
    error("changeMenuIndex: "..problem)
  end
  local newindex = nestTable[index].tblIndex

  -- table index is not the same as index
  -- if element is parent behave differently
  if nestTable[index].isParent then
    if newindex > menuElement.tblIndex then
      newindex = newindex + 1
    end
  end
  --nestTable
  table.remove(nestTable, menuElement.index)
  table.insert(nestTable, index, menuElement)

  menuElement.index = index

  -- MenuItems Table
  -- parents need to bring also their children to their index
  if menuElement.isParent then
    local child = menuTable[menuElement.tblIndex + 1]
    if newindex > menuElement.tblIndex then
      newindex = newindex - 1
    end
    table.remove(menuTable, menuElement.tblIndex + 1)
    table.remove(menuTable, menuElement.tblIndex)
    table.insert(menuTable, newindex, child)
    table.insert(menuTable, newindex, menuElement.menuName)
  else
    table.remove(menuTable, menuElement.tblIndex)
    table.insert(menuTable, newindex, menuElement.menuName)
  end
  self:createMenuItems()
end

--- creates a right click menu for your Label
---@param cons different parameters controlling the size and style of the right click menu elements
--@param[opt="140" ] cons.MenuWidth  default menu width of your right click menu. to give levels different width add a number at the end per level usage MenuWidth1
--@param[opt="25" ] cons.MenuWidth default menu height of your right click menu. to give levels different height add a number at the end per level usage MenuHeight1
--@param[opt="c10"] cons.MenuFormat default font/echo format of your right click menu. different levels can use different formatting. usage MenuFormat1 MenuFormat2
--@param[opt="light"] cons.Style default styling mode of your right click menu. 2 possible modes "light" and "dark". different levels can also have different styling modes
--@param cons.MenuStyle default style of your menu. if this is given cons.Style will be ignored. different levels can also have different MenuStyles
--@param cons.MenuItems list of right click menu items/elements. usage example: MenuItems = {"First", "Second", {"First"},"Third"}
function Geyser.Label:createRightClickMenu(cons)
  cons.width = "0"
  cons.height = "0"
  cons.nestable = true
  cons.name = self.name .. "rightClickMenu"
  cons.MenuWidth = cons.MenuWidth or 140
  cons.MenuHeight = cons.MenuHeight or 25
  cons.MenuFormat = cons.MenuFormat or "c10"
  cons.MenuStyleMode = {}
  cons.MenuStyleMode["light"] = [[QLabel::hover{ background-color: rgba(0,150,255,100%); color: white;} QLabel::!hover{color: black; background-color: rgba(240,240,240,100%);} ]]
  cons.MenuStyleMode["dark"] = [[QLabel::hover{ background-color: #282828;  color: #808080;} QLabel::!hover{color: #707070; background-color:#181818;}]]

  cons.Style = cons.Style or "light"

  local firstMenu = not self.rightClickMenu
  if firstMenu then
    self:setClickCallback(self.onRightClick, self)
  end

  -- create a label with a nestable=true property as base menu
  self.rightClickMenu = Geyser.Label:new(cons, self)
  if firstMenu then
    settleMenuLabelRole(self)
  end
  self:createMenuItems(nil, cons.MenuItems)
end

---
-- The table returned by @{setClickCallback}
-- @field x The x coordinate of the click local to the label
-- @field y The y coordinate of the click local to the label
-- @field globalX The global x coordinate of the click
-- @field globalY The global y coordinate of the click
-- @field button A string corresponding to the button clicked
-- @field buttons A table of strings corresponding to additional buttons held down during the click event
-- @table mouseClickEvent

---
-- The table returned by @{setWheelCallback}
-- @field x The x coordinate of the click local to the label
-- @field y The y coordinate of the click local to the label
-- @field globalX The global x coordinate of the click
-- @field globalY The global y coordinate of the click
-- @field buttons A table of strings corresponding to additional buttons held down during the click event
-- @field angleDeltaX A number corresponding with the vertical wheel motion. For most devices, this number is in increments of 120
-- @field angleDeltaY A number corresponding with the horizontal wheel motion. For most devices, this number is in increments of 120
-- @table mouseWheelEvent

--- Returns a table in the format of getTextFormat which describes the default formatting created by any stylesheets.
-- which are applied to the label, or nil and an error message if the label no longer exists.
-- See: <a href="https://wiki.mudlet.org/w/Manual:Lua_Functions#getLabelFormat">https://wiki.mudlet.org/w/Manual:Lua_Functions#getLabelFormat</a>
-- See: <a href="https://wiki.mudlet.org/w/Manual:Lua_Functions#getTextFormat">https://wiki.mudlet.org/w/Manual:Lua_Functions#getLabelFormat</a>
function Geyser.Label:getFormat()
  return getLabelFormat(self.name)
end

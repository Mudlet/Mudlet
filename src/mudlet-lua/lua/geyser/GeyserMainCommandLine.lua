--- Represents the main command line, placed out of the footer row into a Geyser container.
-- There is only one main command line, so only one of these is meaningful: when a second one
-- places it, the first lets it go and stays out of the way until it is shown again.
-- Hiding it, or a container holding it, puts the main command line back in the footer row, and
-- showing it places the line again. When something else puts the line back in the footer (the
-- compact input line toggle, resetMainCommandLineGeometry(), or the user window or scroll box it
-- was in being hidden or closed), it stays there until show() is called again.
-- As its text grows past one row the line grows upward, but not above the top of its container
-- (for an Adjustable.Container, the area under its title bar); past that it scrolls. A maxHeight
-- given to the constructor or to setMaxHeight() sets that limit instead. To make the container
-- grow with the line, resize the container from a sysMainCommandLineHeightChanged handler: the
-- container repositions this window, which works the limit out again, so the line takes the room.
-- <br/>See also: <a href="https://wiki.mudlet.org/w/Manual:Geyser#Geyser.MainCommandLine">Mudlet Manual</a>
-- @module Geyser.MainCommandLine

--- Represents the main command line, placed out of the footer row.
Geyser.MainCommandLine = Geyser.Window:new({
  name = "MainCommandLineClass"
})

-- Save a reference to our parent constructor
Geyser.MainCommandLine.parent = Geyser.Window

-- The instance whose call is under way, so that its handler can tell its own
-- sysMainCommandLineMoved events from everyone else's. Calls nest: the first placement
-- resizes the main window, and Geyser repositions every window from that event.
local ownCall

-- The instance whose last placement went through, while the line is still where it put it. Only it puts the
-- line back: placing the line where it is already raises no event that would tell the one before to let go.
local owner

-- From its bottom edge up to the top of its container, or what setMaxHeight() gave; nil, for no limit, in Geyser's root
local function maxHeightFor(self, y, height)
  if self.maxHeight then
    return math.max(height, self.maxHeight)
  end
  local container = self.container
  if not container or container == Geyser then
    return nil
  end
  local _, top = container:pixel_geometry()
  return math.max(height, y + height - top)
end

local function placeLine(self)
  local x, y, width, height = self:pixel_geometry()
  local outerCall = ownCall
  ownCall = self
  local ok, placed, err = pcall(setMainCommandLineGeometry, self.windowname, x, y, width, height, maxHeightFor(self, y, height))
  ownCall = outerCall
  if not ok then
    error(placed, 2)
  end
  if placed then
    if owner and owner ~= self then
      owner.placed = false
    end
    owner = self
  end
  return placed, err
end

local function releaseLine(self)
  self.placed = false
  if owner ~= self then
    return
  end
  owner = nil
  local outerCall = ownCall
  ownCall = self
  local ok, err = pcall(resetMainCommandLineGeometry)
  ownCall = outerCall
  if not ok then
    error(err, 2)
  end
end

--- Clears the main command line
-- see: https://wiki.mudlet.org/w/Manual:Lua_Functions#clearCmdLine
function Geyser.MainCommandLine:clear()
  clearCmdLine("main")
end

--- Puts text on the main command line, replacing what was there
-- see: https://wiki.mudlet.org/w/Manual:Lua_Functions#printCmdLine
function Geyser.MainCommandLine:print(text)
  printCmdLine("main", text)
end

--- Appends text to the main command line
-- see: https://wiki.mudlet.org/w/Manual:Lua_Functions#appendCmdLine
function Geyser.MainCommandLine:append(text)
  appendCmdLine("main", text)
end

--- Selects the text on the main command line
function Geyser.MainCommandLine:selectText()
  return selectCmdLineText("main")
end

--- Returns the text on the main command line
-- see: https://wiki.mudlet.org/w/Manual:Lua_Functions#getCmdLine
function Geyser.MainCommandLine:getText()
  return getCmdLine("main")
end

--- Sets the style sheet of the main command line
-- @param css the style sheet string
function Geyser.MainCommandLine:setStyleSheet(css)
  css = css or self.stylesheet
  setCmdLineStyleSheet("main", css)
  self.stylesheet = css
end

--- Sets the tallest the main command line grows to, in pixels, in place of the top of the container.
-- @param pixels the height, or nil to go back to the top of the container
function Geyser.MainCommandLine:setMaxHeight(pixels)
  self.maxHeight = pixels
  self:reposition()
end

--- Places the main command line where this window is, as long as this window has placed it and is shown.
-- @param skipChildren unused, this window holds no others
function Geyser.MainCommandLine:reposition(skipChildren)
  if self.placed and not (self.hidden or self.auto_hidden) then
    placeLine(self)
  end
end

--- Raises the main command line above the other windows, by placing it again where it is.
-- raiseWindow() does not know the main command line by name, and placing it raises it.
-- An Adjustable.Container raises everything in it when its label is clicked, this line included.
-- @param changeWindowIndex false to leave its place in the container's window order alone
function Geyser.MainCommandLine:raise(changeWindowIndex)
  Geyser.Container.raise(self, changeWindowIndex)
  self:reposition()
end

--- Moves the main command line to the start of its container's window order. It stays above the other
-- windows, placed again where it is: below them it could not be seen or typed in.
-- @param changeWindowIndex false to leave its place in the container's window order alone
function Geyser.MainCommandLine:lower(changeWindowIndex)
  Geyser.Container.lower(self, changeWindowIndex)
  self:reposition()
end

--- Puts the main command line back in the footer row, if this window holds it
function Geyser.MainCommandLine:hide_impl()
  releaseLine(self)
end

--- Places the main command line where this window is
function Geyser.MainCommandLine:show_impl()
  self.placed = true
  placeLine(self)
end

--- Puts the main command line back in the footer row, if this window holds it, and stops following its moves
function Geyser.MainCommandLine:type_delete()
  if self.movedHandler then
    killAnonymousEventHandler(self.movedHandler)
    self.movedHandler = nil
  end
  releaseLine(self)
end

--- Constructor. Unlike Geyser.CommandLine it creates no command line: it places the one there is.
-- Created shown, it places the main command line straight away.
-- @param cons table of Geyser window options such as x, y, width and height; the name defaults to "MainCommandLine".
-- cons.maxHeight, in pixels, is the tallest the line grows to, in place of the top of the container.
-- @param container the container to place it in
function Geyser.MainCommandLine:new(cons, container)
  cons = cons or {}
  cons.type = cons.type or "maincommandline"
  cons.name = cons.name or "MainCommandLine"

  -- Call parent's constructor
  local me = self.parent:new(cons, container)
  me.windowname = me.windowname or me.container.windowname or "main"

  -- Set the metatable.
  setmetatable(me, self)
  self.__index = self

  -- Any move this window did not make, placing the line elsewhere or putting it back in the footer, takes the
  -- line from it until it is shown again
  me.movedHandler = registerAnonymousEventHandler("sysMainCommandLineMoved", function()
    if ownCall ~= me then
      me.placed = false
      if owner == me then
        owner = nil
      end
    end
  end)

  if me.stylesheet then
    me:setStyleSheet()
  end
  -- Geyser.Container:new() showed it before it had these methods
  if not (me.hidden or me.auto_hidden) then
    me:show_impl()
  end
  return me
end

--- Overridden constructor to use add2
function Geyser.MainCommandLine:new2(cons, container)
  cons = cons or {}
  cons.useAdd2 = true
  return self:new(cons, container)
end

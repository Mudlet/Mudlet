--- Represents a (sub)commandLine primitive.
-- <br/>See also: <a href="https://wiki.mudlet.org/w/Manual:Geyser#Geyser.CommandLine">Mudlet Manual</a>
-- @author guy
-- @author Edru
-- @module Geyser.CommandLine

--- Represents a (sub)commandLine primitive.
Geyser.CommandLine = Geyser.Window:new({
  name = "CommandLineClass"
})

-- Save a reference to our parent constructor
Geyser.CommandLine.parent = Geyser.Window

--- Clears the cmdLine
-- see: https://wiki.mudlet.org/w/Manual:Lua_Functions#clearCmdLine
function Geyser.CommandLine:clear()
  clearCmdLine(self.name)
end

--- prints text to the commandline and clears text if there was one previously
-- see: https://wiki.mudlet.org/w/Manual:Lua_Functions#printCmdLine(text)
function Geyser.CommandLine:print(text)
  printCmdLine(self.name, text)
end

--- appends text to the commandline
-- see: https://wiki.mudlet.org/w/Manual:Lua_Functions#appendCmdLine
function Geyser.CommandLine:append(text)
  appendCmdLine(self.name, text)
end

--- selects the text in the commandline
function Geyser.CommandLine:selectText()
  return selectCmdLineText(self.name)
end


--- returns the text in the commandline
-- see: https://wiki.mudlet.org/w/Manual:Lua_Functions#getCmdLine
function Geyser.CommandLine:getText()
  return getCmdLine(self.name)
end

--- Sets the style sheet of the command-line
-- @param css the style sheet string
function Geyser.CommandLine:setStyleSheet(css)
  css = css or self.stylesheet
  setCmdLineStyleSheet(self.name, css)
  self.stylesheet = css
end

--- Sets the dimmed hint shown while the command-line is empty
-- see: https://wiki.mudlet.org/w/Manual:Lua_Functions#setCmdLinePlaceholder
-- @param text the hint, or "" to show none
-- @return true, or nil+error if there is no command-line by this name
function Geyser.CommandLine:setPlaceholder(text)
  return setCmdLinePlaceholder(self.name, text)
end

--- Takes the hint set with setPlaceholder away again
-- see: https://wiki.mudlet.org/w/Manual:Lua_Functions#resetCmdLinePlaceholder
-- @return true, or nil+error if there is no command-line by this name
function Geyser.CommandLine:resetPlaceholder()
  return resetCmdLinePlaceholder(self.name)
end

--- returns the hint shown while the command-line is empty
-- see: https://wiki.mudlet.org/w/Manual:Lua_Functions#getCmdLinePlaceholder
-- @return the hint, "" for none, or nil+error if there is no command-line by this name
function Geyser.CommandLine:getPlaceholder()
  return getCmdLinePlaceholder(self.name)
end

--- Sets an action to be used when text is sent in this commandline. When this
-- function is called by the event system, text the commandline sends will be 
-- appended as the final argument.
-- @param func the function to use
-- @param ... parameters to pass to the function
function Geyser.CommandLine:setAction(func, ...)
  setCmdLineAction(self.name, func, ...)
  self.actionFunc = func
  self.actionArgs = { ... }
end

--- Resets the action the command will be send to the game
function Geyser.CommandLine:resetAction()
  resetCmdLineAction(self.name)
  self.actionFunc = nil
  self.actionArgs = nil
end

-- Overridden constructor
function Geyser.CommandLine:new (cons, container)
  cons = cons or {}
  cons.type = cons.type or "commandLine"
  -- the console functions read "" as the main console, so it is no name for a widget
  if cons.name == "" then
    cons.name = nil
  end
  local taken = mudlet.nameTakenByOtherKind(cons.name, "commandline", cons.windowname or (container or Geyser).windowname)
  if taken then
    printError(string.format("Geyser.CommandLine '%s' was not created: %s", cons.name, taken), false, false)
    return nil, taken
  end
  
  -- Call parent's constructor
  local me = self.parent:new(cons, container)
  me.windowname = me.windowname or me.container.windowname or "main"
  
  -- Set the metatable.
  setmetatable(me, self)
  self.__index = self
  
  local ok, err = createCommandLine(me.windowname, me.name, me:pixel_geometry())
  if not mudlet.elementCreated(me.windowname, me.name, ok, err, "commandline") then
    printError(string.format("Geyser.CommandLine '%s' was not created: %s", me.name, err or "unknown error"), false, false)
  end
  if me.stylesheet then 
    me:setStyleSheet()
  end
  -- Geyser.Container:new() settles the hidden constraint before there is a widget to hide, so the hide is made good here
  if me.hidden or me.auto_hidden then
    hideWindow(me.name)
  end

  
  return me
end

--- Deletes the command line using the C++ deleteCommandLine function
function Geyser.CommandLine:type_delete()
  deleteCommandLine(self.name)
end

--- Overridden constructor to use add2
function Geyser.CommandLine:new2 (cons, container)
  cons = cons or {}
  cons.useAdd2 = true
  return self:new(cons, container)
end

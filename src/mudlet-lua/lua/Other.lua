----------------------------------------------------------------------------------
--- Mudlet Unsorted Stuff
----------------------------------------------------------------------------------

mudlet = mudlet or {}
mudlet.supports = {
  coroutines = true,
  mmcp = true,
  namedPatterns = true,
  osVersion = true
}

-- enforce uniform locale so scripts don't get
-- tripped up on number representation differences (. vs ,)
os.setlocale("C")

-- Extending default libraries makes Babelfish happy.
setmetatable( _G, {
  ["__call"] = function(func, ...)
    if type(func) == "function" then
      return func(...)
    else
      local h = metatable(func).__call
      if h then
        return h(func, ...)
      elseif _G[type(func)][func] then
        _G[type(func)][func](...)
      end
    end
  end,
})



--- Mudlet's support for ATCP. This is primarily available on IRE-based MUDs, but Mudlet's implementation is generic enough
--- such that any it should work on others. <br/><br/>
---
--- The latest ATCP data is stored in the atcp table. Whenever new data arrives, the previous is overwritten. An event is also
--- raised for each ATCP message that arrives. To find out the available messages available in the atcp table and the event names,
--- you can use display(atcp). <br/><br/>
---
--- Note that while the typical message comes in the format of Module.Submodule, ie Char.Vitals or Room.Exits, in Mudlet the dot is
--- removed - so it becomes CharVitals and RoomExits. Here's an example:
---   <pre>
---   room_number = tonumber(atcp.RoomNum)
---   echo(room_number)
---   </pre>
---
--- Triggering on ATCP events: <br/>
--- If you'd like to trigger on ATCP messages, then you need to create scripts to attach handlers to the ATCP messages.
--- The ATCP handler names follow the same format as the atcp table - RoomNum, RoomExits, CharVitals and so on. <br/><br/>
---
--- While the concept of handlers for events is to be explained elsewhere in the manual, the quick rundown is this - place
--- the event name you'd like your script to listen to into the Add User Defined Event Handler: field and press the + button
--- to register it. Next, because scripts in Mudlet can have multiple functions, you need to tell Mudlet which function
--- should it call for you when your handler receives a message. You do that by setting the Script name: to the function
--- name in the script you'd like to be called. <br/><br/>
---
--- For example, if you'd like to listen to the RoomExits event and have it call the process_exits() function -
--- register RoomExits as the event handler, make the script name be process_exits, and use this in the script:
---   <pre>
---   function process_exits(event, args)
---       echo("Called event: " .. event .. "\nWith args: " .. args)
---   end
---   </pre>
---
--- Feel free to experiment with this to achieve the desired results. A ATCP demo package is also available on the forums
--- for using event handlers and parsing its messages into Lua datastructures. <br/>
---
--- @release Mudlet 1.0.6
---
--- @see sendATCP
---
--- @class function
--- @name atcp
atcp = {}



--- <b><u>TODO</u></b> Table walklist.
---
--- @class function
--- @name walklist
walklist = {}



--- <b><u>TODO</u></b> Variable walkdelay.
---
--- @class function
--- @name walkdelay
walkdelay = 0



--- <b><u>TODO</u></b> Table SavedVariables.
---
--- @class function
--- @name SavedVariables
SavedVariables = {}


--- Sends a list of commands to the MUD. You can use this to send some things at once instead of having
--- to use multiple send() commands one after another.  Optionally you can delay the sends using a number.
---
--- @param seconds [optional] number of seconds to delay the sending of commands
--- @param ... list of commands
--- @param echoTheValue optional boolean flag (default value is true) which determine if value should
---   be echoed back on client.
---
--- @usage Use sendAll instead of multiple send commands.
---   <pre>
---   sendAll("stand", "wield shield", "say ha!")
---   </pre>
---   Instead of calling:
---   <pre>
---   send ("stand")
---   send ("wield shield")
---   send ("say ha!")
---   </pre>
---   with a time delay of 2 seconds between each command:
---   <pre>
---   sendAll(2, "stand", "wield shield", "say ha!")
---   </pre>
--- @usage Use sendAll and do not echo sent command on the main window.
---   <pre>
---   sendAll("stand", "wield shield", "say ha!", false)
---   </pre>
---
--- @see send
function sendAll(...)
  local time = 0
  local args = { ... }
  local echo = true

  if type(args[#args]) == 'boolean' then
    echo = table.remove(args, #args)
  end
  if type(args[1]) == 'number' then
    time = table.remove(args, 1)
    for i, v in ipairs(args) do
      if type(v) == 'string' then
        tempTimer(time*i, function() send(v, echo) end, false)
      end
    end
    return
  end
  for i, v in ipairs(args) do
    send(v, echo)
  end
end


--- Table of functions used by permGroup to create the appropriate group, based on itemtype.
--- Each perm* binding raises a Lua error on failure (for example a missing parent)
--- rather than returning -1, so permGroup pcalls these and turns a raised error
--- into a false return.
local group_creation_functions = {
  timer = function(name, parent)
    return permTimer(name, parent, 0, "")
  end,
  trigger = function(name, parent)
    return permSubstringTrigger(name, parent, {}, "")
  end,
  alias = function(name, parent)
    return permAlias(name, parent, "", "")
  end,
  key = function(name, parent)
    return permKey(name, parent, -1, "")
  end,
  script = function(name, parent)
    return permScript(name, parent, "", "")
  end
}

--- Creates a group of a given type that will persist through sessions.
---
--- Trigger, alias and key groups are created enabled. Timer and script groups
--- are created disabled, as every permTimer() and permScript() is - enable them
--- with enableTimer()/enableScript() once their contents are in place.
---
--- @param name name of the item
--- @param itemtype type of the item - can be trigger, alias, timer, key, or script
--- @param parent optional name of existing item which the new item
---   will be created as a child of
---
--- @return true on success, or false plus an error message if the item could
---   not be created (for example when the named parent does not exist)
---
--- @usage
--- <pre>
---   --create a new trigger group
---   permGroup("Combat triggers", "trigger")
--- </pre>
--- @usage
--- <pre>
---   --create a new alias group only if one doesn't exist already
---   if exists("Defensive aliases", "alias") == 0 then
---     permGroup("Defensive aliases", "alias")
---   end
--- </pre>
function permGroup(name, itemtype, parent)
  assert(type(name) == "string", "permGroup: need a name for the new thing")
  parent = parent or ""
  assert(group_creation_functions[itemtype], "permGroup: " .. tostring(itemtype) .. " isn't a valid type")
  local ok, err = pcall(group_creation_functions[itemtype], name, parent)
  if not ok then
    return false, err
  end
  return true
end

--- Appends code to an existing script
---
--- @param name name of the script item
--- @param luaCode code to add on a line of its own after what is already there
--- @param pos which script of that name to append to, defaults to the first
---
--- @return the id of the script, or raises an error if no script of that name
---   is at that position
function appendScript(name, luaCode, pos)
  pos = pos or 1
  assert(type(name) == "string", "appendScript: bad argument #1 type (script name as string expected, got "..type(name).."!)")
  assert(type(luaCode) == "string", "appendScript: bad argument #2 type (lua code as string expected, got "..type(luaCode).."!)")
  assert(type(pos) == "number", "appendScript: bad argument #3 type (script position as number expected, got "..type(pos).."!)")
  local existingCode, message = getScript(name, pos)
  if existingCode == -1 then
    error("appendScript: cannot append to script ("..message..")", 0)
  end
  return setScript(name, existingCode.."\n"..luaCode, pos)
end

--- Checks to see if a given file or folder exists. If it exists, it'll return the Lua true boolean value, otherwise false.
---
--- @usage
---   <pre>
---   if io.exists("/home/user/Desktop") then
---      echo("This folder exists!")
---   else
---      echo("This folder doesn't exist.")
---   end
---
---   if io.exists("/home/user/Desktop/file.txt") then
---      echo("This file exists!")
---   else
---      echo("This file doesn't exist.")
---   end
---   </pre>
---
--- @return true or false
function io.exists(item)
  return lfs.attributes(item) and true or false
end



--- Implementation of boolean exclusive or.
---
--- @usage All following will return false.
---   <pre>
---   xor(false, false)
---   xor(true, true)
---   </pre>
---
--- @return true or false
function xor(a, b)
  if (a and (not b)) or (b and (not a)) then
    return true
  else
    return false
  end
end


--- Flags a global variable to be written to "SavedVariables.lua" in the profile directory by saveVars().
--- Nothing is saved or restored automatically: saveVars() and loadVars() have to be called by a script,
--- for example from sysExitEvent and sysLoadEvent handlers. resetProfile() raises sysLoadEvent but not
--- sysExitEvent, so call saveVars() before resetting or the changes since the last save are lost.
--- loadVars() flags the variables it restores, so they need no new remember() call.
---
--- A variable that is nil when remember() or saveVars() runs is neither flagged nor saved: give it a
--- value first, and call remember() again once it has been nil. That is also how to stop saving one,
--- such as a variable a script no longer uses that loadVars() keeps restoring: set it to nil and call
--- saveVars(). Functions, userdata and coroutines are not saved, inside a table or on their own.
---
--- @usage remember("varName")
---
--- @see saveVars
--- @see loadVars
function remember(varName)
  if not _saveTable then
    _saveTable = {}
  end
  _saveTable[varName] = _G[varName]
end



--- Reads the variables saveVars() wrote to "SavedVariables.lua" in the profile directory back into the
--- global namespace. Mudlet does not call it, so call it when the variables are needed, for example
--- from a sysLoadEvent handler. The variables it restores are flagged as remember() would, so the next
--- saveVars() keeps them. The file is run as Lua code: without a "SavedVariables.lua", or with one that
--- returns nothing, it restores nothing, and it raises an error when the file cannot be parsed or
--- returns something other than what table.save() writes.
---
--- @see remember
--- @see saveVars
function loadVars()
  local _sep = ""
  if string.char(getMudletHomeDir():byte()) == "/" then
    _sep = "/"
  else
    _sep = "\\"
  end
  local l_SettingsFile = getMudletHomeDir() .. _sep .. "SavedVariables.lua"
  local lt_VariableHolder = {}
  if (io.exists(l_SettingsFile)) then
    table.load(l_SettingsFile, lt_VariableHolder)
    for k, v in pairs(lt_VariableHolder) do
      _G[k] = v
      remember(k)
    end
  end
end



--- Writes the current values of the variables flagged with remember() to "SavedVariables.lua" in the
--- profile directory, replacing what the file held. Mudlet does not call it, so call it whenever the
--- variables should be kept, for example from a sysExitEvent handler. A flagged variable that is now nil
--- is left out of the file and is no longer flagged.
---
--- @return true on success, or nil and a message when no variable has been flagged (the file is then
---   left as it was) or the file could not be written
--- @see remember
--- @see loadVars
function saveVars()
  local _sep = ""
  if string.char(getMudletHomeDir():byte()) == "/" then
    _sep = "/"
  else
    _sep = "\\"
  end
  local l_SettingsFile = getMudletHomeDir() .. _sep .. "SavedVariables.lua"
  -- checked before the refresh: empty here means only nil variables were remembered, and writing that
  -- would wipe an earlier session's store, while a flagged variable that is nil now is meant to be dropped
  if not _saveTable or next(_saveTable) == nil then
    return nil, "saveVars: no variable has been flagged with remember(), so "..l_SettingsFile.." is left as it was"
  end
  for k, _ in pairs(_saveTable) do
    remember(k)
  end
  return table.save(l_SettingsFile, _saveTable)
end



--- The below functions (table.save, table.load) can be used to save individual Lua tables to disc and load
--- them again at a later time e.g. make a database, collect statistical information etc.
--- saveVars() and loadVars() use them to keep the variables flagged with remember(). <br/><br/>
---
--- Original code written by CHILLCODE™ on https://board.ptokax.ch, distributed under the same terms as Lua itself. <br/><br/>
---
--- Notes: <br/>
---  Functions, userdata and coroutines are not saved, whether as a key or as a value <br/>
---  The standard Lua libraries and _G are not saved, wherever they are reached; other library tables,
---  such as lfs or utf8, are saved without their functions <br/>
---  References are saved <br/>
---
--- @return true, or nil and an error message if the file could not be written. It raises an error,
---   leaving the file as it was, when t is not a table.
--- @usage Saves the given table into the given file.
---   <pre>
---   table.save(file, table)
---   </pre>
---
--- @see table.load
function table.save( sfile, t )
  assert(type(sfile) == "string", "table.save requires a file path to save to")
  -- no default of _G: table.load(file) would then overwrite db, Geyser and the rest with copies
  -- that lost their functions
  assert(type(t) == "table", "table.save requires a table to save")
  local tables = {}
  table.insert( tables, t )
  local lookup = { [t] = 1 }
  -- serialised in full before the file is opened, so an error while serialising leaves the previous
  -- contents in place; a write that fails, such as on a full disk, still loses them
  local chunks = {}
  local buffer = { write = function(_, text) chunks[#chunks + 1] = text end }
  buffer:write( "return {" )
  for i, v in ipairs( tables ) do
    table.pickle( v, buffer, tables, lookup )
  end
  buffer:write( "}" )
  local text = table.concat( chunks )
  local file, msg = io.open( sfile, "w" )
  if not file then return nil, msg end
  local written, write_msg = file:write( text )
  local closed, close_msg = file:close()
  if not written then return nil, write_msg end
  if not closed then return nil, close_msg end
  return true
end



-- these names are left out when saving _G itself, not when a data table merely has a member of
-- the same name
local libraryNames = {
  string = true, xpcall = true, package = true, os = true, io = true, math = true, debug = true,
  coroutine = true, _G = true, _VERSION = true, table = true
}

-- and these tables wherever they are reached: without their functions, what would come back is an
-- empty table, a partial copy of package, or for _G a copy of every global
local libraryTables = {
  [_G] = true, [string] = true, [table] = true, [math] = true, [os] = true, [io] = true,
  [debug] = true, [coroutine] = true, [package] = true
}

-- tostring() gives inf, -inf and nan, which are not Lua literals, and only 14 significant digits.
-- A chunk keeps 0 and -0 in one constant slot, whichever comes first, so -0 is negated from a
-- string at load time and the infinities have no 0 in them: (1/0) after a -0 loads as -inf
local function numberLiteral(n)
  if n ~= n then
    return "(0/0)"
  elseif n == math.huge then
    return "1e999"
  elseif n == -math.huge then
    return "-1e999"
  elseif n == 0 and 1 / n < 0 then
    return '(-"0")'
  end
  local short = tostring( n )
  if tonumber( short ) == n then
    return short
  end
  return string.format( "%.17g", n )
end

-- %q rather than a long bracket, which drops a leading newline and turns a lone \r into \n
local function literal(v)
  local kind = type( v )
  if kind == "string" then
    return string.format( "%q", v )
  elseif kind == "number" then
    return numberLiteral( v )
  elseif kind == "boolean" then
    return tostring( v )
  end
  return nil
end



--- <b><u>TODO</u></b> table.pickle( t, file, tables, lookup )
function table.pickle( t, file, tables, lookup )
  file:write( "{" )
  for i, v in pairs( t ) do
    -- functions, userdata and threads have no literal to be written as, as a key or as a value
    local index = type( i ) == "table" or literal( i )
    local value = type( v ) == "table" or literal( v )
    if index and value and not (libraryTables[i] or libraryTables[v] or (rawequal( t, _G ) and libraryNames[i])) then
      -- handle index
      if type( i ) == "table" then
        if not lookup[i] then
          table.insert( tables, i )
          -- not table.maxn(), which walks every entry: once per table saved, that is quadratic
          lookup[i] = #tables
        end
        file:write( "[{" .. lookup[i] .. "}] = " )
      else
        file:write( "[" .. index .. "] = " )
      end
      -- handle value
      if type( v ) == "table" then
        if not lookup[v] then
          table.insert( tables, v )
          lookup[v] = #tables
        end
        file:write( "{" .. lookup[v] .. "}," )
      else
        file:write( value .. "," )
      end
    end
  end
  file:write( "},\n" )
end



--- Restores a Lua table from a data file that has been saved with table.save().
---
--- @usage Loads a serialized file into the globals table, replacing any global of the same name.
---   <pre>
---   table.load(file)
---   </pre>
--- @usage Loads a serialized file into the given table.
---   <pre>
---   table.load(file, table)
---   </pre>
---
--- @see table.save
function table.load( sfile, loadinto )
  assert(type(sfile) == "string", "table.load requires a file path to load")
  local tables = dofile( sfile )
  if tables then
    if loadinto ~= nil and type(loadinto) == "table" then
      table.unpickle( tables[1], tables, loadinto )
    else
      table.unpickle( tables[1], tables, _G )
    end
  end
end



--- <b><u>TODO</u></b> table.unpickle( t, tables, tcopy, pickled )
function table.unpickle( t, tables, tcopy, pickled )
  pickled = pickled or {}
  pickled[t] = tcopy
  for i, v in pairs( t ) do
    local i2 = i
    if type( i ) == "table" then
      local pointer = tables[ i[1] ]
      if pickled[pointer] then
        i2 = pickled[pointer]
      else
        i2 = {}
        table.unpickle( pointer, tables, i2, pickled )
      end
    end
    local v2 = v
    if type( v ) == "table" then
      local pointer = tables[ v[1] ]
      if pickled[pointer] then
        v2 = pickled[pointer]
      else
        v2 = {}
        table.unpickle( pointer, tables, v2, pickled )
      end
    end
    tcopy[i2] = v2
  end
end



--- local functions used for pausing/resuming a speedwalk
local speedwalkTimerID
local speedwalkDelay
local speedwalkList
local speedwalkShow
local speedwalkPaused = false
-- the walklists whose send() of a step, or whose sysSpeedwalkStarted, is still running:
-- that caller takes its walk on once the handlers return
local speedwalkSending
local speedwalkStarting
local speedwalkCount = 0

local function speedwalkInProgress()
  return speedwalkList ~= nil and #speedwalkList > 0
end

local function cancelSpeedwalkTimer()
  if speedwalkTimerID then
    killTimer(speedwalkTimerID)
    speedwalkTimerID = false
  end
end

local function checkedSpeedwalkDelay(delay, caller, argument)
  local seconds = tonumber(delay)
  assert(seconds, string.format("%s: bad argument #%d type (delay in seconds as number expected, got %s!)", caller, argument, type(delay)))
  -- tempTimer() bounds the delay once rounded to whole milliseconds; checked here so a bad one cannot half-start a walk
  local milliseconds = math.floor(seconds * 1000 + 0.5)
  assert(milliseconds >= 0 and milliseconds < 86400000, string.format("%s: bad argument #%d value (delay in seconds must be at least 0 and less than 86400, got %s)", caller, argument, tostring(delay)))
  return seconds
end

-- false when a sysSpeedwalkStopped handler of the walk it stopped has started another
local function makeWayForSpeedwalk()
  local walksBefore = speedwalkCount
  stopSpeedwalk()
  return speedwalkCount == walksBefore
end

local function beginSpeedwalk(walklist, delay, show)
  cancelSpeedwalkTimer()
  speedwalkList = walklist
  speedwalkDelay = delay
  speedwalkShow = show
  speedwalkPaused = false
  speedwalkCount = speedwalkCount + 1
end

local function speedwalkStep()
  local walklist = speedwalkList
  local outerSending = speedwalkSending
  speedwalkSending = walklist
  local sent, sendError = pcall(send, walklist[1], speedwalkShow)
  speedwalkSending = outerSending
  if not sent then
    -- a step send() refuses ends the walk rather than leaving it stuck on that step
    if speedwalkList == walklist then
      stopSpeedwalk()
    end
    error(sendError, 0)
  end
  -- a sysDataSendRequest handler may have stopped this walk or started another
  if speedwalkList ~= walklist then
    return
  end
  table.remove(walklist, 1)
  if #walklist == 0 then
    speedwalkPaused = false
    raiseEvent("sysSpeedwalkFinished")
  elseif speedwalkDelay and not speedwalkPaused then
    speedwalkTimerID = tempTimer(speedwalkDelay, function()
      speedwalkTimerID = false
      if speedwalkList == walklist and not speedwalkPaused then
        speedwalkStep()
      end
    end)
  end
end

local function continueSpeedwalk()
  if speedwalkDelay then
    speedwalkStep()
    return
  end
  local walklist = speedwalkList
  while speedwalkList == walklist and #walklist > 0 and not speedwalkPaused do
    speedwalkStep()
  end
end

--- Stops the running or paused speedwalk, so there is nothing left to resume, and raises sysSpeedwalkStopped.
--- @return true, or nil and a message when no speedwalk is running or paused
function stopSpeedwalk()
  if speedwalkInProgress() then
    cancelSpeedwalkTimer()
    speedwalkList = {}
    speedwalkPaused = false
    raiseEvent("sysSpeedwalkStopped")
    return true
  end
  return nil, "stopSpeedwalk(): no active speedwalk found"
end



--- Pauses the running speedwalk, leaving the steps still to take for resumeSpeedwalk(), and raises sysSpeedwalkPaused.
--- @return true, or nil and a message when no speedwalk is running, or its last step is being sent
function pauseSpeedwalk()
  -- the walk finishes once the last step's send() returns, leaving nothing to resume
  if speedwalkInProgress() and not speedwalkPaused and not (speedwalkSending == speedwalkList and #speedwalkList == 1) then
    cancelSpeedwalkTimer()
    speedwalkPaused = true
    raiseEvent("sysSpeedwalkPaused")
    return true
  end
  return nil, "pauseSpeedwalk(): no active speedwalk found"
end



--- Raises sysSpeedwalkResumed and carries on with the paused speedwalk from its next step.
--- @return true, or nil and a message when the speedwalk is not paused or there is none
function resumeSpeedwalk()
  if not speedwalkInProgress() then
    return nil, "resumeSpeedwalk(): attempted to resume a speedwalk but no active speedwalk found"
  end
  if not speedwalkPaused then
    return nil, "resumeSpeedwalk(): attempted to resume an already running speedwalk"
  end
  local walklist = speedwalkList
  speedwalkPaused = false
  raiseEvent("sysSpeedwalkResumed")
  if speedwalkList == walklist and not speedwalkPaused and speedwalkSending ~= walklist and speedwalkStarting ~= walklist then
    continueSpeedwalk()
  end
  return true
end


--- Makes walklist the current speedwalk and sends its first step, then the rest one every walkdelay seconds
--- (all at once without a walkdelay), removing each step from walklist as it is sent.
--- speedwalk() is the usual way to start a walk: this raises no sysSpeedwalkStarted, though it does raise
--- sysSpeedwalkFinished after the last step. A different running or paused walk is stopped first.
---
--- @return nil and a message when a sysSpeedwalkStopped handler of the walk it stopped has started another
function speedwalktimer(walklist, walkdelay, show)
  if walkdelay then
    walkdelay = checkedSpeedwalkDelay(walkdelay, "speedwalktimer", 2)
  end
  if #walklist == 0 then
    return
  end
  if walklist ~= speedwalkList and not makeWayForSpeedwalk() then
    return nil, "speedwalktimer(): a sysSpeedwalkStopped handler started another speedwalk"
  end
  beginSpeedwalk(walklist, walkdelay, show)
  continueSpeedwalk()
end



--- Walks the directions in dirString, such as "3n2e" or "north, 2ne, u", sending one command per step.
--- Only one speedwalk runs at a time: a running or paused one is stopped first, whatever its delay.
--- Raises sysSpeedwalkStarted, then sysSpeedwalkFinished once the last step has been sent.
---
--- @param dirString the directions to walk
--- @param backwards true to walk the directions in reverse, back to where they start
--- @param delay seconds between steps, as a number or a string holding one; without one every step is sent straight away
--- @param show false to not echo the commands sent
---
--- @return true once the walk has started, or nil and a message when there is nothing to walk
---   or a sysSpeedwalkStopped handler of the walk it stopped has started another
function speedwalk(dirString, backwards, delay, show)
  assert(type(dirString) == "string", string.format("speedwalk: bad argument #1 type (directions as string expected, got %s!)", type(dirString)))
  if delay then
    delay = checkedSpeedwalkDelay(delay, "speedwalk", 3)
  end
  dirString = dirString:lower()
  if show ~= false then show = true end
  local walklist = {}
  local long_dir = {north = 'n', south = 's', east = 'e', west = 'w', up = 'u', down = 'd'}
  for k,v in pairs(long_dir) do
    dirString = dirString:gsub(k,v)
  end
  -- longest name first, so "nne" is n then ne; a lone i or o is sent as is, but has no opposite to walk back
  local position = 1
  while true do
    local count, start = dirString:match("([0-9]*)()[neswudio]", position)
    if not start then
      break
    end
    local direction = dirString:match("^out", start) or dirString:match("^in", start)
      or dirString:match("^[ns][ew]", start) or dirString:sub(start, start)
    for i = 1, tonumber(count) or 1 do
      walklist[#walklist + 1] = direction
    end
    position = start + #direction
  end
  if backwards then
    local reversedir = {n = "s", ne = "sw", e = "w", se = "nw", s = "n", sw = "ne", w = "e", nw = "se", u = "d", d = "u", ["in"] = "out", out = "in"}
    local forwards = walklist
    walklist = {}
    for index = #forwards, 1, -1 do
      local opposite = reversedir[forwards[index]]
      if opposite then
        walklist[#walklist + 1] = opposite
      end
    end
  end
  if #walklist == 0 then
    return nil, "speedwalk(): no directions found in the walk to take"
  end
  if not makeWayForSpeedwalk() then
    return nil, "speedwalk(): a sysSpeedwalkStopped handler started another speedwalk"
  end
  beginSpeedwalk(walklist, delay or nil, show)
  local outerStarting = speedwalkStarting
  speedwalkStarting = walklist
  raiseEvent("sysSpeedwalkStarted")
  speedwalkStarting = outerStarting
  -- a sysSpeedwalkStarted handler may have paused or stopped this walk, or started another
  if speedwalkList == walklist and not speedwalkPaused then
    continueSpeedwalk()
  end
  return true
end



--- <b><u>TODO</u></b> _comp(a, b)
function _comp(a, b)
  if type(a) ~= type(b) then
    return false
  end
  if type(a) == 'table' then
    local a_size = 0
    for k, v in pairs(a) do
      a_size = a_size + 1
      -- A key missing from b is already caught by the _comp call below, whose
      -- first check is a type comparison and so fails against nil. Testing
      -- `not b[k]` here as well rejected a legitimate `false` value.
      if not _comp(v, b[k]) then
        return false
      end
    end
    if a_size ~= table.size(b) then
      return false
    end
  else
    if a ~= b then
      return false
    end
  end
  return true
end

--- exposes _comp as compare as it's a global, has been for years, and is also
--- extremely useful. But documenting it as _comp is inconsistent with the rest
--- of the API
compare = _comp


--- <b><u>TODO</u></b> phpTable(...) - abuse to: http://richard.warburton.it
function phpTable(...)
  local newTable, keys, values = {}, {}, {}
  newTable.pairs = function(self)
    -- pairs iterator
    local count = 0
    return function()
      count = count + 1
      return keys[count], values[keys[count]]
    end
  end
  setmetatable(newTable, {
    __newindex = function(self, key, value)
      -- Only a nil read means the key is absent: `not self[key]` also matched a
      -- stored false, which appended a second copy of the key to the order list
      -- and left it undeletable. Assigning nil to an absent key must not
      -- register one either.
      if self[key] == nil then
        if value ~= nil then
          table.insert(keys, key)
        end
      elseif value == nil then
        -- Handle item delete
        local count = 1
        while keys[count] ~= key do
          count = count + 1
        end
        table.remove(keys, count)
      end
      values[key] = value -- replace/create
    end,
    __index = function(self, key)
      return values[key]
    end,
    isPhpTable = true,
  })
  local args = { ... }
  for x = 1, #args do
    for k, v in pairs(args[x]) do
      newTable[k] = v
    end
  end
  return newTable
end



--- Returns every run of text on the current trigger line that is shown in the given foreground colour.
--- @param color the colour as isAnsiFgColor() numbers it
--- @return a table of the runs, in the order they appear on the line, or false if no text has that colour
--- @usage Inside a trigger, collect the names a game shows in red:
---   <pre>
---   local names = getColorWildcard(4)
---   </pre>
function getColorWildcard(color)
  color = tonumber(color)
  local results, startc, endc = {}, nil, nil
  -- selectSection() counts UTF-16 units, so the walk keeps that offset alongside
  -- each character's byte position in line
  local offset = 0
  for position, char in line:gmatch("()([%z\1-\127\194-\244][\128-\191]*)") do
    selectSection(offset, 1)
    if isAnsiFgColor(color) then
      startc = startc or position
      endc = position + #char - 1
    elseif startc then
      results[#results + 1] = line:sub(startc, endc)
      startc = nil
    end
    offset = offset + (char:byte() >= 240 and 2 or 1)
  end
  if startc then
    results[#results + 1] = line:sub(startc, endc)
  end
  return results[1] and results or false
end

do
  local oldlockExit = lockExit
  local oldhasExitLock = hasExitLock

  local exitmap = {
    n = 1,
    north = 1,
    ne = 2,
    northeast = 2,
    nw = 3,
    northwest = 3,
    e = 4,
    east = 4,
    w = 5,
    west = 5,
    s = 6,
    south = 6,
    se = 7,
    southeast = 7,
    sw = 8,
    southwest = 8,
    u = 9,
    up = 9,
    d = 10,
    down = 10,
    ["in"] = 11,
    i = 11,
    out = 12,
    o = 12
  }

  local function exitNumber(direction)
    if type(direction) == "string" then
      return exitmap[direction:lower()]
    end
    return direction
  end

  function lockExit(from, direction, status)
    local number = exitNumber(direction)
    if type(direction) == "string" and not number then
      return nil, ("%q is not a valid direction"):format(direction)
    end

    return oldlockExit(from, number, status)
  end

  function hasExitLock(from, direction)
    local number = exitNumber(direction)
    if type(direction) == "string" and not number then
      return nil, ("%q is not a valid direction"):format(direction)
    end

    return oldhasExitLock(from, number)
  end
end

if not _TEST then
  -- special exception, as overwriting print() messes up printing in the test environment
  ioprint = print
  function print(...)
    local t, echo, tostring = { ... }, echo, tostring
    for i = 1, #t do
      echo((tostring(t[i]) or '?') .. "    ")
    end
    echo("\n")
  end
end

-- One function shared by every deleteFull() call: a string script would be
-- compiled into a new Lua chunk each time a line is gagged.
local function deletePromptLine()
  if isPrompt() then
    deleteLine()
  end
end

function deleteFull()
  deleteLine()
  tempLineTrigger(1, 1, deletePromptLine)
end

function deleteMultiline(maxLines)
  local multimatchesSize = table.size(multimatches)
  if multimatchesSize == 0 then
    return nil, "does not appear to be run during a multiline trigger match, please try again."
  end
  maxLines = maxLines or multimatchesSize
  local firstMatch = multimatches[1][1]:patternEscape()
  for i = 1, maxLines do
    local content = getCurrentLine()
    deleteLine()
    if content:find(firstMatch) then
      return true
    end
    moveCursorUp()
  end
  return true
end

-- returns true if your Mudlet is older than the given version
-- for example, it'll return true if you're on 2.1 and you do mudletOlderThan(3,1)
-- it'll return false if you're on 4.0 and you do mudletOlderThan(4,0,0)
function mudletOlderThan(inputmajor, inputminor, inputpatch)
  local mudletmajor, mudletminor, mudletpatch = getMudletVersion("table")
  local type, sformat = type, string.format

  assert(type(inputmajor) == "number", sformat("bad argument #1 type (major version as number expected, got %s!)", type(inputmajor)))
  assert(inputminor == nil or type(inputminor) == "number", sformat("bad argument #2 type (optional minor version as number expected, got %s!)", type(inputminor)))
  assert(inputpatch == nil or type(inputpatch) == "number", sformat("bad argument #3 type (optional patch version as number expected, got %s!)", type(inputpatch)))

  if mudletmajor < inputmajor then
    return true
  elseif mudletmajor > inputmajor then
    return false
  elseif inputminor then
    if mudletminor < inputminor then
      return true
    elseif mudletminor > inputminor then
      return false
    elseif inputpatch and (mudletpatch < inputpatch) then
        return true
    end
  end
  return false
end

-- condendenses the output from map loading if no map load errors
-- were encountered
-- returns: the amount of time map loading took or nil+msg
-- if it failed
function condenseMapLoad()
  local linestodelete
  local startswith = string.starts

  -- first, figure out how many lines back do we need to delete
  -- this isn't a static amount due to line wrapping
  for i = 1, 30 do
    moveCursor(0, getLineCount() - i)
    local line = getCurrentLine()
    if line:find("ALERT") or line:find("WARN") or line:find("ERROR") then
      return nil, "an alert, warning, or error that the user must see is present"
    elseif startswith(line, "[ INFO ]  - Reading map") then
      linestodelete = i
      moveCursorEnd()
      break
    end
  end

  if not linestodelete then
    return nil, "couldn't find the starting line for map load output"
  end

  local loadtime = 0
  for i = linestodelete, 1, -1 do
    moveCursor(0, getLineCount() - i)
    local time = getCurrentLine():match("([%.%d]+)s")
    if time then
      loadtime = loadtime + tonumber(time)
    end
    deleteLine()
  end

  return loadtime
end

do
  -- management things

  -- Dictionary with events as keys and lists of lua functions as values to dispatch events
  -- to the right functions.
  local handlers = {}

  -- Remember highest handler ID to avoid ID reuse.
  local highestHandlerId = 0
  -- Helps us finding the right event handler from an ID.
  local handlerIdsToHandlers = {}
  -- past either, a one-shot handler raising events it handles is taken to be feeding itself for
  -- ever: a chain of events each raised from the last, and all the events raised from those it raised
  local maxDeferredGenerations, maxDeferredEvents = 200, 10000

  -- C function that gets overwritten.
  registerAnonymousEventHandler("*", "dispatchEventToFunctions")

  -- helper function to find an already existing string event handler
  -- This function may not the most performant one as it uses debug.getinfo,
  -- but since event handlers are only rarely registered, this may be ok.
  local function findStringEventHandler(existingHandlers, functionString)
    local functionExists = false
    if existingHandlers then
      for index, handlerFunction in pairs(existingHandlers) do
        local info = debug.getinfo(handlerFunction, "S")
        if info.source == functionString then
          functionExists = index
          break
        end
      end
    end
    return functionExists
  end

  function registerAnonymousEventHandler(event, func, isOneShot)
    if type(event) ~= "string" then
      error(
      string.format(
      "registerAnonymousEventHandler: bad argument #1 type (event name as string expected, got %s!)",
      type(event)
      )
      )
    end

    if type(func) ~= "function" and type(func) ~= "string" then
      error(
      string.format(
      "registerAnonymousEventHandler: bad argument #2 type (function as string or function type expected, got %s!)",
      type(func)
      )
      )
    end

    local existinghandlers = handlers[event]
    if type(func) == "string" then
      local functionString = string.format("return %s(...)", func)
      -- a one-shot is a handler of its own: handing back the ID of one that stays would let killing it end that one
      local functionExists = not isOneShot and findStringEventHandler(existinghandlers, functionString)

      if not functionExists then
        func = assert(loadstring(functionString))
      else
        -- find and return the ID of existing event handlers
        for id, findObject in pairs(handlerIdsToHandlers) do
          if findObject.event == event and findObject.index == functionExists then
            return id
          end
        end
      end

    end

    local eventHandlerId
    if isOneShot then
      -- wrap the original function to remove itself from the event handler list.
      local origFunc = func
      local running, deferred, generation = false, {}, 0
      func = function(...)
        -- an event it raises itself waits until it has said whether to stay, so one that goes
        -- runs once and one that stays still sees it
        if running then
          -- but C++ reads a send request's deny as soon as the event returns
          if ... == "sysDataSendRequest" then
            local ok, keepEvaluating = pcall(origFunc, ...)
            if not (ok and keepEvaluating) then
              killAnonymousEventHandler(eventHandlerId)
            end
            if not ok then
              error(keepEvaluating, 0)
            end
            return
          end
          deferred[#deferred + 1] = {n = select("#", ...), generation = generation + 1, ...}
          return
        end
        running = true
        -- a handler that errors never asked to stay, so it goes like one that returned nothing
        local ok, keepEvaluating = pcall(origFunc, ...)
        local failed, failure = not ok, keepEvaluating
        local nextEvent, failedEvent = 1, nil
        -- events it raised itself come first in the queue, and a burst of those is never a runaway
        local firstBurst = #deferred
        while ok and keepEvaluating and deferred[nextEvent] and handlerIdsToHandlers[eventHandlerId] do
          local args = deferred[nextEvent]
          if args.generation > maxDeferredGenerations or nextEvent - firstBurst > maxDeferredEvents then
            ok, failed = false, true
            failure = string.format("registerAnonymousEventHandler: one-shot handler for '%s' removed as it kept raising events it handles", event)
            break
          end
          generation = args.generation
          nextEvent = nextEvent + 1
          ok, keepEvaluating = pcall(origFunc, unpack(args, 1, args.n))
          if not ok then
            failedEvent = args[1]
          end
        end
        deferred, generation = {}, 0
        running = false
        if not (ok and keepEvaluating) then
          killAnonymousEventHandler(eventHandlerId)
        end
        -- tostring, as showHandlerError raises on anything but a string or number; reported after the cleanup so that cannot skip it
        if failedEvent then
          showHandlerError(failedEvent, tostring(keepEvaluating))
        end
        if failed then
          error(failure, 0)
        end
      end
    end

    if not existinghandlers then
      existinghandlers = {}
      handlers[event] = existinghandlers
    end
    local newId = #existinghandlers + 1
    existinghandlers[newId] = func
    -- Above may fill gaps if handlers have been deleted, but that's okay.
    highestHandlerId = highestHandlerId + 1
    handlerIdsToHandlers[highestHandlerId] = {
      event = event,
      index = newId
    }
    -- do not remove the line below as it must be part of the closure for one shot event handlers.
    eventHandlerId = highestHandlerId
    return eventHandlerId
  end

  function killAnonymousEventHandler(id)
    if type(id) ~= "number" then
      error(
      string.format(
      "killAnonymousEventHandler: bad argument #1 type (handler ID as number expected, got %s!)",
      type(id)
      )
      )
    end

    local findObject = handlerIdsToHandlers[id]
    if not findObject then
      return nil, string.format("Handler with ID '%s' not found.", id)
    end

    handlerIdsToHandlers[id] = nil
    handlers[findObject.event][findObject.index] = nil
    return true
  end

  -- one buffer per nesting level, as a handler can raise another event
  local dispatchBuffers = {}
  local dispatchDepth = 0

  local function collectHandlers(buffer, n, list)
    for key, func in pairs(list) do
      buffer[n + 1], buffer[n + 2], buffer[n + 3] = list, key, func
      n = n + 3
    end
    return n
  end

  -- Dispatches an event to the registered lua functions.
  -- The order of registered events is not preserved.
  -- name: The name of the event that was fired.
  -- ...:  All arguments passed to the raised event.
  function dispatchEventToFunctions(event, ...)
    local eventHandlers, anyHandlers = handlers[event], handlers["*"]
    if not eventHandlers and not anyHandlers then
      return
    end
    -- Handlers run from a copy: Lua 5.1's next() can fail on a key added while pairs() walks the
    -- table, and one registered mid-dispatch waits for the next event; one killed or replaced
    -- mid-dispatch no longer holds its slot, so it is skipped
    dispatchDepth = dispatchDepth + 1
    local buffer = dispatchBuffers[dispatchDepth]
    if not buffer then
      buffer = {}
      dispatchBuffers[dispatchDepth] = buffer
    end
    local n = 0
    if eventHandlers then
      n = collectHandlers(buffer, n, eventHandlers)
    end
    if anyHandlers then
      n = collectHandlers(buffer, n, anyHandlers)
    end
    for i = 1, n, 3 do
      local list, key, func = buffer[i], buffer[i + 1], buffer[i + 2]
      buffer[i], buffer[i + 1], buffer[i + 2] = nil, nil, nil
      if list[key] == func then
        local success, error = pcall(func, event, ...)
        -- the built-in showHandlerError() raises unless given a string or number, which would skip every handler after this one
        if not success and not pcall(showHandlerError, event, error) then
          showHandlerError(event, "error object is a " .. type(error) .. " value")
        end
      end
    end
    dispatchDepth = dispatchDepth - 1
  end
end

local timeframetable = {}

function timeframe(vname, true_time, nil_time, ...)
  local format = string.format

  assert(type(vname) == "string" or type(vname) == "function", format("timeframe: bad argument #1 type (vname as a string or function expected, got %s!", type(vname)))
  assert(type(true_time) == "number" or type(true_time) == "table", format("timeframe: bad argument #2 type (true time as a number or table expected, got %s!)", type(true_time)))
  assert(type(nil_time) == "nil" or type(nil_time) == "number" or type(nil_time) == "table", format("timeframe: bad argument #3 type (nil time as a number or table expected, got %s!)", type(nil_time)))

  -- aggregate timerlist data
  local timerlist = {
    {0, nil},
    (type(true_time) == "number" and {true_time, true}) or (type(true_time) == "table" and true_time),
    ...
  }
  table.insert(
    timerlist,
    (type(nil_time) == "number" and {nil_time, nil}) or (type(nil_time) == "table" and nil_time) or nil
  )

  -- reinitialise timeframe for vname
  killtimeframe(vname)
  timeframetable[vname] = {}

  local vtype = type(vname)
  -- the value goes in as an argument, not pasted into the source, so a quote or
  -- backslash in a string and the full precision of a number both survive
  local assign

  -- loop through timerlist and create tempTimers
  local maxtime = 0
  local vcount = 1
  for step, data in ipairs(timerlist) do
    assert(type(data) == "table", format("timeframe: bad argument #%d type (timerlist data as a table expected, got %s!", step, type(data)))
    local time, value = data[1], data[2]
    assert(type(time) == "number", format("timeframe: bad argument #%d type (timerlist data table argument #1 as a number expected, got %s!", step, type(time)))

    maxtime = (time > maxtime) and time or maxtime

    local fun
    if vtype == "function" then
      fun = function()
        local s,m = pcall(vname, value)
        if not s then error(m) end
      end
    else
      assert(type(value) == "string" or type(value) == "number" or type(value) == "boolean" or type(value) == "nil", format("timeframe: bad argument #%d type (timerlist data argument #2 expects a string, number or boolean value; got %s!", step, type(value)))
      assign = assign or assert(loadstring(vname .. " = ..."))
      fun = function()
        assign(value)
      end
    end

    if time <= 0 then
      fun()
    else
      timeframetable[vname][vcount] = tempTimer(time, fun)
      vcount = vcount + 1
    end
  end

  -- add final tempTimer to kill the timeframe
  timeframetable[vname][vcount] = tempTimer(maxtime + 0.1, function()
    killtimeframe(vname)
  end)

  -- return vname as id
  return vname
end

function killtimeframe(vname)
  if timeframetable[vname] then
    for _, timerId in ipairs(timeframetable[vname]) do
      killTimer(timerId); _G["Timer" .. timerId] = nil
    end
    timeframetable[vname] = nil
  end
end

function translateTable(data, language)
  language = language or mudlet.translations.interfacelanguage
  assert(type(data) == "table", string.format("translateTable: bad argument #1 type (input as table expected, got %s!)", type(data)))

  local t, translations = {}, mudlet.translations[language]

  if not translations then
    return nil, language.." doesn't have any translations for it"
  end

  for i = 1, #data do
    local key = data[i]
    t[#t+1] = translations[key] or key
  end

  return t
end

-- internal function to get the right keys from the translation json file
local function getTranslationTable(inputTable, packageName)
  local outputTable = {}
  for k, v in pairs(inputTable) do
      if k:match("^"..packageName.."%.") then
          outputTable[k:gsub("^.*%.", "")] = inputTable[k]
      end
  end
  return outputTable
end

--internal function to read table from Json file
local function readJsonFile(input)
  local filePointer = io.open(input, "r")
  local str = filePointer:read("*all")
  filePointer:close()
  if str == "" then
    return {}
  end
  return yajl.to_value(str)
end

--- loads Translations located in the /translations folder
-- @param packageName name of the lua package which needs the translations, for example "AdjustableContainer"
-- @param fileName file name of the translations .json file, defaults to "mudlet-lua" [optional]
-- @param languageCode for example de_DE for German, if not given it will take translations from the default file [optional]
-- @param folder folder where your translations can be found, if not given it defaults to the default location [optional]
-- Folder needs to be like (Default File) yourFolder/yourFileName.json (Translated files) yourFolder/translated/yourFileName_lang_code.json
function loadTranslations(packageName, fileName, languageCode, folder)
  fileName = fileName or "mudlet-lua"
  languageCode = languageCode or mudlet.translations.interfacelanguage
  -- get the right folder
  folder = folder or io.exists("../translations/lua") and "../translations/lua/"
  folder = folder or io.exists("../../translations/lua") and "../../translations/lua/"
  folder = folder or io.exists(luaGlobalPath.."/../../translations/lua") and luaGlobalPath.."/../../translations/lua/"
  folder = folder or io.exists(luaGlobalPath.."/../../../translations/lua") and luaGlobalPath.."/../../../translations/lua/"
  folder = folder or luaGlobalPath.."/translations/"

  assert(type(packageName) == "string", string.format("loadTranslations: bad argument #1 type (packageName as string expected, got %s)", type(packageName)))
  assert(type(fileName) == "string", string.format("loadTranslations: bad argument #2 type (fileName as string expected, got %s)", type(fileName)))
  assert(type(languageCode) == "string", string.format("loadTranslations: bad argument #3 type (languageCode as string expected, got %s)", type(languageCode)))
  assert(type(folder) == "string", string.format("loadTranslations: bad argument #4 type (folder path as string expected, got %s)", type(folder)))

  local langFile = io.exists(folder.."translated/"..fileName.."_"..languageCode..".json") and folder.."translated/"..fileName.."_"..languageCode..".json"
  local defaultFile = io.exists(folder..fileName..".json") and folder..fileName..".json"
  if not defaultFile and not langFile then
    return nil, "unable to find '"..fileName..".json' in '"..folder.."'"
  end
  local translation = {}
  if langFile then
      translation = readJsonFile(langFile)
      translation = getTranslationTable(translation, packageName)
  end
  if defaultFile then
    local defaultTranslation = readJsonFile(defaultFile)
    defaultTranslation = getTranslationTable(defaultTranslation, packageName)
    if table.is_empty(translation) then
      translation = defaultTranslation
    else
      -- if some strings in language file are empty, string from defaultTranslation will be used
      translation = table.update(defaultTranslation, translation)
    end
  end
  if table.is_empty(translation) then
      return nil, "couldn't find translations for '"..packageName.."'"
  end
  return translation
end

local acceptableSuffix = {"xml", "mpackage", "zip", "trigger"}

-- the installer itself takes these in any case, as in a file called PACKAGE.MPACKAGE
local function packageSuffix(suffix)
  return type(suffix) == "string" and table.contains(acceptableSuffix, suffix:lower())
end

-- the file name installPackage() downloads a package URL under, or nil when target is not one
local function packageFileFromUrl(target)
  if target:starts("http://") or target:starts("https://") then
    -- the whole URL first, as scripts rely on: get.php?file=package.mpackage names its file in the
    -- query; a link such as .../package.mpackage?raw=true or ?dl=1 names it before the query
    for _, candidate in ipairs({target, target:match("^[^?#]*")}) do
      local fileName, suffix = candidate:match("([^/]+)%.([^./]+)$")
      if packageSuffix(suffix) then
        return string.format("%s.%s", fileName, suffix)
      end
    end
  end
end

-- the English texts of mudlet-lua.json's Mudlet strings, standing in for translations
-- that cannot be found, so they are looked for once rather than on every message
local untranslatedMessages = {
  packageInstallSuccess = {message = "Package '%s' installed successfully."},
  packageInstallPartial = {message = "Package '%s' was installed, but not everything in it is working: %s"},
  packageInstallFail = {message = "Installing '%s' failed: %s"},
  moduleInstallSuccess = {message = "Module '%s' installed successfully."},
  moduleInstallPartial = {message = "Module '%s' was installed, but not everything in it is working: %s"},
  moduleInstallFail = {message = "Installing '%s' failed: %s"},
  packageDownloading = {message = "Downloading package from %s."},
  packageDownloadRefused = {message = "Could not download package from %s: %s"},
  packageDownloadPending = {message = "Package '%s' is already being downloaded."},
  prefixOk = {message = "[  OK  ]  - "},
  prefixWarn = {message = "[ WARN ]  - "},
  prefixInfo = {message = "[ INFO ]  - "},
}

function verbosePackageInstall(fileName)
  local ok, reason = installPackage(fileName)
  -- a URL has only started downloading: installPackageFromUrl() reports that, and the install once it is done
  if packageFileFromUrl(fileName) then
    return
  end
  -- this has to stay a literal prefix strip: as a Lua pattern the profile path's
  -- magic characters bite, and a "-" (as in "Mudlet self-test") stops it
  -- matching at all
  local profileFolder = getMudletHomeDir() .. "/"
  local packageName = fileName:starts(profileFolder) and fileName:sub(#profileFolder + 1) or fileName
  -- That is all for installing, now to announce the result to the user:
  mudlet.Locale = mudlet.Locale or loadTranslations("Mudlet") or untranslatedMessages
  if ok and reason and reason ~= "" then
    -- A quiet install keeps a broken item's error off the console, so it is shown here; a file that did not
    -- load in full was already warned of, and is named again as a reason the package is not all working
    local partialText = mudlet.Locale.packageInstallPartial.message
    partialText = string.format(partialText, packageName, reason)
    local warnPrefix = mudlet.Locale.prefixWarn.message
    decho('<0,150,190>' .. warnPrefix)
    -- echo, as decho would take a tag such as <b> in an error message as formatting
    setFgColor(190, 150, 0)
    echo(partialText .. '\n')
    resetFormat()
  elseif ok then
    local successText = mudlet.Locale.packageInstallSuccess.message
    successText = string.format(successText, packageName)
    local okPrefix = mudlet.Locale.prefixOk.message
    decho('<0,160,0>' .. okPrefix .. '<190,100,50>' .. successText .. '\n')
    -- Light Green and Orange-ish; see cTelnet::postMessage for color comparison
  else
    local failureText = mudlet.Locale.packageInstallFail.message
    failureText = string.format(failureText, packageName, reason)
    local warnPrefix = mudlet.Locale.prefixWarn.message
    decho('<0,150,190>' .. warnPrefix .. '<190,150,0>' .. failureText .. '\n')
    -- Cyan and Orange; see cTelnet::postMessage for color comparison
  end
end

function verboseModuleInstall(fileName)
  local ok, reason = installModule(fileName)
  local moduleName = fileName
  -- That is all for installing, now to announce the result to the user:
  mudlet.Locale = mudlet.Locale or loadTranslations("Mudlet") or untranslatedMessages
  if ok and reason and reason ~= "" then
    local partialText = mudlet.Locale.moduleInstallPartial.message
    partialText = string.format(partialText, moduleName, reason)
    local warnPrefix = mudlet.Locale.prefixWarn.message
    decho('<0,150,190>' .. warnPrefix)
    setFgColor(190, 150, 0)
    echo(partialText .. '\n')
    resetFormat()
  elseif ok then
    local successText = mudlet.Locale.moduleInstallSuccess.message
    successText = string.format(successText, moduleName)
    local okPrefix = mudlet.Locale.prefixOk.message
    decho('<0,160,0>' .. okPrefix .. '<190,100,50>' .. successText .. '\n')
    -- Light Green and Orange-ish; see cTelnet::postMessage for color comparison
  else
    local failureText = mudlet.Locale.moduleInstallFail.message
    failureText = string.format(failureText, moduleName, reason)
    local warnPrefix = mudlet.Locale.prefixWarn.message
    decho('<0,150,190>' .. warnPrefix .. '<190,150,0>' .. failureText .. '\n')
    -- Cyan and Orange; see cTelnet::postMessage for color comparison
  end
end

local oldInstallPackage = installPackage

-- Override of original installPackage to allow installs from URL
-- @param target - file path, or an http(s):// url naming a package file (.mpackage, .zip, .xml or .trigger, in any case), optionally followed by a ?query or #fragment
function installPackage(target)
  -- the C++ side is what reports a bad argument in the same words as its siblings
  if type(target) ~= "string" then
    return oldInstallPackage(target)
  end
  local file = packageFileFromUrl(target)
  if file then
    return installPackageFromUrl(file, target)
  end
  return oldInstallPackage(target)
end

-- downloadFile() sets no transfer timeout, so a stalled download may never end: one that
-- has shown no progress for this long no longer keeps a retry of its file out
local packageDownloadStallSeconds = 30
local packageDownloadsPending = {}

--- Downloads a package into the profile folder, then installs it and removes the download.
-- @param file the name the download is saved under in the profile folder
-- @param url where to download the package from
-- @return true once the download is queued (the install follows when it finishes),
-- or nil and the reason when the download was not started
function installPackageFromUrl(file, url)
  local destination = string.format("%s/%s", getMudletHomeDir(), file)
  mudlet.Locale = mudlet.Locale or loadTranslations("Mudlet") or untranslatedMessages

  local function warn(text)
    decho('<0,150,190>' .. mudlet.Locale.prefixWarn.message)
    -- echo, as decho would take a tag such as <b> in the reason as formatting
    setFgColor(190, 150, 0)
    echo(text .. '\n')
    resetFormat()
  end

  -- a second download would overwrite the same file, and both installs would claim the first to finish
  local earlier = packageDownloadsPending[destination]
  if earlier and os.time() - earlier.lastProgress < packageDownloadStallSeconds then
    local refusal = string.format(mudlet.Locale.packageDownloadPending.message, file)
    warn(refusal)
    return nil, refusal
  end

  -- queued first: a download that never starts would leave the handlers below armed for good,
  -- and its events only arrive once this script has returned
  local queued, refusal = downloadFile(destination, url)
  if not queued then
    refusal = string.format(mudlet.Locale.packageDownloadRefused.message, url, tostring(refusal))
    warn(refusal)
    return nil, refusal
  end
  if earlier then
    earlier.disarm()
  end

  local doneHandler, errorHandler, progressHandler
  local pending = {lastProgress = os.time()}
  function pending.disarm()
    killAnonymousEventHandler(doneHandler)
    killAnonymousEventHandler(errorHandler)
    killAnonymousEventHandler(progressHandler)
    packageDownloadsPending[destination] = nil
  end
  packageDownloadsPending[destination] = pending

  progressHandler = registerAnonymousEventHandler("sysDownloadFileProgress", function(_, progressUrl)
    if progressUrl == url then
      pending.lastProgress = os.time()
    end
  end)

  doneHandler = registerAnonymousEventHandler("sysDownloadDone", function(_, saveTo)
    if saveTo ~= destination then return end
    -- before installing: the package's own scripts run during the install, and one that
    -- downloads this file again (an updater, say) would otherwise be refused as still pending
    pending.disarm()
    local ok, err = pcall(verbosePackageInstall, destination)
    os.remove(destination)
    if not ok then
      error(err, 0)
    end
  end)

  errorHandler = registerAnonymousEventHandler("sysDownloadError", function(_, errorFound, saveTo)
    if saveTo ~= destination then return end
    pending.disarm()
    local warnPrefix = mudlet.Locale.prefixWarn.message
    decho('<0,150,190>' .. warnPrefix .. '<190,150,0>' .. errorFound .. '\n')
  end)

  local infoMessage = mudlet.Locale.packageDownloading.message
  local infoPrefix = mudlet.Locale.prefixInfo.message
    decho('<0,150,190>' ..infoPrefix .. '<190,100,50>' .. string.format(infoMessage, url) .. '\n')
  return true
end

--- Installs packages which are dropped on MainConsole or UserWindow
-- @param event Drag and Drop Event
-- @param fileName name and location of the file
-- @param suffix suffix of the file
function packageDrop(event, fileName, suffix)
  if not packageSuffix(suffix) then
    return
  end
  if holdingModifiers(mudlet.keymodifier.Control) then
    verboseModuleInstall(fileName)
  else
    verbosePackageInstall(fileName)
  end
end
registerAnonymousEventHandler("sysDropEvent", "packageDrop")

--- Installs packages which are dropped on MainConsole or UserWindow
-- @param event Drag and Drop Event
-- @param url package url to download from
-- @param schema url schema
function packageUrlDrop(event, url, schema)
  local acceptedSchemas = {"http", "https"}
  if not table.contains(acceptedSchemas, schema) then
    return
  end

  installPackage(url)
end
registerAnonymousEventHandler("sysDropUrlEvent", "packageUrlDrop")

-- Add dummy functions for the TTS functions if Mudlet has been compiled without them
-- This is to prevent scripts erroring if they've been written with TTS capabilities
-- then loaded into a Mudlet without them.
if not ttsSpeak then --check if ttsSpeak is defined, if not then Mudlet lacks TTS capabilities.
  local funcs = {"ttsClearQueue", "ttsGetCurrentLine", "ttsGetCurrentVoice", "ttsGetPitch", "ttsGetQueue", "ttsGetRate", "ttsGetState", "ttsGetVoices", "ttsGetVolume", "ttsPause", "ttsQueue", "ttsResume", "ttsSpeak", "ttsSetPitch", "ttsSetRate", "ttsSetVolume", "ttsSetVoiceByIndex", "ttsSetVoiceByName", "ttsSkip"}
  for _,fn in ipairs(funcs) do
    _G[fn] = function() debugc(string.format("%s: Mudlet was compiled without TTS capabilities", fn)) end
  end
end

local oldgetConfig = getConfig

-- Please sort this list alphabetically (case insensitive) as it helps to follow changes:
-- This list contains all configuration options that are available in both getConfig and setConfig
-- NOTE: Some options like "showMapInfo", "hideMapInfo" are setConfig-only write operations
-- "logDirectory" is a getConfig-only read operation
-- Left out on purpose: "ircNickName" (with no nick stored it reads as a new random one, and writing it
-- back also replaces the app-wide nick), "ircPassword" (it would show up in every dump of the table) and
-- "mobileLayout" (read-only, and a table taken on a desktop would be refused when handed back on a phone)
local configOptions = {
  "acceptServerGUI",
  "acceptServerMedia",
  "accessibleLabels",
  "advertiseScreenReader",
  "alertOnNewData",
  "ambiguousEAsianWidthCharacters",
  "announceIncomingText",
  "ansiBlack",
  "ansiBlue",
  "ansiCyan",
  "ansiGreen",
  "ansiLightBlack",
  "ansiLightBlue",
  "ansiLightCyan",
  "ansiLightGreen",
  "ansiLightMagenta",
  "ansiLightRed",
  "ansiLightWhite",
  "ansiLightYellow",
  "ansiMagenta",
  "ansiRed",
  "ansiWhite",
  "ansiYellow",
  "askTlsAvailable", 
  "autoClearInputLine",
  "backgroundColor",
  "blankLinesBehaviour",
  "borderBottom",
  "borderLeft",
  "borderRight",
  "borderTop",
  "caretShortcut",
  "commandBackgroundColor",
  "commandForegroundColor",
  "commandLineHistorySaveSize",
  "commandSeparator",
  "compactInputLine",
  "consoleBufferSize",
  "controlCharacterHandling",
  "disablePasswordMasking",
  "echoLuaErrors",
  "editorAutoComplete",
  "editorFont",
  "editorFontFollowsDisplay",
  "editorFontSize",
  "enableBlinkText",
  "enableCHARSET",
  "enableClosedCaption",
  "enableGMCP",
  "enableMNES",
  "enableMSDP", 
  "enableMSP",
  "enableMSSP",
  "enableMTTS",
  "enableMXP",
  "enableNAWS",
  "enableNEWENVIRON",
  "enableOSC8Hyperlinks",
  "f3SearchEnabled",
  "fixUnnecessaryLinebreaks",
  "forceNewEnvironNegotiationOff",
  "foregroundColor",
  "highlightHistory",
  "inputLineStrictUnixEndings",
  "ircChannels",
  "ircHostName",
  "ircHostPort",
  "ircHostSecure",
  "lazyCaptureGlobals",
  "logDirectory",                    -- read-only in getConfig
  "logFileName",
  "logFileNameFormat",
  "logInHTML",
  "logTimestamps",
  "mapAnsiBlack",
  "mapAnsiBlue",
  "mapAnsiCyan",
  "mapAnsiGreen",
  "mapAnsiLightBlack",
  "mapAnsiLightBlue",
  "mapAnsiLightCyan",
  "mapAnsiLightGreen",
  "mapAnsiLightMagenta",
  "mapAnsiLightRed",
  "mapAnsiLightWhite",
  "mapAnsiLightYellow",
  "mapAnsiMagenta",
  "mapAnsiRed",
  "mapAnsiWhite",
  "mapAnsiYellow",
  "mapBackgroundAlpha",
  "mapBackgroundColor",
  "mapDeletedRoomExitsAsStubs",
  "mapExitSize",
  "mapGridAlpha",
  "mapGridColor",
  "mapInfoColor",
  "mapLargeAreaExitArrows",
  "mapLinkColor",
  "mapLowerLevelAlpha",
  "mapLowerLevelColor",
  "mapperButton",
  "mapperPanelVisible",
  "mapPlayerRoomInnerAlpha",
  "mapPlayerRoomInnerColor",
  "mapPlayerRoomInnerDiameter",
  "mapPlayerRoomOuterAlpha",
  "mapPlayerRoomOuterColor",
  "mapPlayerRoomOuterDiameter",
  "mapPlayerRoomStyle",
  "mapRoomBorderColor",
  "mapRoomBorderSize",
  "mapRoomCollisionBorderColor",
  "mapRoomSize",
  "mapRoundRooms",
  "mapShowGrid",
  "mapShowRoomBorders",
  "mapShowSpecialExitMarkers",
  "mapStitchAreas",
  "mapStyle",
  "mapSymbolFont",
  "mapSymbolFontOnlyUseSelected",
  "mapSymbolFontScaling",
  "mapUpperLevelAlpha",
  "mapUpperLevelColor",
  "muteMediaAPI",
  "muteMediaGame",
  "promptForMXPProcessorOn",
  "promptForVersionInTTYPE",
  "runAllKeyMatches",
  "serverEncoding",
  "serverMayRedefineColors",
  "show3dMapView",
  "showRoomIdsOnMap", 
  "showSentText",
  "showTabConnectionIndicators",
  "showUpperLowerLevels",
  "specialForceCharsetNegotiationOff",
  "specialForceCompressionOff",
  "specialForceGAOff",
  "specialForceMxpNegotiationOff",
  "specialForceMXPProcessorOn",
  "sslIgnoreAll",
  "sslIgnoreExpired",
  "sslIgnoreSelfSigned",
  "undoServerWrap",
  "undoServerWrapWidth",
  "useMaxConsoleBufferSize",
  "versionInTTYPE",
}
local isConfigOption = {}
for _, key in ipairs(configOptions) do
  isConfigOption[key] = true
end

-- one level deep, which covers the colour tables getConfig() hands back
local function sameConfigValue(key, wanted, current)
  -- read mapInfoColor as setConfig() does: components cut to whole numbers, and an alpha
  -- that isn't a number is opaque
  if key == "mapInfoColor" and type(wanted) == "table" then
    local function component(value)
      value = tonumber(value)
      return value and (value < 0 and math.ceil(value) or math.floor(value))
    end
    wanted = {component(wanted[1]), component(wanted[2]), component(wanted[3]), component(wanted[4]) or 255}
  end
  if type(wanted) ~= "table" or type(current) ~= "table" then
    return wanted == current
  end
  for k, v in pairs(wanted) do
    if current[k] ~= v then
      return false
    end
  end
  for k, v in pairs(current) do
    if wanted[k] ~= v then
      return false
    end
  end
  return true
end

local oldsetConfig = setConfig
function setConfig(...)
  local args = {...}

  if type(args[1]) ~= "table" then
    return oldsetConfig(...)
  end

  -- A table switching the editor to the display font has no use for a family or
  -- size: a getConfig() snapshot taken while following carries the display font's,
  -- which would give the editor a font of its own once the display font has moved
  local wanted = args[1]
  if wanted.editorFontFollowsDisplay == true then
    wanted = {}
    for k, v in pairs(args[1]) do
      if k ~= "editorFont" and k ~= "editorFontSize" then
        wanted[k] = v
      end
    end
  end

  -- every key is tried before anything is reported, so one refusal - or a raised
  -- bad-argument error - does not leave the rest unapplied
  local failures, warnings, raised = {}, {}, false
  for k,v in pairs(wanted) do
    local called, ok, message = pcall(oldsetConfig, k, v)
    if not called then
      ok, message = nil, ok
    end
    -- C++ refuses logDirectory, and the map keys while no mapper is open, so a
    -- listed option already at the value asked for counts as applied
    if not ok and isConfigOption[k] and sameConfigValue(k, v, oldgetConfig(k)) then
      ok, message = true, nil
    end
    if not ok and not called then
      raised = true
    end
    if not ok or message then
      local key, text = tostring(k), tostring(message)
      -- most C++ messages already lead with the key; elsewhere it may only be part of the value asked for
      if text:sub(1, #key) ~= key and text:sub(1, #key + 2) ~= "'" .. key .. "'" then
        text = string.format("%s: %s", key, text)
      end
      local list = ok and warnings or failures
      list[#list + 1] = {key = key, text = text}
    end
  end

  local function report(entries)
    table.sort(entries, function(a, b) return a.key < b.key end)
    local texts = {}
    for _, entry in ipairs(entries) do
      texts[#texts + 1] = entry.text
    end
    return table.concat(texts, "; ")
  end
  if #failures > 0 then
    local text = report(failures)
    -- an applied key's warning still matters, but must not read as one more refusal
    if #warnings > 0 then
      text = text .. "; applied with warnings: " .. report(warnings)
    end
    if raised then
      error(text, 2)
    end
    return nil, text
  end
  if #warnings > 0 then
    return true, report(warnings)
  end
  return true
end

function getConfig(...)
  local args = {...}
  local result = {}

  if #args == 0 then
    for _,v in ipairs(configOptions) do
      result[v] = oldgetConfig(v)
    end
    return result
  end

  if type(args[1]) == "table" then
    for _,v in pairs(args[1]) do
      result[v] = oldgetConfig(v)
    end
    return result
  end

  -- Pass all arguments to the C++ function to support enhanced API
  return oldgetConfig(unpack(args))
end

function openMudletHomeDir()
  openUrl("file:" .. getMudletHomeDir())
end

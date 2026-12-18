--- Represents a generic container with positional information.
-- Has no notion of contents and is used to contain other windows
-- and impose some sense of order.
-- <br/>See also: <a href="https://wiki.mudlet.org/w/Manual:Geyser#Geyser.Container">Mudlet Manual</a>
-- @author guy
-- @module Geyser.Container
-- @field parent The parent class of this window
-- @field type The type of this window, usually lowercase of the classname and
--             can be used in checks for certain types. For a Container
--             instance, type is “container.”
-- @field name The name of this window. This is the same name that Mudlet will
--             use internally for primitive types like labels and
--             miniconsoles.  If not specified in the constraints table during
--             creation, an anonymous name unique to this session will be
--             made up, with a warning through debugc().
-- @field x The x-coordinate relative to this window's container, not absolute
--          from the Mudlet main window. This is not a number, but a
--          constraint specification. To find out the numeric x-coordinate in
--          terms of pixels from the Mudlet main window's origin, use the
--          get_x() method. Default is "10px".
-- @field y The y-coordinate relative to this window's container, not absolute
--          from the Mudlet main window. This is not a number, but a
--          constraint specification. To find out the numeric y-coordinate in
--          terms of pixels from the Mudlet main window's origin, use the
--          get_y() method. Default is "10px".
-- @field width The width of this window, possibly relative to the window's
--              container. This is not a number, but a constraint
--              specification. To find out the numeric width in terms of
--              pixels, use the get_width() method. Default is "300px".
--              get_x() and get_width() can be fractional: a widget's edges
--              are rounded to the nearest pixel, so it spans from
--              round(get_x()) to round(get_x() + get_width()). A floating
--              UserWindow is the exception: its position and size are truncated.
-- @field height The height of this window, possibly relative to the window's
--               container. This is not a number, but a constraint
--               specification. To find out the numeric height in terms of
--               pixels, use the get_height() method. Default is "200px".
--               Its edges are rounded the same way as the width's.
-- @field windowList This is a list of all windows held by this container. It
--                   used to handle proper resizing of held windows as well as
--                   during show()s and hide()s to recursive show and hide all
--                   children windows.
-- @field windows This is an ordered list of the names of the window held by this container.
-- @field fontSize The default size font used when calculating dimensions
--                 based on the character constraint. Default is 8.
-- @field h_policy This sets if this widget should be stretched/shrunk horizontally or not
-- @field v_policy This sets if this widget should be stretched/shrunk vertically or not
-- @field v_stretch_factor This sets by how much more then window will be stretched horizontally in comparison to other windows
-- @field v_stretch_factor This sets by how much more then window will be stretched vertically in comparison to other windows
Geyser.Container = {
  name = "ContainerClass",
  x = "10px",
  y = "10px",
  height = "200px",
  width = "300px",
  windowList = {},
  windows = {},
  fontSize = 8,
  h_policy = Geyser.Dynamic,
  v_policy = Geyser.Dynamic,
  h_stretch_factor = 1.0,
  v_stretch_factor = 1.0,
}

function Geyser.Container:calculate_dynamic_window_size()
  local total_count = #self.windows
  local fixed_horizontal_count = 0
  local fixed_vertical_count = 0
  local fixed_width_sum = 0
  local fixed_height_sum = 0
  local ret_size = {}
  ret_size.width = self.get_width()
  ret_size.height = self.get_height()
  local dynamic_horizontal_count = 0.0
  local dynamic_vertical_count = 0.0

  -- A lone window still goes through the split: the box multiplies the share by
  -- its stretch factor, so handing it the full size would overflow the box
  if total_count == 0 then
    return ret_size
  end
  for _, window in pairs(self.windowList) do
    if window.h_policy == Geyser.Fixed then
      fixed_horizontal_count = fixed_horizontal_count + 1
      fixed_width_sum = fixed_width_sum + window.get_width()
    else
      dynamic_horizontal_count = dynamic_horizontal_count + window.h_stretch_factor - 1.0
    end
    if window.v_policy == Geyser.Fixed then
      fixed_vertical_count = fixed_vertical_count + 1
      fixed_height_sum = fixed_height_sum + window.get_height()
    else
      dynamic_vertical_count = dynamic_vertical_count + window.v_stretch_factor - 1.0
    end
  end
  dynamic_horizontal_count = dynamic_horizontal_count + total_count - fixed_horizontal_count
  dynamic_vertical_count = dynamic_vertical_count + total_count - fixed_vertical_count
  if dynamic_horizontal_count == 0 then
    ret_size.width = 0
  else
    ret_size.width = (self.get_width() - fixed_width_sum) / dynamic_horizontal_count
  end
  if dynamic_vertical_count == 0 then
    ret_size.height = 0
  else
    ret_size.height = (self.get_height() - fixed_height_sum) / dynamic_vertical_count
  end
  return ret_size
end

-- A neighbour computes the same edge by another sum, which can land a hair either
-- side of a half pixel, so the tolerance rounds both alike.
local function roundEdge(value)
  return math.floor(value + 0.5 + 1e-6)
end

-- Internal function: this window's x, y, width and height in whole pixels. Each
-- edge is rounded to the nearest pixel and the size is the distance between them,
-- so windows whose edges meet at a fraction of a pixel, such as the children of an
-- HBox, still tile.
function Geyser.Container:pixel_geometry()
  local x, y = self:get_x(), self:get_y()
  local left, top = roundEdge(x), roundEdge(y)
  local right, bottom = roundEdge(x + self:get_width()), roundEdge(y + self:get_height())
  return left, top, right - left, bottom - top
end

--- Responsible for placing/moving/resizing this window to the correct place/size.
-- Called on window resize events.
-- @param skipChildren If true, place only this window, for a caller that walks
--                     the children itself.
function Geyser.Container:reposition (skipChildren)
  if self.type ~= "userwindow" then
    local x, y, width, height = self:pixel_geometry()
    moveWindow(self.name, x, y)
    resizeWindow(self.name, width, height)
  end
  -- deal with all children of this container
  if not skipChildren then
    for k, v in pairs(self.windowList) do
      if k ~= self and not v.nestLabels then
        v:reposition()
      end
    end
  end

  -- Calls optional redraw method if it is available to cause a gui element to
  -- redraw itself after moving.
  if self.redraw then
    self:redraw()
  end
end

--- Hides this window and all its contained windows.
function Geyser.Container:hide (auto)
  if not (self.hidden or self.auto_hidden) then
    self:hide_impl()
  end
  auto = auto or false
  if auto then
    self.auto_hidden = true
  else
    self.hidden = true
  end
  for _, v in pairs(self.windowList) do
    v:hide(true)
  end
end

function Geyser.Container:hide_impl()
  hideWindow(self.name)
end

--- Shows this window and all windows it contains.
function Geyser.Container:show (auto)
  auto = auto or false
  -- If my container is hidden I stay hidden and after it get visible again I'm visible too
  if self.container.hidden or self.container.auto_hidden then
    if auto == false then
      self.hidden = false
    end
    return false
  end
  if auto then
    self.auto_hidden = false
  else
    self.hidden = false
  end

  if not self.hidden and not self.auto_hidden then
    self:show_impl()
  end
  for _, v in pairs(self.windowList) do
    v:show(true)
  end
end

function Geyser.Container:show_impl()
  showWindow(self.name)
end

-- An HBox or VBox lays its children out in the order of its windows list, so it
-- keeps their stacking in a separate list that raise/lower reorder instead
local function stackingList(container)
  local class = getmetatable(container)
  while class do
    if class == Geyser.HBox or class == Geyser.VBox then
      -- rawget, as a box made from a subclass would otherwise share the subclass's list
      local stacking = rawget(container, "stacking")
      if not stacking then
        stacking = {}
        for i, name in ipairs(container.windows) do
          stacking[i] = name
        end
        container.stacking = stacking
      end
      return stacking
    end
    class = getmetatable(class)
  end
  return container.windows
end

--- Raises the window to the top of the z-order stack, displaying in front of all other windows
--@param changeWindowIndex used internally
--@see Geyser.Container:raiseAll
function Geyser.Container:raise (changeWindowIndex)
  raiseWindow(self.name)
  if changeWindowIndex ~= false then
    local order = stackingList(self.container)
    local index = table.index_of(order, self.name)
    if index == #order then
      return
    end
    local tempValue = order[index]
    table.remove(order, index)
    order[#order+1] = tempValue
  end
end

--- Lowers the window to the bottom of the z-order stack, displaying behind all other windows
--@param changeWindowIndex used internally
--@see Geyser.Container:lowerAll
function Geyser.Container:lower (changeWindowIndex)
  lowerWindow(self.name)
  if changeWindowIndex ~= false then
    local order = stackingList(self.container)
    local index = table.index_of(order, self.name)
    if index == 1 then
      return
    end
    local tempValue = order[index]
    table.remove(order, index)
    table.insert(order, 1, tempValue)
  end
end

--- Raises the window and all its containing elements to the top of the z-order stack, displaying in front of all other windows.
--@param container used internally
--@param me used internally
--@see Geyser.Container:raise
function Geyser.Container:raiseAll(container, me)
  container = container or self
  -- raise myself
  if me ~= false then
    container:raise()
  end
  for _, v in ipairs(rawget(container, "stacking") or container.windows) do
    container.windowList[v]:raise(false)
    container.windowList[v]:raiseAll(container.windowList[v], false)
  end
end

local function createWindowTable(container)
  Geyser.Container.windowTable = Geyser.Container.windowTable or {}
  for _, v in ipairs(rawget(container, "stacking") or container.windows) do
    Geyser.Container.windowTable[#Geyser.Container.windowTable+1] = container.windowList[v]
    createWindowTable(container.windowList[v])
  end
end

--- Lowers the window and all its containing elements to the bottom of the z-order stack, displaying behind all other windows
--@see Geyser.Container:lower
function Geyser.Container:lowerAll()
  createWindowTable(self)
  -- iterate in reverse order through all elements to keep the same z-axis inside the container
  for i=#Geyser.Container.windowTable,1,-1 do
    Geyser.Container.windowTable[i]:lower(false)
  end
  Geyser.Container.windowTable = nil
  self:lower()
end

--- Moves this window according to the new x and y constraints set.
-- @param x New x constraint to use. If nil, uses current value.
-- @param y New y constraint to use. If nil, uses current value.
function Geyser.Container:move (x, y)
  -- checked first, so a refused move does not leave its constraint behind on the window
  Geyser.check_constraints(self, {x = x or self.x, y = y or self.y, width = self.width, height = self.height})
  self.x = x or self.x
  self.y = y or self.y
  self:set_constraints(self)
end

--- Resizes this window according to the new width and height constraints set.
-- @param width New width constraint to use.  If nil, uses current value.
-- @param height New height constraint to use.  If nil, uses current value.
function Geyser.Container:resize (width, height)
  -- checked first, so a refused resize does not leave its constraint behind on the window
  Geyser.check_constraints(self, {x = self.x, y = self.y, width = width or self.width, height = height or self.height})
  self.width = width or self.width
  self.height = height or self.height
  self:set_constraints(self)
end

--- Sets the default font size for this window.
-- Will resizes this window if necessary to meet constraints.
-- @param fontSize The new font size to use.
function Geyser.Container:setFontSize (fontSize)
  if type(fontSize) ~= "number" then
    error("fontSize must be a number")
    return
  end
  self.fontSize = fontSize or self.fontSize
  self:set_constraints()
end

--- Sets all constraints (x, y, width, height) for this window.
-- @param cons Any Lua table that contains appropriate constraint entries.
function Geyser.Container:set_constraints (cons)
  cons = cons or self
  -- this walk already reaches every descendant, so letting reposition() recurse
  -- too placed each one again for every ancestor. Self first: ScrollBox:reposition
  -- zeroes its own origin once placed, and its children are relative to that.
  Geyser.calc_constraints(self, cons, self.container)
  self:reposition(true)
  for k, v in pairs(self.windowList) do
    v:set_constraints(v)
  end
end

--- Flashes a white box over the dimensions of this container.
-- This is very useful to see where a container actually is if you've
-- forgotten its details or as an alert function to notify the user.
-- @param time Time in seconds to flash for, default is 1.0s.
-- @param[opt=true] onHidden Flash even while this container or one of its parents is hidden through Geyser
-- (hide(), or created with hidden = true). Pass false to skip the flash then, e.g. to use it as an alert.
-- A window hidden directly with hideWindow() does not count as hidden here.
function Geyser.Container:flash (time, onHidden)
  local time = time or 1.0

  if onHidden == false and (self.hidden or self.auto_hidden) then
    return
  end

  local x, y, width, height = self:pixel_geometry()
  local name = self.name .. "_dimensions_flash"
  createLabel(self.windowname ,name, x, y, width, height, 1)
  resizeWindow(name, width, height)
  moveWindow(name, x, y)
  setBackgroundColor(name, 190, 190, 190, 128)
  enableClickthrough(name)
  showWindow(name)
  tempTimer(time, "hideWindow(\"" .. name .. "\")")
end

Geyser.Container.parent = Geyser.Container -- I'm my own grandpa too!

-- Someone has to be the root!
setmetatable(Geyser.Container, Geyser)

--- Constructor for containers.
-- This function creates a new container/window
-- @param cons Any Lua table that contains appropriate constraint entries.
--             Include any parameter such as name or fontSize in cons
--             that are to be used for the new window. Set cons.hidden to true
--             to create the element without ever showing it.
-- @param container The parent container.
function Geyser.Container:new(cons, container)
  -- create new table for the container and copy over constraints
  local me = Geyser.copyTable(cons)

  -- enforce a default type, name and parent
  me.type = me.type or "container"
  me.name = me.name or Geyser.anonymousName(me.type)
  me.windowList = {}
  me.windows = {}
  -- add2() reads these flags itself, while add() shows whatever it adds and
  -- Container:show() clears them on the way - so on that path the constraint is
  -- remembered here and put back once this element is in its container
  local consHidden, consAutoHidden = false, false
  if me.useAdd2 == true or (container and container.useAdd2) then
    me.hidden = me.hidden or false
    me.auto_hidden = me.auto_hidden or false
  else
    consHidden = me.hidden or false
    consAutoHidden = me.auto_hidden or false
    me.hidden = false
    me.auto_hidden = false
  end
  -- Set the metatable.
  setmetatable(me, self)
  self.__index = self

  -- If we're not not a class definition then add to a controlling
  -- container.
  if not string.find(me.name, ".+Class$") then
    -- If passed in a container, add me to that container
    if container then
      if me.useAdd2 then
        container:add2(me)
      else
        container:add(me)
      end
    else
      -- Else assume the root window is my container
      if me.useAdd2 then
        Geyser:add2(me)
      else
        Geyser:add(me)
      end
      container=Geyser
    end
   --Create Root-Container for UserWindow and add Children
   if (container == Geyser) and (me.windowname) and (me.windowname ~= "main") and me.type == "userwindow" then
        container = Geyser.Container:new({name=me.windowname.."Container", type = "userwindow", x=0, y=0, width="100%", height="100%"})
        if me.useAdd2 then
          container:add2(me)
        else
          container:add(me)
        end
        -- a user window that is gone has no size, so whatever is left in its
        -- container takes up none; asking getUserWindowSize about it would warn
        container.get_width = function()
            if windowType(me.windowname) ~= "userwindow" then
                return 0
            end
            return getUserWindowSize(me.windowname) or 0
        end
        container.get_height = function()
            if windowType(me.windowname) ~= "userwindow" then
                return 0
            end
            local w, h = getUserWindowSize(me.windowname)
            return w and h or 0
        end
        -- so the user window can take this container with it when it is deleted
        -- without having to guess at the container by its name
        me.rootContainer = container
    end
  end

  me.hidden = me.hidden or consHidden
  me.auto_hidden = me.auto_hidden or consAutoHidden

  --print("New in " .. self.name .. " : " .. me.name)
  return me
end

-- Internal function: deletes a container's children. A named function rather
-- than an inline loop so that delete() can pcall it without allocating a closure
-- @param container the container whose children are to be deleted
local function deleteChildren(container)
  for _, child in pairs(container.windowList) do
    if child and child.delete then
      child:delete()
    end
  end
end

--- Deletes this window and removes it from its container's tracking.
-- Recursively deletes all child windows first.
-- Properly unregisters from all tracking structures including:
-- - Parent container's windowList and windows array
-- - Geyser.parentWindows (for UserWindows and ScrollBoxes)
-- - Geyser.windowList (for top-level Geyser objects)
function Geyser.Container:delete()
  -- An HBox/VBox lays itself out whenever a child unlinks, so deleting children
  -- one at a time costs a layout pass per child, every one of them laying out
  -- windows the same loop goes on to destroy. Only self needs the flag: each
  -- container in the cascade defers itself when its own delete runs. rawget, so
  -- a container inheriting the flag from Geyser goes back to inheriting it.
  local wasDeferring = rawget(self, "defer_updates")
  self.defer_updates = true
  local ok, err = pcall(deleteChildren, self)
  self.defer_updates = wasDeferring
  if not ok then
    -- a container whose cascade failed stays in the tree, holding whatever
    -- children the cascade did not reach - and they are still laid out for the
    -- child count it started with, so it owes them the pass that was deferred
    self:reposition()
    error(err, 0)
  end

  -- Clear references
  self.windowList = {}
  self.windows = {}
  self.stacking = nil
  
  -- Remove from parent's window list
  if self.container then
    self.container:remove(self)
  end
  
  -- Remove from Geyser.parentWindows if this is a UserWindow or ScrollBox
  if Geyser.parentWindows and Geyser.parentWindows[self.name] then
    Geyser.parentWindows[self.name] = nil
  end
  
  -- Remove from root Geyser.windowList if present
  if Geyser.windowList and Geyser.windowList[self.name] then
    Geyser.windowList[self.name] = nil
    -- Also remove from the windows array
    local index = table.index_of(Geyser.windows, self.name)
    if index then
      table.remove(Geyser.windows, index)
    end
  end
  
  -- Call type-specific delete if available
  if self.type_delete then
    self:type_delete()
  end
end

--- Overridden constructor to use add2
function Geyser.Container:new2 (cons, container)
  cons = cons or {}
  cons.useAdd2 = true
  local me = self:new(cons, container)
  return me
end

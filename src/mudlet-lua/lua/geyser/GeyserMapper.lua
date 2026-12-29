--- Represents a mapper primitive.
-- <br/>See also: <a href="https://wiki.mudlet.org/w/Manual:Geyser#Geyser.Mapper">Mudlet Manual</a>
-- @author guy
-- @author Vadi
-- @module Geyser.Mapper

--- Represents a mapper primitive.
-- @field wrapAt Where line wrapping occurs. Default is 300 characters.
Geyser.Mapper = Geyser.Window:new({
  name = "MapperClass"
})


-- Save a reference to our parent constructor
Geyser.Mapper.parent = Geyser.Window

-- A profile has one embedded map widget, which every embedded Geyser.Mapper
-- moves and resizes in turn. This is the mapper that last put it on screen at its
-- own geometry, so hiding or deleting any other one leaves the widget where it is.
local placedBy

local function placeEmbedded(mapper)
  -- a refused call, made while the map window is open or the user window is gone, placed nothing
  if createMapper(mapper.windowname, mapper:pixel_geometry()) then
    placedBy = mapper
  end
end

-- Overridden reposition function - mapper does it differently right now
-- automatic repositioning/resizing won't work with map widget
function Geyser.Mapper:reposition()
  if self.hidden or self.auto_hidden then
    return
  end
  if self.embedded then
    placeEmbedded(self)
  end
end

-- Overridden move and resize function - map widget does it differently right now
function Geyser.Mapper:move(x, y)
  if self.hidden or self.auto_hidden then
    return
  end
  Geyser.Container.move (self, x, y)
  if not self.embedded then
    moveMapWidget(self:get_x(), self:get_y())
  end
end

function Geyser.Mapper:resize(width, height)
  if self.hidden or self.auto_hidden then
    return
  end
  Geyser.Container.resize (self, width, height)
  if not self.embedded then
    resizeMapWidget(self:get_width(), self:get_height())
  end
end

function Geyser.Mapper:hide_impl()
  if self.embedded then
    -- with no mapper recorded, the map may be one placed with createMapper() directly
    if placedBy and placedBy ~= self then
      return
    end
    if createMapper(self.windowname, self:get_x(), self:get_y(), 0, 0) then
      placedBy = nil
    end
  else
    closeMapWidget()
  end
end

function Geyser.Mapper:show_impl()
  if self.embedded then
    placeEmbedded(self)
  else
    openMapWidget()
    -- A title only reaches a map window that is on screen, so one this mapper
    -- set while it was hidden has to be applied now instead. Only one that did
    -- not land: an unconditional apply here would overwrite a title set through
    -- setMapWindowTitle() directly every time any mapper is shown. An empty
    -- titleText is a reset rather than "no title", which is why this tracks
    -- whether the call failed instead of whether the text is empty.
    if self.titlePending then
      self.titlePending = false
      setMapWindowTitle(self.titleText)
    end
  end
end

-- Overridden raise and lower functions
function Geyser.Mapper:raise()
	raiseWindow("mapper")
end

function Geyser.Mapper:lower()
	lowerWindow("mapper")
end

function Geyser.Mapper:setDockPosition(pos)
  if not self.embedded then
    return openMapWidget(pos)
  end
end

function Geyser.Mapper:setTitle(text)
  self.titleText = text
  local applied, message = setMapWindowTitle(text)
  self.titlePending = not applied
  return applied, message
end

function Geyser.Mapper:resetTitle()
  self.titleText = ""
  -- resetMapWindowTitle() is setMapWindowTitle(""), so show_impl applying
  -- titleText covers a reset as well
  local applied, message = resetMapWindowTitle()
  self.titlePending = not applied
  return applied, message
end

-- Overridden constructor
function Geyser.Mapper:new (cons, container)
  cons = cons or {}
  cons.type = cons.type or "mapper"

  -- Call parent's constructor
  local me = self.parent:new(cons, container)
  me.windowname = me.windowname or me.container.windowname or "main"
  me.was_hidden = false

  -- Set the metatable.
  setmetatable(me, self)
  self.__index = self
  
  if me.embedded == nil and not me.dockPosition then
     me.embedded = true 
  end

  -- Now create the Mapper using primitives
  if me.dockPosition and me.dockPosition:lower() == "floating" then
    me.dockPosition = "f"
  end
  if me.embedded then
    -- placing one that starts out hidden would take the map from the mapper showing it
    if not (me.hidden or me.auto_hidden) then
      placeEmbedded(me)
    end
  else
    me.embedded = false
    if me.dockPosition and me.dockPosition ~= "f" then
      openMapWidget(me.dockPosition)
    elseif me.dockPosition == "f" or cons.x or cons.y or cons.width or cons.height then 
      openMapWidget(me:get_x(), me:get_y(),
      me:get_width(), me:get_height())
    else
      openMapWidget()
    end

    if me.titleText then
      me:setTitle(me.titleText)
    else
      me:resetTitle()
    end
  end
-- Geyser.Container:new() settles the hidden constraint before there is a widget to hide, so the hide is made good here
  if me.hidden or me.auto_hidden then
    me:hide_impl()
  end
  -- Set any defined colors
  Geyser.Color.applyColors(me)

  --print(" New in " .. self.name .. " : " .. me.name)
  return me
end

--- Deletes the mapper. The map data and the profile's one map widget stay. A map
-- window is closed, and an embedded map is shrunk out of sight, but only when this
-- mapper was the last to place it, as another embedded mapper, such as one from a
-- game's own interface, may have placed it since.
function Geyser.Mapper:type_delete()
  if not self.embedded then
    closeMapWidget(self.windowname)
    return
  end
  if placedBy == self then
    self:hide_impl()
    -- also when the hide failed, so a deleted mapper is not kept referenced here
    placedBy = nil
  end
end

--- Overridden constructor to use add2
function Geyser.Mapper:new2 (cons, container)
  cons = cons or {}
  cons.useAdd2 = true
  local me = self:new(cons, container)
  return me
end

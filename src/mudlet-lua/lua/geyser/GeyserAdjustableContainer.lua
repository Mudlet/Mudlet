--- Just like a normal container, only adjustable.
-- Just use it like a normal Geyser Container with some extras like:
-- moveable, adjustable size, attach to borders, minimizeable, save/load.
-- Right click on top border for menu.<br/>
-- Inspired heavily by Adjustable Label (by Jor'Mox) and EMCO (by demonnic)
-- <br/>See: <a href="https://wiki.mudlet.org/w/Manual:Geyser#Adjustable.Container">Mudlet Manual</a>
-- @author guy
-- @author Edru
-- @module Adjustable.Container

Adjustable = Adjustable or {}

Adjustable.Container = Adjustable.Container or Geyser.Container:new({name = "AdjustableContainerClass"})

local adjustInfo = {}

-- how far the mouse pointer has to be taken past a parent container before the
-- container being dragged comes out of it, so that pushing a container flush
-- into a corner of its parent and overshooting a little does not take it out
local dragOutMargin = 20

-- Internal function to add "%" to a value and round it
-- Resulting percentage has five precision points to ensure accurate 
-- representation in pixel space.
-- @param num Any float. For 0-100% output, use 0.0-1.0
local function make_percent(num)
    return string.format("%.5f%%", (num * 100))
end

-- Internal function: the container everything in a window is nested in, which is
-- where a container dragged out of its parent ends up
-- @param self the Adjustable.Container itself
local function windowRoot(self)
    local parentWindow = self.windowname and self.windowname ~= "main" and Geyser.parentWindows and Geyser.parentWindows[self.windowname]
    return parentWindow or Geyser
end

-- Internal function: tells whether a container is still part of the layout. A
-- deleted container is dropped from the one it was in but goes on existing for
-- as long as anything holds a reference to it
-- @param container the container to check
local function stillInLayout(container)
    local owner = container and container.container
    return owner ~= nil and owner.windowList ~= nil and owner.windowList[container.name] == container
end

-- Internal function: tells whether a constraint is a share of the parent
-- @param constraint a Geyser size constraint
local function scalesWithParent(constraint)
    return type(constraint) == "string" and string.find(constraint, "%", 1, true) ~= nil
end

-- Internal function: tells whether a constraint is counted from the parent's anti-origin
-- @param constraint a Geyser size constraint
local function fromAntiOrigin(constraint)
    return type(constraint) == "string" and string.find(constraint, "-", 1, true) ~= nil
end

-- Internal function: tells whether a constraint still re-derives itself from the far edge
-- @param constraint a Geyser size constraint
local function followsFarEdge(constraint)
    return fromAntiOrigin(constraint) and not scalesWithParent(constraint)
end

-- Internal function: tells whether a constraint implies a different size in a different parent
-- @param constraint a Geyser size constraint
local function relativeToParent(constraint)
    return scalesWithParent(constraint) or followsFarEdge(constraint)
end

-- Internal function: the size and origin Geyser resolves a percentage against,
-- which is the container's own parent rather than the main window - the same
-- switch setPercent() and onMove() make
-- @param container the container whose constraint is being recomputed
local function parentFrame(container)
    local x, y = 0, 0
    local winw, winh = getMainWindowSize()
    if (container.container) and (container.container ~= Geyser) then
        x, y = container.container.get_x(), container.container.get_y()
        winw, winh = container.container.get_width(), container.container.get_height()
    end
    return x, y, winw, winh
end

-- Internal function: gives a size constraint a new value while keeping its kind. A
-- share is measured against the parent, since that is what Geyser resolves it
-- against, and floored at zero because a negative share reads as its complement. A
-- size counted from the far edge re-derives itself and is already right, and a
-- parent with no size gives nothing to measure against at all.
-- @param constraint the constraint as it stands
-- @param value the new size in pixels
-- @param total the parent's size along the same axis
local function keepRelativeSize(constraint, value, total)
    if total <= 0 then
        return constraint
    end
    if scalesWithParent(constraint) then
        return make_percent(math.max(0, value)/total)
    end
    if followsFarEdge(constraint) then
        return constraint
    end
    return value
end

-- Internal function: gives a position constraint a new value while keeping its
-- kind. A share is measured from the parent's origin as well as against its size.
-- Nothing is left alone here: Geyser gives only a negative size the container's own
-- position to work from, so a position counted from the far edge cannot follow it.
-- @param constraint the constraint as it stands
-- @param value the new position in pixels
-- @param total the parent's size along the same axis
-- @param origin the parent's origin along the same axis
local function keepRelativePosition(constraint, value, total, origin)
    if total <= 0 then
        return constraint
    end
    if scalesWithParent(constraint) then
        return make_percent(math.max(0, value - origin)/total)
    end
    return value
end

-- Internal function: rounded, as the subtraction can land a hair under a whole pixel that "%dpx" would truncate;
-- a negative pixel position is read from the parent's far edge, so "0%-n" keeps one before the origin
-- @param offset the offset from the parent's origin in pixels
local function pixelPosition(offset)
    offset = math.floor(offset + 0.5)
    if offset < 0 then
        return "0%" .. offset
    end
    return offset
end

-- Internal function: works out what a constraint measures in a given container,
-- by letting Geyser compile it against that container rather than by parsing it
-- @param self the Adjustable.Container itself
-- @param constraint the constraint to measure
-- @param dimension "width" or "height"
-- @param container the container to measure the constraint in
local function constraintInPixels(self, constraint, dimension, container)
    local probe = {name = self.name, x = self.x, y = self.y, width = self.width, height = self.height, fontSize = self.fontSize}
    probe[dimension] = constraint
    Geyser.calc_constraints(probe, probe, container)
    return probe["get_"..dimension](probe)
end

-- With no main window there is no pointer to ask about, so where the event
-- landed on the label stands in for it
local function pointerPosition(label, event)
    local x, y = getMousePosition()
    if x then
        return x, y
    end
    return label:get_x() + event.x, label:get_y() + event.y
end

-- Internal function: checks where the mouse is at on the Label
-- and saves the information for further use at resizing/repositioning
-- also changes the mousecursor for easier use of the resizing/repositioning functionality
-- @param self the Adjustable.Container it self
-- @param label the Label which allows the Container to be adjustable
-- @param event Mouse Click event and its infomations
local function adjust_Info(self, label, event)
    local x, y = pointerPosition(label, event)
    local w, h = self.adjLabel:get_width(), self.adjLabel:get_height()
    local x1, y1 = x - event.x, y - event.y
    local x2, y2 = x1 + w, y1 + h
    local left, right, top, bottom = event.x <= 10, x >= x2 - 10, event.y <= 3, y >= y2 - 10
    if right and left then left = false end
    if top and bottom then top = false end

    if event.button ~= "LeftButton" and not self.minimized then
        if self.noResize then
            label:setCursor("OpenHand")
        elseif (top or bottom) and not (left or right) then
            label:setCursor("ResizeVertical")
        elseif (left or right) and not (top or bottom) then
            label:setCursor("ResizeHorizontal")
        elseif (top and left) or (bottom and right) then
            label:setCursor("ResizeTopLeft")
        elseif (top and right) or (bottom and left) then
            label:setCursor("ResizeTopRight")
        else
            label:setCursor("OpenHand")
        end
    end

    adjustInfo = {name = adjustInfo.name, top = top, bottom = bottom, left = left, right = right, x = x, y = y, move = adjustInfo.move, grabX = event.x, grabY = event.y}
end

-- Internal function: whether a left button drag on the container may do nothing at all.
-- A container connected to others is only ever resized by one, never moved
local function dragHeld(self)
    if self.connectedContainers then
        return self.noResize
    end
    return self.locked
end

--- function to give your adjustable container a new title
-- @param text new title text
-- @param color title text color
-- @param format A format list to use. 'c' - center, 'l' - left, 'r' - right,  'b' - bold, 'i' - italics, 'u' - underline, 's' - strikethrough,  '##' - font size.  For example, "cb18" specifies center bold 18pt font be used.  Order doesn't matter.
function Adjustable.Container:setTitle(text, color, format)
    self.titleFormat = format or self.titleFormat or "l"
    self.titleText = text or self.titleText or string.format("%s - Adjustable Container", self.name)
    -- the fallback is only reached once resetTitle() has cleared the colour, so
    -- it has to be the constructor's default for a reset to restore it
    self.titleTxtColor = color or self.titleTxtColor or "grey"
    if self.locked and (self.connectedContainers or self.lockStyle == "standard" or self.lockStyle == "border" or self.lockStyle == "full") then
        return
    end
    self.adjLabel:echo(string.format("&nbsp;&nbsp;%s", self.titleText), self.titleTxtColor, self.titleFormat)
end


--- function to reset your adjustable containers title to default
function Adjustable.Container:resetTitle()
    self.titleText = nil
    self.titleTxtColor = nil
    self.titleFormat = nil
    self:setTitle()
end

-- internal function to handle the onClick event of main Adjustable.Container Label
-- @param label the main Adjustable.Container Label
-- @param event the onClick event and its information
function Adjustable.Container:onClick(label, event)
    if label.cursorShape == "OpenHand" then
        label:setCursor("ClosedHand")
    end
    if event.button == "LeftButton" and not dragHeld(self) then
        if self.raiseOnClick then
            self:raiseAll()
        end
        adjustInfo.name = label.name
        adjustInfo.move = not (adjustInfo.right or adjustInfo.left or adjustInfo.top or adjustInfo.bottom)
        -- the edges are kept while not resizable, so setResizable(true) applies without a fresh hover
        if self.minimized or self.noResize then adjustInfo.move = true end
        adjust_Info(self, label, event)
    end
    if event.button == "RightButton" then
        --if not in the Geyser main window attach Label is not needed and will be removed
        if self.container ~= Geyser and table.index_of(self.rCLabel.nestedLabels, self.attLabel) then
            label:hideMenuLabel("attLabel")
            -- if we are back to the Geyser main window attach Label will be re-added
        elseif self.container == Geyser and not table.index_of(self.rCLabel.nestedLabels, self.attLabel) then
            label:showMenuLabel("attLabel") 
        end

        if not self.customItemsLabel.nestedLabels then
            label:hideMenuLabel("customItemsLabel")
        else
            label:showMenuLabel("customItemsLabel")
        end
    end
    label:onRightClick(event)
end

-- internal function to handle the onRelease event of main Adjustable.Container Label
--- raises an event "AdjustableContainerRepositionFinish", passed values (name, width, height, x, y)
--- (width, height, x and y are the whole pixels the container's widget was placed at)
-- @param label the main Adjustable.Container Label
-- @param event the onRelease event and its information
function Adjustable.Container:onRelease (label, event)
    if event.button == "LeftButton" and adjustInfo ~= {} and adjustInfo.name == label.name then
        if label.cursorShape == "ClosedHand" then
            label:setCursor("OpenHand")
        end
        local x, y, width, height = self:pixel_geometry()
        raiseEvent(
          "AdjustableContainerRepositionFinish",
          self.name,
          width,
          height,
          x,
          y
        )
        adjustInfo = {}
    end
end

-- internal function to tell if a drag has taken the mouse pointer out of the
-- container this one is nested in.
-- The pointer has to leave rather than the container: the container is held at
-- its parent's edge while the drag carries on, so a test on the container's own
-- position would take it out of its parent as soon as it is dragged flush
-- against that edge.
-- @param ux x position the drag asks for, relative to the parent and before the parent holds it back
-- @param uy y position the drag asks for, relative to the parent and before the parent holds it back
-- @param grabX x position within the container the drag grabbed it at
-- @param grabY y position within the container the drag grabbed it at
function Adjustable.Container:dragLeavesParent(ux, uy, grabX, grabY)
    local parent = self.container
    -- an attached container has a main window border sized to it rather than
    -- being placed by its parent, and adjustBorder() detaches one that is dragged
    -- away from that border, so this only holds it in while it is still attached
    if not self.dragOut or self.attached or not parent or parent == windowRoot(self) then
        return false
    end
    local left, top = 0, 0
    local right, bottom = parent.get_width(), parent.get_height()
    -- an Adjustable.Container keeps its children in an inside container which
    -- leaves room for its title bar and border, and a pointer over those is still
    -- over the parent however far outside that inside container it is
    local owner = parent.container
    if owner and owner.Inside == parent then
        left, top = owner.get_x() - parent.get_x(), owner.get_y() - parent.get_y()
        right, bottom = left + owner.get_width(), top + owner.get_height()
    end
    local pointerX, pointerY = ux + grabX, uy + grabY
    return pointerX < left - dragOutMargin or pointerY < top - dragOutMargin
        or pointerX > right + dragOutMargin or pointerY > bottom + dragOutMargin
end

-- internal function to take the container out of the container it is nested in
-- and put it at the top level of the window it is in, at the position the drag
-- asks for, which keeps the container under the mouse pointer so that the drag
-- carries on from there
-- @param ux x position the drag asks for, relative to the parent
-- @param uy y position the drag asks for, relative to the parent
function Adjustable.Container:dragOutOfParent(ux, uy)
    local parent = self.container
    local root = windowRoot(self)
    if not parent or parent == root then
        return false
    end
    local w, h = self:get_width(), self:get_height()
    local rootw, rooth = root.get_width(), root.get_height()
    local x, y = parent.get_x() + ux - root.get_x(), parent.get_y() + uy - root.get_y()
    -- a scrollBox scrolls to what does not fit into it rather than bounding it.
    -- The lower bound is applied last: a container too big for the window has a
    -- negative upper bound, and a negative position is read as one measured from
    -- the far edge, which would put the container's far corner at the origin
    if root.type ~= "scrollBox" then
        x, y = math.min(x, rootw - w), math.min(y, rooth - h)
    end
    x, y = math.max(0, x), math.max(0, y)
    -- the height a minimized container restores to is measured in its parent as
    -- well, so it has to be read while the parent still is the parent
    local origh = self.minimized and relativeToParent(self.origh) and constraintInPixels(self, self.origh, "height", parent)
    -- where it came from, so that settings saved before it was dragged out can
    -- be loaded back into the parent they were saved for
    self.dragOutParent = parent
    self:changeContainer(root)
    -- changeContainer turns down anything that is not a container, and geometry
    -- for the window would be nonsense inside the parent it did not leave
    if self.container ~= root then
        return false
    end
    -- a size measured against the parent means a different size in the window
    -- the container is in now, so it becomes the share of that window which
    -- keeps the container the size it is
    if relativeToParent(self.width) then self.width = make_percent(w/rootw) end
    if relativeToParent(self.height) then self.height = make_percent(h/rooth) end
    if origh then self.origh = make_percent(origh/rooth) end
    self:move(make_percent(x/rootw), make_percent(y/rooth))
    self.draggedOut = true
    return true
end

-- overridden changeContainer which keeps track of a container dragged out of its
-- parent, so that saved settings only take a container back out of a parent it was
-- dragged out of, and not out of one a script has put it in since
-- @param container the container to move into
-- @return what Geyser:changeContainer returns: nothing when the container moved, nil and a message when it did not
function Adjustable.Container:changeContainer(container)
    local result, err = Geyser.changeContainer(self, container)
    if self.container ~= windowRoot(self) then
        self.draggedOut = false
    end
    if self.attached then
        self:adjustBorder()
    end
    return result, err
end

-- nonzero while a border is being written, as each write raises sysWindowResizeEvent and GeyserReposition answers it,
-- and while a drag or a follower's two-step move and resize lays a container out, as its border is adjusted after
local settlingBorders = 0

-- internal function to handle the onMove event of main Adjustable.Container Label
-- @param label the main Adjustable.Container Label
-- @param event the onMove event and its information
function Adjustable.Container:onMove (label, event)
    if dragHeld(self) then
        if label.cursorShape ~= 0 then
            label:resetCursor()
        end
        return
    end
    
    if adjustInfo.move == nil then
        adjust_Info(self, label, event)
    end

    if self.connectedToBorder then
        for k in pairs(self.connectedToBorder) do
            if adjustInfo[k] then
                label:resetCursor()
                return
            end
        end
    end

    if adjustInfo.x and adjustInfo.name == label.name then
        local x, y = pointerPosition(label, event)
        local winw, winh = getMainWindowSize()
        local x1, y1, w, h = self.get_x(), self.get_y(), self:get_width(), self:get_height()
        if (self.container) and (self.container ~= Geyser) then
            x1,y1 = x1-self.container.get_x(), y1-self.container.get_y()
            winw, winh = self.container.get_width(), self.container.get_height()
        end
        local dx, dy = adjustInfo.x - x, adjustInfo.y - y
        local max, min = math.max, math.min
        local hasScrollBox = self.windowname and Geyser.parentWindows and Geyser.parentWindows[self.windowname] and Geyser.parentWindows[self.windowname].type == "scrollBox"
        if adjustInfo.move and not self.connectedContainers then
            label:setCursor("ClosedHand")
            if self.dragOut then
                -- the parent holds the container at its edge while the drag carries
                -- on, so where the drag asks for the container to be has to be kept
                -- apart from where it is allowed to be to know where the pointer got to
                adjustInfo.ux, adjustInfo.uy = (adjustInfo.ux or x1) - dx, (adjustInfo.uy or y1) - dy
                if self:dragLeavesParent(adjustInfo.ux, adjustInfo.uy, adjustInfo.grabX or 0, adjustInfo.grabY or 0) then
                    self:dragOutOfParent(adjustInfo.ux, adjustInfo.uy)
                    adjustInfo.x, adjustInfo.y = x, y
                    adjustInfo.ux, adjustInfo.uy = nil, nil
                    return
                end
            end
            local tx, ty = x1-dx, y1-dy
            -- get rid of move/size limits when in scrollbox (as it is scrollable)
            if not(hasScrollBox) then
                tx, ty = min(tx, winw - w), min(ty, winh - h)
            end
            -- last, as for a container bigger than its parent the bound above is negative,
            -- and a negative position is read as one measured from the far edge
            tx, ty = max(0, tx), max(0, ty)
            tx = make_percent(tx/winw)
            ty = make_percent(ty/winh)
            self:move(tx, ty)
            --[[
            -- automated lock on border deactivated for now
            if x1-dx <-5 then self:attachToBorder("left") end
            if y1-dy <-5 then self:attachToBorder("top") end
            if winw - w < tx+0.1 then self:attachToBorder("right") end
            if winh - h < ty+0.1 then self:attachToBorder("bottom") end--]]
        elseif adjustInfo.move == false and not self.noResize then
            local minw, minh = 10, 10
            if self.container == Geyser and not self.noLimit then minw, minh = 75, 25 end
            local maxRight, maxBottom = winw, winh
            if hasScrollBox then maxRight, maxBottom = math.huge, math.huge end
            -- a negative position is read as one measured from the far edge, so a container partly
            -- past the parent's top or left edge is shifted back in, or trimmed if that edge is dragged
            local left, top = max(0, x1), max(0, y1)
            local right = (adjustInfo.left and x1 or left) + w
            local bottom = (adjustInfo.top and y1 or top) + h
            -- a dragged edge stops at the minimum size and at the parent's edge (no right or
            -- bottom limit in a scroll box) while the opposite edge stays put
            if adjustInfo.top then
                top = max(0, min(y1 - dy, bottom - minh))
            elseif adjustInfo.bottom then
                bottom = min(maxBottom, max(bottom - dy, top + minh))
            end
            if adjustInfo.left then
                left = max(0, min(x1 - dx, right - minw))
            elseif adjustInfo.right then
                right = min(maxRight, max(right - dx, left + minw))
            end
            local tx, ty = make_percent(left/winw), make_percent(top/winh)
            local tw, th = make_percent(max(minw, right - left)/winw), make_percent(max(minh, bottom - top)/winh)
            -- one pass over the subtree per drag event, where move() then resize()
            -- took two; neither runs here, so an override of either is not invoked
            self.x, self.y, self.width, self.height = tx, ty, tw, th
            settlingBorders = settlingBorders + 1
            self:set_constraints(self)
            settlingBorders = settlingBorders - 1
            if self.connectedContainers then
                self:adjustConnectedContainers()
            end
        end
        -- measured after the drag applies, not before: the border is the container's own size
        self:adjustBorder()
        adjustInfo.x, adjustInfo.y = x, y
    end
end

-- internal function to check which valid attach position the container is at; there is none
-- outside the main window, as user windows have no borders to reserve
function Adjustable.Container:validAttachPositions()
    if self.windowname ~= "main" then
        return {}
    end
    local winw, winh = getMainWindowSize()
    local found_positions = {}
    if  (winh*0.8)-self.get_height()<= self.get_y()  then  found_positions[#found_positions+1] = "bottom" end
    if  (winw*0.8)-self.get_width() <= self.get_x() then  found_positions[#found_positions+1] = "right" end
    if self.get_y() <= winh*0.2 then found_positions[#found_positions+1] = "top" end
    if self.get_x() <= winw*0.2 then found_positions[#found_positions+1] = "left" end
    return found_positions
end

local oppositeBorder = {top = "bottom", bottom = "top", left = "right", right = "left"}

local function setConsoleBorder(where, size)
    _G[string.format("setBorder%s", string.title(where))](size)
end

-- internal function to set self.borderSize to the room this container requests, without reserving it;
-- the facing border may leave less. Returns false if not attached to a known border.
function Adjustable.Container:measureBorder()
    local winw, winh = getMainWindowSize()
    local where = type(self.attached) == "string" and self.attached:lower()
    -- measured from the edges the widget was placed at, so it never overlaps the console
    local x, y, width, height = self:pixel_geometry()

    if  where == "right" then 
        self.borderSize = winw+self.attachedMargin-x
    elseif  where == "left"    then
        self.borderSize =  width+x+self.attachedMargin
    elseif  where == "bottom"  then 
        self.borderSize = winh+self.attachedMargin-y
    elseif  where == "top"     then 
        self.borderSize = height+y+self.attachedMargin
    else
        return false
    end
    return true
end

-- internal function to re-measure one border's containers and return the largest request
local function neededBorder(attached)
    local needed = 0
    for k,v in pairs(attached) do
        if v:measureBorder() and v.borderSize > needed then
            needed = v.borderSize
        end
    end
    return needed
end

-- internal function to split one axis between its two borders so the console keeps room: each side
-- gets up to half the spare space, plus whatever the other side leaves unused
local function axisShares(where, opposite)
    local winw, winh = getMainWindowSize()
    local vertical = (where == "top" or where == "bottom")
    local charWidth, charHeight = calcFontSize("main")
    -- the console always keeps room for its scroll bar, which Lua cannot measure
    local minimumConsole = math.max(40, 2 * (vertical and charHeight or charWidth))
    local spare = math.max(0, (vertical and winh or winw) - minimumConsole)
    local near = neededBorder(Adjustable.Container.Attached[where])
    -- the facing border may never have had anything attached
    local far = neededBorder(Adjustable.Container.Attached[opposite] or {})
    if near + far > spare then
        local half = spare / 2
        if near < half then
            far = spare - near
        elseif far < half then
            near = spare - far
        else
            near, far = half, half
        end
    end
    return near, far
end

-- internal function to reserve both borders of one axis. The named border is always written, as
-- writing 0 releases it; the facing one only if attached to, as the user may have set it by hand.
local function setAxisBorders(where)
    local opposite = oppositeBorder[where]
    if not opposite then
        return
    end
    settlingBorders = settlingBorders + 1
    local near = axisShares(where, opposite)
    setConsoleBorder(where, near)
    if next(Adjustable.Container.Attached[opposite] or {}) then
        -- re-measured: the write above raised sysWindowResizeEvent, whose handlers may move containers
        local _, far = axisShares(where, opposite)
        setConsoleBorder(opposite, far)
    end
    settlingBorders = settlingBorders - 1
end

-- internal function to adjust the main console borders if needed
function Adjustable.Container:adjustBorder()
    if type(self.attached) ~= "string" then
        return false
    end

    local where = self.attached:lower()
    if table.contains(self:validAttachPositions(), where) == false or self.minimized or self.hidden then
        self:detach()
        return
    end

    if not self:measureBorder() then
        self.attached = false
        return
    end
    -- recorded before writing: setAxisBorders() re-measures borderSize without reserving it
    self.reservedBorder = self.borderSize
    setAxisBorders(where)
end

-- internal function: lines a container on another border up with the given edge of the one it follows,
-- keeping its own far side where it is
local function followEdge(container, where, edge)
    -- every size below is measured from where the move actually put the
    -- container rather than from the position it asked for: a pixel
    -- constraint is stored whole, so dropping the fraction twice walks
    -- the far edge in a pixel on every mouse move
    local px, py, pw, ph = parentFrame(container)
    settlingBorders = settlingBorders + 1
    if where == "right" then
        Geyser.Container.resize(container, keepRelativeSize(container.width, edge - container:get_x(), pw), nil)
    end
    if where == "left" then
        local right_x = container:get_x() + container:get_width()
        local left_x = math.min(edge, right_x)
        Geyser.Container.move(container, keepRelativePosition(container.x, left_x, pw, px), nil)
        Geyser.Container.resize(container, keepRelativeSize(container.width, right_x - container:get_x(), pw), nil)
    end
    if where == "bottom" then
        Geyser.Container.resize(container, nil, keepRelativeSize(container.height, edge - container:get_y(), ph))
    end
    if where == "top" then
        local bottom_y = container:get_y() + container:get_height()
        local top_y = math.min(edge, bottom_y)
        Geyser.Container.move(container, nil, keepRelativePosition(container.y, top_y, ph, py))
        Geyser.Container.resize(container, nil, keepRelativeSize(container.height, bottom_y - container:get_y(), ph))
    end
    settlingBorders = settlingBorders - 1
end

-- internal function: the containers on other borders that follow the given border line up with the
-- inner edge of whatever is still attached to it, or with the window's edge once nothing is
local function closeGap(where)
    local inward = (where == "left" or where == "top") and math.max or math.min
    for _, container in pairs(Adjustable.Container.all) do
        if container.connectedToBorder and container.connectedToBorder[where]
            and (container.attached or container.hiddenAttached) ~= where then
            local px, py, pw, ph = parentFrame(container)
            local edge = ({left = px, right = px + pw, top = py, bottom = py + ph})[where]
            for _, anchor in pairs(Adjustable.Container.Attached[where] or {}) do
                local inner = ({left = anchor:get_x() + anchor:get_width(), right = anchor:get_x(),
                                top = anchor:get_y() + anchor:get_height(), bottom = anchor:get_y()})[where]
                edge = inward(edge, inner)
            end
            followEdge(container, where, edge)
            container:adjustBorder()
        end
    end
end

-- internal function to adjust connected containers
function Adjustable.Container:adjustConnectedContainers()
    local where = self.attached
    local x, y, height, width = self.x, self.y, self.height, self.width
    if not where or not self.connectedContainers then
        return false
    end
    for k in pairs(self.connectedContainers) do
        local container = Adjustable.Container.all[k]
        if container then
            -- a hidden container keeps following the border it takes back when shown
            if (container.attached or container.hiddenAttached) == where then
                if where == "right" or where == "left" then
                    height = nil
                    y = nil
                end
                if where == "top" or where == "bottom" then
                    width = nil
                    x = nil
                end
                settlingBorders = settlingBorders + 1
                Geyser.Container.move(container, x, y)
                Geyser.Container.resize(container, width, height)
                settlingBorders = settlingBorders - 1
            else
                local edges = {left = self:get_x() + self:get_width(), right = self:get_x(),
                               top = self:get_y() + self:get_height(), bottom = self:get_y()}
                followEdge(container, where, edges[where])
            end
            container:adjustBorder()
        end
    end
end

--- connect your container to a border
-- @param border main border ("top", "bottom", "left", "right"), in any case
-- @return true, or nil and an error message if the border does not exist, the container is not attached
-- to a border, or nothing is attached to the border to connect to
function Adjustable.Container:connectToBorder(border)
    border = type(border) == "string" and border:lower()
    if not oppositeBorder[border] then
        return nil, "connectToBorder: bad argument #1 value (\"top\", \"bottom\", \"left\" or \"right\" expected)"
    end
    local attached = self.attached or self.hiddenAttached
    if not attached then
        return nil, "connectToBorder: the container is not attached to a border"
    end
    -- a hidden container is off the registry but takes its border back when shown, so it counts too
    local onBorder = {}
    for k, v in pairs(Adjustable.Container.Attached[border] or {}) do
        onBorder[k] = v
    end
    for k, v in pairs(Adjustable.Container.all) do
        if v.hiddenAttached == border then
            onBorder[k] = v
        end
    end
    if not next(onBorder) then
        return nil, string.format("connectToBorder: nothing is attached to the %s border", border)
    end
    self.connectedToBorder = self.connectedToBorder or {}
    self.connectedToBorder[border] = true
    self.connectedContainers = self.connectedContainers or {}
    for k,v in pairs(onBorder) do
        v.connectedContainers = v.connectedContainers or {}
        v.connectedContainers[self.name] = true
        if attached == border then
            v.connectedToBorder = v.connectedToBorder or {}
            v.connectedToBorder[border] = true
            self.connectedContainers[k] = v
        end
        v:adjustConnectedContainers()
    end
    -- adjustConnectedContainers() leaves a hidden anchor's followers alone
    if not next(Adjustable.Container.Attached[border] or {}) then
        closeGap(border)
    end
    return true
end

--- adds elements to connect containers to borders into the right click menu
function Adjustable.Container:addConnectMenu()
    local label = self.adjLabel
    -- Check if menu already exists to prevent duplicates when called multiple times
    if label:findMenuElement("Connect To: ") then
        return
    end
    local menuTxt = self.Locale.connectTo.message
    label:addMenuLabel("Connect To: ")
    label:findMenuElement("Connect To: "):echo(menuTxt, "nocolor", "c")
    local menuParent = self.rCLabel.MenuItems
    menuParent[#menuParent + 1] = {"top", "bottom", "left", "right"}
    self.rCLabel.MenuWidth3 = self.ChildMenuWidth
    self.rCLabel.MenuFormat3 = self.rCLabel.MenuFormat2
    label:createMenuItems()
    for  k,v in ipairs(menuParent[#menuParent]) do
        menuTxt = self.Locale[v] and self.Locale[v].message or v
        label:findMenuElement("Connect To: ."..v):echo(menuTxt, "nocolor")
        label:setMenuAction("Connect To: ."..v, function() closeAllLevels(self.rCLabel) self:connectToBorder(v) end)
    end
    menuTxt = self.Locale.disconnect.message
    label:addMenuLabel("Disconnect ")
    label:setMenuAction("Disconnect ", function() closeAllLevels(self.rCLabel) self:disconnect() end)
    label:findMenuElement("Disconnect "):echo(menuTxt, "nocolor", "c")
end

--- disconnects your container from a border
function Adjustable.Container:disconnect()
    if not self.connectedToBorder then
        return
    end
    -- every container, not just those on the border: a hidden one has left it but still links back
    for _, container in pairs(Adjustable.Container.all) do
        if container.connectedContainers and container.connectedContainers[self.name] then
            container.connectedContainers[self.name] = nil
            if table.is_empty(container.connectedContainers) then
                container.connectedContainers = nil
            end
        end
    end
    self.connectedToBorder = nil
    self.connectedContainers = nil
end

--- gives your MainWindow borders a margin
-- @param margin in pixel
function Adjustable.Container:setBorderMargin(margin)
    self.attachedMargin = margin
    self:adjustBorder()
end

function Adjustable.Container:move(x, y)
    Geyser.Container.move(self, x, y)
    if self.attached then self:adjustBorder() end
end

function Adjustable.Container:resize(width, height)
    Geyser.Container.resize(self, width, height)
    if self.attached then self:adjustBorder() end
end

-- internal function to resize the border automatically if the window size changes
function Adjustable.Container:resizeBorder()
    local winw, winh = getMainWindowSize()
    -- setBorder raises another resize event; Host::setBorders ignoring an unchanged border is what ends the chain, recording the size first only spares it a measurement
    if winw ~= self.old_w_value or winh ~= self.old_h_value then
        self.old_w_value = winw
        self.old_h_value = winh
        self:adjustBorder()
        self:adjustConnectedContainers()
    end
end

--- attaches your container to the given border
-- attach is only possible if the container is located near the border
-- @param border possible border values are "top", "bottom", "right", "left", in any case
-- @return true, or nil and an error message for any other border, if the container has been deleted
-- or is not in the main window, or if it is minimized or too far from that border to attach; a refused
-- attach changes nothing, unless a sysWindowResizeEvent handler moves the container away while it
-- leaves its old border, and a hidden container takes the border when shown
function Adjustable.Container:attachToBorder(border)
    -- the registry and adjustBorder() both work in lower case
    border = type(border) == "string" and border:lower()
    if not oppositeBorder[border] then
        return nil, "attachToBorder: bad argument #1 value (\"top\", \"bottom\", \"left\" or \"right\" expected)"
    end
    if self.deleted then
        return nil, "attachToBorder: the container has been deleted"
    end
    if self.windowname ~= "main" then
        return nil, "attachToBorder: only a container in the main window can attach to its borders"
    end
    local refused = string.format("attachToBorder: the container is minimized or too far from the %s border to attach", border)
    -- adjustBorder()'s own test, made before this container or a namesake is taken off its border
    if self.minimized or not table.contains(self:validAttachPositions(), border) then
        closeAllLevels(self.rCLabel)
        return nil, refused
    end
    if self.attached then self:detach() end
    -- a hidden container reserves nothing, so it takes the border when shown
    if self.hidden or self.auto_hidden then
        self.hiddenAttached = border
        return true
    end
    self.hiddenAttached = nil
    Adjustable.Container.Attached[border] = Adjustable.Container.Attached[border] or {}
    -- the registry is keyed by name, so a still live container of the same name
    -- has to be taken off the border properly instead of being dropped from it:
    -- it would otherwise go on believing it is attached while nothing reserves
    -- a border for it, and its own detach() would then delete our entry
    local superseded = Adjustable.Container.Attached[border][self.name]
    if superseded and superseded ~= self then
        superseded:detach()
    end
    Adjustable.Container.Attached[border][self.name] = self
    self.attached = border
    self:adjustBorder()
    closeAllLevels(self.rCLabel)
    -- the detaches above raise sysWindowResizeEvent, whose handlers may have moved this container away
    if self.attached ~= border then
        return nil, refused
    end
    -- hide() keeps the handler, so connected containers go on answering the event in the order they attached
    self.resizeHandlerID = self.resizeHandlerID or registerAnonymousEventHandler("sysWindowResizeEvent", function() self:resizeBorder() end)
    return true
end

--- detaches the given container
-- this means the mudlet main window border will be reset
function Adjustable.Container:detach()
    -- a container of the same name may have taken over the registration, so
    -- only unregister while it is still ours - the same guard type_delete uses
    local where = self.attached
    self.hiddenAttached = nil
    self.minimizedAttached = nil
    local attachedTo = Adjustable.Container.Attached and Adjustable.Container.Attached[where]
    if attachedTo and attachedTo[self.name] == self then
        attachedTo[self.name] = nil
    end
    self.borderSize = nil
    self.reservedBorder = nil
    -- unhooked first: handing the border back raises an event we would answer by re-reserving
    self.attached = false
    if self.resizeHandlerID then killAnonymousEventHandler(self.resizeHandlerID) end
    self.resizeHandlerID = nil
    self:resetBorder(where)
end

-- internal function to re-settle the given border's axis, so the facing border regains what it gave up
-- @param where possible border values are "top", "bottom", "right", "left"
function Adjustable.Container:resetBorder(where)
    if not Adjustable.Container.Attached[where] then
        return
    end
    setAxisBorders(where)
end

-- creates the adjustable label and the container where all the elements will be put in
function Adjustable.Container:createContainers()
    self.adjLabel = Geyser.Label:new({
        x = "0",
        y = "0",
        height = "100%",
        width = "100%",
        name = self.name.."adjLabel"
    },self)
    self.Inside = Geyser.Container:new({
        x = self.padding,
        y = self.padding*2,
        height = "-"..self.padding,
        width = "-"..self.padding,
        name = self.name.."InsideContainer"
    },self)
end

local function callable(func)
    if type(func) == "function" then
        return true
    end
    local mt = getmetatable(func)
    return type(mt) == "table" and mt.__call ~= nil
end

local function usableLockStyle(self, name)
    local style = type(name) == "string" and self.lockStyles[name]
    return style and callable(style[2]) or false
end

--- locks your adjustable container
--lock means that your container is no longer moveable/resizable by mouse. 
--You can also choose different lockStyles which changes the border or container style. 
--if no lockStyle is given the container's current lockStyle is used, or "standard" if that one does not exist (yet)
-- @param lockNr the number or the name of the lockStyle [optional]; anything else, such as the
-- mouse event of a click callback, is ignored
-- @param lockStyle the name or the number of the lockstyle used to lock the container, only used when
-- lockNr is not given; the lockStyle is the behaviour/mode of the locked state.
-- integrated lockStyles are "standard", "border", "full" and "light" (default "standard")
-- standard:    This is the default lockstyle, with a small margin on top to keep the right click menu usable.
-- light:       Only hides the min/restore and close labels. Borders and margin are not affected.
-- full:        The container gets fully locked without any margin left for the right click menu.
-- border:      Keeps the borders of the container visible while locked.
-- @return true once locked, or nil and an error message for a lock style that does not exist or a minimized
-- container that is not locked yet (a locked one that is minimized takes the new style)

function Adjustable.Container:lockContainer(lockNr, lockStyle)
    closeAllLevels(self.rCLabel)

    if type(lockNr) == "number" or type(lockNr) == "string" then
      lockStyle = lockNr
    end
    if type(lockStyle) == "number" then
      if not self.lockStyles[lockStyle] then
        return nil, string.format("lockContainer: there is no lock style number %s", lockStyle)
      end
      lockStyle = self.lockStyles[lockStyle][1]
    end

    if lockStyle ~= nil and not usableLockStyle(self, lockStyle) then
      return nil, string.format("lockContainer: unknown lock style \"%s\"", tostring(lockStyle))
    end

    if self.minimized == true and not self.locked then
      return nil, "lockContainer: a minimized container cannot be locked"
    end

    if lockStyle then
      self.pendingLockStyle = nil
    else
      lockStyle = self.lockStyle
      -- a saved layout or the constructor may name a style the script only adds later with
      -- newLockStyle, so it is kept for that and for save() instead of being refused
      if not usableLockStyle(self, lockStyle) then
        self.pendingLockStyle = lockStyle
        lockStyle = "standard"
      elseif lockStyle ~= "standard" then
        -- "standard" may still be the stand-in for the pending style; any other was set since
        self.pendingLockStyle = nil
      end
    end

    self.lockStyle = lockStyle
    self.lockStyles[lockStyle][2](self)
    self.exitLabel:hide()
    self.minimizeLabel:hide()
    self.locked = true
    self:adjustBorder()
    return true
end

-- internal function to handle the custom Items onClick event
-- @param customItem the item clicked at
function Adjustable.Container:customMenu(customItem)
    closeAllLevels(self.rCLabel)
    if self.minimized ~= true then
        self.customItems[customItem][2](self)
    end
end

--- unlocks your previous locked container
-- what means that the container is moveable/resizable by mouse again 
function Adjustable.Container:unlockContainer()
    closeAllLevels(self.rCLabel)
    self.Inside:resize("-"..self.padding,"-"..self.padding)
    self.Inside:move(self.padding, self.padding*2)
    self.adjLabel:setStyleSheet(self.adjLabelstyle)
    self.exitLabel:show()
    self.minimizeLabel:show()
    self.locked = false
    self:setTitle()
end

-- internal function: a padding goes into "-"..padding constraints, which the constraint parser reads after
-- stripping letters, so "--5", "-inf", "-nan" and an exponent all break it. Rounding to 4 decimal places turns
-- a tiny padding into 0; one just below 1e14 rounds up to "1e+14", while one below 1e13 never gets an exponent
local function validPadding(padding)
    padding = tonumber(padding)
    if not (padding and padding >= 0) then
        return nil
    end
    padding = math.floor(padding * 10000 + 0.5) / 10000
    if padding < 1e13 then
        return padding
    end
end

--- sets the padding of your container
-- changes how far the the container is positioned from the border of the container 
-- padding behaviour also depends on your lockStyle
-- @param padding the padding value, a number of 0 or more and below 1e13 (standard is 10), rounded to 4 decimal places
-- @return true, or nil and an error message if the padding is not a number of 0 or more and below 1e13
function Adjustable.Container:setPadding(padding)
    local valid = validPadding(padding)
    if not valid then
        return nil, "setPadding: bad argument #1 value (padding as a number of 0 or more and below 1e13 expected, got "..tostring(padding)..")"
    end
    self.padding = valid
    if self.locked then
        self:lockContainer()
    else
        self:unlockContainer()
    end
    return true
end

-- internal function: onClick Lock event
function Adjustable.Container:onClickL()
    if self.locked == true then
        self:unlockContainer()
    else
        self:lockContainer()
    end
end

-- internal function: onClick close event
function Adjustable.Container:hideObj()
    self:hide()
end

-- internal function: onClick minimize event
function Adjustable.Container:onClickMin()
    closeAllLevels(self.rCLabel)
    if self.minimized == true then
        self:restore()
    else
        self:minimize()
    end
end

-- internal function: onClick save event
function Adjustable.Container:onClickSave()
    closeAllLevels(self.rCLabel)
    self:save()
end

-- internal function: onClick load event
function Adjustable.Container:onClickLoad()
    closeAllLevels(self.rCLabel)
    self:load()
end

--- minimizes the container
-- hides everything beside the title; does nothing if it is already minimized.
-- One attached to a border, or hidden while attached, gives the border back while minimized, and
-- restore() attaches it again if it still can
function Adjustable.Container:minimize()
    if self.minimized == true then
        return
    end
    local attached = self.attached or self.hiddenAttached or nil
    -- restore() takes the border back instead: show() cannot attach a minimized container.
    -- detach() also kills the resize handler hide() kept for show()
    if self.hiddenAttached then
        self:detach()
    end
    self.origh = self.height
    self.Inside:hide()
    self:resize(nil, self.buttonsize + 10)
    self.minimized = true
    if self.connectedToBorder or self.connectedContainers then
        self:disconnect()
    end
    self:adjustBorder()
    -- set after adjustBorder(): the detach() it makes for an attached container clears minimizedAttached
    self.minimizedAttached = attached
end

--- restores the container after it was minimized, attaching it again to the border it had,
-- unless detach() was called meanwhile or it has since been moved too far from that border
function Adjustable.Container:restore()
    if self.minimized == true then
        self.origh = self.origh or "25%"
        self.Inside:show()
        self:resize(nil,self.origh)
        self.minimized = false
        local border = self.minimizedAttached
        self.minimizedAttached = nil
        if border then
            self:attachToBorder(border)
        end
        self:adjustBorder()
    end
end

-- internal function to create the menu labels for lockstyle and custom items
-- @param self the container itself
-- @param menu name of the menu
-- @param onClick function which will be executed onClick
local function createMenus(self, parent, name, func)
    local label = self.adjLabel
    local menuTxt = self.Locale[name] and self.Locale[name].message or name
    -- addMenuLabel reports a parent it cannot use rather than raising, and the
    -- two lines below would then index a nil menu element instead of saying why
    local added, err = label:addMenuLabel(name, parent)
    if not added then
        error(err)
    end
    label:findMenuElement(parent.."."..name):echo(menuTxt, "nocolor")
    label:setMenuAction(parent.."."..name, func, self, name)
end

-- internal function: Handler for the onEnter event of the attach menu
-- the attach menu will be created with the valid positions onEnter of the mouse
function Adjustable.Container:onEnterAtt()
    local attm = self:validAttachPositions()
    self.attLabel.nestedLabels = {}
    for i=1,#attm do
        if self.att[i].container ~= Geyser then
            self.att[i]:changeContainer(Geyser)
        end
        self.att[i].flyDir = self.attLabel.flyDir
        self.att[i]:echo("<center>"..self.Locale[attm[i]].message, "nocolor")
        self.att[i]:setClickCallback("Adjustable.Container.attachToBorder", self, attm[i])
        self.attLabel.nestedLabels[#self.attLabel.nestedLabels+1] = self.att[i]
    end
    doNestShow(self.attLabel)
end

-- internal function to create the Minimize/Close and the right click Menu Labels
function Adjustable.Container:createLabels()
    self.exitLabel = Geyser.Label:new({
        x = -(self.buttonsize * 1.4), y=4, width = self.buttonsize, height = self.buttonsize, fontSize = self.buttonFontSize, name = self.name.."exitLabel"

    },self)
    self.exitLabel:echo("<center>x</center>")


    self.minimizeLabel = Geyser.Label:new({
        x = -(self.buttonsize * 2.6), y=4, width = self.buttonsize, height = self.buttonsize, fontSize = self.buttonFontSize, name = self.name.."minimizeLabel"

    },self)
    self.minimizeLabel:echo("<center>-</center>")
end

-- internal function to create the right click menu
function Adjustable.Container:createRightClickMenu()
    self.adjLabel:createRightClickMenu(
        {MenuItems = {"lockLabel", "minLabel", "saveLabel", "loadLabel", "attLabel", {"att1","att2","att3","att4"}, "lockStylesLabel",{}, "customItemsLabel",{}},
        Style = self.menuStyleMode,
        MenuStyle = self.menustyle,
        MenuWidth = self.ParentMenuWidth,
        MenuWidth2 = self.ChildMenuWidth,
        MenuHeight = self.MenuHeight,
        MenuFormat = "l"..self.MenuFontSize,
        MenuFormat2 = "c"..self.MenuFontSize,
        }
        )
    self.rCLabel = self.adjLabel.rightClickMenu
    for k,v in pairs(self.rCLabel.MenuLabels) do
        self[k] = v
    end
    for k,v in ipairs(self.rCLabel.MenuLabels["attLabel"].MenuItems) do
        self.att[k] = self.rCLabel.MenuLabels["attLabel"].MenuLabels[v]
    end
end

-- internal function to set the text on the right click menu labels
function Adjustable.Container:echoRightClickMenu()
    for k,v in ipairs(self.adjLabel.rightClickMenu.MenuItems) do
        if type(v) == "string" then
            self[v]:echo(self[v].txt, "nocolor")
        end
    end
end

--- function to change the right click menu style
-- there are 2 styles: dark and light
--@param mode the style mode (dark or light)
function Adjustable.Container:changeMenuStyle(mode)
    self.menuStyleMode = mode
    self.adjLabel:styleMenuItems(self.menuStyleMode)
end

-- overridden add function to put every new window to the Inside container
-- @param window derives from the original Geyser.Container:add function
-- @param cons derives from the original Geyser.Container:add function
function Adjustable.Container:add(window, cons)
    if self.goInside then
        if self.useAdd2 == false then
            self.Inside:add(window, cons)
        else
            --add2 inheritance set to true
            self.Inside:add2(window, cons, true)
        end
    else
        if self.useAdd2 == false then
           Geyser.add(self, window, cons)
        else
            --add2 inheritance set to true
            self:add2(window, cons, true)
        end
    end
end

function Adjustable.Container:remove(window)
    if self.Inside and self.Inside.windowList[window.name] then
        self.Inside:remove(window)
    else
        Geyser.remove(self, window)
    end
end

--- hides the container. One attached to a border gives the border back while hidden:
-- its attached field reads false and its hiddenAttached field names the border, which show() takes back
-- if the container can still attach to it
-- @param auto true when a parent container is hiding it [optional]
function Adjustable.Container:hide(auto)
    local attached = self.attached
    Geyser.Container.hide(self, auto)
    if attached then
        -- kept from detach() for show() to reuse, see attachToBorder()
        local handler = self.resizeHandlerID
        self.resizeHandlerID = nil
        self:detach()
        self.resizeHandlerID = handler
        self.hiddenAttached = attached
        closeGap(attached)
    end
end

--- shows the container, closing its right click menu, and attaches it again to the border it
-- gave back when it was hidden (its hiddenAttached field); if it can no longer attach there, for
-- example because it was moved out of reach, it lets go of that border for good
-- @param auto true when a parent container is showing it [optional]
function Adjustable.Container:show(auto)
    Geyser.Container.show(self, auto)
    closeAllLevels(self.rCLabel)
    if self.hiddenAttached and not (self.hidden or self.auto_hidden) then
        if self:attachToBorder(self.hiddenAttached) then
            -- resizeBorder() only lays the connected containers out again when the window itself changes size
            self:adjustConnectedContainers()
        else
            -- a refused attach changes nothing, so the border is let go of here as adjustBorder() would
            self:detach()
        end
    end
end

--- saves your container settings
-- like position/size and some other variables in your Mudlet Profile Dir/ AdjustableContainer 
-- to be reliable it is important that the Adjustable.Container has an unique 'name'
-- @param slot defines a save slot for example a number (1,2,3..) or a string "backup" [optional]
-- @param dir defines save directory [optional]; any missing directories in it are created
-- @return true, or nil and an error message if the settings could not be written
-- @see Adjustable.Container:load
function Adjustable.Container:save(slot, dir)
    assert(slot == nil or type(slot) == "string" or type(slot) == "number", "Adjustable.Container.save: bad argument #1 type (slot as string or number expected, got "..type(slot).."!)")
    assert(dir == nil or type(dir) == "string" , "Adjustable.Container.save: bad argument #2 type (directory as string expected, got "..type(dir).."!)")
    dir = dir or self.defaultDir
    local saveDir = string.format("%s%s.lua", dir, self.name)
    local mainTable = {}
    mainTable.slot = {}
    local mytable = {}

    -- check if there are already saved settings and if so load them to the mainTable
    if io.exists(saveDir) and not pcall(table.load, saveDir, mainTable) then
        -- a corrupt file holds nothing to keep, so it is written over rather than stopping every later save
        debugc(string.format("Adjustable.Container.save: Save file %s got corrupted. It is replaced by the current settings.", saveDir))
        mainTable = {slot = {}}
    end

    if slot then
        mainTable.slot[slot] = mytable
    else
        mytable = mainTable
    end

    mytable.x = self.x
    mytable.y = self.y
    mytable.height= self.height
    mytable.width= self.width
    mytable.minimized= self.minimized
    mytable.origh= self.origh
    mytable.locked = self.locked
    mytable.attached = self.attached
    mytable.hiddenAttached = self.hiddenAttached
    mytable.minimizedAttached = self.minimizedAttached
    mytable.lockStyle = self.pendingLockStyle or self.lockStyle
    mytable.padding = self.padding
    mytable.attachedMargin = self.attachedMargin
    mytable.hidden = self.hidden
    mytable.auto_hidden = self.auto_hidden
    mytable.connectedToBorder = self.connectedToBorder
    mytable.connectedContainers = self.connectedContainers
    mytable.windowname = self.windowname
    mytable.draggedOut = self.draggedOut
    -- every missing directory on the way, as lfs.mkdir() only makes the last one
    for separator in dir:gmatch("()[/\\]") do
        local parent = dir:sub(1, separator - 1)
        if parent ~= "" and not io.exists(parent) then lfs.mkdir(parent) end
    end
    if not(io.exists(dir)) then lfs.mkdir(dir) end
    local saved, err = table.save(saveDir, mainTable)
    if not saved then
        return nil, string.format("Adjustable.Container.save: couldn't save settings to %s: %s", saveDir, tostring(err))
    end
    return true
end

--- restores/loads the before saved settings 
-- @param slot defines a load slot for example a number (1,2,3..) or a string "backup" [optional]
-- @param dir defines load directory [optional]
-- @see Adjustable.Container:save
function Adjustable.Container:load(slot, dir)
    local mytable = {}
    mytable.slot = {}
    assert(slot == nil or type(slot) == "string" or type(slot) == "number", "Adjustable.Container.load: bad argument #1 type (slot as string or number expected, got "..type(slot).."!)")
    assert(dir == nil or type(dir) == "string" , "Adjustable.Container.load: bad argument #2 type (directory as string expected, got "..type(dir).."!)")
    dir = dir or self.defaultDir
    local loadDir = string.format("%s%s.lua", dir, self.name)
    if not (io.exists(loadDir)) then
        return string.format("Adjustable.Container.load: Couldn't load settings from %s", loadDir)
    end

    local ok = pcall(table.load, loadDir, mytable)
    if not ok then
        self:deleteSaveFile(dir)
        debugc(string.format("Adjustable.Container.load: Save file %s got corrupted. It was deleted so everything else can load properly.", loadDir))
        return false
    end

    -- if slot settings not found load default settings
    if slot then
        mytable = mytable.slot[slot] or mytable
    end

    mytable.windowname = mytable.windowname or "main"
    
    -- send Adjustable Container to a UserWindow/ScrollBox if saved there
    if mytable.windowname ~= self.windowname then
        if mytable.windowname == "main" then
            self:changeContainer(Geyser)
        else
            self:changeContainer(Geyser.parentWindows[mytable.windowname])
        end
    end

    -- a saved position is a position in whichever container the container was in,
    -- and which container that was is not part of what gets saved. Only the drag
    -- out itself is, so settings from before one go back into the parent and
    -- settings from after it stay out of it
    if self.dragOut then
        if mytable.draggedOut then
            self:changeContainer(windowRoot(self))
            self.draggedOut = true
        elseif self.draggedOut and stillInLayout(self.dragOutParent) then
            self:changeContainer(self.dragOutParent)
        end
    end

    self.lockStyle = mytable.lockStyle or self.lockStyle
    self.pendingLockStyle = nil
    if mytable.padding ~= nil and not validPadding(mytable.padding) then
        debugc(string.format("Adjustable.Container.load: ignored the invalid padding %s saved for %s", tostring(mytable.padding), self.name))
    end
    self.padding = validPadding(mytable.padding) or self.padding
    self.attachedMargin = mytable.attachedMargin or self.attachedMargin


    if mytable.x then
        local fullHeight = self.minimized == true and self.origh or self.height
        self:move(mytable.x, mytable.y)
        self:resize(mytable.width, mytable.height)
        -- lockContainer refuses a minimized container, so lock it before minimizing it again
        self.minimized = false
        if mytable.locked == true then self:lockContainer()  else self:unlockContainer() end
        self.minimized = mytable.minimized == true

        if self.minimized == true then self.Inside:hide() self:resize(nil, self.buttonsize + 10) else self.Inside:show() end
        self.origh = mytable.origh
        -- a layout saved by a version that let minimize() run twice holds the
        -- collapsed height as the one to restore to, which would never expand again
        if self.minimized == true and mytable.origh == mytable.height then
            self.origh = fullHeight
        end
    end

    -- detached first, so a hidden container is not shown back onto the border it had before the load
    self:detach()
    if mytable.auto_hidden or mytable.hidden then
        self:hide()
        if not mytable.hidden then
            self.hidden = false
            self.auto_hidden = true
        end
    else
        self:show()
    end

    if mytable.attached or mytable.hiddenAttached then
        self:attachToBorder(mytable.attached or mytable.hiddenAttached)
    end
    if self.minimized then
        self.minimizedAttached = mytable.minimizedAttached
    end

    self:adjustBorder()

    self.connectedContainers = mytable.connectedContainers or self.connectedContainers
    local connectedToBorder = mytable.connectedToBorder or self.connectedToBorder
    if connectedToBorder then
        -- a layout saved before border names were lower cased can hold "Left"
        self.connectedToBorder = {}
        for k, v in pairs(connectedToBorder) do
            self.connectedToBorder[type(k) == "string" and k:lower() or k] = v
        end
        for k in pairs(self.connectedToBorder) do
            self:connectToBorder(k)
        end
    end
    self:adjustConnectedContainers()
    return true
end

--- overridden reposition function to raise an "AdjustableContainerReposition" event
--- Event: "AdjustableContainerReposition" passed values (name, width, height, x, y, isMouseAction)
--- (width, height, x and y are the whole pixels the container's widget was placed at)
--- (the isMouseAction property is true if the reposition is an effect of user dragging/resizing the window,
--- and false if the reposition event comes as effect of external action, such as resizing of main window)
function Adjustable.Container:reposition(skipChildren)
    Geyser.Container.reposition(self, skipChildren)
    -- set_constraints() places the container through here, so a script laying it out again moves its border too;
    -- this runs on every resize event, so re-reserving an unchanged request would fight a script's own border forever
    if self.attached and settlingBorders == 0 then
        if not self:measureBorder() or self.borderSize ~= self.reservedBorder or self.minimized or self.hidden
            or not table.contains(self:validAttachPositions(), self.attached:lower()) then
            self:adjustBorder()
        end
    end
    local x, y, width, height = self:pixel_geometry()
    raiseEvent(
      "AdjustableContainerReposition",
      self.name,
      width,
      height,
      x,
      y,
      adjustInfo.name == self.adjLabel.name and (adjustInfo.move or adjustInfo.right or adjustInfo.left or adjustInfo.top or adjustInfo.bottom)
    )
end

-- internal function: a container recreated under the same name builds its labels
-- with the same widget names, so deleting the stale object must not take the live
-- container's widgets with it
-- @param label the label to delete if it is still the registered one
local function deleteIfStillRegistered(label)
    -- ask the container the label was added to: menu labels of a container that
    -- lives in a user window are registered there, not in Geyser.windowList
    local windowList = label and label.delete and label.container and label.container.windowList
    if windowList and windowList[label.name] == label then
        label:delete()
    end
end

-- internal function to delete the "More..." labels doNestShow adds to a menu that
-- does not fit on screen. They are kept in Geyser.Label.scrollV/scrollH, keyed by
-- the menu they scroll, rather than in the menu's own MenuLabels.
-- @param label the menu label whose scroll labels are to be deleted
local function deleteScrollLabels(label)
    for _, cache in pairs({vertical = Geyser.Label.scrollV, horizontal = Geyser.Label.scrollH}) do
        local scrollLabels = cache[label]
        if scrollLabels then
            cache[label] = nil
            for _, scrollLabel in ipairs(scrollLabels) do
                deleteIfStillRegistered(scrollLabel)
            end
        end
    end
end

-- internal function to delete the labels of a right click menu and of all its submenus.
-- Menu labels are created as top level Geyser objects rather than as children of
-- the menu they belong to. Geyser.Label:type_delete deletes them when the
-- container's cascade reaches the menu, so this normally finds none left.
-- @param menu the menu label whose MenuLabels are to be deleted
local function deleteMenuLabels(menu)
    if not menu or not menu.MenuLabels then
        return
    end
    local menuLabels = menu.MenuLabels
    menu.MenuLabels = {}
    deleteScrollLabels(menu)
    for _, label in pairs(menuLabels) do
        deleteMenuLabels(label)
        deleteIfStillRegistered(label)
    end
end

-- internal function called by Geyser.Container:delete() to clean up what the
-- delete cascade does not: the event handlers that keep firing on a deleted
-- container and the container's entries in Adjustable.Container's own
-- bookkeeping, along with any right click menu label the cascade left
function Adjustable.Container:type_delete()
    deleteMenuLabels(self.adjLabel and self.adjLabel.rightClickMenu)
    self.deleted = true
    -- detach() also kills the resize handler and drops the container out of
    -- Adjustable.Container.Attached, which otherwise keeps reserving a border;
    -- a hidden one still holds its handler and the border show() would take back
    if self.attached or self.hiddenAttached then
        self:detach()
    end
    self:disconnect()
    self:disableAutoSave()
    -- a container recreated under the same name has taken over the registration,
    -- so only unregister while it is still ours
    if Adjustable.Container.all[self.name] == self then
        Adjustable.Container.all[self.name] = nil
        local index = table.index_of(Adjustable.Container.all_windows, self.name)
        if index then
            table.remove(Adjustable.Container.all_windows, index)
        end
    end
end

--- deletes the file where your saved settings are stored
-- @param dir defines directory where the saved file is in [optional]
-- @see Adjustable.Container:save
function Adjustable.Container:deleteSaveFile(dir)
    assert(dir == nil or type(dir) == "string" , "Adjustable.Container.deleteSaveFile: bad argument #1 type (directory as string expected, got "..type(dir).."!)")
    dir = dir or self.defaultDir
    local deleteDir = string.format("%s%s.lua", dir, self.name)
    if io.exists(deleteDir) then
        os.remove(deleteDir)
    else
        return "Adjustable.Container.deleteSaveFile: Couldn't find file to delete at " .. deleteDir
    end
    return true
end

--- saves all your adjustable containers at once
-- @param slot defines a save slot for example a number (1,2,3..) or a string "backup" [optional]
-- @param dir defines save directory [optional]
-- @see Adjustable.Container:save
function Adjustable.Container:saveAll(slot, dir)
    for  k,v in pairs(Adjustable.Container.all) do
        v:save(slot, dir)
    end
end

--- loads all your adjustable containers at once
-- @param slot defines a load slot for example a number (1,2,3..) or a string "backup" [optional]
-- @param dir defines load directory [optional]
-- @see Adjustable.Container:load
function Adjustable.Container:loadAll(slot, dir)
    for  k,v in pairs(Adjustable.Container.all) do
        v:load(slot, dir)
    end
end

--- shows all your adjustable containers
-- @see Adjustable.Container:doAll
function Adjustable.Container:showAll()
    for  k,v in pairs(Adjustable.Container.all) do
        v:show()
    end
end

--- executes the function myfunc which affects all your containers
-- @param myfunc function which will be executed at all your containers
function Adjustable.Container:doAll(myfunc)
    for  k,v in pairs(Adjustable.Container.all) do
        myfunc(v)
    end
end

--- changes the values of your container to absolute values
-- (standard settings are set values to percentages)
-- @param size_as_absolute bool true to have the size as absolute values
-- @param position_as_absolute bool true to have the position as absolute values
function Adjustable.Container:setAbsolute(size_as_absolute, position_as_absolute)
    if position_as_absolute then
        -- get_x/get_y are on screen, while x and y are taken from the parent's origin
        local originX, originY = parentFrame(self)
        self.x, self.y = pixelPosition(self.get_x() - originX), pixelPosition(self.get_y() - originY)
    end
    if size_as_absolute then
        self.width, self.height = self.get_width(), self.get_height()
    end
    self:set_constraints(self)
end

--- lets the container be resized with the mouse or not; one that is not can still be moved by any part of it,
-- unless it is connected to other containers, which are never moved by the mouse, as then dragging it does nothing.
-- It still follows a connected container that is resized, as they share the border.
-- This is not part of the saved layout, so save() and load() leave it as it is
-- @param resizable bool false to stop the container being resized by dragging its edges, true to allow it again
-- @return true, or nil and an error message if resizable is not a boolean
-- @see Adjustable.Container:new for the noResize option, which sets this at creation
function Adjustable.Container:setResizable(resizable)
    if type(resizable) ~= "boolean" then
        return nil, "setResizable: bad argument #1 type (resizable as boolean expected, got "..type(resizable)..")"
    end
    self.noResize = not resizable
    return true
end

--- changes the values of your container to be percentage values
-- only needed if values where set to absolute before
-- @param size_as_percent bool true to have the size as percentage values
-- @param position_as_percent bool true to have the position as percentage values
function Adjustable.Container:setPercent (size_as_percent, position_as_percent)
    local x, y, w, h = self:get_x(), self:get_y(), self:get_width(), self:get_height()
    local winw, winh = getMainWindowSize()
    if (self.container) and (self.container ~= Geyser) then
        x,y = x-self.container.get_x(),y-self.container.get_y()
        winw, winh = self.container.get_width(), self.container.get_height()
    end
    -- an axis the container has no size on (such as the root container of a
    -- deleted user window) has nothing to be a share of, so it is left as it is
    local function share(value, total)
        if total ~= 0 then
            return make_percent(value/total)
        end
    end
    x, y, w, h = share(x, winw), share(y, winh), share(w, winw), share(h, winh)
    if size_as_percent and (w or h) then self:resize(w,h) end
    if position_as_percent and (x or y) then self:move(x,y) end
end
-- Save a reference to our parent constructor
Adjustable.Container.parent = Geyser.Container
-- Create table to put every Adjustable.Container in it
Adjustable.Container.all = Adjustable.Container.all or {}
Adjustable.Container.all_windows = Adjustable.Container.all_windows or {}
Adjustable.Container.Attached = Adjustable.Container.Attached or {}

-- Internal function to create all the standard lockstyles
function Adjustable.Container:globalLockStyles()
    self.lockStyles = self.lockStyles or {}
    self:newLockStyle("standard", function (s)
        s.Inside:resize("100%",-1)
        s.Inside:move(0, s.padding)
        s.adjLabel:setStyleSheet(string.gsub(s.adjLabelstyle, "(border.-)%d(.-;)","%10%2"))
        s.adjLabel:echo("")
    end)

    self:newLockStyle("border",  function (s)
        s.Inside:resize("-"..s.padding,"-"..s.padding)
        s.Inside:move(s.padding, s.padding)
        s.adjLabel:setStyleSheet(s.adjLabelstyle)
        s.adjLabel:echo("")
    end)

    self:newLockStyle("full", function (s)
        s.Inside:resize("100%","100%")
        s.Inside:move(0,0)
        s.adjLabel:setStyleSheet(string.gsub(s.adjLabelstyle, "(border.-)%d(.-;)","%10%2"))
        s.adjLabel:echo("")
    end)

    self:newLockStyle("light", function (s)
        s:setTitle()
        s.Inside:resize("-"..s.padding,"-"..s.padding)
        s.Inside:move(s.padding, s.padding*2)
        s.adjLabel:setStyleSheet(s.adjLabelstyle)
    end)
end

--- creates a new Lockstyle
-- @param name Name of the menu item/lockstyle
-- @param func function of the new lockstyle
-- @return true, also when the name already exists (its style is kept), or nil and an error message
-- when func is neither a function nor a callable table
function Adjustable.Container:newLockStyle(name, func)
    if self.lockStyles[name] then
        return true
    end
    if not callable(func) then
        return nil, string.format("newLockStyle: lock style \"%s\" needs a function, got %s", tostring(name), type(func))
    end
    self.lockStyles[#self.lockStyles + 1] = {name, func}
    self.lockStyles[name] = self.lockStyles[#self.lockStyles]
    if self.lockStylesLabel then
        createMenus(self, "lockStylesLabel", name, "Adjustable.Container.lockContainer")
    end
    if name == self.pendingLockStyle then
        self.pendingLockStyle = nil
        self.lockStyle = name
        if self.locked then
            self:lockContainer(name)
        end
    end
    return true
end

--- creates a new custom menu item
-- @param name Name of the new menu item
-- @param func function of the new custom menu item
function Adjustable.Container:newCustomItem(name, func)
    self.customItems = self.customItems or {}
    if self.customItems[name] then
        return
    end
    self.customItems[#self.customItems + 1] = {name, func}
    self.customItems[name] = self.customItems[#self.customItems]
    createMenus(self, "customItemsLabel", name, "Adjustable.Container.customMenu")
end
--- enablesAutoSave normally only used internally
-- only useful if autoSave was set to false before
function Adjustable.Container:enableAutoSave()
    self.autoSave = true
    self.autoSaveHandler = self.autoSaveHandler or registerAnonymousEventHandler("sysExitEvent", function() self:save() end)
end

--- disableAutoSave function to turn autoSave off, whether or not it was enabled
function Adjustable.Container:disableAutoSave()
    self.autoSave = false
    if self.autoSaveHandler then
        killAnonymousEventHandler(self.autoSaveHandler)
        self.autoSaveHandler = nil
    end
end

-- stands in for translations that cannot be found, showing each text's key, so they are looked for once rather than on every new()
local untranslated = setmetatable({}, {__index = function(_, key) return {message = key} end})

--- constructor for the Adjustable Container
---@param cons besides standard Geyser.Container parameters there are also:
---@param container
--@param[opt="getMudletHomeDir().."/AdjustableContainer/"" ] cons.defaultDir default dir where settings are loaded/saved to/from
--@param[opt="102" ] cons.ParentMenuWidth  menu width of the main right click menu
--@param[opt="82"] cons.ChildMenuWidth  menu width of the children in the right click menu (for attached, lockstyles and custom items)
--@param[opt="22"] cons.MenuHeight  height of a single menu item
--@param[opt="8"] cons.MenuFontSize  font size of the menu items
--@param[opt="15"] cons.buttonsize  size of the minimize and close buttons
--@param[opt="8"] cons.buttonFontSize  font size of the minimize and close buttons
--@param[opt="10"] cons.padding  how far is the inside element placed from the corner (depends also on the lockstyle setting); one setPadding() would refuse is replaced by 10
--@param[opt="5"] cons.attachedMargin  margin for the MainWindow border if an adjustable container is attached
--@param cons.adjLabelstyle  style of the main Label where all elements are in
--@param cons.menustyle  menu items style
--@param cons.buttonstyle close and minimize buttons style
--@param[opt=false] cons.minimized  minimized at creation?
--@param[opt=false] cons.locked  locked at creation?
--@param[opt=false] cons.attached  attached to a border at creation? possible borders are ("top", "bottom", "left", "right")
--@param cons.lockLabel.txt  text of the "lock" menu item
--@param cons.minLabel.txt  text of the "min/restore" menu item
--@param cons.saveLabel.txt  text of the "save" menu item
--@param cons.loadLabel.txt  text of the "load" menu item
--@param cons.attLabel.txt  text of the "attached menu" item
--@param cons.lockStylesLabel.txt  text of the "lockstyle menu" item
--@param cons.customItemsLabel.txt  text of the "custom menu" item
--@param[opt="grey"] cons.titleTxtColor  color of the title text
--@param cons.titleText  title text
--@param cons.titleFormat  a format list to use. 'c' - center, 'l' - left, 'r' - right,  'b' - bold, 'i' - italics, 'u' - underline, 's' - strikethrough,  '##' - font size.
--@param[opt="standard"] cons.lockStyle  choose lockstyle at creation. possible integrated lockstyle are: "standard", "border", "light" and "full"
--@param[opt=false] cons.noLimit  there is a minimum size limit if this constraint is set to false.
--@param[opt=false] cons.noResize  stops the container being resized by dragging its edges, so a drag anywhere on it moves it; see setResizable
--@param[opt=true] cons.raiseOnClick  raise your container if you click on it with your left mouse button
--@param[opt=true] cons.autoSave  saves your container settings on exit (sysExitEvent). If set to false it won't autoSave
--@param[opt=true] cons.autoLoad  loads the container settings (if there are some to load) at creation of the container. If set to false it won't load the settings at creation
--@param[opt=false] cons.dragOut  lets a container nested in another container be dragged out of it, into the window it is in. A nested container is otherwise held inside its parent. There is no dragging back in, use changeContainer for that

function Adjustable.Container:new(cons,container)
    Adjustable.Container.Locale = Adjustable.Container.Locale or loadTranslations("AdjustableContainer") or untranslated
    cons = cons or {}
    cons.type = cons.type or "adjustablecontainer"
    -- its labels are made only once it is in its container, too late to stop there
    if cons.name then
        for _, suffix in ipairs({"adjLabel", "exitLabel", "minimizeLabel"}) do
            local taken = mudlet.nameTakenByOtherKind(cons.name .. suffix, "label", cons.windowname or (container or Geyser).windowname)
            if taken then
                printError(string.format("Adjustable.Container '%s' was not created: %s", cons.name, taken), false, false)
                return nil, taken
            end
        end
    end
    local me = self.parent:new(cons, container)
    setmetatable(me, self)
    self.__index = self
    me.defaultDir = me.defaultDir or getMudletHomeDir().."/AdjustableContainer/"
    me.ParentMenuWidth = me.ParentMenuWidth or "102"
    me.ChildMenuWidth = me.ChildMenuWidth or "82"
    me.MenuHeight = me.MenuHeight or "22"
    me.MenuFontSize = me.MenuFontSize or "8"
    me.buttonsize = me.buttonsize or "15"
    me.buttonFontSize = me.buttonFontSize or "8"
    local givenPadding = me.padding
    me.padding = validPadding(me.padding) or 10
    me.attachedMargin = me.attachedMargin or 5

    me.adjLabelstyle = me.adjLabelstyle or [[
    background-color: rgba(0,0,0,100%);
    border: 2px groove white;]]
    me.menuStyleMode = "light"
    me.buttonstyle= me.buttonstyle or [[
    QLabel{ border-color: rgba(255,255,255,100%); background-color: rgba(0,0,0,100%); }
    QLabel::hover{ background-color: rgba(160,160,160,50%); }
    ]]

    me:createContainers()
    me.att = me.att or {}
    me:createLabels()
    me:createRightClickMenu()

    me:globalLockStyles()
    me.minimized =  me.minimized or false
    me.locked =  me.locked or false

    me.adjLabelstyle = me.adjLabelstyle..[[ qproperty-alignment: 'AlignLeft | AlignTop';]]
    me.lockLabel.txt = me.lockLabel.txt or [[<font size="5" face="Noto Emoji">🔒</font>]] .. self.Locale.lock.message
    me.minLabel.txt = me.minLabel.txt or [[<font size="5" face="Noto Emoji">🗕</font>]] ..self.Locale.min_restore.message
    me.saveLabel.txt = me.saveLabel.txt or [[<font size="5" face="Noto Emoji">💾</font>]].. self.Locale.save.message
    me.loadLabel.txt = me.loadLabel.txt or [[<font size="5" face="Noto Emoji">📁</font>]].. self.Locale.load.message
    me.attLabel.txt  = me.attLabel.txt or [[<font size="5" face="Noto Emoji">⚓</font>]]..self.Locale.attach.message
    me.lockStylesLabel.txt = me.lockStylesLabel.txt or [[<font size="5" face="Noto Emoji">🖌</font>]]..self.Locale.lockstyle.message
    me.customItemsLabel.txt = me.customItemsLabel.txt or [[<font size="5" face="Noto Emoji">🖇</font>]]..self.Locale.custom.message

    me.adjLabel:setStyleSheet(me.adjLabelstyle)
    me.exitLabel:setStyleSheet(me.buttonstyle)
    me.minimizeLabel:setStyleSheet(me.buttonstyle)
    me:echoRightClickMenu()
    
    me.adjLabel:setClickCallback("Adjustable.Container.onClick",me, me.adjLabel)
    me.adjLabel:setReleaseCallback("Adjustable.Container.onRelease",me, me.adjLabel)
    me.adjLabel:setMoveCallback("Adjustable.Container.onMove",me, me.adjLabel)
    -- A drag handle: its callbacks start and end a move, which a screen reader's press cannot make
    me.adjLabel:setAccessibleRole("text")
    me.minLabel:setClickCallback("Adjustable.Container.onClickMin", me)
    me.saveLabel:setClickCallback("Adjustable.Container.onClickSave", me)
    me.lockLabel:setClickCallback("Adjustable.Container.onClickL", me)
    me.loadLabel:setClickCallback("Adjustable.Container.onClickLoad", me)
    me.origh = me.height
    me.exitLabel:setClickCallback("Adjustable.Container.hideObj", me)
    me.minimizeLabel:setClickCallback("Adjustable.Container.onClickMin", me)
    me.attLabel:setOnEnter("Adjustable.Container.onEnterAtt", me)
    me.goInside = true
    me.titleTxtColor = me.titleTxtColor or "grey"
    me.titleText = me.titleText or me.name.." - Adjustable Container"
    me:setTitle()
    me.lockStyle = me.lockStyle or "standard"
    me.noLimit = me.noLimit or false
    me.noResize = me.noResize or false
    me.dragOut = me.dragOut or false
    if not(me.raiseOnClick == false) then
        me.raiseOnClick = true
    end

    if not Adjustable.Container.all[me.name] then
        Adjustable.Container.all_windows[#Adjustable.Container.all_windows + 1] = me.name
    else
        --prevent showing the container on recreation if hidden is true
        if Adjustable.Container.all[me.name].hidden then
            me:hide()
        end
        if Adjustable.Container.all[me.name].auto_hidden then
            me:hide(true)
        end
        -- detach if setting at creation changed
        Adjustable.Container.all[me.name]:detach()
    end

    -- minimize() skips a container already flagged as minimized and
    -- lockContainer() refuses one, so lock first and minimize after
    local startMinimized = me.minimized
    me.minimized = false
    if me.locked then
        me:lockContainer()
    end

    if startMinimized then
        me:minimize()
    end

    if me.attached then
        local attached = me.attached
        me.attached = nil
        me:attachToBorder(attached)
    end

    -- hide/show on creation
    if cons.hidden == true then
        me:hide()
    elseif cons.hidden == false then
        me:show()
    end

    -- Loads on creation (by Name) if autoLoad is not false
    if not(me.autoLoad == false) then
        me.autoLoad = true
        me:load()
    end

    -- after load(), which may have replaced the fallback 10 with a saved padding
    if givenPadding ~= nil and not validPadding(givenPadding) then
        debugc(string.format("Adjustable.Container:new: ignored the invalid padding %s given for %s, using %s", tostring(givenPadding), me.name, tostring(me.padding)))
    end

    -- Saves on Exit if autoSave is not false
    if not(me.autoSave == false) then
        me.autoSave = true
        me:enableAutoSave()
    end

    Adjustable.Container.all[me.name] = me
    me:adjustBorder()
    return me
end

-- Adjustable Container already uses add2 as it is essential for its functioning (especially for the autoLoad function)
-- added this wrapper for consistency
Adjustable.Container.new2 = Adjustable.Container.new

--- Overridden constructor to use the old add 
-- if someone really wants to use the old add for Adjustable Container
-- use this function (not recommended)
-- or just create elements inside the Adjustable Container with the cons useAdd2 = false
function Adjustable.Container:oldnew(cons, container)
    cons = cons or {}
    cons.useAdd2 = false
    local me = self:new(cons, container)
    return me
end

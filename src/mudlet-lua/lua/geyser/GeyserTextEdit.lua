--- @module Geyser.TextEdit

Geyser.TextEdit = Geyser.Window:new({
  name = "TextEditClass"
})

Geyser.TextEdit.parent = Geyser.Window

--- @return string the current text
function Geyser.TextEdit:getText()
  return getTextEditText(self.name)
end

--- @param text the text to set
function Geyser.TextEdit:setText(text)
  setTextEditText(self.name, text)
end

function Geyser.TextEdit:clear()
  clearTextEdit(self.name)
end

--- @param bool true to make read-only, false to make editable
function Geyser.TextEdit:setReadOnly(bool)
  setTextEditReadOnly(self.name, bool)
end

--- @param text the placeholder text
function Geyser.TextEdit:setPlaceholder(text)
  setTextEditPlaceholder(self.name, text)
end

--- @param css the style sheet string
function Geyser.TextEdit:setStyleSheet(css)
  css = css or self.stylesheet
  setTextEditStyleSheet(self.name, css)
  self.stylesheet = css
end

--- @param font the font family name. A family the font database does not list is
-- passed on for Qt to substitute for
-- @return true, or nil+error if there is no text edit by that name
function Geyser.TextEdit:setFont(font)
  return setTextEditFont(self.name, font)
end

--- @param size the font size in points
function Geyser.TextEdit:setFontSize(size)
  setTextEditFontSize(self.name, size)
end

--- @param bool true to have Tab move focus, false to insert tab characters
function Geyser.TextEdit:setTabMovesFocus(bool)
  setTextEditTabMovesFocus(self.name, bool)
end

function Geyser.TextEdit:new (cons, container)
  cons = cons or {}
  cons.type = cons.type or "textEdit"
  -- the console functions read "" as the main console, so it is no name for a widget
  if cons.name == "" then
    cons.name = nil
  end

  local taken = mudlet.nameTakenByOtherKind(cons.name, "textedit", cons.windowname or (container or Geyser).windowname)
  if taken then
    printError(string.format("Geyser.TextEdit '%s' was not created: %s", cons.name, taken), false, false)
    return nil, taken
  end
  local me = self.parent:new(cons, container)
  me.windowname = me.windowname or me.container.windowname or "main"

  setmetatable(me, self)
  self.__index = self

  local ok, err = createTextEdit(me.windowname, me.name, me:pixel_geometry())
  if not mudlet.elementCreated(me.windowname, me.name, ok, err, "textedit") then
    printError(string.format("Geyser.TextEdit '%s' was not created: %s", me.name, err or "unknown error"), false, false)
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

function Geyser.TextEdit:type_delete()
  deleteTextEdit(self.name)
end

function Geyser.TextEdit:new2(cons, container)
  cons = cons or {}
  cons.useAdd2 = true
  return self:new(cons, container)
end

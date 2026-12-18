----------------------------------------------------------------------------------
--- Mudlet GUI Utils
----------------------------------------------------------------------------------


--- The <i>gaugesTable table</i>. First we need to make this table which will be
--- used later to store important data in.
---
--- @class function
--- @name gaugesTable
gaugesTable = {}

--- The <i>color_table table</i> holds definition of color names. These are intended to be
-- used in conjunction with fg() and bg() colorizer functions.
-- Mudlet's original table - going back a few years - differs from the
-- "standard" which can be found at https://www.w3.org/TR/SVG11/types.html#ColorKeywords
-- Mudlet has additional colours not in the standard:
-- "light_goldenrod", "light_slate_blue", "navy_blue" and "violet_red"
-- Mudlet is missing some colours:
-- "aqua", "fuchsia", "dark_blue", "dark_cyan", "dark_gray"/"dark_grey",
-- "dark_magenta", "dark_red", "indigo", "light_green", "olive", "silver",
-- "teal", "violet_red"
-- Also Mudlet redefines:
-- "gray"/"grey", "green", "maroon" and "purple"
-- All of the above also implies the Camel Case equivalents; in summary:
--  Colour               Mudlet            Web Standard
--  aqua                                     0, 255, 255
--  fuchsia                                255,   0, 255
--  dark_blue                                0,   0, 139
--  dark_gray/dark_grey                    169, 169, 169
--  dark_magenta                           139,   0, 139
--  dark_red                               139,   0,   0
--  gray/grey            190, 190, 190     128, 128, 128
--  green                  0, 255,   0       0, 128,   0
--  indigo                                  75,   0, 130
--  light_goldrod        238, 221, 130
--  light_slate_blue     132, 112, 255
--  light_green                            144, 238, 144
--  maroon               176,  48,  96     128,   0,   0
--  navy_blue              0,   0, 128
--  olive                                  128, 128,   0
--  purple               160,  32, 240     128,   0, 128
--  silver                                 192, 192, 192
--  teal                                     0, 128, 128
--  violet_red                             208,  32, 240
-- @see showColors
-- @see bg
-- @see fg
-- @class function
-- @name color_table
color_table = color_table or {}
color_table["alice_blue"]             = { 240, 248, 255 }
color_table["AliceBlue"]              = { 240, 248, 255 }
color_table["antique_white"]          = { 250, 235, 215 }
color_table["AntiqueWhite"]           = { 250, 235, 215 }
color_table["aquamarine"]             = { 127, 255, 212 }
color_table["azure"]                  = { 240, 255, 255 }
color_table["beige"]                  = { 245, 245, 220 }
color_table["bisque"]                 = { 255, 228, 196 }
color_table["black"]                  = { 0, 0, 0 }
color_table["blanched_almond"]        = { 255, 235, 205 }
color_table["BlanchedAlmond"]         = { 255, 235, 205 }
color_table["blue"]                   = { 0, 0, 255 }
color_table["blue_violet"]            = { 138, 43, 226 }
color_table["BlueViolet"]             = { 138, 43, 226 }
color_table["brown"]                  = { 165, 42, 42 }
color_table["burlywood"]              = { 222, 184, 135 }
color_table["cadet_blue"]             = { 95, 158, 160 }
color_table["CadetBlue"]              = { 95, 158, 160 }
color_table["chartreuse"]             = { 127, 255, 0 }
color_table["chocolate"]              = { 210, 105, 30 }
color_table["coral"]                  = { 255, 127, 80 }
color_table["cornflower_blue"]        = { 100, 149, 237 }
color_table["CornflowerBlue"]         = { 100, 149, 237 }
color_table["cornsilk"]               = { 255, 248, 220 }
color_table["cyan"]                   = { 0, 255, 255 }
color_table["dark_goldenrod"]         = { 184, 134, 11 }
color_table["DarkGoldenrod"]          = { 184, 134, 11 }
color_table["dark_green"]             = { 0, 100, 0 }
color_table["DarkGreen"]              = { 0, 100, 0 }
color_table["dark_khaki"]             = { 189, 183, 107 }
color_table["DarkKhaki"]              = { 189, 183, 107 }
color_table["dark_olive_green"]       = { 85, 107, 47 }
color_table["DarkOliveGreen"]         = { 85, 107, 47 }
color_table["dark_orange"]            = { 255, 140, 0 }
color_table["DarkOrange"]             = { 255, 140, 0 }
color_table["dark_orchid"]            = { 153, 50, 204 }
color_table["DarkOrchid"]             = { 153, 50, 204 }
color_table["dark_salmon"]            = { 233, 150, 122 }
color_table["DarkSalmon"]             = { 233, 150, 122 }
color_table["dark_slate_blue"]        = { 72, 61, 139 }
color_table["dark_sea_green"]         = { 143, 188, 143 }
color_table["DarkSeaGreen"]           = { 143, 188, 143 }
color_table["DarkSlateBlue"]          = { 72, 61, 139 }
color_table["dark_slate_gray"]        = { 47, 79, 79 }
color_table["DarkSlateGray"]          = { 47, 79, 79 }
color_table["dark_slate_grey"]        = { 47, 79, 79 }
color_table["DarkSlateGrey"]          = { 47, 79, 79 }
color_table["dark_turquoise"]         = { 0, 206, 209 }
color_table["DarkTurquoise"]          = { 0, 206, 209 }
color_table["dark_violet"]            = { 148, 0, 211 }
color_table["DarkViolet"]             = { 148, 0, 211 }
color_table["deep_pink"]              = { 255, 20, 147 }
color_table["DeepPink"]               = { 255, 20, 147 }
color_table["deep_sky_blue"]          = { 0, 191, 255 }
color_table["DeepSkyBlue"]            = { 0, 191, 255 }
color_table["dodger_blue"]            = { 30, 144, 255 }
color_table["DodgerBlue"]             = { 30, 144, 255 }
color_table["dim_gray"]               = { 105, 105, 105 }
color_table["DimGray"]                = { 105, 105, 105 }
color_table["dim_grey"]               = { 105, 105, 105 }
color_table["DimGrey"]                = { 105, 105, 105 }
color_table["firebrick"]              = { 178, 34, 34 }
color_table["floral_white"]           = { 255, 250, 240 }
color_table["FloralWhite"]            = { 255, 250, 240 }
color_table["forest_green"]           = { 34, 139, 34 }
color_table["ForestGreen"]            = { 34, 139, 34 }
color_table["gainsboro"]              = { 220, 220, 220 }
color_table["ghost_white"]            = { 248, 248, 255 }
color_table["GhostWhite"]             = { 248, 248, 255 }
color_table["gold"]                   = { 255, 215, 0 }
color_table["goldenrod"]              = { 218, 165, 32 }
color_table["gray"]                   = { 190, 190, 190 }
color_table["grey"]                   = { 190, 190, 190 }
color_table["green"]                  = { 0, 255, 0 }
color_table["green_yellow"]           = { 173, 255, 47 }
color_table["GreenYellow"]            = { 173, 255, 47 }
color_table["honeydew"]               = { 240, 255, 240 }
color_table["hot_pink"]               = { 255, 105, 180 }
color_table["HotPink"]                = { 255, 105, 180 }
color_table["indian_red"]             = { 205, 92, 92 }
color_table["IndianRed"]              = { 205, 92, 92 }
color_table["khaki"]                  = { 240, 230, 140 }
color_table["ivory"]                  = { 255, 255, 240 }
color_table["lavender"]               = { 230, 230, 250 }
color_table["lavender_blush"]         = { 255, 240, 245 }
color_table["LavenderBlush"]          = { 255, 240, 245 }
color_table["lawn_green"]             = { 124, 252, 0 }
color_table["LawnGreen"]              = { 124, 252, 0 }
color_table["lemon_chiffon"]          = { 255, 250, 205 }
color_table["LemonChiffon"]           = { 255, 250, 205 }
color_table["light_blue"]             = { 173, 216, 230 }
color_table["LightBlue"]              = { 173, 216, 230 }
color_table["light_coral"]            = { 240, 128, 128 }
color_table["LightCoral"]             = { 240, 128, 128 }
color_table["light_cyan"]             = { 224, 255, 255 }
color_table["LightCyan"]              = { 224, 255, 255 }
color_table["light_goldenrod"]        = { 238, 221, 130 }
color_table["LightGoldenrod"]         = { 238, 221, 130 }
color_table["light_goldenrod_yellow"] = { 250, 250, 210 }
color_table["LightGoldenrodYellow"]   = { 250, 250, 210 }
color_table["light_gray"]             = { 211, 211, 211 }
color_table["LightGray"]              = { 211, 211, 211 }
color_table["light_grey"]             = { 211, 211, 211 }
color_table["LightGrey"]              = { 211, 211, 211 }
color_table["light_pink"]             = { 255, 182, 193 }
color_table["LightPink"]              = { 255, 182, 193 }
color_table["light_salmon"]           = { 255, 160, 122 }
color_table["LightSalmon"]            = { 255, 160, 122 }
color_table["light_sea_green"]        = { 32, 178, 170 }
color_table["LightSeaGreen"]          = { 32, 178, 170 }
color_table["light_sky_blue"]         = { 135, 206, 250 }
color_table["LightSkyBlue"]           = { 135, 206, 250 }
color_table["light_slate_blue"]       = { 132, 112, 255 }
color_table["LightSlateBlue"]         = { 132, 112, 255 }
color_table["light_slate_gray"]       = { 119, 136, 153 }
color_table["LightSlateGray"]         = { 119, 136, 153 }
color_table["light_slate_grey"]       = { 119, 136, 153 }
color_table["LightSlateGrey"]         = { 119, 136, 153 }
color_table["light_steel_blue"]       = { 176, 196, 222 }
color_table["LightSteelBlue"]         = { 176, 196, 222 }
color_table["light_yellow"]           = { 255, 255, 224 }
color_table["LightYellow"]            = { 255, 255, 224 }
color_table["lime_green"]             = { 50, 205, 50 }
color_table["LimeGreen"]              = { 50, 205, 50 }
color_table["linen"]                  = { 250, 240, 230 }
color_table["magenta"]                = { 255, 0, 255 }
color_table["maroon"]                 = { 176, 48, 96 }
color_table["medium_aquamarine"]      = { 102, 205, 170 }
color_table["MediumAquamarine"]       = { 102, 205, 170 }
color_table["medium_blue"]            = { 0, 0, 205 }
color_table["MediumBlue"]             = { 0, 0, 205 }
color_table["medium_orchid"]          = { 186, 85, 211 }
color_table["MediumOrchid"]           = { 186, 85, 211 }
color_table["medium_purple"]          = { 147, 112, 219 }
color_table["MediumPurple"]           = { 147, 112, 219 }
color_table["medium_sea_green"]       = { 60, 179, 113 }
color_table["MediumSeaGreen"]         = { 60, 179, 113 }
color_table["medium_slate_blue"]      = { 123, 104, 238 }
color_table["MediumSlateBlue"]        = { 123, 104, 238 }
color_table["medium_spring_green"]    = { 0, 250, 154 }
color_table["MediumSpringGreen"]      = { 0, 250, 154 }
color_table["medium_turquoise"]       = { 72, 209, 204 }
color_table["MediumTurquoise"]        = { 72, 209, 204 }
color_table["medium_violet_red"]      = { 199, 21, 133 }
color_table["MediumVioletRed"]        = { 199, 21, 133 }
color_table["midnight_blue"]          = { 25, 25, 112 }
color_table["MidnightBlue"]           = { 25, 25, 112 }
color_table["mint_cream"]             = { 245, 255, 250 }
color_table["MintCream"]              = { 245, 255, 250 }
color_table["misty_rose"]             = { 255, 228, 225 }
color_table["MistyRose"]              = { 255, 228, 225 }
color_table["moccasin"]               = { 255, 228, 181 }
color_table["navajo_white"]           = { 255, 222, 173 }
color_table["NavajoWhite"]            = { 255, 222, 173 }
color_table["navy"]                   = { 0, 0, 128 }
color_table["navy_blue"]              = { 0, 0, 128 }
color_table["NavyBlue"]               = { 0, 0, 128 }
color_table["old_lace"]               = { 253, 245, 230 }
color_table["OldLace"]                = { 253, 245, 230 }
color_table["olive_drab"]             = { 107, 142, 35 }
color_table["OliveDrab"]              = { 107, 142, 35 }
color_table["orange"]                 = { 255, 165, 0 }
color_table["orange_red"]             = { 255, 69, 0 }
color_table["OrangeRed"]              = { 255, 69, 0 }
color_table["orchid"]                 = { 218, 112, 214 }
color_table["pale_goldenrod"]         = { 238, 232, 170 }
color_table["PaleGoldenrod"]          = { 238, 232, 170 }
color_table["pale_green"]             = { 152, 251, 152 }
color_table["PaleGreen"]              = { 152, 251, 152 }
color_table["pale_turquoise"]         = { 175, 238, 238 }
color_table["PaleTurquoise"]          = { 175, 238, 238 }
color_table["pale_violet_red"]        = { 219, 112, 147 }
color_table["PaleVioletRed"]          = { 219, 112, 147 }
color_table["papaya_whip"]            = { 255, 239, 213 }
color_table["PapayaWhip"]             = { 255, 239, 213 }
color_table["peach_puff"]             = { 255, 218, 185 }
color_table["PeachPuff"]              = { 255, 218, 185 }
color_table["peru"]                   = { 205, 133, 63 }
color_table["pink"]                   = { 255, 192, 203 }
color_table["plum"]                   = { 221, 160, 221 }
color_table["powder_blue"]            = { 176, 224, 230 }
color_table["PowderBlue"]             = { 176, 224, 230 }
color_table["purple"]                 = { 160, 32, 240 }
color_table["royal_blue"]             = { 65, 105, 225 }
color_table["RoyalBlue"]              = { 65, 105, 225 }
color_table["red"]                    = { 255, 0, 0 }
color_table["rosy_brown"]             = { 188, 143, 143 }
color_table["RosyBrown"]              = { 188, 143, 143 }
color_table["saddle_brown"]           = { 139, 69, 19 }
color_table["SaddleBrown"]            = { 139, 69, 19 }
color_table["salmon"]                 = { 250, 128, 114 }
color_table["sandy_brown"]            = { 244, 164, 96 }
color_table["SandyBrown"]             = { 244, 164, 96 }
color_table["sea_green"]              = { 46, 139, 87 }
color_table["SeaGreen"]               = { 46, 139, 87 }
color_table["seashell"]               = { 255, 245, 238 }
color_table["sienna"]                 = { 160, 82, 45 }
color_table["sky_blue"]               = { 135, 206, 235 }
color_table["SkyBlue"]                = { 135, 206, 235 }
color_table["slate_blue"]             = { 106, 90, 205 }
color_table["SlateBlue"]              = { 106, 90, 205 }
color_table["slate_gray"]             = { 112, 128, 144 }
color_table["SlateGray"]              = { 112, 128, 144 }
color_table["slate_grey"]             = { 112, 128, 144 }
color_table["SlateGrey"]              = { 112, 128, 144 }
color_table["snow"]                   = { 255, 250, 250 }
color_table["steel_blue"]             = { 70, 130, 180 }
color_table["SteelBlue"]              = { 70, 130, 180 }
color_table["spring_green"]           = { 0, 255, 127 }
color_table["SpringGreen"]            = { 0, 255, 127 }
color_table["tan"]                    = { 210, 180, 140 }
color_table["thistle"]                = { 216, 191, 216 }
color_table["tomato"]                 = { 255, 99, 71 }
color_table["transparent"]            = { 255, 255, 255, 0}
color_table["turquoise"]              = { 64, 224, 208 }
color_table["violet_red"]             = { 208, 32, 144 }
color_table["VioletRed"]              = { 208, 32, 144 }
color_table["violet"]                 = { 238, 130, 238 }
color_table["wheat"]                  = { 245, 222, 179 }
color_table["white"]                  = { 255, 255, 255 }
color_table["white_smoke"]            = { 245, 245, 245 }
color_table["WhiteSmoke"]             = { 245, 245, 245 }
color_table["yellow"]                 = { 255, 255, 0 }
color_table["yellow_green"]           = { 154, 205, 50 }
color_table["YellowGreen"]            = { 154, 205, 50 }


-- The value and maximum setGauge() was last given, unless a script has written the gauge's value itself since
local function gaugeReading(gaugeName)
  local info = gaugesTable[gaugeName]
  local given = info.valueSetWith
  if given and info.value == given.value then
    return given.current, given.maximum
  end
  return info.value, 1
end

--- Move a custom gauge.
---
--- @usage This would move the health bar gauge to the location 1200, 400.
---   <pre>
---   moveGauge("healthBar", 1200, 400)
---   </pre>
---
--- @see createGauge
function moveGauge(gaugeName, x, y)
  assert(gaugesTable[gaugeName], "moveGauge: no such gauge exists.")
  assert(type(x) == 'number', 'moveGauge: bad argument #2 type (expected number, got '..type(x)..'!)')
  assert(type(y) == 'number', 'moveGauge: bad argument #3 type (expected number, got '..type(y)..'!)')
  moveWindow(gaugeName .. "_back", x, y)
  moveWindow(gaugeName .. "_text", x, y)
  -- save new values in table
  gaugesTable[gaugeName].x, gaugesTable[gaugeName].y = x, y
  setGauge(gaugeName, gaugeReading(gaugeName))
end


--- Hide a custom gauge.
---
--- @usage This should hide the given gauge.
---   <pre>
---   hideGauge("healthBar")
---   </pre>
---
--- @see createGauge, moveGauge, showGauge
function hideGauge(gaugeName)
  assert(gaugesTable[gaugeName], "hideGauge: no such gauge exists.")
  hideWindow(gaugeName .. "_back")
  hideWindow(gaugeName .. "_front")
  hideWindow(gaugeName .. "_text")
end


--- Show a custom gauge.
---
--- @usage This should show the given gauge.
---   <pre>
---   showGauge("healthBar")
---   </pre>
---
--- @see createGauge, moveGauge, hideGauge
function showGauge(gaugeName)
  assert(gaugesTable[gaugeName], "showGauge: no such gauge exists.")
  showWindow(gaugeName .. "_back")
  showWindow(gaugeName .. "_front")
  showWindow(gaugeName .. "_text")
end

--- @see createGauge
function setGaugeWindow(windowName, gaugeName, x, y, show)
  windowName = windowName or "main"
  x = x or 0
  y = y or 0
  -- `show or true` would turn an explicit false into true, since false is the
  -- one value the `x or default` idiom cannot carry
  if show == nil then
    show = true
  end
  assert(gaugesTable[gaugeName], "setGaugeWindow: no such gauge exists.")
  for _, part in ipairs({"_back", "_front", "_text"}) do
    -- setWindow numbers its arguments as this function does, so only its name needs swapping
    local ok, moved, message = pcall(setWindow, windowName, gaugeName .. part, x, y, show)
    if not ok then
      error((tostring(moved):gsub("^setWindow:", "setGaugeWindow:")), 2)
    end
    if not moved then
      return nil, message
    end
  end
  -- save new values in table
  gaugesTable[gaugeName].x, gaugesTable[gaugeName].y = x, y
  setGauge(gaugeName, gaugeReading(gaugeName))
end

local function namedColorError(message)
  -- 1 is this function, 2 namedColorRGB, 3 getRGB or the wrapper that called it, 4 their caller.
  -- A C caller, as in pcall(getRGB, name), or a tail call has no line, so blame the library line then
  local caller = debug.getinfo(4, "l")
  error(message, (caller and caller.currentline > 0) and 4 or 3)
end

local function namedColorRGB(colorName)
  if type(colorName) ~= 'string' then
    namedColorError('getRGB: bad argument #1 type (expected string, got '..type(colorName)..'!)')
  end
  local color = color_table[colorName]
  if not color then
    namedColorError('getRGB: bad argument #1 value (unknown color name "'..colorName..'")')
  end
  return color[1], color[2], color[3]
end

--- Set the text on a custom gauge.
---
--- @usage
---   <pre>
---   setGaugeText("healthBar", "HP: 100%", 40, 40, 40)
---   </pre>
--- @usage
---   <pre>
---   setGaugeText("healthBar", "HP: 100%", "red")
---   </pre>
---
--- @param gaugeName
--- @param gaugeText An empty gaugeText will clear the text entirely.
--- @param color1 Colors are optional and will default to 0,0,0(black) if not passed as args.
--- @param color2
--- @param color3
---
--- @see createGauge
function setGaugeText(gaugeName, gaugeText, r, g, b)
  assert(gaugesTable[gaugeName], "setGaugeText: no such gauge exists.")
  if r ~= nil then
    if g == nil then
      r, g, b = namedColorRGB(r)
    end
  else
    r, g, b = 0, 0, 0
  end
  gaugeText = gaugeText or ""
  local echoString = [[<font color="#]] .. RGB2Hex(r, g, b) .. [[">]] .. gaugeText .. [[</font>]]
  echo(gaugeName .. "_text", echoString)
  -- save new values in table
  gaugesTable[gaugeName].text = echoString
end

--- Set gauge to no longer intercept mouse events
--- @param gaugeName
function enableGaugeClickthrough(gaugeName)
  assert(gaugesTable[gaugeName], "enableGaugeClickthrough: no such gauge exists.")
  enableClickthrough(gaugeName .. "_back")
  enableClickthrough(gaugeName .. "_front")
  enableClickthrough(gaugeName .. "_text")
end

--- Set gauge to once again intercept mouse events
--- @param gaugeName
function disableGaugeClickthrough(gaugeName)
  assert(gaugesTable[gaugeName], "disableGaugeClickthrough: no such gauge exists.")
  disableClickthrough(gaugeName .. "_back")
  disableClickthrough(gaugeName .. "_front")
  disableClickthrough(gaugeName .. "_text")
end

--- Set gauge to have a tooltip
--- @param gaugeName
--- @param text the tooltip text
--- @param duration tooltip duration
function setGaugeToolTip(gaugeName, text, duration)
  duration = duration or 0
  assert(gaugesTable[gaugeName], "setGaugeToolTip: no such gauge exists.")
  assert(type(text) == 'string' or type(text) == 'number', 'setGaugeToolTip: bad argument #2 type (text as string expected, got '..type(text)..'!)')
  assert(tonumber(duration), 'setGaugeToolTip: bad argument #3 type (duration as number expected, got '..type(duration)..'!)')
  setLabelToolTip(gaugeName .. "_text", text, duration)
end

--- Reset gauge tooltip
--- @param gaugeName
function resetGaugeToolTip(gaugeName)
  assert(gaugesTable[gaugeName], "resetGaugeToolTip: no such gauge exists.")
  resetLabelToolTip(gaugeName .. "_text")
end

--- Pads a hex number to ensure a minimum of 2 digits.
---
--- @usage Following command will return "0F".
---   <pre>
---   PadHexNum("F")
---   </pre>
function PadHexNum(incString)
  assert(type(incString) == 'string', 'PadHexNum: bad argument #1 type (expected string, got '..type(incString)..'!)')
  assert(tonumber(incString, 16) ~= nil, 'PadHexNum: bad argument #1 value (hex number as string expected, got "'..incString..'"!)')

  -- the pad goes on the front, and it is the width that decides whether one is
  -- needed: "00" is already two digits wide even though its value is below 16
  if #incString < 2 then
    return "0" .. incString
  end

  return incString
end


-- %X of an out of range component is not two digits (-5 gives FFFFFFFFFFFFFFFB)
local function clampColorComponent(value)
  return math.min(255, math.max(0, math.floor(value)))
end

local rgbComponentNames = {"red", "green", "blue"}

-- from a colour name the position is not an argument the caller passed, so name the component
local function rgb2HexComponent(value, position, colorName)
  if not tonumber(value) then
    if colorName then
      error(string.format("RGB2Hex: colour %q has a bad %s component (number expected, got %s!)", tostring(colorName), rgbComponentNames[position], type(value)), 3)
    end
    error(string.format("RGB2Hex: bad argument #%d type (number expected, got %s!)", position, type(value)), 3)
  end
  return PadHexNum(string.format("%X", clampColorComponent(value)))
end

--- Converts an RGB value into an HTML compliant(label usable) HEX number.
--- This function is colorNames aware and can take any defined global color as its first argument.
--- Components are rounded down and clamped to 0-255.
---
--- @usage Both following commands will returns "FFFFFF".
---   <pre>
---   RGB2Hex(255,255,255)
---   RGB2Hex("white")
---   </pre>
---
--- @see showColor
function RGB2Hex(red, green, blue)
  assert(red, "RGB2Hex: require at least one argument (color_name or r,g,b)!")
  local l_Red, l_Green, l_Blue = 0, 0, 0
  local colorName
  if green == nil then
    -- Not an RGB but a "color" instead!
    colorName = red
    l_Red, l_Green, l_Blue = namedColorRGB(red)
  else -- Nope, true color here
    l_Red, l_Green, l_Blue = red, green, blue
  end

  return rgb2HexComponent(l_Red, 1, colorName) .. rgb2HexComponent(l_Green, 2, colorName) .. rgb2HexComponent(l_Blue, 3, colorName)
end



--- Get RGB component from color name.
---
--- Raises an error if colorName is not a string, or is not a key of color_table (see showColors).
---
--- @usage Following will display "0.255.0" on your screen.
---   <pre>
---   local red, green, blue = getRGB("green")
---   echo(red .. "." .. green .. "." .. blue )
---   </pre>
function getRGB(colorName)
  -- not a tail call: namedColorError counts this frame
  local red, green, blue = namedColorRGB(colorName)
  return red, green, blue
end



--- Make your very own customized gauge with this function.
---
--- @usage This would make a gauge at that's 300px width, 20px in height, located at Xpos and Ypos and is green.
---   <pre>
---   createGauge("healthBar", 300, 20, 30, 300, nil, 0, 255, 0)
---   </pre>
--- @usage The second example is using the same names you'd use for something like fg() or bg().
---   <pre>
---   createGauge("healthBar", 300, 20, 30, 300, nil, "green")
---   </pre>
--- @usage Finally we'll add some text to our gauge.
---   <pre>
---   createGauge("healthBar", 300, 20, 30, 300, "Now with some text", "green")
---   </pre>
--- @usage You can add an orientation argument as well now:
---   <pre>
---   createGauge("healthBar", 300, 20, 30, 300, "Now with some text", "green", "horizontal, vertical, goofy, or batty")
---   </pre>
function createGauge(windowname, gaugeName, width, height, x, y, gaugeText, r, g, b, orientation)
  --Make windowname optional
  if type(gaugeName) == "number" then
    orientation = b
    b = g
    g = r
    r = gaugeText
    gaugeText = y
    y = x
    x = height
    height = width
    width = gaugeName
    gaugeName = windowname
    windowname = nil
  end
  windowname = windowname or "main"
  gaugeText = gaugeText or ""
  if type(r) == "string" then
    orientation = g
    r, g, b = namedColorRGB(r)
  elseif r == nil then
    orientation = orientation or g
    -- default colors
    r, g, b = 128, 128, 128
  end

  assert(type(x) == 'number', 'createGauge: expected x to be a number (got '..type(x)..'!)')
  assert(type(y) == 'number', 'createGauge: expected y to be a number (got '..type(y)..'!)')
  assert(type(width) == 'number', 'createGauge: expected width to be a number (got '..type(width)..'!)')
  assert(type(height) == 'number', 'createGauge: expected height to be a number (got '..type(height)..'!)')

  orientation = orientation or "horizontal"
  assert(table.contains({ "horizontal", "vertical", "goofy", "batty" }, orientation), "createGauge: orientation must be horizontal, vertical, goofy, or batty")
  local tbl = { width = width, height = height, x = x, y = y, text = gaugeText, r = r, g = g, b = b, orientation = orientation, value = 1 }
  createLabel(windowname, gaugeName .. "_back", 0, 0, 0, 0, 1)
  setBackgroundColor(gaugeName .. "_back", r, g, b, 100)

  createLabel(windowname, gaugeName .. "_front", 0, 0, 0, 0, 1)
  setBackgroundColor(gaugeName .. "_front", r, g, b, 255)

  createLabel(windowname, gaugeName .. "_text", 0, 0, 0, 0, 1)
  setBackgroundColor(gaugeName .. "_text", 0, 0, 0, 0)

  -- save new values in table
  gaugesTable[gaugeName] = tbl
  resizeGauge(gaugeName, tbl.width, tbl.height)
  moveGauge(gaugeName, tbl.x, tbl.y)
  setGaugeText(gaugeName, gaugeText, "black")
  showGauge(gaugeName)
end



--- Use this function when you want to change the gauges look according to your values.
--- Typical usage would be in a prompt with your current health or whatever value, and throw
--- in some variables instead of the numbers.
---
--- @usage In that example, we'd change the looks of the gauge named healthBar and make it fill
---   to half of its capacity. The height is always remembered.
---   <pre>
---   setGauge("healthBar", 200, 400)
---   </pre>
--- @usage Change the text on your gauge.
---   <pre>
---   setGauge("healthBar", 200, 400, "some text")
---   </pre>
function setGauge(gaugeName, currentValue, maxValue, gaugeText)
  assert(gaugesTable[gaugeName], "setGauge: no such gauge exists.")
  assert(tonumber(currentValue) ~= nil, 'setGauge: bad argument #2 type (unable to convert '..type(currentValue)..' to a number!)')
  assert(tonumber(maxValue) ~= nil, 'setGauge: bad argument #3 type (unable to convert '..type(maxValue)..' to a number!)')
  local value = currentValue / maxValue
  -- save new values in table, and those given, which moving or resizing the gauge lays it out with again
  gaugesTable[gaugeName].value = value
  gaugesTable[gaugeName].valueSetWith = {current = currentValue, maximum = maxValue, value = value}
  local info = gaugesTable[gaugeName]
  local x, y, w, h = info.x, info.y, info.width, info.height

  if info.orientation == "horizontal" then
    resizeWindow(gaugeName .. "_front", w * value, h)
    moveWindow(gaugeName .. "_front", x, y)
  elseif info.orientation == "vertical" then
    resizeWindow(gaugeName .. "_front", w, h * value)
    moveWindow(gaugeName .. "_front", x, y + h * (1 - value))
  elseif info.orientation == "goofy" then
    resizeWindow(gaugeName .. "_front", w * value, h)
    moveWindow(gaugeName .. "_front", x + w * (1 - value), y)
  elseif info.orientation == "batty" then
    resizeWindow(gaugeName .. "_front", w, h * value)
    moveWindow(gaugeName .. "_front", x, y)
  end
  -- screen readers read the gauge from its back label, as Geyser.Gauge:setValue() gives it; a reading it cannot
  -- give is checked here, as setLabelAccessibleValue() would warn of it at every prompt
  local current, maximum = tonumber(currentValue), tonumber(maxValue)
  if maximum > 0 and maximum < math.huge and current > -math.huge then
    setLabelAccessibleValue(gaugeName .. "_back", math.min(current, maximum), 0, maximum)
  else
    clearLabelAccessibleValue(gaugeName .. "_back")
  end
  if gaugeText then
    setGaugeText(gaugeName, gaugeText)
  end
end



--- Answers whether a create...() call left the element the caller asked for in place.
-- The native creators refuse a parent window they cannot resolve before they ever look at the
-- element's name, so an element that already exists under that name is no proof that the call
-- did what was asked - the parent window's own refusal is what tells the two apart, as does,
-- when kind is given, another kind of element holding the name. Any other refusal counts as in
-- place when an element holds the name: a call over a name the creator's own kind holds, which
-- some creators answer by moving or resizing that element and others by leaving it as it was.
-- @param windowName the parent window name given to the creator
-- @param name the element's name
-- @param ok the creator's first return value
-- @param err the creator's second return value
-- @param[opt] kind the kind the creator makes, as mudlet.nameTakenByOtherKind takes it
function mudlet.elementCreated(windowName, name, ok, err, kind)
  if ok then
    return true
  end
  if err == string.format("window '%s' not found", windowName) then
    return false
  end
  if kind and mudlet.nameTakenByOtherKind(name, kind) then
    return false
  end
  return windowType(name) ~= nil
end

--- Answers whether another kind of element holds a name, which a creator of this kind refuses.
-- A label cannot share its name with any other element, and the other kinds cannot share theirs
-- with a label. Geyser asks before it adds the element to its container, because adding it moves,
-- resizes and shows whatever window the name reaches.
-- @param name the element's name
-- @param kind "label", or the kind of element being made otherwise
-- @param[opt] windowName the parent window the element is to go in, which the native creator checks first
-- @return the refusal the native creator gives, or nil when the name is free to use
function mudlet.nameTakenByOtherKind(name, kind, windowName)
  if type(name) ~= "string" then
    return nil
  end
  local held = windowType(name)
  if not held or held == "main" then
    return nil
  end
  local taken
  if kind == "label" then
    if held == "label" then
      return nil
    end
    if held == "miniconsole" or held == "userwindow" or held == "buffer" then
      taken = string.format("a miniconsole/userwindow with the name '%s' already exists", name)
    else
      taken = string.format("a scroll box, command line or text edit with the name '%s' already exists", name)
    end
  elseif held == "label" then
    taken = string.format("label with the name '%s' already exists", name)
  else
    return nil
  end
  if type(windowName) == "string" and windowName ~= "" and windowName:lower() ~= "main" then
    local parent = windowType(windowName)
    if parent ~= "userwindow" and parent ~= "scrollbox" then
      return string.format("window '%s' not found", windowName)
    end
  end
  return taken
end


--- Make a new console window with ease. The default background is black and text color white.
--- If you wish to change the color you can easily do this when updating your text or manually somewhere, using
--- setFgColor() and setBackgroundColor().
---
--- @usage This will create a miniconsole window that has a font size of 8pt, will display 80 characters in width,
---   hold a maximum of 20 lines and be place at 200x400 of your Mudlet window.
---   <pre>
---   createConsole("myConsoleWindow", 8, 80, 20, 200, 400)
---   </pre>
function createConsole(windowName, consoleName, fontSize, charsPerLine, numberOfLines, Xpos, Ypos)
  if Ypos == nil then
    Ypos = Xpos
    Xpos = numberOfLines
    numberOfLines = charsPerLine
    charsPerLine = fontSize
    fontSize = consoleName
    consoleName = windowName
    windowName = "main"
  end
  assert(type(windowName) == 'string', 'createConsole: invalid type for windowName (expected string, got '..type(windowName)..'!)')
  assert(type(consoleName) == 'string', 'createConsole: invalid type for consoleName (expected string, got '..type(consoleName)..'!)')
  assert(type(fontSize) == 'number', 'createConsole: invalid type for fontSize (expected number, got '..type(fontSize)..'!)')
  assert(type(charsPerLine) == 'number', 'createConsole: invalid type for charsPerLine (expected number, got '..type(charsPerLine)..'!)')
  assert(charsPerLine >= 1, 'createConsole: charsPerLine must be 1 or more, got '..charsPerLine..'!')
  assert(type(numberOfLines) == 'number', 'createConsole: invalid type for numberOfLines (expected number, got '..type(numberOfLines)..'!)')
  assert(type(Xpos) == 'number', 'createConsole: invalid type for Xpos (expected number, got '..type(Xpos)..'!)')
  assert(type(Ypos) == 'number', 'createConsole: invalid type for Ypos (expected number, got '..type(Ypos)..'!)')
  local ok, err = createMiniConsole(windowName, consoleName, 0, 0, 1, 1)
  if not mudlet.elementCreated(windowName, consoleName, ok, err, "miniconsole") then
    printError(string.format("createConsole: '%s' was not created: %s", consoleName, err or "unknown error"), false, false)
    return false, err
  end
  setMiniConsoleFontSize(consoleName, fontSize)
  local x, y = calcFontSize( fontSize )
  resizeWindow(consoleName, x * charsPerLine, y * numberOfLines)
  setWindowWrap(consoleName, charsPerLine)
  moveWindow(consoleName, Xpos, Ypos)

  setBackgroundColor(consoleName, 0, 0, 0, 0)
  setFgColor(consoleName, 255, 255, 255)
  return true
end




--- Function will gag the whole line. <b>Use deleteLine() instead.</b>
--- @param window optional name of the window to gag the line in, the main console if not given
--- @return what deleteLine() answers: true, or nil and an error message for a window that does not exist
function gagLine(window)
  if window then
    return deleteLine(window)
  end
  return deleteLine()
end



-- Cursor columns count UTF-16 code units: one per character, two for one outside the BMP.
-- Each byte of a malformed sequence becomes its own U+FFFD when Qt decodes the text.
local function utf16Length(str)
  local length, i, n = 0, 1, #str
  while i <= n do
    local lead = str:byte(i)
    local size, low, high = 1, 0x80, 0xBF
    if lead >= 0xC2 and lead <= 0xDF then
      size = 2
    elseif lead >= 0xE0 and lead <= 0xEF then
      size = 3
      if lead == 0xE0 then low = 0xA0 elseif lead == 0xED then high = 0x9F end
    elseif lead >= 0xF0 and lead <= 0xF4 then
      size = 4
      if lead == 0xF0 then low = 0x90 elseif lead == 0xF4 then high = 0x8F end
    end
    local valid = size > 1 and i + size - 1 <= n
    if valid then
      local second = str:byte(i + 1)
      valid = second >= low and second <= high
      for j = i + 2, i + size - 1 do
        local byte = str:byte(j)
        valid = valid and byte >= 0x80 and byte <= 0xBF
      end
    end
    if valid then
      length = length + (size == 4 and 2 or 1)
      i = i + size
    else
      length = length + 1
      i = i + 1
    end
  end
  return length
end

-- lead-byte-only, which holds for the getCurrentLine() text copy2color() walks: Qt keeps it valid UTF-8
local utf8Char = "[%z\1-\127\194-\244][\128-\191]*"

local function utf16Units(char)
  return char:byte() >= 240 and 2 or 1
end


--- Replaces all occurrences of what in the current line with <i>with</i>.
---
--- @usage This will replace all occurrences of John with the word Doe.
---   <pre>
---   replaceAll("John", "Doe")
---
---   -- also handles recursive matches:
---   replaceAll("you", "you and me")
---   </pre>
function replaceAll(word, what, keepColor)
  assert(type(word) == 'string', 'replaceAll: bad argument #1 type (expected string, got '..type(word)..'!)')
  assert(type(what) == 'string', 'replaceAll: bad argument #2 type (expected string, got '..type(what)..'!)')
  local getCurrentLine, selectSection, replace = getCurrentLine, selectSection, replace
  local whatLength = utf8.len(what)
  local resumeAt = 1
  while true do
    -- utf8.find() reports character offsets, which resumeAt and whatLength also count;
    -- selectSection() wants them in UTF-16 units
    local line = getCurrentLine()
    local startp, endp = utf8.find(line, word, resumeAt)
    if not startp then
      break
    end
    if endp < startp then
      -- an empty match replaces nothing, so stepping over it is the only way to advance
      resumeAt = startp + 1
    elseif not selectSection(utf16Length(utf8.sub(line, 1, startp - 1)), utf16Length(utf8.sub(line, startp, endp))) then
      -- a refused selection would leave replace() splicing into line 0 column 0
      break
    else
      replace(what, keepColor)
      -- resume past what was written: advancing by the pattern's length instead can
      -- land back inside the replacement and match it forever
      resumeAt = startp + whatLength
    end
  end
end



--- Replace an entire line with a string you'd like.
---
--- @see deleteLine
function replaceLine(window, text)
  assert(type(window) == 'string', 'replaceLine: bad argument #1 type (expected string, got '..type(window)..'!)')
  if not text then
    selectCurrentLine()
  else
    selectCurrentLine(window)
  end
  return replace(window, text)
end



--- Default resizeEvent handler function. Overwrite this function to make a custom event handler
--- if the main window is being resized. <br/><br/>
---
--- The standard implementation of this function does nothing. However, this function gets called whenever
--- the main window is being manually resized. You can overwrite this function in your own scripts to handle window
--- resize events yourself and e.g. adjust the screen position and size of your mini console windows, labels or
--- other relevant GUI elements in your scripts that depend on the size of the main Window. To override this
--- function you can simply put a function with the same name in one of your scripts thus overwriting the
--- original empty implementation of this function.
---   <pre>
---   function handleWindowResizeEvent()
---      -- determine the size of your screen
---      WindowWidth=0;
---      WindowHeight=0;
---      WindowWidth, WindowHeight = getMainWindowSize();
---      -- move mini console "sys" to the far right side of the screen whenever the screen gets resized
---      moveWindow("sys",WindowWidth-300,0)
---   end
---   </pre>
function handleWindowResizeEvent()
end


--- Sets current background color to a named color.
---
--- @usage Set background color to magenta.
---   <pre>
---   bg("magenta")
---
---   bg("my miniconsole", "blue")
---   </pre>
---
--- @see fg
--- @see showColors
function bg(console, colorName)
  colorName = colorName or console
  if colorName == nil then
    error("bg: bad argument #1 type (color name as string expected, got nil)!")
  end
  if not color_table[colorName] then
    error(string.format("bg: '%s' color doesn't exist - see showColors()", colorName))
  end
  local alpha = color_table[colorName][4] or 255

  if console == colorName or console == "main" then
    setBgColor(color_table[colorName][1], color_table[colorName][2], color_table[colorName][3], alpha)
  else
    setBgColor(console, color_table[colorName][1], color_table[colorName][2], color_table[colorName][3], alpha)
  end
end



--- Sets current foreground color to a named color.
---
--- @usage Set foreground color to black.
---   <pre>
---   fg("black")
---   </pre>
---
--- @see bg
--- @see showColors
function fg(console, colorName)
  colorName = colorName or console
  if colorName == nil then
    error("fg: bad argument #1 type (color name as string expected, got nil)!")
  end
  if not color_table[colorName] then
    error(string.format("fg: '%s' color doesn't exist - see showColors()", colorName))
  end

  if console == colorName or console == "main" then
    setFgColor(color_table[colorName][1], color_table[colorName][2], color_table[colorName][3])
  else
    setFgColor(console, color_table[colorName][1], color_table[colorName][2], color_table[colorName][3])
  end
end



--- Replaces the given wildcard (as a number) with the given text.
--- Does nothing if that capture group did not match or is empty.
---
--- @usage Replace "goodbye" with "hello" on a trigger of "^You wave (goodbye)\.$"
---   <pre>
---   replaceWildcard(2, "hello")
---   </pre>
---   Is equivalent to doing:
---   <pre>
---   selectString(matches[2], 1)
---   replace("hello")
---   </pre>
function replaceWildcard(what, replacement, keepColor)
  if replacement == nil or what == nil then
    return
  end
  -- selectCaptureGroup() keeps the old selection when it selects nothing, and
  -- replace() would then overwrite that instead
  if selectCaptureGroup(what) ~= 1 then
    return
  end
  replace(replacement, keepColor)
end

-- internal sorting function, sorts first by hue, then luminosity, then value
local sortColorsByHue = function(lhs,rhs)
  local lh,ll,lv = unpack(lhs.sort)
  local rh,rl,rv = unpack(rhs.sort)
  if lh < rh then
    return true
  elseif lh > rh then
    return false
  elseif ll < rl then
    return true
  elseif ll > rl then
    return false
  else
    return lv < rv
  end
end

-- internal sorting function, removes _ from snake_case and compares to camelCase
local sortColorsByName = function(a,b)
  local aname = string.gsub(string.lower(a.name), "_", "")
  local bname = string.gsub(string.lower(b.name), "_", "")
  return aname < bname
end

-- internal function, converts rgb to hsv
-- found at https://github.com/EmmanuelOga/columns/blob/master/utils/color.lua#L89
local rgbToHsv = function(r, g, b)
  r, g, b = r / 255, g / 255, b / 255
  local max, min = math.max(r, g, b), math.min(r, g, b)
  local h, s, v
  v = max

  local d = max - min
  if max == 0 then
    s = 0
  else
    s = d / max
  end

  if max == min then
    h = 0 -- achromatic
  else
    if max == r then
      h = (g - b) / d
      if g < b then h = h + 6 end
    elseif max == g then
      h = (b - r) / d + 2
    elseif max == b then
      h = (r - g) / d + 4
    end
    h = h / 6
  end

  return h, s, v
end

-- internal stepping function, removes some of the noise for a more pleasing sort
-- cribbed from the python on https://www.alanzucconi.com/2015/09/30/colour-sorting/
local step = function(r,g,b)
  local lum = math.sqrt( .241 * r + .691 * g + .068 * b )
  local reps = 8

  local h, s, v = rgbToHsv(r,g,b)

  local h2 = math.floor(h * reps)
  local v2 = math.floor(v * reps)
  if h2 % 2 == 1 then
    v2 = reps - v2
    lum = reps - lum
  end
  return h2, lum, v2
end

local function calc_luminosity(r,g,b)
  r = r < 11 and r / (255 * 12.92) or ((0.055 + r / 255) / 1.055) ^ 2.4
  g = g < 11 and g / (255 * 12.92) or ((0.055 + g / 255) / 1.055) ^ 2.4
  b = b < 11 and b / (255 * 12.92) or ((0.055 + b / 255) / 1.055) ^ 2.4
  return (0.2126 * r) + (0.7152 * g) + (0.0722 * b)
end


--- Prints out a formatted list of all available named colors (EXCEPT FOR
--- the 256 colors with names of form "ansi_###" where ### is 000 to 255),
--- optional args specifies:
--- * (number) number of columns to print in, defaults to 4;
--- * (string) substring required to match to include in output, defaults to
--- showing all if not supplied;
--- * (boolean) whether to sort the output, defaults to false.
--- @usage Print list in 4 columns by default.
---   <pre>
---   showColors()
---   </pre>
--- @usage Print list in 2 columns.
---   <pre>
---   showColors(2)
---   </pre>
---
--- @see color_table
function showColors(...)
  local cols, search, sort = 4, "", false
  for _, val in ipairs(arg) do
    if type(val) == "string" then
      search = val:lower()
    elseif type(val) == "number" then
      cols = val
    elseif type(val) == "boolean" then
      sort = val
    end
  end

  local colors = {}
  for k, v in pairs(color_table) do
    local color = {}
    color.rgb = v
    color.name = k
    color.sort = {step(unpack(v))}
    if not string.find(k, "ansi_%d%d%d") then
      table.insert(colors,color)
    end
  end

  if sort then
    table.sort(colors, sortColorsByName)
  else
    table.sort(colors,sortColorsByHue)
  end
  local i = 1
  for _, k in ipairs(colors) do
    if k.name:lower():find(search) then
      local v = k.rgb
      local fgc = "white"
      if calc_luminosity(v[1],v[2],v[3]) > 0.5 then
        fgc = "black"
      end
      cechoLink(string.format('<%s:%s> %-23s<reset> ',fgc,k.name,k.name), [[appendCmdLine("]] .. k.name .. [[")]], table.concat(v, ", "), true)
      if i == cols then
        echo("\n")
        i = 1
      else
        i = i + 1
      end
    end
  end
  if i ~= 1 then echo("\n") end
end

--- Prints out a sorted, formatted list of the 256 colors with names of form
--- "ansi_###" where ### is 000 to 255), optional arg specifies:
--- * (number) number of columns to print in, defaults to 4;
--- @usage Print list in 4 columns by default.
---   <pre>
---   showAnsiColors()
---   </pre>
--- @usage Print list in 2 columns.
---   <pre>
---   showAnsiColors(2)
---   </pre>
---
--- @see color_table
function showAnsiColors(...)
  local cols = 8
  for _, val in ipairs(arg) do
    if type(val) == "number" then
      cols = val
    end
  end

  local colors = {}
  for k, v in pairs(color_table) do
    -- Only use the ansi_### 256 colors entries
    if string.find(k, "ansi_%d%d%d") then
      table.insert(colors,k)
    end
  end

  table.sort(colors)

  local i = 1
  for _, k in ipairs(colors) do
    local v = color_table[k]
    local fgc = "white"
    if calc_luminosity(v[1],v[2],v[3]) > 0.5 then
      fgc = "black"
    end
    cechoLink(string.format('<%s:%s> %8s <reset> ',fgc,k,k), [[printCmdLine("]] .. k .. [[")]], table.concat(v, ", "), true)
    if i == cols then
      echo("\n")
      i = 1
    else
      i = i + 1
    end
  end
  if i ~= 1 then echo("\n") end
end


--- <b><u>TODO</u></b> resizeGauge(gaugeName, width, height)
function resizeGauge(gaugeName, width, height)
  assert(gaugesTable[gaugeName], "resizeGauge: no such gauge exists.")
  assert(type(width) == 'number', 'resizeGauge: bad argument #2 type (expected number, got '..type(width)..'!)')
  assert(type(height) == 'number', 'resizeGauge: bad argument #3 type (expected number, got '..type(height)..')')
  resizeWindow(gaugeName .. "_back", width, height)
  resizeWindow(gaugeName .. "_text", width, height)
  -- save new values in table
  gaugesTable[gaugeName].width, gaugesTable[gaugeName].height = width, height
  setGauge(gaugeName, gaugeReading(gaugeName))
end



--- <b><u>TODO</u></b> setGaugeStyleSheet(gaugeName, css, cssback)
function setGaugeStyleSheet(gaugeName, css, cssback, csstext)
  if not setLabelStyleSheet then
    return
  end -- mudlet 1.0.5 and lower compatibility
  assert(gaugesTable[gaugeName], "setGaugeStyleSheet: no such gauge exists.")
  assert(type(css) == 'string', 'setGaugeStyleSheet: bad argument #2 type (expected string, got '..type(css)..'!)')
  setLabelStyleSheet(gaugeName .. "_back", cssback or css)
  setLabelStyleSheet(gaugeName .. "_front", css)
  setLabelStyleSheet(gaugeName .. "_text", csstext or "")
end

-- https://wiki.mudlet.org/w/Manual:Lua_Functions#getHTMLformat
-- used by xEcho for creating formatting span tags for labels
-- fmt is a table of format options as returned by getTextFormat
function getHTMLformat(fmt)
  assert(type(fmt) == 'table', 'getHTMLformat: bad argument #1 type (expected table, got '..type(fmt)..'!)')
  -- next two lines effectively invert the colors if fmt.reverse is true
  local type = type
  local sfmt = string.format
  local fore = fmt.foreground
  local back = fmt.background
  if fmt.reverse then
    if type(back) ~= "table" then
      if back:find("Q.-Gradient") then
        -- we can't gradient the foreground, so we'll make the background the foreground, and the foreground the inverse of that
        if type(fore) == "table" then
          back = table.deepcopy(fore)
        else
          local r,g,b = fore:match("rgb%((%d+),%s*(%d+),%s*(%d+))")
          if b then
            back = { r, g, b, 255 }
          else
            local hexstring = fore:match("(#......)")
            if hexstring then
              r,g,b = Geyser.Color.parse(hexstring)
            else
              back = { 255, 255, 255, 255 } -- can't parse the foreground, default to black on white
            end
          end
        end
        for index,value in ipairs(back) do
          fore[index] = 255 - value
        end
      elseif back:find("rgba") then
        local r,g,b = back:match("rgba%((%d+),%s*(%d+),%s*(%d+),%s*%d+%)")
        fore = { r, g, b }
        back = fmt.foreground
      else
        -- back should work as-is as a foreground
        fore = fmt.background
        back = fmt.foreground
      end
    else
      fore = fmt.background
      back = fmt.foreground
    end
  end

  local color,background
  if type(fore) == "table" then
    color = sfmt("color: rgb(%d, %d, %d);", unpack(fore))
  else
    color = sfmt("color: %s;", fore)
  end
  if type(back) == "table" then
    back[4] = back[4] or 255 -- if alpha isn't specified, assume 255
    background = sfmt("background-color: rgba(%d, %d, %d, %d);", unpack(back))
  else
    background = sfmt("background-color: %s;", back)
  end
  local bold = fmt.bold and " font-weight: bold;" or " font-weight: normal;"
  local italic = fmt.italic and " font-style: italic;" or " font-style: normal;"
  local textDecoration
  if not (fmt.underline or fmt.overline or fmt.strikeout) then
    textDecoration = " text-decoration: none;"
  else
    textDecoration = sfmt(" text-decoration:%s%s%s;", fmt.overline and " overline" or "", fmt.underline and " underline" or "", fmt.strikeout and " line-through" or "")
  end
  local result = sfmt([[<span style="%s%s%s%s%s">]], color, background, bold, italic, textDecoration)
  return result
end

-- what getLabelFormat() last read out of each label's stylesheet, by label name, kept
-- with the stylesheet it was read from so a changed one is read afresh
local labelStyleSheetFormats = {}
local labelDeletedHandler

local function parseLabelStyleSheet(stylesheet)
  local parsed = {
    bold = false,
    italic = false,
    overline = false,
    strikeout = false,
    underline = false,
  }
  if stylesheet ~= "" then
    if stylesheet:find(";") then
      local styleTable = {}
      stylesheet = stylesheet:gsub("[\r\n]", "")
      for _,element in ipairs(stylesheet:split(";")) do
        element = element:trim()
        local attr, val = element:match("^(.-):(.+)$")
        if attr and val then
          styleTable[attr:trim()] = val:trim()
        end
      end

      if styleTable.color then
        parsed.foreground = styleTable.color
      end

      if styleTable["text-decoration"] then
        local td = styleTable["text-decoration"]
        if td:match("underline") then
          parsed.underline = true
        end
        if td:match("overline") then
          parsed.overline = true
        end
        if td:match("line%-through") then
          parsed.strikeout = true
        end
      end

      if styleTable.font then
        parsed.bold = styleTable.font:match("bold") and true or false
        parsed.italic = styleTable.font:match("italic") and true or false
      end

      if styleTable["font-weight"] and styleTable["font-weight"]:match("bold") then
        parsed.bold = true
      end

      if styleTable["font-style"] and styleTable["font-style"]:match("italic") then
        parsed.italic = true
      end
    end
  end
  return parsed
end

-- https://wiki.mudlet.org/w/Manual:Lua_Functions#getLabelFormat
-- used by xEcho for getting the default format for a label, taking into account
-- the background color setting and stylesheet; nil and an error message for a name that is not a label
function getLabelFormat(win)
  assert(win, "getLabelFormat: requires at least one argument")
  local winType = type(win)
  assert(winType == "string" or winType == "number", "getLabelFormat: bad argument #1 type (label as string expected, got " .. winType .. "!)")
  -- registered here rather than at load, as this file loads before Other.lua lets
  -- registerAnonymousEventHandler take a function
  labelDeletedHandler = labelDeletedHandler or registerAnonymousEventHandler("sysLabelDeleted", function(_, name)
    labelStyleSheetFormats[name] = nil
  end)
  -- keyed by the name as a string, which is how sysLabelDeleted names it
  local key = tostring(win)
  local stylesheet, err = getLabelStyleSheet(win)
  if not stylesheet then
    labelStyleSheetFormats[key] = nil
    return nil, err
  end
  local cached = labelStyleSheetFormats[key]
  local parsed
  if cached and cached.stylesheet == stylesheet then
    parsed = cached.parsed
  else
    parsed = parseLabelStyleSheet(stylesheet)
    labelStyleSheetFormats[key] = { stylesheet = stylesheet, parsed = parsed }
  end
  -- a new table every call, as callers are free to change the one they get
  return {
    foreground = parsed.foreground or { 192, 192, 192 },
    background = "rgba(0, 0, 0, 0)",
    bold = parsed.bold,
    italic = parsed.italic,
    overline = parsed.overline,
    reverse = false,
    strikeout = parsed.strikeout,
    underline = parsed.underline,
  }
end

_Echos = {
  Patterns = {
    Hex = {
      rex.new [[(\x5c?(?:#|\|c)?(?:[0-9a-fA-F]{6}|(?:#,|\|c,)[0-9a-fA-F]{6,8})(?:,[0-9a-fA-F]{6,8})?)|(?:\||#)(\/?[biruso])]],
      rex.new [[(?:#|\|c)(?:([0-9a-fA-F]{2})([0-9a-fA-F]{2})([0-9a-fA-F]{2}))?(?:,([0-9a-fA-F]{2})([0-9a-fA-F]{2})([0-9a-fA-F]{2})([0-9a-fA-F]{2})?)?]],
    },
    Decimal = {
      rex.new [[(<[0-9,:]+>)|<(/?[biruso])>]],
      rex.new [[<(?:([0-9]{1,3}),([0-9]{1,3}),([0-9]{1,3}))?(?::(?=>))?(?::([0-9]{1,3}),([0-9]{1,3}),([0-9]{1,3}),?([0-9]{1,3})?)?>]],
    },
    Color = {
      rex.new [[(</?[a-zA-Z0-9_,:]+>)]],
      rex.new [[<([a-zA-Z0-9_]+)?(?:[:,](?=>))?(?:[:,]([a-zA-Z0-9_]+))?>]],
    },
    Ansi = {
      rex.new [[(<[0-9,:]+>)]],
      rex.new [[<([0-9]{1,2})?(?::([0-9]{1,2}))?>]],
    },
  },
  Process = function(str, style)
    local t = {}
    local tonumber, _Echos, color_table = tonumber, _Echos, color_table
    local patterns = _Echos.Patterns[style]
    local capturePattern = patterns[2]

    -- s: A subject section (can be an empty string)
    -- c: colour code
    -- r: reset code
    for s, c, r in rex.split(str, patterns[1]) do
      if c and (c:byte(1) == 92) then
        c = c:sub(2)
        if s then
          s = s .. c else s = c
        end
        c = nil
      end
      if s then
        t[#t + 1] = s
      end
      if r == 'r' then
        t[#t + 1] = "\27reset"
      elseif r == "b" then
        t[#t + 1] = "\27bold"
      elseif r == "/b" then
        t[#t + 1] = "\27boldoff"
      elseif r == "i" then
        t[#t + 1] = "\27italics"
      elseif r == "/i" then
        t[#t + 1] = "\27italicsoff"
      elseif r == "u" then
        t[#t + 1] = "\27underline"
      elseif r == "/u" then
        t[#t + 1] = "\27underlineoff"
      elseif r == "s" then
        t[#t + 1] = "\27strikethrough"
      elseif r == "/s" then
        t[#t + 1] = "\27strikethroughoff"
      elseif r == "o" then
        t[#t + 1] = "\27overline"
      elseif r == "/o" then
        t[#t + 1] = "\27overlineoff"
      end
      if c then
        if style == 'Hex' or style == 'Decimal' then
          -- try the common single-foreground form with a native match first,
          -- falling back to PCRE for combined/background/alpha forms
          local fr, fg, fb, br, bg, bb, ba
          if style == 'Decimal' then
            fr, fg, fb = c:match("^<(%d%d?%d?),(%d%d?%d?),(%d%d?%d?)>$")
          else
            fr, fg, fb = c:match("^#(%x%x)(%x%x)(%x%x)$")
          end
          if not fr then
            fr, fg, fb, br, bg, bb, ba = capturePattern:match(c)
          end
          local color = {}
          if style == 'Hex' then
            -- hex has alpha value in front
            if ba then
              local temp = ba
              ba = br
              br = bg
              bg = bb
              bb = temp
            else
              ba = "ff"
            end
            if fr and fg and fb then
              fr, fg, fb = tonumber(fr, 16), tonumber(fg, 16), tonumber(fb, 16)
            end
            if br and bg and bb and ba  then
              ba, br, bg, bb = tonumber(ba, 16), tonumber(br, 16), tonumber(bg, 16), tonumber(bb, 16)
            end
          end
          if fr and fg and fb then
            color.fg = { fr, fg, fb }
          end
          ba = ba or 255
          if br and bg and bb and ba then
            color.bg = { br, bg, bb, ba }
          end

          -- if the colour failed to match anything, then what we captured in <> wasn't a colour -
          -- pass it into the text stream then
          t[#t + 1] = ((fr or br) and color or c)
        elseif style == 'Color' then
          if c == "<reset>" or c == "<r>" then
            t[#t + 1] = "\27reset"
          elseif c == "<b>" then
            t[#t + 1] = "\27bold"
          elseif c == "</b>" then
            t[#t + 1] = "\27boldoff"
          elseif c == "<i>" then
            t[#t + 1] = "\27italics"
          elseif c == "</i>" then
            t[#t + 1] = "\27italicsoff"
          elseif c == "<u>" then
            t[#t + 1] = "\27underline"
          elseif c == "</u>" then
            t[#t + 1] = "\27underlineoff"
          elseif c == "<s>" then
            t[#t + 1] = "\27strikethrough"
          elseif c == "</s>" then
            t[#t + 1] = "\27strikethroughoff"
          elseif c == "<o>" then
            t[#t + 1] = "\27overline"
          elseif c == "</o>" then
            t[#t + 1] = "\27overlineoff"
          else
            local fcolor, bcolor = c:match("^<([%w_]+)>$")
            if not fcolor then
              fcolor, bcolor = capturePattern:match(c)
            end
            local color = {}
            if fcolor and color_table[fcolor] then
              color.fg = color_table[fcolor]
            end
            if bcolor and color_table[bcolor] then
              color.bg = color_table[bcolor]
            end
            if color.fg or color.bg then
              t[#t + 1] = color
            else
              t[#t + 1] = c
            end
          end
        end
      end
    end
    return t
  end,
}

-- internal function which takes a processed echo table and a table of 'default'
-- formatting options and returns it as an html string. used by xEcho for Label
-- outputs and the html output for c/d/hecho2html functions.
local processedEchoToHTML = function(t, reset)
  reset = reset or {
    background = { 0, 0, 0 },
    bold = false,
    foreground = { 255, 255, 255 },
    italic = false,
    overline = false,
    reverse = false,
    strikeout = false,
    underline = false
  }
  local format = table.deepcopy(reset)
  local parts = { getHTMLformat(format) }
  for i,v in ipairs(t) do
    local formatChanged = false
    if type(v) == "table" then
      if v.fg then
        format.foreground = {v.fg[1], v.fg[2], v.fg[3]}
        formatChanged = true
      end
      if v.bg then
        format.background = {v.bg[1], v.bg[2], v.bg[3]}
        formatChanged = true
      end
    elseif v == "\27bold" then
      format.bold = true
      formatChanged = true
    elseif v == "\27boldoff" then
      format.bold = false
      formatChanged = true
    elseif v == "\27italics" then
      format.italic = true
      formatChanged = true
    elseif v == "\27italicsoff" then
      format.italic = false
      formatChanged = true
    elseif v == "\27underline" then
      format.underline = true
      formatChanged = true
    elseif v == "\27underlineoff" then
      format.underline = false
      formatChanged = true
    elseif v == "\27strikethrough" then
      format.strikeout = true
      formatChanged = true
    elseif v == "\27strikethroughoff" then
      format.strikeout = false
      formatChanged = true
    elseif v == "\27overline" then
      format.overline = true
      formatChanged = true
    elseif v == "\27overlineoff" then
      format.overline = false
      formatChanged = true
    elseif v == "\27reset" then
      format = table.deepcopy(reset)
      formatChanged = true
    end
    parts[i + 1] = formatChanged and getHTMLformat(format) or v
  end
  return table.concat(parts)
end

-- resetFormat() turns silencing off, which a write inside setSilenced(true) must keep
local function resetFormatKeepingSilence(window)
  local silenced = getSilenced(window)
  local reset, resetError = resetFormat(window)
  if silenced then
    setSilenced(window, true)
  end
  return reset, resetError
end

--- Generic color echo and insert function (allowing hecho, decho, cecho, hinsertText, dinsertText and cinsertText).
---
--- @param style Hex, Decimal or Color
--- @param func name of the function to write with: echo, insertText, echoLink, insertLink, echoPopup or insertPopup
--- @param win windowName optional
--- @param str text with embedded color information
--- @return true, or nil and an error message if the window does not exist or a label is asked for anything but echo
---
--- @see cecho
--- @see decho
--- @see hecho
--- @see cinsertText
--- @see dinsertText
--- @see hinsertText
function xEcho(style, func, ...)
  local publicName = style:sub(1, 1):lower() .. func
  local arg1, arg2 = ...
  if type(arg1) ~= 'string' then
    error(publicName .. ': bad argument #1, string expected, got '..type(arg1)..'!)')
  end

  local win, str, cmd, hint, fmt
  local windowLeftOut = false
  local plain = func == "echo" or func == "insertText"
  if not plain and string.find(func, "Link") then
    local args = { ... }
    local n = #args
    if n < 3 then
      error(publicName .. ': Insufficient arguments, usage: ([window, ] string, command, hint)')
    elseif n == 3 then
      str, cmd, hint = ...
      windowLeftOut = true
    elseif n == 4 and type(args[4]) == 'boolean' then
      str, cmd, hint, fmt = ...
      windowLeftOut = true
    elseif n >= 4 and type(args[4]) == 'string' then
      win, str, cmd, hint, fmt = ...
    else
      error(publicName .. ': Improper arguments, usage: ([window, ] string, command, hint)')
    end
  elseif not plain and string.find(func, "Popup") then
    local args = { ... }
    local n = #args
    if n < 3 then
      error(publicName .. ': Insufficient arguments, usage: ([window, ] string, {commands}, {hints})')
    elseif n == 3 then
      str, cmd, hint = ...
      windowLeftOut = true
    elseif n == 4 and type(args[4]) == 'boolean' then
      str, cmd, hint, fmt = ...
      windowLeftOut = true
    elseif n >= 4 and type(args[4]) == 'table' then
      win, str, cmd, hint, fmt = ...
    else
      error(publicName .. ': Improper arguments, usage: ([window, ] string, {commands}, {hints})')
    end

  else
    if arg1 and arg2 and arg1 ~= "main" then
      win, str = arg1, arg2
    elseif arg1 and arg2 and arg1 == "main" then
      str = arg2
    else
      str = arg1
    end
  end
  win = win or "main"

  if win ~= "main" and windowType(win) == "label" then
    str = str:gsub("\n", "<br>")
    local t = _Echos.Process(str, style)
    if func ~= "echo" then
      return nil, "you cannot use echoLink, echoPopup, or insertText with Labels"
    end
    local reset = getLabelFormat(win)
    local result = processedEchoToHTML(t, reset)
    return echo(win, result)
  else
    local reset, resetError = resetFormatKeepingSilence(win)
    if not reset then
      return nil, resetError
    end
    local t = _Echos.Process(str, style)
    for _, v in ipairs(t) do
      if type(v) == 'table' then
        if v.fg then
          local fr, fg, fb = unpack(v.fg)
          setFgColor(win, fr, fg, fb)
        end
        if v.bg then
          local br, bg, bb, ba = unpack(v.bg)
          ba = ba or 255
          setBgColor(win, br, bg, bb, ba)
        end
      elseif v == "\27bold" then
        setBold(win, true)
      elseif v == "\27boldoff" then
        setBold(win, false)
      elseif v == "\27italics" then
        setItalics(win, true)
      elseif v == "\27italicsoff" then
        setItalics(win, false)
      elseif v == "\27underline" then
        setUnderline(win, true)
      elseif v == "\27underlineoff" then
        setUnderline(win, false)
      elseif v == "\27strikethrough" then
        setStrikeOut(win, true)
      elseif v == "\27strikethroughoff" then
        setStrikeOut(win, false)
      elseif v == "\27overline" then
        setOverline(win, true)
      elseif v == "\27overlineoff" then
        setOverline(win, false)
      elseif v == "\27reset" then
        resetFormatKeepingSilence(win)
      else
        if plain then
          _G[func](win, v)
          if func == 'insertText' then
            moveCursor(win, getColumnNumber(win) + utf16Length(v), getLineNumber(win))
          end
        elseif v ~= "" then
          -- a tag at the start or two tags in a row leave an empty run, which would be a link on no text
          -- if fmt then setUnderline(win, true) end -- not sure if underline is necessary unless asked for
          local ok, err = pcall(_G[func], win, v, cmd, hint, fmt == true)
          if not ok then
            -- named and numbered for the call the script made: the primitive is
            -- always handed a window, which that call may have left out
            if type(err) == "string" and err:sub(1, #func + 1) == func .. ":" then
              err = style:sub(1, 1):lower() .. err
              if windowLeftOut then
                -- covers "bad argument #N" and "bad item #i in table argument #N"
                err = err:gsub("argument #(%d+)", function(position) return "argument #" .. (tonumber(position) - 1) end, 1)
              end
            end
            error(err, 0)
          end
        end
      end
    end
    resetFormatKeepingSilence(win)
    return true
  end
end



--- Echo string with embedded hex color information. <br/><br/>
---
--- Color changes can be made within the string using the format |cFRFGFB,BRBGBB where FR is the foreground red value,
--- FG is the foreground green value, FB is the foreground blue value, BR is the background red value, etc., BRBGBB is optional.
--- |r can be used within the string to reset the colors to default.
---
--- @usage Print red test on green background.
---   <pre>
---   hecho("|cff0000,00ff00test")
---   </pre>
---
--- @see xEcho
--- @see hinsertText
function hecho(...)
  return xEcho("Hex", "echo", ...)
end



--- Echo string with embedded decimal color information. <br/><br/>
---
--- Color changes can be made using the format &lt;FR,FG,FB:BR,BG,BB&gt; where each field is a number from 0 to 255.
--- The background portion can be omitted using &lt;FR,FG,FB&gt; or the foreground portion can be omitted using &lt;:BR,BG,BB&gt;.
---
--- @usage Print red test on green background.
---   <pre>
---   decho("&lt;255,0,0:0,255,0&gt;test")
---   </pre>
---
--- @see xEcho
--- @see dinsertText
function decho(...)
  return xEcho("Decimal", "echo", ...)
end



--- Echo string with embedded color name information.
---
--- @usage Consider following example:
---   <pre>
---   cecho("&lt;green&gt;green text &lt;blue&gt;blue text &lt;red&gt;red text")
---   </pre>
---
--- @see xEcho
--- @see cinsertText
function cecho(...)
  return xEcho("Color", "echo", ...)
end


-- Builds a function that writes one text to the main console with setSilenced() on, then puts
-- silencing back as it was, even when the write raises an error
local function silentWriter(name, write)
  return function(...)
    local count = select("#", ...)
    if count ~= 1 then
      error(string.format("%s: exactly one argument expected, got %d!", name, count), 2)
    end
    local text = ...
    if type(text) == "number" then
      text = tostring(text)
    elseif type(text) ~= "string" then
      error(string.format("%s: bad argument #1 type (text as string expected, got %s!)", name, type(text)), 2)
    end
    -- setSilenced() also changes the selection, which is not what is being written, and an event
    -- handler the write runs can make a new one
    deselect()
    local wasSilenced = getSilenced()
    setSilenced(true)
    local ok, err = pcall(_G[write], text)
    deselect()
    setSilenced(wasSilenced)
    if not ok then
      error(err, 0)
    end
    return true
  end
end

--- Echoes text to the main console without a screen reader announcement, keeping the text in the buffer.
--- Clears the main console's selection, as cecho() does.
--- @param text string or number to display; accepts exactly one argument
--- @return true
--- @see setSilenced
silentEcho = silentWriter("silentEcho", "echo")

--- cecho() to the main console without a screen reader announcement, keeping the text in the buffer.
--- @param text string or number to display; accepts exactly one argument
--- @return true
--- @see silentEcho
silentCecho = silentWriter("silentCecho", "cecho")

--- decho() to the main console without a screen reader announcement, keeping the text in the buffer.
--- @param text string or number to display; accepts exactly one argument
--- @return true
--- @see silentEcho
silentDecho = silentWriter("silentDecho", "decho")

--- hecho() to the main console without a screen reader announcement, keeping the text in the buffer.
--- @param text string or number to display; accepts exactly one argument
--- @return true
--- @see silentEcho
silentHecho = silentWriter("silentHecho", "hecho")


--- Inserts string with embedded hex color information.
---
--- @see xEcho
--- @see hecho
function hinsertText(...)
  return xEcho("Hex", "insertText", ...)
end


--- Inserts string with embedded decimal color information.
---
--- @see xEcho
--- @see decho
function dinsertText(...)
  return xEcho("Decimal", "insertText", ...)
end


--- Inserts string with embedded color name information.
---
--- @see xEcho
--- @see cecho
function cinsertText(...)
  return xEcho("Color", "insertText", ...)
end


--- Echos a link with embedded hex color information.
---
--- @usage hechoLink([window, ] string, command, hint)
---
--- @see xEcho
--- @see hecho
function hechoLink(...)
  return xEcho("Hex", "echoLink", ...)
end


--- Echos a link with embedded decimal color information.
---
--- @usage dechoLink([window, ] string, command, hint)
---
--- @see xEcho
--- @see decho
function dechoLink(...)
  return xEcho("Decimal", "echoLink", ...)
end


--- Echos a link with embedded color name information.
---
--- @usage cechoLink([window, ] string, command, hint)
---
--- @see xEcho
--- @see cecho
function cechoLink(...)
  return xEcho("Color", "echoLink", ...)
end

--- Inserts a link with embedded color name information at the current position
---
--- @usage cinsertLink([window, ] string, command, hint)
---
--- @see xEcho
--- @see cecho
function cinsertLink(...)
  return xEcho("Color", "insertLink", ...)
end

--- Inserts a link with embedded decimal color information at the current position
---
--- @usage dinsertLink([window, ] string, command, hint)
---
--- @see xEcho
--- @see decho
function dinsertLink(...)
  return xEcho("Decimal", "insertLink", ...)
end

--- Inserts a link with embedded hex color information at the current position
---
--- @usage hinsertLink([window, ] string, command, hint)
---
--- @see xEcho
--- @see hecho
function hinsertLink(...)
  return xEcho("Hex", "insertLink", ...)
end

--- Echos a popup with embedded color name information.
---
--- @usage cechoPopup([window, ] string, {commands}, {hints})
---
--- @see xEcho
--- @see cecho
function cechoPopup(...)
  return xEcho("Color", "echoPopup", ...)
end

--- Echos a popup with embedded color name information.
---
--- @usage dechoPopup([window, ] string, {commands}, {hints})
---
--- @see xEcho
--- @see decho
function dechoPopup(...)
  return xEcho("Decimal", "echoPopup", ...)
end

--- Echos a popup with embedded hex color information.
---
--- @usage hechoPopup([window, ] string, {commands}, {hints})
---
--- @see xEcho
--- @see hecho
function hechoPopup(...)
  return xEcho("Hex", "echoPopup", ...)
end

--- Echos a popup with embedded color name information.
---
--- @usage cinsertPopup([window, ] string, {commands}, {hints})
---
--- @see xEcho
--- @see cecho
function cinsertPopup(...)
  return xEcho("Color", "insertPopup", ...)
end

--- Echos a popup with embedded decimal color information.
---
--- @usage dinsertPopup([window, ] string, {commands}, {hints})
---
--- @see xEcho
--- @see decho
function dinsertPopup(...)
  return xEcho("Decimal", "insertPopup", ...)
end

--- Echos a popup with embedded hex color information.
---
--- @usage hinsertPopup([window, ] string, {commands}, {hints})
---
--- @see xEcho
--- @see hecho
function hinsertPopup(...)
  return xEcho("Hex", "insertPopup", ...)
end


-- Backwards compatibility
checho = cecho

-- table to facilitate converting color names to ansi escapes
local ctable =
{
  black = "0",
  red = "1",
  green = "2",
  yellow = "3",
  blue = "4",
  magenta = "5",
  cyan = "6",
  white = "7",
  light_black = "8",
  light_red = "9",
  light_green = "10",
  light_yellow = "11",
  light_blue = "12",
  light_magenta = "13",
  light_cyan = "14",
  light_white = "15",
  lightBlack = "8",
  lightRed = "9",
  lightGreen = "10",
  lightYellow = "11",
  lightBlue = "12",
  lightMagenta = "13",
  lightCyan = "14",
  lightWhite = "15",
}
for i = 0, 255 do
  local key = tostring(i)
  ctable[key] = key
  ctable["ansi_" .. key] = key
end

-- local lookup table to find ansi escapes for to ansi conversions
local resets = {
  ["r"]     = "\27[0m",
  ["reset"] = "\27[0m",
  ["i"]     = "\27[3m",
  ["/i"]    = "\27[23m",
  ["b"]     = "\27[1m",
  ["/b"]    = "\27[22m",
  ["u"]     = "\27[4m",
  ["/u"]    = "\27[24m",
  ["s"]     = "\27[9m",
  ["/s"]    = "\27[29m",
  ["o"]     = "\27[53m",
  ["/o"]    = "\27[55m"
}

local function colorCodeToAnsi(name, layer, namesOnly)
  if not name or (namesOnly and not color_table[name]) then
    return ""
  end
  local colorNumber = ctable[name]
  if colorNumber then
    return string.format("\27[%d:5:%sm", layer, colorNumber)
  end
  local rgb = color_table[name]
  if rgb then
    return string.format("\27[%d:2::%s:%s:%sm", layer, rgb[1], rgb[2], rgb[3])
  end
  return ""
end

local colorCapturePattern = _Echos.Patterns.Color[2]
-- converts the inside of a cecho tag to ansi escape sequences, or returns nil when it names no colour
local function colorToAnsi(tag)
  -- as in cecho, a style or reset code only counts as the whole tag
  if resets[tag] then
    return resets[tag]
  end
  local fore, back = colorCapturePattern:match("<" .. tag .. ">")
  -- unlike cecho, <124> and <light_red:blue> take ctable's numbers and extra names; the comma form keeps to cecho's names
  local namesOnly = tag:find(",", 1, true) ~= nil
  local ansi = colorCodeToAnsi(fore, 38, namesOnly) .. colorCodeToAnsi(back, 48, namesOnly)
  return ansi ~= "" and ansi or nil
end

local decimalCapturePattern = _Echos.Patterns.Decimal[2]
-- converts a decho colour tag to ansi escape sequences, or returns nil when decho would print it as text
local function rgbToAnsi(tag)
  local fr, fg, fb, br, bg, bb = decimalCapturePattern:match(tag)
  if not (fr or br) then
    return nil
  end
  local result = ""
  if fr then
    result = string.format("\27[38:2::%s:%s:%sm", fr, fg, fb)
  end
  if br then
    result = string.format("%s\27[48:2::%s:%s:%sm", result, br, bg, bb)
  end
  return result
end

-- converts a 6 digit hex color code to ansi escape sequence
local function hexToAnsi(hexcode)
  local result = ""
  local cols = hexcode:split(",")
  local fore = cols[1]
  local back = cols[2]
  if fore ~= "" then
    local components = {
      tonumber(fore:sub(1,2),16),
      tonumber(fore:sub(3,4),16),
      tonumber(fore:sub(5,6),16)
    }
    result = string.format("%s\27[38:2::%s:%s:%sm", result, components[1] or "0", components[2] or "0", components[3] or "0")
  end
  if back then
    local components = {
      tonumber(back:sub(1,2),16),
      tonumber(back:sub(3,4),16),
      tonumber(back:sub(5,6),16)
    }
    result = string.format("%s\27[48:2::%s:%s:%sm", result, components[1] or "0", components[2] or "0", components[3] or "0")
  end
  return result
end

function cecho2ansi(text)
  assert(type(text) == 'string', 'cecho2ansi: bad argument #1 type (expected string, got '..type(text)..'!)')
  local colorPattern = _Echos.Patterns.Color[1]
  local parts, n = {}, 0
  for str, color in rex.split(text, colorPattern) do
    n = n + 1
    parts[n] = str
    if color then
      n = n + 1
      parts[n] = colorToAnsi(color:match("<(.+)>")) or color
    end
  end
  return table.concat(parts, "", 1, n)
end

--- feedTriggers with cecho style color information.
-- Valid colors are  black,red,green,yellow,blue,magenta,cyan,white and light_* versions of same
-- Can also pass in a number between 0 and 255 to use the expanded ansi 255 colors. IE <124> will set foreground to the color ANSI124
-- Will also take ansi colors as ansi_#, IE <ansi_124>
-- Reset using <r> or <reset>
--@param text the text to pump into feedTriggers
--@see cecho
--@see cinsertText
function cfeedTriggers(text)
  assert(type(text) == 'string', 'cfeedTriggers: bad argument #1 type (expected string, got '..type(text)..'!)')
  feedTriggers(cecho2ansi(text) .. "\n")
  echo("")
end

--- Returns a string with decho style color codes converted to ANSI color
-- IE <128,0,0> for red, <0,128,0> for green, <0,128,0:128,0,0> for green on red background.
-- <r> to reset
--@param text the text to convert to ansi colors
--@see decho
--@see dinsertText
function decho2ansi(text)
  assert(type(text) == 'string', 'decho2ansi: bad argument #1 type (expected string, got '..type(text)..'!)')
  local colorPattern = _Echos.Patterns.Decimal[1]
  local parts, n = {}, 0
  for str, color, res in rex.split(text, colorPattern) do
    n = n + 1
    parts[n] = str
    if color then
      n = n + 1
      parts[n] = rgbToAnsi(color) or color
    end
    if res then
      n = n + 1
      -- concatenated so that a tag with no ANSI equivalent, like </r>, still errors here
      parts[n] = resets[res] .. ""
    end
  end
  return table.concat(parts, "", 1, n)
end

--- feedTriggers with decho style color information.
-- IE <128,0,0> for red, <0,128,0> for green, <0,128,0:128,0,0> for green on red background.
-- <r> to reset
--@param text the text to pump into feedTriggers
--@see decho
--@see dinsertText
function dfeedTriggers(text)
  assert(type(text) == 'string', 'dfeedTriggers: bad argument #1 type (expected string, got '..type(text)..'!)')
  feedTriggers(decho2ansi(text) .. "\n")
  echo("")
end

--- turn hecho style color information into an ANSI color string
-- IE #800000 for red, #008000 for green, #008000,800000 for green on red background
-- #r to reset
--@param text the text convert to ansi colors
--@see hecho
--@see hinsertText
function hecho2ansi(text)
  assert(type(text) == 'string', 'hecho2ansi: bad argument #1 type (expected string, got '..type(text)..'!)')
  local colorPattern = _Echos.Patterns.Hex[1]
  local parts, n = {}, 0
  for str, color, res in rex.split(text, colorPattern) do
    n = n + 1
    parts[n] = str
    if color then
      n = n + 1
      local first = color:sub(1, 1)
      if first == "#" or first == "|" then
        parts[n] = hexToAnsi(color:gsub("^|c", "#"):sub(2, -1))
      else
        -- the pattern also matches bare and backslash-escaped hex digits, which hecho shows as text
        parts[n] = first == "\\" and color:sub(2) or color
      end
    end
    if res then
      n = n + 1
      -- concatenated so that a tag with no ANSI equivalent, like </r>, still errors here
      parts[n] = resets[res] .. ""
    end
  end
  return table.concat(parts, "", 1, n)
end

--- feedTriggers with hecho style color information.
-- IE #800000 for red, #008000 for green, #008000,800000 for green on red background
-- #r to reset
--@param text the text to pump into feedTriggers
--@see hecho
--@see hinsertText
function hfeedTriggers(text)
  assert(type(text) == 'string', 'hfeedTriggers: bad argument #1 type (expected string, got '..type(text)..'!)')

  feedTriggers(hecho2ansi(text) .. "\n")
  echo("")
end

-- lets replace() take keepcolor without a window name, and refuse an empty selection
do
  local oldreplace = replace
  function replace(arg1, arg2, arg3)
    local windowname, text, keepcolor = "main", nil, false

    if arg1 and arg2 and arg3 ~= nil then
      windowname, text, keepcolor = arg1, arg2, arg3
    elseif arg1 and type(arg2) == "string" then
      windowname, text = arg1, arg2
    elseif arg1 and type(arg2) == "boolean" then
      text, keepcolor = arg1, arg2
    else
      text = arg1
    end

    local selected, start, length = getSelection(windowname)
    if selected == "" and start == 0 and length == 0 then
      return nil, "replace: nothing is selected to be replaced. Did selectString return -1?"
    end
    text = text or ""

    return oldreplace(windowname, text, keepcolor)
  end
end


-- function for converting a color formatted string to 'plaintext' string
local function x2string(text, style)
  local ttbl = _Echos.Process(text, style)
  local parts, n = {}, 0
  for _, val in ipairs(ttbl) do
    -- 27 is the "\27" that starts every control token
    if type(val) == "string" and val:byte(1) ~= 27 then
      n = n + 1
      parts[n] = val
    end
  end
  return table.concat(parts, "", 1, n)
end

-- function to convert a cecho formatted string to a nonformatted string
function cecho2string(text)
  assert(type(text) == 'string', 'cecho2string: bad argument #1 type (expected string, got '..type(text)..'!)')
  return x2string(text, "Color")
end

-- function to convert a decho formatted string to a nonformatted string
function decho2string(text)
  assert(type(text) == 'string', 'decho2string: bad argument #1 type (expected string, got '..type(text)..'!)')
  return x2string(text, "Decimal")
end

-- function to convert a hecho formatted string to a nonformatted string
function hecho2string(text)
  assert(type(text) == 'string', 'hecho2string: bad argument #1 type (expected string, got '..type(text)..'!)')
  return x2string(text, "Hex")
end

-- captures an SGR, an MXP line mode, a cursor forward, a line ending or a run of text; the uncaptured
-- alternatives are dropped: a string sequence, any other CSI, a charset, ESC 7/8/c/\, a stray ESC
local ansiTokenPattern = rex.new("\\e\\[([0-9:;]*)m|(\\e\\[[0-9:;]*z)|\\e\\[([0-9]+)C"
  .. "|\\e[\\]PX^_](?:[^\\a\\e\\n\\x04\\xff]++|\\e(?!\\\\))*+(?:\\a|\\e\\\\)?|\\e\\[[\\x20-\\x3F]*[\\x40-\\x7E]?|\\e[()*+][\\x30-\\x7E]?|\\e[78c\\\\]|\\e"
  .. "|([\\n\\r\\x04\\xff])|([^\\e\\n\\r\\x04\\xff]+)")
-- TBuffer's widest line; as there, a cursor forward stops at its last column
local ansiLineWidth = 1000

local function convertAnsi(text, onSgr, onMxp, onCursorForward)
  local column = 0
  return (rex.gsub(text, ansiTokenPattern, function(sgr, mxp, cursorForward, lineEnding, plain)
    if plain then
      column = (column + (utf8.len(plain) or #plain)) % ansiLineWidth
      return nil
    elseif lineEnding then
      column = 0
      return nil
    elseif sgr then
      return onSgr(sgr)
    elseif mxp then
      return onMxp(mxp)
    elseif cursorForward then
      local requested = tonumber(cursorForward)
      -- TBuffer ignores a count that does not fit an int
      if requested > 2147483647 then
        return ""
      end
      local spaces = math.max(0, math.min(requested, ansiLineWidth - 1 - column))
      column = column + spaces
      return onCursorForward(spaces)
    end
    return ""
  end))
end

local function dropAnsiToken()
  return ""
end

local function ansiSpaces(count)
  return string.rep(" ", count)
end

-- function for converting a raw ANSI string into plain strings
function ansi2string(text)
  assert(type(text) == 'string', 'ansi2string: bad argument #1 type (expected string, got '..type(text)..'!)')
  return convertAnsi(text, dropAnsiToken, dropAnsiToken, ansiSpaces)
end

local ansiColorNames = {}
for index = 0, 255 do
  ansiColorNames[index] = string.format("ansi_%03d", index)
end
local basicColourNames, brightColourNames = {}, {}
for index = 0, 7 do
  basicColourNames[index] = ansiColorNames[index]
  brightColourNames[index] = ansiColorNames[index + 8]
end

-- given an xterm256 index, returns an rgb string for decho use
local function convertindex(tag)
  local name = ansiColorNames[tag] or string.format("ansi_%03d", tag)
  return color_table[name] or false
end

-- a field left empty or out, as in 38;2;;5m or 38;2m, counts as 0
local function rgbComponent(field)
  return tonumber(field) or 0
end

-- function for converting a raw ANSI string into something decho can process
-- italics and underline not currently supported since decho doesn't support them
-- bold is emulated so it is supported, up to an extent
function ansi2decho(text, ansi_default_color)
  assert(type(text) == 'string', 'ansi2decho: bad argument #1 type (expected string, got '..type(text)..'!)')
  local lastColour = ansi_default_color
  local namesToUse = basicColourNames
  local decorations = {}
  -- the colours in effect, carried across sequences so 39 and 49 can restore the other one
  local currentFg, currentBg

  -- match each set of ansi tags, ie [0;36;40m and convert to decho equivalent.
  -- this works since both ansi colours and echo don't need closing tags and map to each other
  local result = convertAnsi(text, function(s)
    local output = {} -- assemble the output into this table

    local delim = ";"
    if s:find(":") then delim = ":" end
    local t = string.split(s, delim) -- split the codes into an indexed table

    -- since fg/bg can come in different order and we need them as fg:bg for decho, collect
    -- the data first, then assemble it in the order we need at the end
    local fg, bg
    local i = 1
    local floor = math.floor

    while i <= #t do
      local code = t[i]
      local formatCodeHandled = false

      if code == '0' or code == '00' or code == '' then
        -- reset attributes
        output[#output + 1] = "<r>"
        decorations = {}
        fg, bg = nil, nil
        currentFg, currentBg = nil, nil
        namesToUse = basicColourNames
        lastColour = ansi_default_color
      elseif code == "39" or code == "49" then
        -- decho can only return to the default colours together, so reset both and restore the other
        local foreground = code == "39"
        -- like 0, a 39 falls through below to take on ansi_default_color
        formatCodeHandled = not foreground
        if foreground then
          fg = nil
          lastColour = ansi_default_color
        else
          bg = nil
        end
        if foreground and currentFg or not foreground and currentBg then
          output[#output + 1] = "<r>"
          for _, tag in ipairs({"i", "u", "s", "o"}) do
            if decorations[tag] then
              output[#output + 1] = "<" .. tag .. ">"
            end
          end
          if foreground then
            currentFg, bg = nil, bg or currentBg
          else
            currentBg, fg = nil, fg or currentFg
          end
        end
      elseif code == "1" then
        -- light or bold
        namesToUse = brightColourNames
      elseif code == "22" then
        -- not light or bold
        namesToUse = basicColourNames
      elseif code == "3" then
        formatCodeHandled = true
        output[#output+1] = "<i>"
        decorations.i = true
      elseif code == "23" then
        -- turn off italics
        formatCodeHandled = true
        output[#output+1] = "</i>"
        decorations.i = nil
      elseif code == "4" then
        -- underline
        formatCodeHandled = true
        output[#output+1] = "<u>"
        decorations.u = true
      elseif code == "24" then
        -- turn off underline
        formatCodeHandled = true
        output[#output+1] = "</u>"
        decorations.u = nil
      elseif code == "9" then
        -- strikethrough
        formatCodeHandled = true
        output[#output+1] = "<s>"
        decorations.s = true
      elseif code == "29" then
        -- turn off strikethrough
        formatCodeHandled = true
        output[#output+1] = "</s>"
        decorations.s = nil
      elseif code == "53" then
        -- turn on overline
        formatCodeHandled = true
        output[#output+1] = "<o>"
        decorations.o = true
      elseif code == "55" then
        -- turn off overline
        formatCodeHandled = true
        output[#output+1] = "</o>"
        decorations.o = nil
      else
        formatCodeHandled = true
        local layerCode = floor(code / 10)  -- extract the "layer": 3 is fore
        --                      4 is back
        local cmd = code - (layerCode * 10) -- extract the actual "command"
        -- 0-7 is a colour, 8 is xterm256
        local colour = nil
        local cutShort = false

        if cmd == 8 and t[i + 1] == '5' then
          -- xterm256, colour indexed
          local index = tonumber(t[i + 2])
          cutShort = index == nil
          colour = index and convertindex(index)
          i = i + 2

        elseif cmd == 8 and t[i + 1] == '2' then
          -- xterm256, rgb
          if delim == ";" then
            colour = { rgbComponent(t[i + 2]), rgbComponent(t[i + 3]), rgbComponent(t[i + 4]) }
            i = i + 4
          elseif delim == ":" then
            colour = { rgbComponent(t[i + 3]), rgbComponent(t[i + 4]), rgbComponent(t[i + 5]) }
            i = i + 5
          end
        elseif layerCode == 9 or layerCode == 10 then
          --light colours
          colour = color_table[brightColourNames[cmd]]
        elseif layerCode == 4 then
          -- background colours know no "bright" for
          colour = color_table[basicColourNames[cmd]]  -- mudlet
        else -- usual ANSI colour index
          colour = color_table[namesToUse[cmd]]
        end

        if cutShort then
          -- a sequence cut short, like 38;5m, names no colour, so nothing changes
        elseif layerCode == 3 or layerCode == 9 then
          fg = colour
          lastColour = cmd
        elseif layerCode == 4 or layerCode == 10 then
          bg = colour
        end
      end

      -- If formatCodeHandled is false it means that we've encountered a SGBR
      -- code such as 'bold' or 'dim'.
      -- In those cases, if there's a previous color, we are supposed to
      -- modify it
      -- only the eight basic colours have a bright form: after an xterm256 or
      -- rgb foreground lastColour is 8, and that colour stays as it is
      if not formatCodeHandled then
        fg = color_table[namesToUse[lastColour]] or fg
      end

      i = i + 1
    end

    currentFg, currentBg = fg or currentFg, bg or currentBg

    -- assemble and return the data
    if fg or bg then
      output[#output + 1] = '<'

      if fg then
        output[#output + 1] = table.concat(fg, ",")
      end

      if bg then
        output[#output + 1] = ':'
        output[#output + 1] = table.concat(bg, ",")
      end
      output[#output + 1] = '>'
    end

    return table.concat(output)
  end, function() end, function(count)
    -- the console draws these spaces in the background colour, so no line through or under them shows
    local closing, opening = {}, {}
    for _, tag in ipairs({"u", "s", "o"}) do
      if decorations[tag] then
        closing[#closing + 1] = "</" .. tag .. ">"
        opening[#opening + 1] = "<" .. tag .. ">"
      end
    end
    return count > 0 and table.concat(closing) .. string.rep(" ", count) .. table.concat(opening) or ""
  end)

  return result, lastColour
end

--- Form of setFgColor that accepts a hex color string instead of decimal values
--- @param windowName Optional name of the window to use the function on
--- @param colorString hex string for the color to use
--- @return what setFgColor() answers: true, or nil and an error message for a window that does not exist
function setHexFgColor(windowName, colorString)
  assert(type(windowName) == 'string', 'setHexFgColor: bad argument #1 type (expected string, got '..type(windowName)..'!)')

  local win = colorString and windowName
  local col = colorString or windowName

  if win == "main" then
    win = nil
  end

  if type(col) ~= "string" or not col:match("^%x%x%x%x%x%x$") then
    error("setHexFgColor needs a 6 digit hex color code.")
  end

  local colTable = {
    r = tonumber(col:sub(1, 2), 16),
    g = tonumber(col:sub(3, 4), 16),
    b = tonumber(col:sub(5, 6), 16)
  }

  if win then
    return setFgColor(win, colTable.r, colTable.g, colTable.b)
  end
  return setFgColor(colTable.r, colTable.g, colTable.b)
end

--- Form of setBgColor that accepts a hex color string instead of decimal values
--- @param windowName Optional name of the window to use the function on
--- @param colorString hex string for the color to use
--- @return what setBgColor() answers: true, or nil and an error message for a window that does not exist
function setHexBgColor(windowName, colorString)
  assert(type(windowName) == 'string', 'setHexBgColor: bad argument #1 type (expected string, got '..type(windowName)..'!)')

  local win = colorString and windowName
  local col = colorString or windowName

  if win == "main" then
    win = nil
  end

  if type(col) ~= "string" or not col:match("^%x%x%x%x%x%x$") then
    error("setHexBgColor needs a 6 digit hex color code.")
  end

  local colTable = {
    r = tonumber(col:sub(1, 2), 16),
    g = tonumber(col:sub(3, 4), 16),
    b = tonumber(col:sub(5, 6), 16)
  }

  if win then
    return setBgColor(win, colTable.r, colTable.g, colTable.b)
  end
  return setBgColor(colTable.r, colTable.g, colTable.b)
end



local insertFuncs = {[echo] = insertText, [cecho] = cinsertText, [decho] = dinsertText, [hecho] = hinsertText}
--- Suffixes text at the end of the current line when used in a trigger.
---
--- @see prefix
function suffix(what, func, fgc, bgc, window)
  assert(type(what) == 'string', 'suffix: bad argument #1 type (expected string, got '..type(what)..'!)')
  window = window or "main"
  func = insertFuncs[func] or func or insertText
  local length = utf16Length(getCurrentLine(window))
  moveCursor(window, length, getLineNumber(window))
  -- fg()/bg() also repaint whatever is selected in the window, so drop any
  -- live selection first - only the text being added is meant to be coloured
  deselect(window)
  if fgc then fg(window,fgc) end
  if bgc then bg(window,bgc) end
  func(window,what)
  resetFormatKeepingSilence(window)
end



--- Prefixes text at the beginning of the current line when used in a trigger.
---
--- @usage Prefix the hours, minutes and seconds onto our prompt even though Mudlet has a button for that.
---   <pre>
---   prefix(os.date("%H:%M:%S "))
---   </pre>
---
--- @see suffix
function prefix(what, func, fgc, bgc, window)
  assert(type(what) == 'string', 'prefix: bad argument #1 type (expected string, got '..type(what)..'!)')
  window = window or "main"
  func = insertFuncs[func] or func or insertText
  moveCursor(window, 0, getLineNumber(window))
  -- see suffix() - colouring must not leak onto the current selection
  deselect(window)
  if fgc then fg(window,fgc) end
  if bgc then bg(window,bgc) end
  func(window,what)
  resetFormatKeepingSilence(window)
end

--- Moves the cursor in the given window up a specified number of lines
--- @param windowName Optional name of the window to use the function on
--- @param lines Number of lines to move cursor
--- @param keep_horizontal Optional boolean to specify if horizontal position should be retained
function moveCursorUp(window, lines, keep_horizontal)
  if type(window) ~= "string" then lines, window, keep_horizontal = window, "main", lines end
  lines = tonumber(lines) or 1
  if type(keep_horizontal) ~= "boolean" then keep_horizontal = false end
  local curLine = getLineNumber(window)
  if not curLine then return nil, "window does not exist" end
  local x = 0
  if keep_horizontal then x = getColumnNumber(window) end
  moveCursor(window, x, math.max(curLine - lines, 0))
end

--- Moves the cursor in the given window down a specified number of lines
--- @param windowName Optional name of the window to use the function on
--- @param lines Number of lines to move cursor
--- @param keep_horizontal Optional boolean to specify if horizontal position should be retained
function moveCursorDown(window, lines, keep_horizontal)
  if type(window) ~= "string" then lines, window, keep_horizontal = window, "main", lines end
  lines = tonumber(lines) or 1
  if type(keep_horizontal) ~= "boolean" then keep_horizontal = false end
  local curLine = getLineNumber(window)
  if not curLine then return nil, "window does not exist" end
  local x = 0
  if keep_horizontal then x = getColumnNumber(window) end
  moveCursor(window, x, math.min(curLine + lines, getLastLineNumber(window)))
end

-- internal function that handles coloured replace variants
function xReplace(window, text, type, wholeLine)
  if not text then
    text = window
    window = "main"
  end
  local str, start, stop = getSelection(window)
  if not str then
    return nil, start
  end
  local blanked, blankError = replace(window, "")
  -- an empty line selects as "", 0, 0, which replace() cannot tell from no selection
  if not blanked and not wholeLine then
    return nil, (blankError:gsub("^replace:", (type or "") .. "replace:"))
  end
  moveCursor(window, start, getLineNumber(window))
  if type == 'c' then
    return cinsertText(window, text)
  elseif type == 'd' then
    return dinsertText(window, text)
  elseif type == 'h' then
    return hinsertText(window, text)
  else
    return insertText(window, text)
  end
end

--- version of replace function that allows for color, by way of cinsertText
--- @param windowName Optional name of the window to replace on
--- @param text The text to replace the selection with.
function creplace(window, text)
  assert(type(window) == 'string', 'creplace: bad argument #1 type (expected string, got '..type(window)..'!)')
  return xReplace(window, text, 'c')
end

--- version of replaceLine function that allows for color, by way of cinsertText
--- @param windowName Optional name of the window to replace on
--- @param text The text to replace the selection with.
function creplaceLine(window, text)
  assert(type(window) == 'string', 'creplaceLine: bad argument #1 type (expected string, got '..type(window)..'!)')
  -- checked before the line is selected and blanked, which xReplace does first
  assert(text == nil or type(text) == 'string' or type(text) == 'number', 'creplaceLine: bad argument #2 type (text as string expected, got '..type(text)..'!)')
  if not text then
    selectCurrentLine()
  else
    selectCurrentLine(window)
  end
  return xReplace(window, text, 'c', true)
end

--- version of replace function that allows for color, by way of dinsertText
--- @param windowName Optional name of the window to replace on
--- @param text The text to replace the selection with.
function dreplace(window, text)
  assert(type(window) == 'string', 'dreplace: bad argument #1 type (expected string, got '..type(window)..'!)')
  return xReplace(window, text, 'd')
end

--- version of replaceLine function that allows for color, by way of dinsertText
--- @param windowName Optional name of the window to replace on
--- @param text The text to replace the selection with.
function dreplaceLine(window, text)
  assert(type(window) == 'string', 'dreplaceLine: bad argument #1 type (expected string, got '..type(window)..'!)')
  assert(text == nil or type(text) == 'string' or type(text) == 'number', 'dreplaceLine: bad argument #2 type (text as string expected, got '..type(text)..'!)')
  if not text then
    selectCurrentLine()
  else
    selectCurrentLine(window)
  end
  return xReplace(window, text, 'd', true)
end

--- version of replace function that allows for color, by way of hinsertText
--- @param windowName Optional name of the window to replace on
--- @param text The text to replace the selection with.
function hreplace(window, text)
  assert(type(window) == 'string', 'hreplace: bad argument #1 type (expected string, got '..type(window)..'!)')
  return xReplace(window, text, 'h')
end

--- version of replaceLine function that allows for color, by way of hinsertText
--- @param windowName Optional name of the window to replace on
--- @param text The text to replace the selection with.
function hreplaceLine(window, text)
  assert(type(window) == 'string', 'hreplaceLine: bad argument #1 type (expected string, got '..type(window)..'!)')
  assert(text == nil or type(text) == 'string' or type(text) == 'number', 'hreplaceLine: bad argument #2 type (text as string expected, got '..type(text)..'!)')
  if not text then
    selectCurrentLine()
  else
    selectCurrentLine(window)
  end
  return xReplace(window, text, 'h', true)
end

function resetLabelToolTip(label)
  assert(type(label) == 'string' or type(label) == 'number', 'resetLabelToolTip: bad argument #1 type (label name as string expected, got '..type(label)..'!)')
  return setLabelToolTip(label, "")
end

-- functions to move and resize Map Widget
-- be aware that moving or resizing Map Widget puts the Map Widget in floating state
function moveMapWidget(x, y)
  assert(type(x) == 'number', 'moveMapWidget: bad argument #1 type (x-coordinate as number expected, got '..type(x)..'!)')
  assert(type(y) == 'number', 'moveMapWidget: bad argument #2 type (y-coordinate as number expected, got '..type(y)..'!)')
  openMapWidget(x, y)
end

function resizeMapWidget(width, height)
  assert(type(width) == 'number', 'resizeMapWidget: bad argument #1 type (width as number expected, got '..type(width)..'!)')
  assert(type(height) == 'number', 'resizeMapWidget: bad argument #2 type (height as number expected, got '..type(height)..'!)')
  openMapWidget(-1, -1, width, height)
end

--
-- functions to manipulate room label display and offsets
--
-- get offset of room's label (x,y)
-- @param room Room ID
function getRoomNameOffset(room)
  assert(type(room) == 'number', 'getRoomNameOffset: bad argument #1 type (room ID as number expected, got '..type(room)..'!)')

  local d = getRoomUserData(room, "room.ui_nameOffset")
  if d == nil or d == "" then return 0,0 end
  local split = {}
  -- the minus has to be part of the match: T2DMap parses the same user data with
  -- QString::toDouble(), so a negative offset the renderer honours must read
  -- back negative here too. This still only scrapes numbers out of the string,
  -- so malformed user data reads back as a plausible pair the renderer will not
  -- draw - unchanged by the sign fix
  for w in string.gfind(d, '%-?[%.%d]+') do split[#split+1] = tonumber(w) end
  if #split == 1 then return 0,split[1] end
  if #split >= 2 then return split[1],split[2] end
  return 0,0
end

-- set offset of room's label (x,y)
-- @param room Room ID
-- @param room X shift (positive = to the right)
-- @param room Y shift (positive = down)
function setRoomNameOffset(room, x, y)
  assert(type(room) == 'number', 'setRoomNameOffset: bad argument #1 type (room ID as number expected, got '..type(room)..'!)')
  assert(type(x) == 'number', 'setRoomNameOffset: bad argument #2 type (X shift as number expected, got '..type(x)..'!)')
  assert(type(y) == 'number', 'setRoomNameOffset: bad argument #3 type (y shift as number expected, got '..type(y)..'!)')

  if x == 0 then
    setRoomUserData(room, "room.ui_nameOffset", y)
  else
    setRoomUserData(room, "room.ui_nameOffset", x .. " " .. y)
  end
end

-- show or hide a room's name
-- @param room Room ID
-- @param flag (bool)
function setRoomNameVisible(room, flag)
  assert(type(room) == 'number', 'setRoomNameVisible: bad argument #1 type (room ID as number expected, got '..type(room)..'!)')
  assert(type(flag) == 'boolean', 'setRoomNameVisible: bad argument #2 type (flag as boolean expected, got '..type(flag)..'!)')

  setRoomUserData(room, "room.ui_showName", flag and "1" or "0")
end

--wrapper for createButton
-- createButton is deprecated better use createLabel instead
createButton = createLabel

-- Internal function used by copy2html and copy2decho
local function copy2color(name,win,str,inst)
  local line,err = getCurrentLine(win or "main")
  if err ~= nil then
    win, str, inst = "main", win, str
    line,err = getCurrentLine(win)
    if err ~= nil then
      error(err)
    end
  end

  win = win or "main"
  str = str or line
  inst = inst or 1
  if str == "" then
    -- happens when you try to use copy2decho() on an empty line
    return ""
  end
  local start = selectString(win, str, inst)
  if start < 0 then
    -- happens when the text is not on the current line, which is all selectString() searches
    return ""
  end
  -- the selection's length is in the same UTF-16 units as start, and is what Qt made
  -- of str, so it also holds for a number or for bytes that are not valid UTF-8
  local _, _, len = getSelection(win)
  local style, endspan, r, g, b, rb, gb, bb, ab, cr, cg, cb, crb, cgb, cbb, cab, char, format
  local selectSection, getFgColor, getBgColor, getTextFormat = selectSection, getFgColor, getBgColor, getTextFormat
  local conversions = {
    ["¦"] = "&brvbar;",
    ["×"] = "&times;",
    ["«"] = "&#171;",
    ["»"] = "&raquo;",
    ["<"] = "&lt;",
    [">"] = "&gt;",
    ['"'] = "&quot;",
    ["'"] = "&#39;",
    ["&"] = "&amp;"
  }
  local html = name == "copy2html"
  if html then
    style = "%s<span style=\'color: rgb(%d,%d,%d);background: rgb(%d,%d,%d);'>"
    endspan = "</span>"
  else
    style = "%s<%d,%d,%d:%d,%d,%d%s>"
    endspan = "<r>"
  end
  -- getTextFormat() keys and the decho tags for them, in the order tags are written;
  -- decho has no tag for the other attributes
  local dechoFlags = { { "bold", "b" }, { "italic", "i" }, { "underline", "u" }, { "strikeout", "s" }, { "overline", "o" } }
  local flags, currentFlags = {}, {}
  -- walk the line once, tracking the UTF-16 offset: utf8.sub() would index by
  -- character instead, and rescans the line from its start on every call
  local pieces = {}
  local offset, stop = 0, start + len
  for lineChar in line:gmatch(utf8Char) do
    if offset >= stop then
      break
    end
    if offset >= start then
      if win ~= "main" then
        selectSection(win, offset, 1)
      else
        selectSection(offset, 1)
      end

      char = lineChar
      if html then
        char = conversions[char] or char
        if win ~= "main" then
          r,g,b = getFgColor(win)
          rb,gb,bb = getBgColor(win)
        else
          r,g,b = getFgColor()
          rb,gb,bb = getBgColor()
        end
      else
        if win ~= "main" then
          format = getTextFormat(win)
        else
          format = getTextFormat()
        end
        r,g,b = format.foreground[1], format.foreground[2], format.foreground[3]
        rb,gb,bb,ab = format.background[1], format.background[2], format.background[3], format.backgroundAlpha
        for i, flag in ipairs(dechoFlags) do
          flags[i] = format[flag[1]]
        end
      end

      if r ~= cr or g ~= cg or b ~= cb or rb ~= crb or gb ~= cgb or bb ~= cbb or ab ~= cab then
        cr,cg,cb,crb,cgb,cbb,cab = r,g,b,rb,gb,bb,ab
        if html then
          pieces[#pieces + 1] = string.format(style, #pieces > 0 and endspan or "", r, g, b, rb, gb, bb)
        else
          pieces[#pieces + 1] = string.format(style, #pieces > 0 and endspan or "", r, g, b, rb, gb, bb, (ab and ab ~= 255) and "," .. ab or "")
          -- every colour but the first comes after an <r>, which ends formatting, so restate what is on
          for i, flag in ipairs(dechoFlags) do
            if flags[i] then
              pieces[#pieces + 1] = "<" .. flag[2] .. ">"
            end
            currentFlags[i] = flags[i]
          end
        end
      elseif not html then
        for i, flag in ipairs(dechoFlags) do
          if flags[i] ~= currentFlags[i] then
            pieces[#pieces + 1] = flags[i] and "<" .. flag[2] .. ">" or "</" .. flag[2] .. ">"
            currentFlags[i] = flags[i]
          end
        end
      end
      pieces[#pieces + 1] = char
    end
    offset = offset + utf16Units(lineChar)
  end
  pieces[#pieces + 1] = endspan
  return table.concat(pieces)
end

--- copies text with color information in decho format, keeping bold, italic, underline,
--- strikeout and overline as decho tags and a translucent background's alpha
--- @param win optional, the window to copy from. Defaults to the main window
--- @param str optional, the string to copy. Defaults to copying the entire line
--- @param inst optional, the instance of the string to copy. Defaults to the first instance.
--- @usage to copy matches[2] with color information and echo it to miniconsole "test"
---   <pre>
---   decho("test", copy2decho(matches[2]))
---   </pre>
---
--- @usage to copy the entire line with color information, then echo it to miniconsole "test"
---   <pre>
---   decho("test", copy2decho())
---   </pre>
function copy2decho(win, str, inst)
  return copy2color("copy2decho", win, str, inst)
end

--- copies text with color information in html format, for echoing to a label for instance
--- @param win optional, the window to copy from. Defaults to the main window
--- @param str optional, the string to copy. Defaults to copying the entire line
--- @param inst optional, the instance of the string to copy. Defaults to the first instance.
--- @usage to copy matches[2] with color information and echo it to label "test"
---   <pre>
---   echo("test", copy2html(matches[2]))
---   </pre>
---
--- @usage to copy the entire line with color information, then echo it to label "test"
---   <pre>
---   echo("test", copy2html())
---   </pre>
function copy2html(win, str, inst)
  return copy2color("copy2html", win, str, inst)
end

function resetLabelCursor(name)
  assert(type(name) == 'string', 'resetLabelCursor: bad argument #1 type (name as string expected, got '..type(name)..'!)')
  return setLabelCursor(name, -1)
end

local setLabelCursorLayer = setLabelCursor
function setLabelCursor(labelname, cursorShape)
  if type(cursorShape) == "string" then
    -- a name not in mudlet.cursor goes on as a string, for the C++ layer to refuse once it has checked the label
    cursorShape = mudlet.cursor[cursorShape] or cursorShape
  end
  return setLabelCursorLayer(labelname, cursorShape)
end

mudlet.BgImageMode ={
  ["border"] = 1,
  ["center"] = 2,
  ["tile"]   = 3,
  ["style"]  = 4,
  ["cover"]  = 5,
}

local setConsoleBackgroundImageLayer = setBackgroundImage
function setBackgroundImage(...)
  -- fullWindow, if given, is always the last argument - mode is whatever precedes it
  local modePos = arg.n
  if type(arg[arg.n]) == "boolean" then
    modePos = arg.n - 1
  end
  local mode = arg[modePos]
  if type(mode) == "string" then
    mode = mudlet.BgImageMode[mode] or mode
  end
  arg[modePos] = mode
  return setConsoleBackgroundImageLayer(unpack(arg))
end


--These functions ensure backward compatibility for the setActionCallback functions
--unpack function which also returns the nil values
-- the arg_table (arg) saves the number of arguments in n -> arg_table.n (arg.n)
function unpack_w_nil (arg_table, counter)
  counter = counter or 1
  if counter >= arg_table.n then
    return arg_table[counter]
  end
  return arg_table[counter], unpack_w_nil(arg_table, counter + 1)
end

-- This wrapper gives callback functions the possibility to be used like
-- setCallBackFunction (name,function as string,args)
-- it is used by setLabelCallBack functions and setCmdLineAction
local function setActionCallback(callbackFunc, funcName, name, func, ...)
  if func == nil and funcName ~= "setCmdLineAction" then
    return callbackFunc(name, nil)
  end
  local nr = arg.n + 1
  arg.n = arg.n + 1
  if type(func) == "string" then
    -- chunk named after the user's text so the error is labelled with it rather than the
    -- "return ...(...)" wrapper; Lua reads a leading "=" or "@" as a literal or file name
    local chunkName = func:find("^[=@]") and string.format('=[string "%s"]', func) or func
    local compiled, compileError = loadstring("return "..func.."(...)", chunkName)
    assert(compiled, string.format('<%s: bad argument #2 value (%s)>', funcName, tostring(compileError)))
    func = compiled
  end
  assert(type(func) == 'function', string.format('<%s: bad argument #2 type (function expected, got %s!)>', funcName, type(func)))
  if nr > 1 then
    return callbackFunc(name,
    function(event)
      if not event then
        arg.n = nr - 1
      end
      arg[nr] = event
      func(unpack_w_nil(arg))
    end )
  end
  return callbackFunc(name, func)
end

local callBackFunc = {"setLabelClickCallback", "setLabelDoubleClickCallback", "setLabelReleaseCallback", "setLabelMoveCallback", "setLabelWheelCallback", "setLabelOnEnter", "setLabelOnLeave", "setCmdLineAction"}

for i = 1, #callBackFunc do
  local funcName = callBackFunc[i]
  local callBackFunction = _G[funcName]
  _G[funcName] = function(...) return setActionCallback(callBackFunction, funcName, ...) end
end

function resetUserWindowTitle(windowname)
  assert(type(windowname) == 'string' or type(windowname) == 'number', 'resetUserWindowTitle: bad argument #1 type (name as string expected, got '..type(windowname)..'!)')
  return setUserWindowTitle(windowname, "")
end

function resetMapWindowTitle()
  return setMapWindowTitle("")
end

-- closestColor() answers for whole-number r, g, b, keyed by r * 65536 + g * 256 + b.
-- Equidistant colours are decided by which one pairs() reaches first, so the answers are
-- only reused while color_table still iterates as the same names holding the same
-- values in the same order as the snapshot taken when they were cached.
local closestColorCache, closestColorCacheSize = {}, 0
-- flat list of name, colour, r, g, b per color_table entry in pairs() order; false while
-- color_table holds anything other than tables
local colorTableSnapshot = nil
-- its length, as a missing colour component leaves a hole that # cannot see past
local colorTableSnapshotLength = 0

-- true when the cached answers can be used, retaking the snapshot if color_table changed
local function closestColorCacheUsable()
  local snapshot = colorTableSnapshot
  if snapshot then
    local i = 1
    for name, color in pairs(color_table) do
      if snapshot[i] ~= name or snapshot[i + 1] ~= color or snapshot[i + 2] ~= color[1]
        or snapshot[i + 3] ~= color[2] or snapshot[i + 4] ~= color[3] then
        snapshot = nil
        break
      end
      i = i + 5
    end
    if snapshot and i - 1 == colorTableSnapshotLength then
      return true
    end
  end
  closestColorCache, closestColorCacheSize = {}, 0
  snapshot = {}
  local i = 1
  for name, color in pairs(color_table) do
    if type(color) ~= "table" then
      colorTableSnapshot = false
      return false
    end
    local r, g, b = color[1], color[2], color[3]
    snapshot[i], snapshot[i + 1], snapshot[i + 2], snapshot[i + 3], snapshot[i + 4] = name, color, r, g, b
    i = i + 5
  end
  colorTableSnapshot = snapshot
  colorTableSnapshotLength = i - 1
  return true
end

-- cacheChecked: the caller has already had closestColorCacheUsable() answer true, and
-- nothing could have changed color_table since
local function findClosestColor(cacheChecked, r, g, b)
  local rtype = type(r)
  local rgb
  if rtype == "table" then
    local tmp = r
    if #tmp ~= 3 then
      return nil, f"Could not parse {table.concat(tmp, ',')} into RGB coordinates to look for.\n"
    end
    rgb = {}
    for index,coord in ipairs(tmp) do
      local num = tonumber(coord)
      if not num or num < 0 or num > 255 then
        return nil, f"Could not parse {table.concat(tmp, ',')} into RGB coordinates to look for.\n"
      end
      rgb[index] = num
    end
    if not rgb[3] then
      -- a hole in tmp, which table.concat() refuses just as it always has here
      return nil, f"Could not parse {table.concat(tmp, ',')} into RGB coordinates to look for.\n"
    end
  elseif rtype == "string" and not tonumber(r) then
    if color_table[r] then
      return r
    end
    rgb = {Geyser.Color.parse(r)}
    if rgb[1] == nil then
      return nil, f"Could not parse {r} into a set of RGB coordinates to look for.\n"
    end
  elseif rtype == "number" or tonumber(r) then
    local nr = tonumber(r)
    local ng = tonumber(g)
    local nb = tonumber(b)
    if not nr or not ng or not nb or (nr < 0 or nr > 255) or (ng < 0 or ng > 255) or (nb < 0 or nb > 255) then
      return nil, f"Could not parse {r},{g},{b} into a set of RGB coordinates to look for.\n"
    end
    rgb = {nr,ng,nb}
  else
    return nil, f"Could not parse your parameters into RGB coordinates.\n"
  end
  local sqrt = math.sqrt
  local least_distance = math.huge
  local cname = ""
  local cr, cg, cb = rgb[1], rgb[2], rgb[3]
  if type(cr) == "number" and type(cg) == "number" and type(cb) == "number"
    and cr % 1 == 0 and cg % 1 == 0 and cb % 1 == 0 and cr >= 0 and cr <= 255 and cg >= 0 and cg <= 255
    and cb >= 0 and cb <= 255 and (cacheChecked or closestColorCacheUsable()) then
    local key = (cr * 256 + cg) * 256 + cb
    local cached = closestColorCache[key]
    if cached then
      return cached
    end
    local snapshot = colorTableSnapshot
    for i = 1, colorTableSnapshotLength, 5 do
      local color_distance = sqrt((snapshot[i + 2] - cr) ^ 2 + (snapshot[i + 3] - cg) ^ 2 + (snapshot[i + 4] - cb) ^ 2)
      if color_distance < least_distance then
        least_distance = color_distance
        cname = snapshot[i]
      end
    end
    if closestColorCacheSize >= 4096 then
      closestColorCache, closestColorCacheSize = {}, 0
    end
    closestColorCache[key] = cname
    closestColorCacheSize = closestColorCacheSize + 1
    return cname
  end
  for name, color in pairs(color_table) do
    local color_distance = sqrt((color[1] - cr) ^ 2 + (color[2] - cg) ^ 2 + (color[3] - cb) ^ 2)
    if color_distance < least_distance then
      least_distance = color_distance
      cname = name
    end
  end
  return cname
end

--- This function takes in a color and returns the closest color from color_table. The following all return "ansi_001"
--- closestColor({127,0,0})
--- closestColor(127,0,0)
--- closestColor("#7f0000")
--- closestColor("|c7f0000")
--- closestColor("<127,0,0>")
function closestColor(r,g,b)
  return findClosestColor(false, r, g, b)
end
local builtinClosestColor = closestColor

--[[
The following functions are to allow easily and efficiently converting from
one color echo type to another. So from cecho to decho. decho to hecho.
Also includes an html output option to make html logging of c/d/hecho strings
easy.
--]]

-- lookup tables for formatting strings in c/d/hecho formats
-- table keys chosen to match the ones in _Echos.Patterns
local echoOutputs = {
  Color = {
    ["\27reset"] = "<reset>",
    ["\27bold"] = "<b>",
    ["\27boldoff"] = "</b>",
    ["\27italics"] = "<i>",
    ["\27italicsoff"] = "</i>",
    ["\27underline"] = "<u>",
    ["\27underlineoff"] = "</u>",
    ["\27strikethrough"] = "<s>",
    ["\27strikethroughoff"] = "</s>",
    ["\27overline"] = "<o>",
    ["\27overlineoff"] = "</o>",
  },
  Decimal = {
    ["\27reset"] = "<r>",
    ["\27bold"] = "<b>",
    ["\27boldoff"] = "</b>",
    ["\27italics"] = "<i>",
    ["\27italicsoff"] = "</i>",
    ["\27underline"] = "<u>",
    ["\27underlineoff"] = "</u>",
    ["\27strikethrough"] = "<s>",
    ["\27strikethroughoff"] = "</s>",
    ["\27overline"] = "<o>",
    ["\27overlineoff"] = "</o>",
  },
  Hex = {
    ["\27reset"] = "#r",
    ["\27bold"] = "#b",
    ["\27boldoff"] = "#/b",
    ["\27italics"] = "#i",
    ["\27italicsoff"] = "#/i",
    ["\27underline"] = "#u",
    ["\27underlineoff"] = "#/u",
    ["\27strikethrough"] = "#s",
    ["\27strikethroughoff"] = "#/s",
    ["\27overline"] = "#o",
    ["\27overlineoff"] = "#/o",
  }
}

-- make these items local for easier and swifter use
local echoPatterns = _Echos.Patterns
local echoProcess = _Echos.Process

--- internal function responsible for taking the color information
-- returned as part of the table by _Echos.Process and outputting
-- it for a specific Xecho formatting type.
-- cacheChecked: as for findClosestColor(), and closestColor() is still the one defined above
local function processedColorsToEchoString(colorType, colors, cacheChecked)
  colorType = colorType:lower()
  local result
  if colorType == "hex" then
    local fg,bg = "", ""
    if colors.fg then
      fg = string.format("%02x%02x%02x", clampColorComponent(colors.fg[1]), clampColorComponent(colors.fg[2]), clampColorComponent(colors.fg[3]))
    end
    if colors.bg then
      bg = string.format(",%02x%02x%02x", clampColorComponent(colors.bg[1]), clampColorComponent(colors.bg[2]), clampColorComponent(colors.bg[3]))
    end
    result = string.format("#%s%s", fg, bg)
  elseif colorType == "color" then
    local fg,bg = "",""
    if colors.fg then
      if cacheChecked then
        fg = findClosestColor(true, colors.fg)
      else
        fg = closestColor(colors.fg)
      end
    end
    if colors.bg then
      -- closestColor chokes if you provide an alpha channel for the background
      if cacheChecked then
        bg = ":" .. findClosestColor(true, colors.bg[1], colors.bg[2], colors.bg[3])
      else
        bg = ":" .. closestColor(colors.bg[1], colors.bg[2], colors.bg[3])
      end
    end
    result = string.format("<%s%s>", fg, bg)
  elseif colorType == "decimal" then
    local fg,bg = "", ""
    if colors.fg then
      fg = string.format("%d,%d,%d", unpack(colors.fg))
    end
    if colors.bg then
      bg = string.format(":%d,%d,%d", colors.bg[1], colors.bg[2], colors.bg[3])
    end
    result = string.format("<%s%s>", fg, bg)
  end
  return result
end

-- internal function that powers the c/d/hecho2c/d/hecho/html functions below
-- @tparam string str the formatted color string to transform
-- @tparam string from the type of color formatting that str uses. What you're converting from. 'Color', 'Hex', or 'Decimal'
-- @tparam string to the type of color formatting to output. 'Color', 'Hex', 'Decimal', or 'html'
-- @tparam table resetFormat optional table of default formatting options to use when outputting as html.
local function echoConverter(str, from, to, resetFormat)
  local strType, fromType, toType, resetType = type(str), type(from), type(to), type(resetFormat)
  local errTemplate = "bad argument #{argNum} type ({argName} as string expected, got {argType})"
  local argNum, argName, argType
  local err = false
  if strType ~= "string" then
    argNum = 1
    argName = "str"
    argType = strType
    err = true
  elseif fromType ~= "string" then
    argNum = 2
    argName = "from"
    argType = fromType
    err = true
  elseif toType ~= "string" then
    argNum = 3
    argName = "to"
    argType = toType
    err = true
  elseif resetFormat and resetType ~= "table" then
    argType = resetType
    errTemplate = "bad argument #4 type (optional resetFormat as table of formatting options expected, got {argType})"
    err = true
  end
  if err then
    printError(f(errTemplate), true, true)
  end
  from = from:title()
  if not echoPatterns[from] then
    local msg = "argument #4 (from) must be a valid echo type. Valid types are: " .. table.concat(table.keys(echoPatterns), ",")
    printError(msg, true, true)
  end
  local processed = echoProcess(str, from)
  if to:lower() == "html" then
    return processedEchoToHTML(processed, resetFormat)
  end
  local outputs = echoOutputs[to]
  if not outputs then
    local msg = "argument #3 (to) must be a valid echo type. Valid types are: " .. table.concat(table.keys(echoOutputs), ",")
    printError(msg, true, true)
  end
  local parts = {}
  -- only checked once a colour turns up, and then once for the whole string
  local cacheChecked
  for i, token in ipairs(processed) do
    -- every key of outputs is a "\27..." control token
    local formatter = outputs[token]
    if formatter then
      parts[i] = formatter
    elseif type(token) == "table" then
      if cacheChecked == nil then
        cacheChecked = to == "Color" and closestColor == builtinClosestColor and closestColorCacheUsable()
      end
      parts[i] = processedColorsToEchoString(to, token, cacheChecked)
    else
      parts[i] = token
    end
  end
  return table.concat(parts)
end

-- converts cecho formatted string to html
-- @tparam string str the string you're converting
-- @tparam table resetFormat optional table of default formatting options, as returned by getTextFormat or getLabelFormat
function cecho2html(str, resetFormat)
  assert(type(str) == "string", "cecho2html: bad argument #1 type (string expected, got " .. type(str) .. ")")
  return echoConverter(str, "Color", "html", resetFormat)
end

-- converts cecho formatted string to decho
-- @tparam string str the string you're converting
function cecho2decho(str)
  assert(type(str) == "string", "cecho2decho: bad argument #1 type (string expected, got " .. type(str) .. ")")
  return echoConverter(str, "Color", "Decimal")
end

-- converts cecho formatted string to hecho
-- @tparam string str the string you're converting
function cecho2hecho(str)
  assert(type(str) == "string", "cecho2hecho: bad argument #1 type (string expected, got " .. type(str) .. ")")
  return echoConverter(str, "Color", "Hex")
end

-- converts decho formatted string to hecho
-- @tparam string str the string you're converting
function decho2hecho(str)
  assert(type(str) == "string", "decho2hecho: bad argument #1 type (string expected, got " .. type(str) .. ")")
  return echoConverter(str, "Decimal", "Hex")
end

-- converts decho formatted string to cecho
-- @tparam string str the string you're converting
function decho2cecho(str)
  assert(type(str) == "string", "decho2cecho: bad argument #1 type (string expected, got " .. type(str) .. ")")
  return echoConverter(str, "Decimal", "Color")
end

-- converts decho formatted string to html
-- @tparam string str the string you're converting
-- @tparam table resetFormat optional table of default formatting options, as returned by getTextFormat or getLabelFormat
function decho2html(str, resetFormat)
  assert(type(str) == "string", "decho2html: bad argument #1 type (string expected, got " .. type(str) .. ")")
  return echoConverter(str, "Decimal", "html", resetFormat)
end

-- converts hecho formatted string to decho
-- @tparam string str the string you're converting
function hecho2decho(str)
  assert(type(str) == "string", "hecho2decho: bad argument #1 type (string expected, got " .. type(str) .. ")")
  return echoConverter(str, "Hex", "Decimal")
end

-- converts hecho formatted string to cecho
-- @tparam string str the string you're converting
function hecho2cecho(str)
  assert(type(str) == "string", "hecho2cecho: bad argument #1 type (string expected, got " .. type(str) .. ")")
  return echoConverter(str, "Hex", "Color")
end

-- converts hecho formatted string to html
-- @tparam string str the string you're converting
-- @tparam table resetFormat optional table of default formatting options, as returned by getTextFormat or getLabelFormat
function hecho2html(str, resetFormat)
  assert(type(str) == "string", "hecho2html: bad argument #1 type (string expected, got " .. type(str) .. ")")
  return echoConverter(str, "Hex", "html", resetFormat)
end

--- Selects all occurrences of a string on the current line and calls a function
--- for each match. Optionally operates on a named window.
---
--- @usage Select all occurrences on the main window:
---   <pre>
---   selectAll("hello", function() setBgColor(255, 0, 0) end)
---   </pre>
--- @usage Select all occurrences on a named window:
---   <pre>
---   selectAll("myWindow", "hello", function() setBgColor("myWindow", 255, 0, 0) end)
---   </pre>
---
--- @see selectString
function selectAll(windowName, str, func)
  if not func then
    func = str
    str = windowName
    windowName = nil
  end

  local strType = type(str)
  local funcType = type(func)
  if strType ~= "string" then
    local argNum = windowName and "#2" or "#1"
    printError("selectAll: bad argument " .. argNum .. " type (string expected, got " .. strType .. "!)", true, true)
    return
  elseif funcType ~= "function" then
    local argNum = windowName and "#3" or "#2"
    printError("selectAll: bad argument " .. argNum .. " type (function expected, got " .. funcType .. "!)", true, true)
    return
  end

  local count = 1
  while true do
    local pos, err
    if windowName then
      pos, err = selectString(windowName, str, count)
    else
      pos, err = selectString(str, count)
    end
    if not pos then
      return nil, err
    end
    if pos == -1 then
      return
    end
    func()
    count = count + 1
  end
end

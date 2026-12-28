-- This block must stay first in the file: once a later spec calls
-- openMapWidget(), the widget persists for the rest of the session - only an
-- embedded mapper takes it away again, and no spec makes one - so the
-- pre-widget state becomes unreachable.
describe("Tests map events and menus before the map widget is opened", function()
  it("should return an empty table when nothing is registered yet", function()
    assert.are.same({}, getMapEvents())
    assert.are.same({}, getMapMenus())
  end)

  it("should register and remove a map event before the widget is opened", function()
    assert.is_true(addMapEvent("preWidgetEvent", "myEvent", "", "Pre-widget Event"))

    local events = getMapEvents()
    assert.is_not_nil(events.preWidgetEvent)
    assert.are.equal("myEvent", events.preWidgetEvent["event name"])
    assert.are.equal("Pre-widget Event", events.preWidgetEvent["display name"])

    assert.is_true(removeMapEvent("preWidgetEvent"))
    assert.is_nil(getMapEvents().preWidgetEvent)
  end)

  it("should register and remove a map menu before the widget is opened", function()
    assert.is_true(addMapMenu("PreWidgetMenu"))
    assert.are.equal("top-level", getMapMenus()["PreWidgetMenu"])

    assert.is_true(removeMapMenu("PreWidgetMenu"))
    assert.is_nil(getMapMenus()["PreWidgetMenu"])
  end)

  -- the dock widget itself outlives closeMapWidget(), but a closed one answers
  -- the map window functions exactly as a never-opened profile does, so these
  -- two reach the same branch whether or not an earlier file opened it
  it("should report that there is no map widget to read a title from", function()
    closeMapWidget()
    local title, err = getMapWindowTitle()
    assert.is_nil(title)
    assert.are.equal("no floating/dockable type map window found", err)
  end)

  it("should report that there is no map widget to read a geometry from", function()
    closeMapWidget()
    local x, err = getMapWidgetGeometry()
    assert.is_nil(x)
    assert.are.equal("no floating/dockable type map window found", err)
  end)

  it("should hide and show a built-in map menu item before the widget is opened", function()
    finally(function() showMapMenuItem("setPlayerLocation") end)
    assert.is_true(hideMapMenuItem("setPlayerLocation"))
    assert.are.same({"setPlayerLocation"}, getHiddenMapMenuItems())

    assert.is_true(showMapMenuItem("setPlayerLocation"))
    assert.are.same({}, getHiddenMapMenuItems())
  end)

  it("should retain a registration for when the widget opens later", function()
    assert.is_true(addMapEvent("preWidgetKeptEvent", "myEvent", "", "Kept Event"))
  end)
end)

describe("Tests custom map event and menu functions", function()

  setup(function()
    openMapWidget()
  end)

  after_each(function()
    removeMapEvent("testEvent1")
    removeMapEvent("testEvent2")
    removeMapMenu("TestMenu")
    removeMapMenu("TestSubMenu")
  end)

  describe("Tests that pre-widget registrations survive opening the widget", function()
    it("should still list an event registered before the widget was opened", function()
      local events = getMapEvents()
      assert.is_not_nil(events.preWidgetKeptEvent)
      assert.are.equal("myEvent", events.preWidgetKeptEvent["event name"])
      assert.are.equal("Kept Event", events.preWidgetKeptEvent["display name"])
      removeMapEvent("preWidgetKeptEvent")
    end)
  end)

  describe("Tests addMapEvent and getMapEvents", function()
    it("should add a top-level map event", function()
      addMapEvent("testEvent1", "myEvent", "", "Test Event 1")

      local events = getMapEvents()
      assert.is_not_nil(events.testEvent1)
      assert.are.equal("myEvent", events.testEvent1["event name"])
      assert.are.equal("", events.testEvent1["parent"])
      assert.are.equal("Test Event 1", events.testEvent1["display name"])
    end)

    it("should add a map event under a menu", function()
      addMapMenu("TestMenu")
      addMapEvent("testEvent1", "myEvent", "TestMenu", "Test Event 1")

      local events = getMapEvents()
      assert.is_not_nil(events.testEvent1)
      assert.are.equal("TestMenu", events.testEvent1["parent"])
    end)

    it("should use unique name as display text when not provided", function()
      addMapEvent("testEvent1", "myEvent")

      local events = getMapEvents()
      assert.is_not_nil(events.testEvent1)
      assert.are.equal("testEvent1", events.testEvent1["display name"])
    end)
  end)

  describe("Tests addMapMenu and getMapMenus", function()
    it("should add a top-level menu", function()
      addMapMenu("TestMenu")

      local menus = getMapMenus()
      assert.are.equal("top-level", menus["TestMenu"])
    end)

    it("should add a nested submenu", function()
      addMapMenu("TestMenu")
      addMapMenu("TestSubMenu", "TestMenu")

      local menus = getMapMenus()
      assert.are.equal("top-level", menus["TestMenu"])
      assert.are.equal("TestMenu", menus["TestSubMenu"])
    end)

    it("should key menus by display name by default", function()
      addMapMenu("TestMenu", nil, "Test Display Name")

      local menus = getMapMenus()
      assert.are.equal("top-level", menus["Test Display Name"])
      assert.is_nil(menus["TestMenu"])
    end)

    it("should treat a nil argument like no argument", function()
      addMapMenu("TestMenu")

      local menus = getMapMenus(nil)
      assert.are.equal("top-level", menus["TestMenu"])
    end)

    it("should key menus by unique name when requested", function()
      addMapMenu("TestMenu", nil, "Test Display Name")
      addMapMenu("TestSubMenu", "TestMenu", "Sub Display Name")

      local menus = getMapMenus(true)
      assert.is_table(menus["TestMenu"])
      assert.are.equal("Test Display Name", menus["TestMenu"]["display name"])
      assert.are.equal("top-level", menus["TestMenu"]["parent"])
      assert.is_table(menus["TestSubMenu"])
      assert.are.equal("Sub Display Name", menus["TestSubMenu"]["display name"])
      assert.are.equal("TestMenu", menus["TestSubMenu"]["parent"])
    end)

    it("should let getMapEvents parents be resolved via getMapMenus(true)", function()
      addMapMenu("TestMenu", nil, "Test Display Name")
      addMapEvent("testEvent1", "myEvent", "TestMenu", "Test Event 1")

      local events = getMapEvents()
      local menus = getMapMenus(true)
      assert.is_not_nil(menus[events.testEvent1.parent])
      assert.are.equal("Test Display Name", menus[events.testEvent1.parent]["display name"])
    end)
  end)

  describe("Tests removeMapEvent", function()
    it("should remove an event", function()
      addMapEvent("testEvent1", "myEvent", "", "Test Event 1")
      removeMapEvent("testEvent1")

      local events = getMapEvents()
      assert.is_nil(events.testEvent1)
    end)
  end)

  describe("Tests removeMapMenu", function()
    it("should remove a menu and its children", function()
      addMapMenu("TestMenu")
      addMapMenu("TestSubMenu", "TestMenu")
      removeMapMenu("TestMenu")

      local menus = getMapMenus()
      assert.is_nil(menus["TestMenu"])
      assert.is_nil(menus["TestSubMenu"])
    end)
  end)

end)

-- map menus and events belong to no area, so deleteArea() leaves them behind
describe("Tests map label and map menu refusals on a scratch area", function()
  local areaName = "MapperSpecLabelsAndMenus"
  local area

  setup(function()
    assert.is_true(openMapWidget())
  end)

  before_each(function()
    area = assert(addAreaName(areaName))
  end)

  after_each(function()
    deleteArea(areaName)
    removeMapEvent("MapperSpecOrphanEvent")
    removeMapEvent("MapperSpecOnlyOrphanEvent")
    removeMapMenu("MapperSpecOrphanMenu")
    removeMapMenu("MapperSpecNeverAdded")
  end)

  it("deleteMapLabel returns true, or nil and a message for an area or label it cannot find", function()
    local labelId = createMapLabel(area, "MapperSpecScratchLabel", 0, 0, 0, 255, 255, 255, 0, 0, 0)
    assert.is_true(labelId >= 0, "createMapLabel could not make the label these checks delete")
    local ok, err = deleteMapLabel(990000102, labelId)
    assert.is_nil(ok)
    assert.are.equal("areaID 990000102 does not exist", err)
    ok, err = deleteMapLabel(area, labelId + 1)
    assert.is_nil(ok)
    assert.are.equal(("labelID %d does not exist in area with areaID %d"):format(labelId + 1, area), err)
    assert.is_true(deleteMapLabel(area, labelId))
    ok, err = deleteMapLabel(area, labelId)
    assert.is_nil(ok)
    assert.are.equal(("labelID %d does not exist in area with areaID %d"):format(labelId, area), err)
  end)

  it("deleteMapLabel refuses a negative labelID as getMapLabel does", function()
    local ok, err = deleteMapLabel(area, -1)
    assert.is_nil(ok)
    assert.are.equal("labelID -1 is invalid, it must be zero or greater", err)
  end)

  it("removeMapEvent and removeMapMenu return nil and a message for a name never added", function()
    local ok, err = removeMapEvent("MapperSpecNoSuchEvent")
    assert.is_nil(ok)
    assert.are.equal("map event 'MapperSpecNoSuchEvent' does not exist", err)
    ok, err = removeMapMenu("MapperSpecNoSuchMenu")
    assert.is_nil(ok)
    assert.are.equal("map menu 'MapperSpecNoSuchMenu' does not exist", err)
  end)

  it("removeMapMenu removes what was filed under a parent that was never added", function()
    assert.is_true(addMapMenu("MapperSpecOrphanMenu", "MapperSpecNeverAdded"))
    assert.is_true(addMapEvent("MapperSpecOrphanEvent", "mapperSpecOrphanEvent", "MapperSpecNeverAdded"))
    assert.is_true(removeMapMenu("MapperSpecNeverAdded"))
    assert.is_nil(getMapMenus()["MapperSpecOrphanMenu"])
    assert.is_nil(getMapEvents()["MapperSpecOrphanEvent"])
  end)

  it("removeMapMenu removes an event filed under a parent that was never added, with no menu beside it", function()
    assert.is_true(addMapEvent("MapperSpecOnlyOrphanEvent", "mapperSpecOnlyOrphanEvent", "MapperSpecNeverAdded"))
    assert.is_true(removeMapMenu("MapperSpecNeverAdded"))
    assert.is_nil(getMapEvents()["MapperSpecOnlyOrphanEvent"])
  end)
end)

describe("Tests per-room border functions", function()

  local testRoomId

  setup(function()
    -- Create a test area and room
    local areaId = addAreaName("TestBorderArea")
    testRoomId = createRoomID()
    addRoom(testRoomId)
    setRoomArea(testRoomId, areaId)
    setRoomCoordinates(testRoomId, 0, 0, 0)
  end)

  teardown(function()
    -- Clean up test room and area
    deleteRoom(testRoomId)
    deleteArea("TestBorderArea")
  end)

  describe("Tests setRoomBorderColor", function()
    it("should set border color with RGB", function()
      local result = setRoomBorderColor(testRoomId, 255, 0, 0)
      assert.is_true(result)

      local r, g, b, a = getRoomBorderColor(testRoomId)
      assert.are.equal(255, r)
      assert.are.equal(0, g)
      assert.are.equal(0, b)
      assert.are.equal(255, a) -- default alpha
    end)

    it("should set border color with RGBA", function()
      local result = setRoomBorderColor(testRoomId, 0, 255, 0, 128)
      assert.is_true(result)

      local r, g, b, a = getRoomBorderColor(testRoomId)
      assert.are.equal(0, r)
      assert.are.equal(255, g)
      assert.are.equal(0, b)
      assert.are.equal(128, a)
    end)

    it("should return nil for invalid color values", function()
      local result, err = setRoomBorderColor(testRoomId, 256, 0, 0)
      assert.is_nil(result)
      assert.is_string(err)

      result, err = setRoomBorderColor(testRoomId, -1, 0, 0)
      assert.is_nil(result)
      assert.is_string(err)
    end)

    it("should return nil for invalid room ID", function()
      local result, err = setRoomBorderColor(-999, 255, 0, 0)
      assert.is_nil(result)
      assert.is_string(err)
    end)
  end)

  describe("Tests getRoomBorderColor", function()
    it("should return nil when no custom color is set", function()
      clearRoomBorderColor(testRoomId)
      local result = getRoomBorderColor(testRoomId)
      assert.is_nil(result)
    end)
  end)

  describe("Tests clearRoomBorderColor", function()
    it("should clear the border color", function()
      setRoomBorderColor(testRoomId, 255, 0, 0)
      local result = clearRoomBorderColor(testRoomId)
      assert.is_true(result)
      assert.is_nil(getRoomBorderColor(testRoomId))
    end)
  end)

  describe("Tests setRoomBorderThickness", function()
    it("should set valid thickness", function()
      local result = setRoomBorderThickness(testRoomId, 5)
      assert.is_true(result)
      assert.are.equal(5, getRoomBorderThickness(testRoomId))
    end)

    it("should return nil for thickness below 1", function()
      local result, err = setRoomBorderThickness(testRoomId, 0)
      assert.is_nil(result)
      assert.is_string(err)
    end)

    it("should return nil for thickness above 10", function()
      local result, err = setRoomBorderThickness(testRoomId, 11)
      assert.is_nil(result)
      assert.is_string(err)
    end)
  end)

  describe("Tests getRoomBorderThickness", function()
    it("should return nil when using global default", function()
      clearRoomBorderThickness(testRoomId)
      local result = getRoomBorderThickness(testRoomId)
      assert.is_nil(result)
    end)
  end)

  describe("Tests clearRoomBorderThickness", function()
    it("should clear the thickness", function()
      setRoomBorderThickness(testRoomId, 3)
      local result = clearRoomBorderThickness(testRoomId)
      assert.is_true(result)
      assert.is_nil(getRoomBorderThickness(testRoomId))
    end)
  end)

end)

describe("Tests addRoom", function()

  it("should return true when the room is created", function()
    local roomID = createRoomID()
    assert.is_true(addRoom(roomID))
    deleteRoom(roomID)
  end)

  it("should report the requested areaID when it does not exist", function()
    local roomID = createRoomID()
    local ok, err = addRoom(roomID, 987654)
    assert.is_nil(ok)
    assert.is_string(err)
    assert.is_not_nil(err:find("areaID 987654", 1, true), err)
    -- the room is still created, parked in the default area (-1)
    assert.are.equal(-1, getRoomArea(roomID))
    deleteRoom(roomID)
  end)

  it("refuses a roomID of zero or below", function()
    assert.is_false(addRoom(0))
    assert.is_false(roomExists(0))
    assert.is_false(addRoom(-3))
    assert.is_false(roomExists(-3))
  end)

end)

describe("Tests room function refusals on a scratch area", function()
  local areaName = "MapperSpecRoomRefusals"
  local area

  local function room(x, y, z)
    local id = createRoomID()
    addRoom(id)
    setRoomArea(id, area)
    setRoomCoordinates(id, x, y, z or 0)
    return id
  end

  setup(function()
    assert.is_true(openMapWidget())
  end)

  before_each(function()
    area = addAreaName(areaName)
  end)

  after_each(function()
    deleteArea(areaName)
  end)

  it("room functions return nil and a message for a room that does not exist", function()
    local missing = 990000101
    local expected = ("number %d is not a valid roomID"):format(missing)
    for _, name in ipairs({"getRoomExits", "getRoomEnv", "getRoomWeight", "getRoomHidden", "clearSpecialExits"}) do
      local result, err = _G[name](missing)
      assert.is_nil(result, name)
      assert.are.equal(expected, err, name)
    end
    local locked, err = hasExitLock(missing, "north")
    assert.is_nil(locked)
    assert.are.equal(expected, err)
    local done
    done, err = lockExit(missing, "north", true)
    assert.is_nil(done)
    assert.are.equal(expected, err)
    for _, id in ipairs({missing, 0, -5}) do
      done, err = deleteRoom(id)
      assert.is_nil(done, id)
      assert.are.equal(("number %d is not a valid roomID"):format(id), err, id)
    end
  end)

  it("hasExitLock and lockExit return nil and a message for a direction they do not know", function()
    local id = room(0, 0)
    for _, name in ipairs({"hasExitLock", "lockExit"}) do
      local result, err = _G[name](id, "sideways", true)
      assert.is_nil(result, name)
      assert.are.equal('"sideways" is not a valid direction', err, name)
    end
  end)

  it("lockExit returns true once it has set or cleared an exit lock", function()
    local id = room(0, 0)
    setExit(id, room(0, 1), "n")
    assert.is_true(lockExit(id, "north", true))
    assert.is_true(hasExitLock(id, "north"))
    assert.is_true(lockExit(id, "north", false))
    assert.is_false(hasExitLock(id, "north"))
  end)

  it("hasExitLock and lockExit take the direction spellings setExit takes", function()
    local id = room(0, 0)
    setExit(id, room(0, 1), "North")
    setExit(id, room(1, 0), "in")
    setExit(id, room(-1, 0), "out")
    for _, direction in ipairs({"North", "N", "NORTH"}) do
      assert.is_true(lockExit(id, direction, true), direction)
      assert.is_true(hasExitLock(id, direction), direction)
      assert.is_true(lockExit(id, direction, false), direction)
      assert.is_false(hasExitLock(id, direction), direction)
    end
    for _, pair in ipairs({{"i", "in"}, {"O", "out"}}) do
      assert.is_true(lockExit(id, pair[1], true), pair[1])
      assert.is_true(hasExitLock(id, pair[2]), pair[1])
    end
  end)

  it("getRoomWeight and getRoomHidden with no roomID say the player has no room", function()
    local playerRoom = getPlayerRoom()
    finally(function()
      if playerRoom then
        centerview(playerRoom)
      end
    end)
    local id = room(0, 0)
    assert.is_true(centerview(id))
    assert.is_true(deleteRoom(id))
    local expected = "no roomID provided and the player does not have a valid roomID set"
    for _, name in ipairs({"getRoomWeight", "getRoomHidden"}) do
      local result, err = _G[name]()
      assert.is_nil(result, name)
      assert.are.equal(expected, err, name)
    end
  end)

  it("clearSpecialExits returns true once it has cleared a room's special exits", function()
    local from, to = room(0, 0), room(1, 0)
    assert.is_true(addSpecialExit(from, to, "climb"))
    assert.is_true(clearSpecialExits(from))
    assert.is_nil(next(getSpecialExitsSwap(from)))
  end)
end)

describe("Tests map info functions", function()

  describe("Tests getMapInfo", function()
    it("should return a table with contributor states", function()
      local info = getMapInfo()
      assert.is_table(info)
      -- "Short" is a built-in contributor and should exist
      assert.is_not_nil(info["Short"])
    end)

    it("should reflect enabled/disabled state", function()
      enableMapInfo("Short")
      local info = getMapInfo()
      assert.is_true(info["Short"])

      disableMapInfo("Short")
      info = getMapInfo()
      assert.is_false(info["Short"])

      -- Re-enable for clean state
      enableMapInfo("Short")
    end)
  end)

  describe("Tests enableMapInfo and disableMapInfo", function()
    it("should return nil for non-existent contributor", function()
      local result, err = enableMapInfo("NonExistentContributor")
      assert.is_nil(result)
      assert.is_string(err)
    end)

    it("should return nil for non-existent contributor on disable", function()
      local result, err = disableMapInfo("NonExistentContributor")
      assert.is_nil(result)
      assert.is_string(err)
    end)
  end)

end)

describe("Tests searchRoom", function()

  local testRoomId
  local missingRoomId = 999999999

  setup(function()
    local areaId = addAreaName("TestSearchRoomArea")
    testRoomId = createRoomID()
    addRoom(testRoomId)
    setRoomArea(testRoomId, areaId)
    setRoomName(testRoomId, "SearchRoomSpecRoom")
  end)

  teardown(function()
    deleteRoom(testRoomId)
    deleteArea("TestSearchRoomArea")
  end)

  it("should return the room name for an existing room ID", function()
    local result = searchRoom(testRoomId)
    assert.are.equal("SearchRoomSpecRoom", result)
  end)

  it("should return nil and a message for a non-existent room ID", function()
    assert.is_false(roomExists(missingRoomId))
    local result, err = searchRoom(missingRoomId)
    assert.is_nil(result)
    assert.is_string(err)
    assert.is_truthy(err:find("not a valid roomID", 1, true))
  end)

  it("should return a table of matches for a name search", function()
    local result = searchRoom("SearchRoomSpecRoom")
    assert.is_table(result)
    assert.are.equal("SearchRoomSpecRoom", result[testRoomId])
  end)

  it("should return an empty table for a name search with no matches", function()
    local result = searchRoom("NoSuchRoomNameAnywhere")
    assert.is_table(result)
    assert.is_nil(next(result))
  end)

  it("should match a substring of a room name by default", function()
    local result = searchRoom("roomspecroom")
    assert.are.equal("SearchRoomSpecRoom", result[testRoomId])
  end)

  it("should respect the case sensitive flag", function()
    assert.is_nil(searchRoom("searchroomspecroom", true)[testRoomId])
    assert.are.equal("SearchRoomSpecRoom", searchRoom("SearchRoomSpec", true)[testRoomId])
  end)

  it("should want the whole name when asked for an exact match", function()
    assert.is_nil(searchRoom("SearchRoomSpec", false, true)[testRoomId])
    assert.are.equal("SearchRoomSpecRoom", searchRoom("searchroomspecroom", false, true)[testRoomId])
    assert.is_nil(searchRoom("searchroomspecroom", true, true)[testRoomId])
  end)

  it("should fold the case of letters beyond ASCII", function()
    local accented = createRoomID()
    addRoom(accented)
    setRoomName(accented, "Écurie Ünter Straße")
    finally(function() deleteRoom(accented) end)
    assert.are.equal("Écurie Ünter Straße", searchRoom("écurie ünter", false)[accented])
    assert.are.equal("Écurie Ünter Straße", searchRoom("écurie ünter straße", false, true)[accented])
    assert.is_nil(searchRoom("écurie ünter", true)[accented])
    assert.is_nil(searchRoom("écurie ünter straße", true, true)[accented])
    -- the same name with a letter more is not an exact match
    assert.is_nil(searchRoom("écurie ünter straßee", false, true)[accented])
  end)

  it("should find letters from beyond the BMP, in any case", function()
    local astral = createRoomID()
    addRoom(astral)
    setRoomName(astral, "The 😀 Tavern 𐐀")
    finally(function() deleteRoom(astral) end)
    assert.are.equal("The 😀 Tavern 𐐀", searchRoom("😀")[astral])
    assert.are.equal("The 😀 Tavern 𐐀", searchRoom("😀 tavern")[astral])
    assert.are.equal("The 😀 Tavern 𐐀", searchRoom("𐐨")[astral])
    assert.are.equal("The 😀 Tavern 𐐀", searchRoom("😀 Tavern", true)[astral])
    assert.are.equal("The 😀 Tavern 𐐀", searchRoom("the 😀 tavern 𐐨", false, true)[astral])
  end)

  it("should match every room for an empty name unless an exact match is wanted", function()
    assert.are.equal("SearchRoomSpecRoom", searchRoom("")[testRoomId])
    assert.is_nil(searchRoom("", false, true)[testRoomId])
  end)

  it("should hard-error on a search argument of the wrong type", function()
    assert.has_error(function() searchRoom({}) end)
    assert.has_error(function() searchRoom("SearchRoomSpecRoom", "yes") end)
    assert.has_error(function() searchRoom("SearchRoomSpecRoom", true, "yes") end)
  end)

  it("should treat a numeric string as a room ID and return nil and a message when it does not exist", function()
    local result, err = searchRoom(tostring(missingRoomId))
    assert.is_nil(result)
    assert.is_string(err)
    assert.is_truthy(err:find("not a valid roomID", 1, true))
  end)

end)

-- Outside the shared fixture, whose rooms take the IDs 2 to 11 that a direction code can be mistaken for
describe("Tests connectExitStub with a direction code on a map without those room IDs", function()
  it("connectExitStub takes a direction code from 2 to 11 as a direction when no room has that ID", function()
    local east = 4
    if roomExists(east) then
      pending("room 4 exists in this profile, so the code is ambiguous")
      return
    end
    local area = addAreaName("connectExitStub code")
    finally(function() deleteArea(area) end)
    -- above 11, so neither room can take the ID being tested
    local a = createRoomID(12); addRoom(a); setRoomArea(a, area); setRoomCoordinates(a, 0, 0, 0)
    local b = createRoomID(12); addRoom(b); setRoomArea(b, area); setRoomCoordinates(b, 1, 0, 0)
    setExitStub(a, "east", true)
    setExitStub(b, "west", true)
    assert.is_true(connectExitStub(a, east))
    assert.are.equal(b, getRoomExits(a)["east"])
    assert.are.equal(a, getRoomExits(b)["west"])
  end)

  it("connectExitStub refuses a number past int's range as a toID", function()
    local area = addAreaName("connectExitStub huge")
    finally(function() deleteArea(area) end)
    local a = createRoomID(12); addRoom(a); setRoomArea(a, area)
    for _, id in ipairs({2147483648, -2147483649, math.huge, -math.huge, 0/0}) do
      assert.error_matches(function() connectExitStub(a, id) end, "toID", nil, true, tostring(id))
    end
  end)

  it("connectExitStub treats a number that rounds past int's range as a missing room", function()
    local area = addAreaName("connectExitStub rounds huge")
    finally(function() deleteArea(area) end)
    local a = createRoomID(12); addRoom(a); setRoomArea(a, area)
    for _, id in ipairs({2147483647.5, -2147483648.5}) do
      local ok, err = connectExitStub(a, id)
      assert.is_nil(ok, tostring(id))
      assert.is_string(err, tostring(id))
    end
  end)
end)

-- A shared in-memory fixture: three areas and ten rooms wired into a
-- pathfinding diamond, a cross-area link, a special exit and a pair of sandbox
-- rooms used for the mutation-heavy tests. Everything is torn down at the end.
describe("Tests mapper functions against a shared fixture", function()

  local missingRoomId = 990000001
  local missingAreaId = 990000002

  local areaAlpha, areaBeta, areaGamma
  local rA1, rA2, rA3, rA4, rA5
  local rB1, rB2, rG1
  local rSandA, rSandB

  setup(function()
    -- The mapper widget is required for zoom, views, player room, export and
    -- map info repaint paths; it persists once opened. Asserted so a headless
    -- failure surfaces here rather than as dozens of downstream failures.
    assert.is_true(openMapWidget())

    areaAlpha = addAreaName("MapperSpecAlpha")
    areaBeta = addAreaName("MapperSpecBeta")
    areaGamma = addAreaName("MapperSpecGamma")

    local function makeRoom(area, x, y, z)
      local id = createRoomID()
      addRoom(id)
      setRoomArea(id, area)
      setRoomCoordinates(id, x, y, z)
      return id
    end

    rA1 = makeRoom(areaAlpha, 0, 0, 0)
    rA2 = makeRoom(areaAlpha, 1, 0, 0)
    rA3 = makeRoom(areaAlpha, 2, 0, 0)
    rA4 = makeRoom(areaAlpha, 1, -1, 0)
    rA5 = makeRoom(areaAlpha, 2, -1, 0)
    rSandA = makeRoom(areaAlpha, 0, -3, 0)
    rSandB = makeRoom(areaAlpha, 1, -3, 0)
    rB1 = makeRoom(areaBeta, 0, 0, 1)
    rB2 = makeRoom(areaBeta, 1, 0, 1)
    rG1 = makeRoom(areaGamma, 0, 0, 2)

    -- Pathfinding diamond: a 2-hop east route and a 3-hop south route between
    -- rA1 and rA3, both bidirectional.
    setExit(rA1, rA2, "east"); setExit(rA2, rA1, "west")
    setExit(rA2, rA3, "east"); setExit(rA3, rA2, "west")
    setExit(rA1, rA4, "south"); setExit(rA4, rA1, "north")
    setExit(rA4, rA5, "east"); setExit(rA5, rA4, "west")
    setExit(rA5, rA3, "north"); setExit(rA3, rA5, "south")
    -- Cross-area link into Beta.
    setExit(rA3, rB1, "up"); setExit(rB1, rA3, "down")
    setExit(rB1, rB2, "east"); setExit(rB2, rB1, "west")
    -- Gamma is only reachable through a special exit from rB2.
    addSpecialExit(rB2, rG1, "enter gate")

    -- Sandbox rooms carry the mutation-heavy exits so the diamond stays clean.
    setExit(rSandA, rSandB, "east"); setExit(rSandB, rSandA, "west")
    addSpecialExit(rSandA, rSandB, "wibble")
    setExitStub(rSandB, "north", true)
  end)

  teardown(function()
    closeAllMapViews()
    for _, id in ipairs({rA1, rA2, rA3, rA4, rA5, rSandA, rSandB, rB1, rB2, rG1}) do
      deleteRoom(id)
    end
    deleteArea("MapperSpecAlpha")
    deleteArea("MapperSpecBeta")
    deleteArea("MapperSpecGamma")
  end)

  -- saveJsonMap/loadJsonMap replace and re-initialise the entire map, which is
  -- incompatible with this shared fixture, so they have a block of their own
  -- below.

  describe("Tests area listing and naming", function()
    it("getAreaTable maps every area name to its ID", function()
      local areas = getAreaTable()
      assert.is_table(areas)
      assert.are.equal(areaAlpha, areas["MapperSpecAlpha"])
      assert.are.equal(areaBeta, areas["MapperSpecBeta"])
      assert.are.equal(areaGamma, areas["MapperSpecGamma"])
    end)

    it("getAreaTableSwap maps every area ID to its name", function()
      local areas = getAreaTableSwap()
      assert.is_table(areas)
      assert.are.equal("MapperSpecAlpha", areas[areaAlpha])
      assert.are.equal("MapperSpecGamma", areas[areaGamma])
    end)

    it("getRoomAreaName resolves an area ID to its name", function()
      assert.are.equal("MapperSpecAlpha", getRoomAreaName(areaAlpha))
    end)

    it("getRoomAreaName resolves an area name to its ID", function()
      assert.are.equal(areaBeta, getRoomAreaName("MapperSpecBeta"))
    end)

    it("getRoomAreaName returns -1 and a message for an unknown area ID", function()
      local id, err = getRoomAreaName(missingAreaId)
      assert.are.equal(-1, id)
      assert.is_string(err)
    end)

    it("getRoomAreaName hard-errors on a non-number, non-string argument", function()
      assert.has_error(function() getRoomAreaName(true) end)
    end)

    it("setAreaName renames an area and getAreaTable reflects it", function()
      assert.is_true(setAreaName(areaGamma, "MapperSpecGammaRenamed"))
      assert.are.equal("MapperSpecGammaRenamed", getRoomAreaName(areaGamma))
      -- restore so later assertions and teardown keep working
      assert.is_true(setAreaName(areaGamma, "MapperSpecGamma"))
    end)

    it("setAreaName rejects an empty new name with nil and a message", function()
      local ok, err = setAreaName(areaAlpha, "")
      assert.is_nil(ok)
      assert.is_string(err)
    end)

    it("setAreaName rejects duplicating an existing area name", function()
      local ok, err = setAreaName(areaAlpha, "MapperSpecBeta")
      assert.is_nil(ok)
      assert.is_string(err)
    end)

    it("setAreaName takes the area's current name in place of its ID", function()
      -- the fixture teardown deletes this area by the name it started with
      finally(function() setAreaName(areaGamma, "MapperSpecGamma") end)
      assert.is_true(setAreaName("MapperSpecGamma", "MapperSpecGammaByName"))
      assert.are.equal("MapperSpecGammaByName", getRoomAreaName(areaGamma))
    end)

    it("setAreaName accepts renaming an area to the name it already has", function()
      assert.is_true(setAreaName(areaAlpha, "MapperSpecAlpha"))
      assert.are.equal("MapperSpecAlpha", getRoomAreaName(areaAlpha))
    end)

    it("setAreaName rejects an empty name in place of the ID", function()
      local ok, err = setAreaName("", "MapperSpecRenameTarget")
      assert.is_nil(ok)
      assert.is_truthy(err:find("area name cannot be empty", 1, true), err)
    end)

    it("setAreaName rejects a name that belongs to no area", function()
      local ok, err = setAreaName("MapperSpecNoSuchArea", "MapperSpecRenameTarget")
      assert.is_nil(ok)
      assert.is_string(err)
      assert.is_nil(getAreaTable()["MapperSpecRenameTarget"])
    end)

    it("setAreaName refuses to rename the default area by its name", function()
      local ok, err = setAreaName(getRoomAreaName(-1), "MapperSpecRenameTarget")
      assert.is_nil(ok)
      assert.is_truthy(err:find("reserved and protected", 1, true), err)
    end)

    it("setAreaName renames an area by a name that is only part of the default area's name", function()
      local defaultName = getRoomAreaName(-1)
      local made = {}
      finally(function()
        for _, id in ipairs(made) do
          deleteArea(id)
        end
      end)
      -- Taken from the name itself, as it is translated
      for _, oldName in ipairs({utf8.sub(defaultName, 1, 3), utf8.sub(defaultName, -3), utf8.sub(defaultName, 2, 2)}) do
        local id = addAreaName(oldName)
        assert.is_number(id, oldName)
        made[#made + 1] = id

        assert.is_true(setAreaName(oldName, "MapperSpecRenamed " .. oldName))
        assert.are.equal(id, getAreaTable()["MapperSpecRenamed " .. oldName])
        assert.is_nil(getAreaTable()[oldName])
      end
      assert.are.equal(defaultName, getRoomAreaName(-1))
    end)

    it("setAreaName rejects an areaID below one", function()
      local ok, err = setAreaName(0, "MapperSpecRenameTarget")
      assert.is_nil(ok)
      assert.is_truthy(err:find("not a valid areaID greater than zero", 1, true), err)
    end)

    it("setAreaName hard-errors on an area argument that is neither number nor string", function()
      assert.has_error(function() setAreaName(true, "MapperSpecRenameTarget") end)
    end)

    it("addAreaName rejects an empty (whitespace-only) name with nil and a message", function()
      local ok, err = addAreaName("   ")
      assert.is_nil(ok)
      assert.is_string(err)
    end)

    it("addAreaName rejects a duplicate name with nil and a message", function()
      local ok, err = addAreaName("MapperSpecAlpha")
      assert.is_nil(ok)
      assert.is_string(err)
    end)
  end)

  describe("Tests deleteArea", function()
    it("removes a throwaway area from getAreaTable", function()
      addAreaName("MapperSpecDeleteMe")
      assert.is_not_nil(getAreaTable()["MapperSpecDeleteMe"])
      assert.is_true(deleteArea("MapperSpecDeleteMe"))
      assert.is_nil(getAreaTable()["MapperSpecDeleteMe"])
    end)

    it("removes every room of a large area and the exits other areas had into them", function()
      local doomed = addAreaName("MapperSpecDeleteMany")
      local survivor = addAreaName("MapperSpecDeleteManyNeighbour")
      local base, count = 991000000, 2000
      for i = 1, count do
        addRoom(base + i)
        setRoomArea(base + i, doomed)
        setRoomCoordinates(base + i, i % 50, math.floor(i / 50), 0)
        if i > 1 then
          setExit(base + i, base + i - 1, "w")
          setExit(base + i - 1, base + i, "e")
        end
        if i % 7 == 0 then
          addSpecialExit(base + i, base + 1, "jump " .. i)
        end
      end
      local outside = base + count + 1
      addRoom(outside)
      setRoomArea(outside, survivor)
      setExit(outside, base + 1, "n")
      setExit(outside, base + count, "s")
      addSpecialExit(outside, base + 500, "climb")
      finally(function()
        deleteArea("MapperSpecDeleteManyNeighbour")
        deleteArea("MapperSpecDeleteMany")
      end)

      assert.is_true(deleteArea(doomed))

      for i = 1, count do
        assert.is_false(roomExists(base + i))
      end
      assert.is_true(roomExists(outside))
      assert.are.same({}, getRoomExits(outside))
      assert.are.same({}, getSpecialExitsSwap(outside))
      assert.is_nil(getAreaTable()["MapperSpecDeleteMany"])
    end)

    it("returns nil and a message for an unknown areaID", function()
      local ok, err = deleteArea(missingAreaId)
      assert.is_nil(ok)
      assert.is_string(err)
    end)

    it("returns nil and a message for an empty area name", function()
      local ok, err = deleteArea("")
      assert.is_nil(ok)
      assert.is_string(err)
    end)

    it("refuses to delete the default area", function()
      local ok, err = deleteArea(getRoomAreaName(-1))
      assert.is_nil(ok)
      assert.is_string(err)
    end)

    it("removes an area name that never got an area of its own", function()
      -- setAreaName on an unused ID registers the name without instantiating
      -- the area, which from Lua only happens once a room is moved into it, so
      -- this is the one way to reach a name with nothing behind it
      local orphanAreaId = 990000003
      assert.is_nil(getAreaTable()["MapperSpecOrphanArea"])
      assert.is_true(setAreaName(orphanAreaId, "MapperSpecOrphanArea"))
      assert.are.equal(orphanAreaId, getAreaTable()["MapperSpecOrphanArea"])

      assert.is_true(deleteArea(orphanAreaId))
      assert.is_nil(getAreaTable()["MapperSpecOrphanArea"])
    end)
  end)

  describe("Tests area room membership", function()
    it("getAreaRooms1 lists the rooms of an area 1-based", function()
      local rooms = getAreaRooms1(areaBeta)
      assert.is_table(rooms)
      assert.is_not_nil(rooms[1])
      assert.is_not_nil(rooms[2])
      assert.is_nil(rooms[3])
      local set = {}
      for _, id in pairs(rooms) do set[id] = true end
      assert.is_true(set[rB1])
      assert.is_true(set[rB2])
    end)

    it("getAreaRooms lists the rooms of an area 0-based for compatibility", function()
      local rooms = getAreaRooms(areaBeta)
      assert.is_table(rooms)
      assert.is_not_nil(rooms[0])
      assert.is_nil(rooms[2])
    end)

    it("getAreaRooms returns nil for an unknown area", function()
      assert.is_nil(getAreaRooms(missingAreaId))
    end)

    it("getRoomsByPosition1 finds the room at a coordinate 1-based", function()
      local rooms = getRoomsByPosition1(areaAlpha, 0, 0, 0)
      assert.is_table(rooms)
      assert.are.equal(rA1, rooms[1])
    end)

    it("getRoomsByPosition finds the room at a coordinate 0-based", function()
      local rooms = getRoomsByPosition(areaAlpha, 1, 0, 0)
      assert.is_table(rooms)
      assert.are.equal(rA2, rooms[0])
    end)

    it("getRoomsByPosition returns nil for an unknown area", function()
      assert.is_nil(getRoomsByPosition(missingAreaId, 0, 0, 0))
    end)

    it("getAreaExits lists the rooms with exits leaving the area", function()
      local exits = getAreaExits(areaBeta)
      assert.is_table(exits)
      local set = {}
      for _, id in pairs(exits) do set[id] = true end
      -- rB1 exits Beta via "down" to rA3, rB2 exits via the special exit to rG1
      assert.is_true(set[rB1])
      assert.is_true(set[rB2])
    end)

    it("getAreaExits with full data keys by source room and command", function()
      local exits = getAreaExits(areaBeta, true)
      assert.is_table(exits)
      assert.is_table(exits[rB1])
      -- rB1 leaves Beta down to rA3; the inner table maps a command to that room
      local leavesToRA3 = false
      for _, toRoom in pairs(exits[rB1]) do
        if toRoom == rA3 then leavesToRA3 = true end
      end
      assert.is_true(leavesToRA3)
    end)

    it("getAreaExits names an in or out exit that leaves the area", function()
      -- the two directions the shared fixture has no cross-area exit for, and
      -- the full-data form spells each direction out in a branch of its own
      local inside = createRoomID(); addRoom(inside); setRoomArea(inside, areaAlpha)
      local outside = createRoomID(); addRoom(outside); setRoomArea(outside, areaBeta)
      finally(function() deleteRoom(inside); deleteRoom(outside) end)
      assert.is_true(setExit(inside, outside, "in"))
      assert.is_true(setExit(outside, inside, "out"))

      assert.are.equal(outside, getAreaExits(areaAlpha, true)[inside]["in"])
      assert.are.equal(inside, getAreaExits(areaBeta, true)[outside]["out"])
    end)

    it("getAreaExits returns nil and a message for an unknown area", function()
      local exits, err = getAreaExits(missingAreaId)
      assert.is_nil(exits)
      assert.is_string(err)
    end)
  end)

  describe("Tests grid mode", function()
    it("getGridMode reports false for a normal area", function()
      assert.is_false(getGridMode(areaGamma))
    end)

    it("setGridMode toggles the flag which getGridMode reads back", function()
      assert.is_true(setGridMode(areaGamma, true))
      assert.is_true(getGridMode(areaGamma))
      assert.is_true(setGridMode(areaGamma, false))
      assert.is_false(getGridMode(areaGamma))
    end)

    it("setGridMode returns false for an unknown area", function()
      assert.is_false(setGridMode(missingAreaId, true))
    end)

    it("getGridMode returns nil and a message for an unknown area", function()
      local ok, err = getGridMode(missingAreaId)
      assert.is_nil(ok)
      assert.is_string(err)
    end)
  end)

  describe("Tests room area assignment", function()
    it("getRoomArea returns the area a room belongs to", function()
      assert.are.equal(areaBeta, getRoomArea(rB1))
    end)

    it("getRoomArea returns nil for an unknown room", function()
      assert.is_nil(getRoomArea(missingRoomId))
    end)

    it("resetRoomArea parks a room in the default area (-1)", function()
      local id = createRoomID()
      addRoom(id)
      setRoomArea(id, areaAlpha)
      assert.are.equal(areaAlpha, getRoomArea(id))
      assert.is_true(resetRoomArea(id))
      assert.are.equal(-1, getRoomArea(id))
      deleteRoom(id)
    end)

    it("resetRoomArea returns nil and a message for an unknown room", function()
      local ok, err = resetRoomArea(missingRoomId)
      assert.is_nil(ok)
      assert.is_string(err)
    end)
  end)

  describe("Tests setRoomArea forms", function()
    it("moves a table of rooms into an area in one call", function()
      local a = createRoomID(); addRoom(a); setRoomArea(a, areaAlpha)
      local b = createRoomID(); addRoom(b); setRoomArea(b, areaAlpha)
      assert.is_true(setRoomArea({a, b}, areaBeta))
      assert.are.equal(areaBeta, getRoomArea(a))
      assert.are.equal(areaBeta, getRoomArea(b))
      deleteRoom(a); deleteRoom(b)
    end)

    it("accepts an area name as well as an ID", function()
      local a = createRoomID(); addRoom(a); setRoomArea(a, areaAlpha)
      assert.is_true(setRoomArea(a, "MapperSpecBeta"))
      assert.are.equal(areaBeta, getRoomArea(a))
      deleteRoom(a)
    end)

    it("returns nil and a message for an unknown areaID", function()
      local ok, err = setRoomArea(rSandA, missingAreaId)
      assert.is_nil(ok)
      assert.is_string(err)
    end)

    it("rejects an empty area name with nil and a message", function()
      local ok, err = setRoomArea(rSandA, "")
      assert.is_nil(ok)
      assert.is_string(err)
    end)

    it("rejects an area name that belongs to no area", function()
      local ok, err = setRoomArea(rSandA, "MapperSpecNoSuchAreaName")
      assert.is_nil(ok)
      assert.is_truthy(err:find("does not exist", 1, true), err)
      assert.are.equal(areaAlpha, getRoomArea(rSandA))
    end)

    it("names resetRoomArea when the areaID is below one", function()
      local ok, err = setRoomArea(rSandA, 0)
      assert.is_nil(ok)
      assert.is_truthy(err:find("resetRoomArea", 1, true), err)
      assert.are.equal(areaAlpha, getRoomArea(rSandA))
    end)

    it("rejects a roomID that belongs to no room, on its own or in a table", function()
      local ok, err = setRoomArea(missingRoomId, areaBeta)
      assert.is_nil(ok)
      assert.is_truthy(err:find("not a valid roomID", 1, true), err)

      -- the whole table is checked before any room is moved, so the good room
      -- alongside the bad one must stay where it was
      local good = createRoomID(); addRoom(good); setRoomArea(good, areaAlpha)
      finally(function() deleteRoom(good) end)
      ok, err = setRoomArea({good, missingRoomId}, areaBeta)
      assert.is_nil(ok)
      assert.is_truthy(err:find("not a valid roomID", 1, true), err)
      assert.are.equal(areaAlpha, getRoomArea(good))
    end)

    it("hard-errors when the room argument is neither a number nor a table", function()
      assert.has_error(function() setRoomArea("MapperSpecAlpha", areaBeta) end)
    end)
  end)

  describe("Tests room existence and names", function()
    it("roomExists is true for a fixture room and false for a missing one", function()
      assert.is_true(roomExists(rA1))
      assert.is_false(roomExists(missingRoomId))
    end)

    it("getRooms maps every room ID to its name", function()
      local rooms = getRooms()
      assert.is_table(rooms)
      assert.is_not_nil(rooms[rA1])
      assert.is_not_nil(rooms[rG1])
    end)

    it("setRoomName is read back by getRoomName", function()
      assert.is_true(setRoomName(rSandA, "SandboxRoomName"))
      assert.are.equal("SandboxRoomName", getRoomName(rSandA))
    end)

    it("getRoomName returns nil and a message for an unknown room", function()
      local name, err = getRoomName(missingRoomId)
      assert.is_nil(name)
      assert.is_string(err)
    end)
  end)

  describe("Tests room coordinates", function()
    it("getRoomCoordinates returns the stored x, y and z", function()
      local x, y, z = getRoomCoordinates(rA3)
      assert.are.equal(2, x)
      assert.are.equal(0, y)
      assert.are.equal(0, z)
    end)

    it("getRoomCoordinates returns three nils for an unknown room", function()
      local x, y, z = getRoomCoordinates(missingRoomId)
      assert.is_nil(x)
      assert.is_nil(y)
      assert.is_nil(z)
    end)
  end)

  describe("Tests room environment", function()
    it("setRoomEnv is read back by getRoomEnv", function()
      assert.is_true(setRoomEnv(rSandA, 42))
      assert.are.equal(42, getRoomEnv(rSandA))
    end)

    it("setRoomEnv returns nil and a message for an unknown room", function()
      local ok, err = setRoomEnv(missingRoomId, 1)
      assert.is_nil(ok)
      assert.is_string(err)
    end)
  end)

  describe("Tests room weight", function()
    it("rooms default to a weight of 1", function()
      assert.are.equal(1, getRoomWeight(rB2))
    end)

    it("setRoomWeight is read back by getRoomWeight", function()
      assert.is_true(setRoomWeight(rSandB, 5))
      assert.are.equal(5, getRoomWeight(rSandB))
      setRoomWeight(rSandB, 1)
    end)

    it("setRoomWeight returns nil and a message for an unknown room", function()
      local ok, err = setRoomWeight(missingRoomId, 3)
      assert.is_nil(ok)
      assert.is_string(err)
    end)

    it("setRoomWeight stores a weight below 1 as 1 by default", function()
      assert.is_true(setRoomWeight(rSandB, -3))
      assert.are.equal(1, getRoomWeight(rSandB))
    end)

    it("setRoomWeight with full error reporting refuses a weight below 1", function()
      setRoomWeight(rSandB, 4)
      local ok, err = setRoomWeight(rSandB, 0, true)
      assert.is_nil(ok)
      assert.are.equal("weight 0 is outside of the usable range of 1 to 2147483647", err)
      assert.are.equal(4, getRoomWeight(rSandB))
      setRoomWeight(rSandB, 1)
    end)

    it("setRoomWeight with full error reporting still accepts a valid weight", function()
      assert.is_true(setRoomWeight(rSandB, 6, true))
      assert.are.equal(6, getRoomWeight(rSandB))
      setRoomWeight(rSandB, 1)
    end)

    it("setRoomWeight with full error reporting returns nil and a message for an unknown room", function()
      local ok, err = setRoomWeight(missingRoomId, 3, true)
      assert.is_nil(ok)
      assert.are.equal(string.format("number %d is not a valid roomID", missingRoomId), err)
    end)
  end)

  describe("Tests room symbol character", function()
    it("setRoomChar is read back by getRoomChar", function()
      assert.is_true(setRoomChar(rSandA, "@"))
      assert.are.equal("@", getRoomChar(rSandA))
    end)

    it("an empty string clears the room symbol", function()
      setRoomChar(rSandA, "#")
      assert.is_true(setRoomChar(rSandA, ""))
      assert.are.equal("", getRoomChar(rSandA))
    end)

    it("getRoomChar returns nil and a message for an unknown room", function()
      local ch, err = getRoomChar(missingRoomId)
      assert.is_nil(ch)
      assert.is_string(err)
    end)
  end)

  describe("Tests room symbol colour", function()
    it("setRoomCharColor is read back by getRoomCharColor", function()
      assert.is_true(setRoomCharColor(rSandA, 10, 20, 30))
      local r, g, b = getRoomCharColor(rSandA)
      assert.are.equal(10, r)
      assert.are.equal(20, g)
      assert.are.equal(30, b)
    end)

    it("setRoomCharColor hard-errors naming the out-of-range component and its value", function()
      assert.has_error(function() setRoomCharColor(rSandA, 256, 0, 0) end,
        "setRoomCharColor: bad argument #2 value (red component 256 is out of range 0 to 255)")
      assert.has_error(function() setRoomCharColor(rSandA, 10, 300, 0) end,
        "setRoomCharColor: bad argument #3 value (green component 300 is out of range 0 to 255)")
      assert.has_error(function() setRoomCharColor(rSandA, 10, 20, -1) end,
        "setRoomCharColor: bad argument #4 value (blue component -1 is out of range 0 to 255)")
    end)

    it("unsetRoomCharColor returns true and clears the stored colour", function()
      setRoomCharColor(rSandA, 100, 100, 100)
      -- The symbol colour is reset to an invalid QColor whose RGB read-back is
      -- undefined, so only the success contract is pinned here.
      assert.is_true(unsetRoomCharColor(rSandA))
    end)

    it("unsetRoomCharColor returns nil and a message for an unknown room", function()
      local ok, err = unsetRoomCharColor(missingRoomId)
      assert.is_nil(ok)
      assert.is_string(err)
    end)
  end)

  describe("Tests room hidden state", function()
    it("setRoomHidden is read back by getRoomHidden", function()
      assert.is_true(setRoomHidden(rSandB, true))
      assert.is_true(getRoomHidden(rSandB))
      assert.is_true(setRoomHidden(rSandB, false))
      assert.is_false(getRoomHidden(rSandB))
    end)

    it("getHiddenRooms lists only the hidden rooms", function()
      setRoomHidden(rSandB, true)
      local hidden = getHiddenRooms()
      assert.is_table(hidden)
      local set = {}
      for _, id in pairs(hidden) do set[id] = true end
      assert.is_true(set[rSandB])
      assert.is_nil(set[rA1])
      setRoomHidden(rSandB, false)
    end)

    it("setRoomHidden returns nil and a message for an unknown room", function()
      local ok, err = setRoomHidden(missingRoomId, true)
      assert.is_nil(ok)
      assert.is_string(err)
    end)
  end)

  describe("Tests room locking", function()
    it("lockRoom toggles a flag that roomLocked reads back", function()
      assert.is_true(lockRoom(rSandB, true))
      assert.is_true(roomLocked(rSandB))
      assert.is_true(lockRoom(rSandB, false))
      assert.is_false(roomLocked(rSandB))
    end)

    it("lockRoom returns false for an unknown room", function()
      assert.is_false(lockRoom(missingRoomId, true))
    end)

    it("roomLocked returns false for an unknown room", function()
      assert.is_false(roomLocked(missingRoomId))
    end)
  end)

  describe("Tests room hashes", function()
    it("setRoomIDbyHash is read back by both hash getters", function()
      setRoomIDbyHash(rSandA, "sandbox-hash")
      assert.are.equal(rSandA, getRoomIDbyHash("sandbox-hash"))
      assert.are.equal("sandbox-hash", getRoomHashByID(rSandA))
    end)

    it("setRoomIDbyHash refuses a room that does not exist", function()
      assert.is_true(setRoomIDbyHash(rSandA, "sandbox-hash"))
      assert.is_false(roomExists(999999))
      local ok, err = setRoomIDbyHash(999999, "phantom-hash")
      assert.is_nil(ok)
      assert.are.equal("number 999999 is not a valid roomID", err)
      assert.are.equal(-1, getRoomIDbyHash("phantom-hash"))
      -- nor does a refused room take a hash another room has
      ok = setRoomIDbyHash(999999, "sandbox-hash")
      assert.is_nil(ok)
      assert.are.equal(rSandA, getRoomIDbyHash("sandbox-hash"))
    end)

    it("setRoomIDbyHash refuses the -1 and 0 a failed room lookup gives", function()
      for _, id in ipairs({-1, 0}) do
        local ok, err = setRoomIDbyHash(id, "failed-lookup-hash")
        assert.is_nil(ok)
        assert.are.equal(string.format("number %d is not a valid roomID", id), err)
        assert.are.equal(-1, getRoomIDbyHash("failed-lookup-hash"))
      end
    end)

    it("setRoomIDbyHash with an empty hash clears the room's hash", function()
      assert.is_true(setRoomIDbyHash(rSandA, "sandbox-hash"))
      assert.is_true(setRoomIDbyHash(rSandA, ""))
      assert.are.equal(-1, getRoomIDbyHash(""))
      assert.are.equal(-1, getRoomIDbyHash("sandbox-hash"))
      assert.is_nil(getRoomHashByID(rSandA))
      assert.is_true(setRoomIDbyHash(rSandA, ""))
      assert.is_true(setRoomIDbyHash(rSandA, "sandbox-hash"))
    end)

    it("setRoomIDbyHash moves a hash another room holds", function()
      assert.is_true(setRoomIDbyHash(rSandA, "sandbox-hash"))
      assert.is_true(setRoomIDbyHash(rSandB, "sandbox-hash"))
      assert.are.equal(rSandB, getRoomIDbyHash("sandbox-hash"))
      assert.are.equal("sandbox-hash", getRoomHashByID(rSandB))
      assert.is_nil(getRoomHashByID(rSandA))
      assert.is_true(setRoomIDbyHash(rSandA, "sandbox-hash"))
      assert.is_nil(getRoomHashByID(rSandB))
    end)

    it("getRoomIDbyHash returns -1 for an unknown hash", function()
      assert.are.equal(-1, getRoomIDbyHash("no-such-hash-anywhere"))
    end)

    it("getRoomHashByID returns nil and a message for a room without a hash", function()
      local hash, err = getRoomHashByID(rB1)
      assert.is_nil(hash)
      assert.is_string(err)
    end)
  end)

  describe("Tests room highlighting", function()
    it("highlightRoom returns true for a valid room", function()
      assert.is_true(highlightRoom(rSandA, 255, 0, 0, 0, 255, 0, 10, 100, 100))
    end)

    it("highlightRoom returns false for an unknown room", function()
      assert.is_false(highlightRoom(missingRoomId, 255, 0, 0, 0, 255, 0, 10, 100, 100))
    end)

    it("unHighlightRoom returns true for a valid room and false for a missing one", function()
      highlightRoom(rSandA, 255, 0, 0, 0, 255, 0, 10, 100, 100)
      assert.is_true(unHighlightRoom(rSandA))
      assert.is_false(unHighlightRoom(missingRoomId))
    end)
  end)

  describe("Tests normal exits", function()
    it("getRoomExits reports every stored exit direction", function()
      local exits = getRoomExits(rA1)
      assert.is_table(exits)
      assert.are.equal(rA2, exits["east"])
      assert.are.equal(rA4, exits["south"])
    end)

    it("getRoomExits returns nothing for an unknown room", function()
      assert.is_nil(getRoomExits(missingRoomId))
    end)

    it("setExit adds a new exit that getRoomExits reflects", function()
      local a = createRoomID(); addRoom(a); setRoomArea(a, areaAlpha)
      local b = createRoomID(); addRoom(b); setRoomArea(b, areaAlpha)
      assert.is_true(setExit(a, b, "north"))
      assert.are.equal(b, getRoomExits(a)["north"])
      deleteRoom(a); deleteRoom(b)
    end)

    it("setExit hard-errors on an unparseable direction", function()
      assert.has_error(function() setExit(rA1, rA2, "sideways") end)
    end)

    it("setExit takes the short alias of every direction, whatever its case", function()
      -- dirToNumber() accepts a one or two letter alias as well as the full
      -- name, and nothing reached that half of it: every spec here writes a
      -- full name, and the lockExit/hasExitLock wrappers in Other.lua translate
      -- their direction to a number before the C++ call ever sees it.
      local aliases = {
        {"n", "north"}, {"e", "east"}, {"s", "south"}, {"w", "west"},
        {"u", "up"}, {"d", "down"}, {"ne", "northeast"}, {"nw", "northwest"},
        {"se", "southeast"}, {"sw", "southwest"}, {"i", "in"}, {"o", "out"},
      }
      local a = createRoomID(); addRoom(a); setRoomArea(a, areaAlpha)
      local b = createRoomID(); addRoom(b); setRoomArea(b, areaAlpha)
      for _, pair in ipairs(aliases) do
        local short, long = pair[1], pair[2]
        assert.is_true(setExit(a, b, short), short)
        assert.are.equal(b, getRoomExits(a)[long], short)
      end
      -- the direction is lowercased before it is matched, so the aliases are
      -- as case-insensitive as the full names are
      local c = createRoomID(); addRoom(c); setRoomArea(c, areaAlpha)
      assert.is_true(setExit(a, c, "SW"))
      assert.are.equal(c, getRoomExits(a)["southwest"])
      deleteRoom(a); deleteRoom(b); deleteRoom(c)
    end)

    it("deleting a room clears every exit and special exit that led into it", function()
      local directions = {"north", "northeast", "northwest", "east", "west", "south",
                          "southeast", "southwest", "up", "down", "in", "out"}
      -- one entrance room per direction, so a deletion that only cleared some of
      -- the twelve stored exits leaves the rest pointing at a room that is gone
      local hub = createRoomID(); addRoom(hub); setRoomArea(hub, areaAlpha)
      local entrances = {}
      finally(function()
        deleteRoom(hub)
        for _, id in pairs(entrances) do deleteRoom(id) end
      end)

      for _, direction in ipairs(directions) do
        local entrance = createRoomID(); addRoom(entrance); setRoomArea(entrance, areaAlpha)
        entrances[direction] = entrance
        assert.is_true(setExit(entrance, hub, direction))
        assert.are.equal(hub, getRoomExits(entrance)[direction])
      end
      local specialEntrance = createRoomID(); addRoom(specialEntrance); setRoomArea(specialEntrance, areaAlpha)
      entrances["special"] = specialEntrance
      assert.is_true(addSpecialExit(specialEntrance, hub, "crawl under"))
      assert.is_true(setDoor(specialEntrance, "crawl under", 2))

      deleteRoom(hub)

      for _, direction in ipairs(directions) do
        assert.is_nil(getRoomExits(entrances[direction])[direction], direction)
      end
      assert.is_nil(getSpecialExitsSwap(specialEntrance)["crawl under"])
      -- the door the special exit carried goes with it rather than lingering
      assert.is_nil(getDoors(specialEntrance)["crawl under"])
    end)

    it("getAllRoomEntrances lists the rooms that exit into a room", function()
      local entrances = getAllRoomEntrances(rA2)
      assert.is_table(entrances)
      local set = {}
      for _, id in pairs(entrances) do set[id] = true end
      -- rA1 (east) and rA3 (west) both lead into rA2
      assert.is_true(set[rA1])
      assert.is_true(set[rA3])
    end)

    it("getAllRoomEntrances lists a room once however many of its exits lead in", function()
      local from = createRoomID(); addRoom(from); setRoomArea(from, areaAlpha)
      local viaSpecial = createRoomID(); addRoom(viaSpecial); setRoomArea(viaSpecial, areaAlpha)
      local to = createRoomID(); addRoom(to); setRoomArea(to, areaAlpha)
      finally(function()
        deleteRoom(from); deleteRoom(viaSpecial); deleteRoom(to)
      end)

      assert.is_true(setExit(from, to, "north"))
      assert.is_true(setExit(from, to, "up"))
      assert.is_true(addSpecialExit(from, to, "climb"))
      assert.is_true(addSpecialExit(viaSpecial, to, "crawl"))

      local entrances = getAllRoomEntrances(to)
      table.sort(entrances)
      assert.are.same({from, viaSpecial}, entrances)
    end)

    it("getAllRoomEntrances returns nil and a message for an unknown room", function()
      local entrances, err = getAllRoomEntrances(missingRoomId)
      assert.is_nil(entrances)
      assert.is_string(err)
    end)
  end)

  describe("Tests exit stubs", function()
    it("getExitStubs1 lists stub direction codes 1-based", function()
      local stubs = getExitStubs1(rSandB)
      assert.is_table(stubs)
      assert.are.equal(1, stubs[1]) -- DIR_NORTH
    end)

    it("getExitStubs lists stub direction codes 0-based for compatibility", function()
      local stubs = getExitStubs(rSandB)
      assert.is_table(stubs)
      assert.are.equal(1, stubs[0])
    end)

    it("getExitStubsNames maps stub codes to direction names", function()
      local names = getExitStubsNames(rSandB)
      assert.is_table(names)
      assert.are.equal("north", names[1])
    end)

    it("getExitStubs1 returns nil and a message for an unknown room", function()
      local stubs, err = getExitStubs1(missingRoomId)
      assert.is_nil(stubs)
      assert.is_string(err)
    end)

    it("setExitStub hard-errors when the room does not exist", function()
      assert.has_error(function() setExitStub(missingRoomId, "north", true) end)
    end)

    it("setExitStub hard-errors on an unparseable direction", function()
      assert.has_error(function() setExitStub(rSandA, "sideways", true) end)
    end)

    it("setExitStub returns true when it sets or clears a stub", function()
      local a = createRoomID(); addRoom(a); setRoomArea(a, areaAlpha)
      assert.is_true(setExitStub(a, "east", true))
      assert.are.same({4}, getExitStubs1(a)) -- DIR_EAST
      assert.is_true(setExitStub(a, "east", false))
      assert.are.same({}, getExitStubs1(a))
      deleteRoom(a)
    end)

    it("setExitStub returns nil and a message where the room already has an exit", function()
      local a = createRoomID(); addRoom(a); setRoomArea(a, areaAlpha)
      local b = createRoomID(); addRoom(b); setRoomArea(b, areaAlpha)
      setExit(a, b, "east")
      local ok, err = setExitStub(a, "east", true)
      assert.is_nil(ok)
      assert.are.equal("roomID " .. a .. " already has an exit in direction 'east', so it cannot have a stub there too", err)
      assert.are.same({}, getExitStubs1(a))
      assert.is_true(setExitStub(a, "east", false))
      deleteRoom(a); deleteRoom(b)
    end)

    it("connectExitStub turns a stub into a real exit", function()
      local a = createRoomID(); addRoom(a); setRoomArea(a, areaAlpha)
      local b = createRoomID(); addRoom(b); setRoomArea(b, areaAlpha)
      -- Both rooms need a matching stub: the source going up, the target the
      -- reverse (down).
      setExitStub(a, "up", true)
      setExitStub(b, "down", true)
      assert.is_true(connectExitStub(a, b, "up"))
      assert.are.equal(b, getRoomExits(a)["up"])
      deleteRoom(a); deleteRoom(b)
    end)

    it("connectExitStub hard-errors when the second argument is missing", function()
      assert.has_error(function() connectExitStub(rSandA) end)
    end)

    it("connectExitStub with only a target ID reports when there is no matching stub", function()
      local a = createRoomID(); addRoom(a); setRoomArea(a, areaAlpha)
      local b = createRoomID(); addRoom(b); setRoomArea(b, areaAlpha)
      local ok, err = connectExitStub(a, b)
      assert.is_nil(ok)
      assert.is_string(err)
      deleteRoom(a); deleteRoom(b)
    end)

    it("connectExitStub returns nil and a message for an unparseable direction", function()
      local a = createRoomID(); addRoom(a); setRoomArea(a, areaAlpha)
      local b = createRoomID(); addRoom(b); setRoomArea(b, areaAlpha)
      local ok, err = connectExitStub(a, b, "sideways")
      assert.is_nil(ok)
      assert.is_string(err)
      deleteRoom(a); deleteRoom(b)
    end)

    -- the reverse of each direction, which the stub connector has to work out
    -- for the far room by itself
    local reverses = {
      {"north", "south"}, {"south", "north"}, {"east", "west"}, {"west", "east"},
      {"northeast", "southwest"}, {"southwest", "northeast"},
      {"northwest", "southeast"}, {"southeast", "northwest"},
      {"up", "down"}, {"down", "up"}, {"in", "out"}, {"out", "in"},
    }

    local function stubPair(direction, reverse)
      local a = createRoomID(); addRoom(a); setRoomArea(a, areaAlpha)
      local b = createRoomID(); addRoom(b); setRoomArea(b, areaAlpha)
      if direction then setExitStub(a, direction, true) end
      if reverse then setExitStub(b, reverse, true) end
      return a, b
    end

    it("connectExitStub joins a pair of facing stubs in every direction", function()
      -- TRoom::setExit(), which nothing but the stub connector reaches, stores
      -- each direction in a member of its own, so one pair per direction is
      -- what catches a direction wired to the wrong member
      local made = {}
      -- one finally for the whole loop: busted keeps only the last function
      -- handed to it, so registering one per iteration would clean up the last
      -- pair alone
      finally(function()
        for _, id in ipairs(made) do deleteRoom(id) end
      end)
      for _, pair in ipairs(reverses) do
        local direction, reverse = pair[1], pair[2]
        local a, b = stubPair(direction, reverse)
        made[#made + 1] = a
        made[#made + 1] = b
        assert.is_true(connectExitStub(a, b, direction), direction)
        assert.are.equal(b, getRoomExits(a)[direction], direction)
        assert.are.equal(a, getRoomExits(b)[reverse], reverse)
      end
    end)

    it("connectExitStub weighs a direction code from 2 to 11 against a room with that ID", function()
      local east = 4
      local createdEast = not roomExists(east)
      if createdEast then
        addRoom(east); setRoomArea(east, areaAlpha)
      end
      local a = createRoomID(); addRoom(a); setRoomArea(a, areaAlpha)
      -- one finally: busted keeps only the last function handed to it
      finally(function()
        deleteRoom(a)
        if createdEast then deleteRoom(east) end
      end)
      setExitStub(a, east, true)
      local ok, err = connectExitStub(a, east)
      assert.is_nil(ok)
      assert.is_truthy(err:find("too ambiguous", 1, true), err)
    end)

    it("connectExitStub given in joins the room at the same position with an out stub", function()
      local area = addAreaName("connectExitStub in")
      finally(function() deleteArea(area) end)
      local a = createRoomID(); addRoom(a); setRoomArea(a, area); setRoomCoordinates(a, 0, 0, 0)
      local b = createRoomID(); addRoom(b); setRoomArea(b, area); setRoomCoordinates(b, 0, 0, 0)
      setExitStub(a, "in", true)
      setExitStub(b, "out", true)
      assert.is_true(connectExitStub(a, "in"))
      assert.are.equal(b, getRoomExits(a)["in"])
      assert.are.equal(a, getRoomExits(b)["out"])
    end)

    it("connectExitStub given only a target joins the one pair of facing stubs", function()
      local a, b = stubPair("up", "down")
      assert.is_true(connectExitStub(a, b))
      assert.are.equal(b, getRoomExits(a)["up"])
      assert.are.equal(a, getRoomExits(b)["down"])
      deleteRoom(a); deleteRoom(b)
    end)

    it("connectExitStub given only a target reports a target with no stubs at all", function()
      local a, b = stubPair("up", nil)
      local ok, err = connectExitStub(a, b)
      assert.is_nil(ok)
      assert.is_truthy(err:find(("toID (%d) does not have any stub exits"):format(b), 1, true), err)
      deleteRoom(a); deleteRoom(b)
    end)

    it("connectExitStub given only a target reports stubs that do not face each other", function()
      local a, b = stubPair("up", "up")
      local ok, err = connectExitStub(a, b)
      assert.is_nil(ok)
      assert.is_truthy(err:find("no pairs of reverse stubs found", 1, true), err)
      deleteRoom(a); deleteRoom(b)
    end)

    it("connectExitStub given only a target reports more than one usable pair", function()
      local a, b = stubPair("up", "down")
      setExitStub(a, "north", true)
      setExitStub(b, "south", true)
      local ok, err = connectExitStub(a, b)
      assert.is_nil(ok)
      assert.is_truthy(err:find("multiple pairs of reverse stubs", 1, true), err)
      -- the message names the directions to pick from, since picking is what
      -- the caller is being sent away to do
      assert.is_truthy(err:find("'up'", 1, true), err)
      assert.is_truthy(err:find("'north'", 1, true), err)
      assert.is_nil(getRoomExits(a)["up"])
      deleteRoom(a); deleteRoom(b)
    end)

    it("connectExitStub refuses to join a room to itself", function()
      local a = createRoomID(); addRoom(a); setRoomArea(a, areaAlpha)
      setExitStub(a, "up", true)
      local ok, err = connectExitStub(a, a)
      assert.is_nil(ok)
      assert.is_truthy(err:find("fromID and toID are the same", 1, true), err)
      deleteRoom(a)
    end)

    it("connectExitStub reports a source with no stub in the given direction", function()
      local a, b = stubPair(nil, "down")
      local ok, err = connectExitStub(a, b, "up")
      assert.is_nil(ok)
      assert.is_truthy(err:find("does not have an exit stub in the given direction", 1, true), err)
      deleteRoom(a); deleteRoom(b)
    end)

    it("connectExitStub reports a target with no stub in the reverse direction", function()
      local a, b = stubPair("up", "north")
      local ok, err = connectExitStub(a, b, "up")
      assert.is_nil(ok)
      assert.is_truthy(err:find("does not have an exit stub in the reverse direction", 1, true), err)
      deleteRoom(a); deleteRoom(b)
    end)

    it("connectExitStub reports a target room that is not there", function()
      local a = createRoomID(); addRoom(a); setRoomArea(a, areaAlpha)
      setExitStub(a, "up", true)
      local ok, err = connectExitStub(a, missingRoomId, "up")
      assert.is_nil(ok)
      assert.is_truthy(err:find(("toID (%d) room does not exist"):format(missingRoomId), 1, true), err)
      deleteRoom(a)
    end)

    it("connectExitStub given only a direction takes the nearest room that faces back", function()
      -- an area of its own: this form searches the whole area the room is in
      -- for candidates, so the shared fixture rooms would be in the running
      local area = addAreaName("MapperSpecStubDirectionArea")
      local rooms = {}
      finally(function()
        for _, id in ipairs(rooms) do deleteRoom(id) end
        deleteArea(area)
      end)
      local function placed(x)
        local id = createRoomID(); addRoom(id); setRoomArea(id, area)
        setRoomCoordinates(id, x, 0, 0)
        rooms[#rooms + 1] = id
        return id
      end
      local from = placed(0)
      setExitStub(from, "east", true)
      local near, far = placed(2), placed(9)
      setExitStub(near, "west", true)
      setExitStub(far, "west", true)

      assert.is_true(connectExitStub(from, "east"))
      assert.are.equal(near, getRoomExits(from)["east"])
      assert.are.equal(from, getRoomExits(near)["west"])
      assert.is_nil(getRoomExits(far)["west"])
    end)

    it("connectExitStub given only up takes the room straight above that faces back", function()
      local area = addAreaName("MapperSpecStubUpArea")
      local rooms = {}
      finally(function()
        for _, id in ipairs(rooms) do deleteRoom(id) end
        deleteArea(area)
      end)
      local function placed(x, z)
        local id = createRoomID(); addRoom(id); setRoomArea(id, area)
        setRoomCoordinates(id, x, 0, z)
        rooms[#rooms + 1] = id
        setExitStub(id, "down", true)
        return id
      end
      local from = createRoomID(); addRoom(from); setRoomArea(from, area)
      setRoomCoordinates(from, 0, 0, 0)
      rooms[#rooms + 1] = from
      setExitStub(from, "up", true)
      -- a room below faces back but is the wrong way, one a level up is off
      -- to the side, and the one to take is further up but directly above
      local below = placed(0, -1)
      local aside = placed(1, 1)
      local above = placed(0, 3)

      assert.is_true(connectExitStub(from, "up"))
      assert.are.equal(above, getRoomExits(from)["up"])
      assert.are.equal(from, getRoomExits(above)["down"])
      assert.is_nil(getRoomExits(below)["down"])
      assert.is_nil(getRoomExits(aside)["down"])
    end)

    it("connectExitStub given only a direction reports when nothing faces back", function()
      local area = addAreaName("MapperSpecStubLonelyArea")
      local from = createRoomID(); addRoom(from); setRoomArea(from, area)
      finally(function() deleteRoom(from); deleteArea(area) end)
      setRoomCoordinates(from, 0, 0, 0)
      setExitStub(from, "east", true)

      local ok, err = connectExitStub(from, "east")
      assert.is_nil(ok)
      assert.is_truthy(err:find("does not have another room in the indicated direction", 1, true), err)
    end)
  end)

  describe("Tests special exits", function()
    it("getSpecialExits reports the special exit and its lock state", function()
      local exits = getSpecialExits(rB2)
      assert.is_table(exits)
      assert.is_table(exits[rG1])
      assert.are.equal("0", exits[rG1]["enter gate"])
    end)

    it("getSpecialExitsSwap keys special exits by command", function()
      local exits = getSpecialExitsSwap(rB2)
      assert.is_table(exits)
      assert.are.equal(rG1, exits["enter gate"])
    end)

    it("getSpecialExits returns nil and a message for an unknown room", function()
      local exits, err = getSpecialExits(missingRoomId)
      assert.is_nil(exits)
      assert.is_string(err)
    end)

    it("addSpecialExit is read back and removeSpecialExit clears it", function()
      assert.is_true(addSpecialExit(rSandB, rSandA, "crawl"))
      assert.are.equal(rSandA, getSpecialExitsSwap(rSandB)["crawl"])
      assert.is_true(removeSpecialExit(rSandB, "crawl"))
      assert.is_nil(getSpecialExitsSwap(rSandB)["crawl"])
    end)

    it("addSpecialExit rejects an empty command with nil and a message", function()
      local ok, err = addSpecialExit(rSandA, rSandB, "")
      assert.is_nil(ok)
      assert.is_string(err)
    end)

    it("addSpecialExit returns nil and a message for an unknown source room", function()
      local ok, err = addSpecialExit(missingRoomId, rSandB, "go")
      assert.is_nil(ok)
      assert.is_string(err)
    end)

    it("addSpecialExit returns nil and a message for an unknown entrance room", function()
      local ok, err = addSpecialExit(rSandA, missingRoomId, "go")
      assert.is_nil(ok)
      assert.is_string(err)
    end)

    it("getSpecialExits picks the best unlocked exit, or lists all with showAllExits", function()
      local x = createRoomID(); addRoom(x); setRoomArea(x, areaAlpha)
      local y = createRoomID(); addRoom(y); setRoomArea(y, areaAlpha)
      addSpecialExit(x, y, "path1")
      addSpecialExit(x, y, "path2")
      lockSpecialExit(x, 0, "path1", true)

      -- Default: only the best (unlocked) command to y is returned.
      local best = getSpecialExits(x)[y]
      assert.is_table(best)
      assert.is_nil(best["path1"])
      assert.are.equal("0", best["path2"])

      -- showAllExits=true: every command is returned with its lock state.
      local all = getSpecialExits(x, true)[y]
      assert.are.equal("1", all["path1"])
      assert.are.equal("0", all["path2"])

      deleteRoom(x); deleteRoom(y)
    end)

    it("removeSpecialExit returns nil and a message for a non-existent command", function()
      local ok, err = removeSpecialExit(rB2, "no such command")
      assert.is_nil(ok)
      assert.is_string(err)
    end)

    it("clearSpecialExits removes every special exit of a room", function()
      local a = createRoomID(); addRoom(a); setRoomArea(a, areaAlpha)
      addSpecialExit(a, rSandB, "one")
      addSpecialExit(a, rSandA, "two")
      clearSpecialExits(a)
      assert.is_nil(next(getSpecialExitsSwap(a)))
      deleteRoom(a)
    end)

    it("removing the east exit keeps the custom line, door and weight of a special exit named \"e\" (Issue #13142)", function()
      local a = createRoomID(); addRoom(a); setRoomArea(a, areaAlpha); setRoomCoordinates(a, 10, 10, 0)
      local b = createRoomID(); addRoom(b); setRoomArea(b, areaAlpha); setRoomCoordinates(b, 11, 10, 0)
      local c = createRoomID(); addRoom(c); setRoomArea(c, areaAlpha); setRoomCoordinates(c, 13, 12, 0)
      assert.is_true(setExit(a, b, "e"))
      assert.is_true(addSpecialExit(a, c, "e"))
      assert.is_true(addCustomLine(a, {{11, 12, 0}, {13, 12, 0}}, "e", "dash line", {0, 255, 0}, true))
      assert.is_true(setDoor(a, "e", 2))
      assert.is_true(setExitWeight(a, "e", 7))

      assert.is_true(setExit(a, -1, "e"))

      assert.are.equal(-1, getRoomExits(a).east or -1)
      assert.are.equal(c, getSpecialExitsSwap(a)["e"])
      assert.is_table(getCustomLines(a)["e"])
      assert.are.equal(2, getDoors(a)["e"])
      assert.are.equal(7, getExitWeights(a)["e"])
      deleteRoom(a); deleteRoom(b); deleteRoom(c)
    end)

    it("setExit with -1 where there is no east exit keeps the custom line of a special exit named \"e\" (Issue #13142)", function()
      local a = createRoomID(); addRoom(a); setRoomArea(a, areaAlpha); setRoomCoordinates(a, 10, 14, 0)
      local b = createRoomID(); addRoom(b); setRoomArea(b, areaAlpha); setRoomCoordinates(b, 11, 14, 0)
      local c = createRoomID(); addRoom(c); setRoomArea(c, areaAlpha); setRoomCoordinates(c, 12, 14, 0)
      -- addCustomLine only takes "e" while the room has an east exit, so that exit goes once the line is drawn
      assert.is_true(setExit(a, b, "e"))
      assert.is_true(addSpecialExit(a, c, "e"))
      assert.is_true(addCustomLine(a, {{12, 14, 0}}, "e", "solid line", {0, 255, 0}, false))
      assert.is_true(setExit(a, -1, "e"))
      assert.is_table(getCustomLines(a)["e"])

      setExit(a, -1, "e")

      assert.are.equal(c, getSpecialExitsSwap(a)["e"])
      assert.is_table(getCustomLines(a)["e"])
      deleteRoom(a); deleteRoom(b); deleteRoom(c)
    end)

    it("removing the east exit still drops its own custom line, door and weight when no special exit is named \"e\"", function()
      local a = createRoomID(); addRoom(a); setRoomArea(a, areaAlpha); setRoomCoordinates(a, 10, 16, 0)
      local b = createRoomID(); addRoom(b); setRoomArea(b, areaAlpha); setRoomCoordinates(b, 11, 16, 0)
      local c = createRoomID(); addRoom(c); setRoomArea(c, areaAlpha); setRoomCoordinates(c, 13, 18, 0)
      assert.is_true(setExit(a, b, "e"))
      assert.is_true(addSpecialExit(a, c, "climb"))
      assert.is_true(addCustomLine(a, {{11, 16, 0}}, "e", "solid line", {0, 255, 0}, false))
      assert.is_true(addCustomLine(a, {{13, 18, 0}}, "climb", "solid line", {0, 255, 0}, false))
      assert.is_true(setDoor(a, "e", 2))
      assert.is_true(setExitWeight(a, "e", 7))
      lockExit(a, "e", true)

      assert.is_true(setExit(a, -1, "e"))

      assert.is_nil(getCustomLines(a)["e"])
      assert.is_table(getCustomLines(a)["climb"])
      assert.is_nil(getDoors(a)["e"])
      assert.is_nil(getExitWeights(a)["e"])
      assert.is_false(hasExitLock(a, "e"))
      deleteRoom(a); deleteRoom(b); deleteRoom(c)
    end)
  end)

  describe("Tests exit weights", function()
    it("setExitWeight is read back by getExitWeights", function()
      assert.is_true(setExitWeight(rSandA, "east", 7))
      assert.are.equal(7, getExitWeights(rSandA)["e"])
      setExitWeight(rSandA, "east", 0)
    end)

    it("setExitWeight rejects a negative weight with nil and a message", function()
      local ok, err = setExitWeight(rSandA, "east", -1)
      assert.is_nil(ok)
      assert.is_string(err)
    end)

    it("setExitWeight returns nil and a message for a direction with no exit", function()
      local ok, err = setExitWeight(rSandA, "down", 3)
      assert.is_nil(ok)
      assert.is_string(err)
    end)

    it("getExitWeights returns an empty table for a room with no weights", function()
      assert.is_nil(next(getExitWeights(rB1)))
    end)

    it("getExitWeights returns an empty table for an unknown room by default", function()
      local weights = getExitWeights(missingRoomId)
      assert.is_table(weights)
      assert.is_nil(next(weights))
    end)

    it("getExitWeights with full error reporting returns nil and a message for an unknown room", function()
      local weights, err = getExitWeights(missingRoomId, true)
      assert.is_nil(weights)
      assert.are.equal(string.format("number %d is not a valid roomID", missingRoomId), err)
    end)

    it("full error reporting flags must be booleans", function()
      assert.has_error(function() getExitWeights(rSandA, "yes") end)
      assert.has_error(function() getMapLabels(areaAlpha, 1) end)
      assert.has_error(function() setRoomWeight(rSandA, 1, "yes") end)
    end)

    it("getExitWeights with full error reporting still returns the weights of a known room", function()
      assert.is_true(setExitWeight(rSandA, "east", 7))
      assert.are.equal(7, getExitWeights(rSandA, true)["e"])
      setExitWeight(rSandA, "east", 0)
    end)
  end)

  describe("Tests exit locks", function()
    it("lockExit is read back by hasExitLock", function()
      lockExit(rSandA, "east", true)
      assert.is_true(hasExitLock(rSandA, "east"))
      lockExit(rSandA, "east", false)
      assert.is_false(hasExitLock(rSandA, "east"))
    end)

    it("hasExitLock returns nothing for an unknown room", function()
      assert.is_nil(hasExitLock(missingRoomId, "east"))
    end)

    it("hasExitLock names the type of a direction it cannot use (#10670)", function()
      local function expected(typeName)
        return "hasExitLock: bad argument #2 type (direction as number or string expected, got " .. typeName .. "!)"
      end
      for _, bad in ipairs({ {}, true, print }) do
        assert.has_error(function() hasExitLock(rSandA, bad) end, expected(type(bad)))
      end
      assert.has_error(function() hasExitLock(rSandA, nil) end, expected("nil"))
      -- 0 is a number but no direction, so it is refused on the same path
      assert.has_error(function() hasExitLock(rSandA, 0) end)
    end)

    it("lockSpecialExit is read back by hasSpecialExitLock", function()
      assert.is_true(lockSpecialExit(rB2, 0, "enter gate", true))
      assert.is_true(hasSpecialExitLock(rB2, 0, "enter gate"))
      assert.is_true(lockSpecialExit(rB2, 0, "enter gate", false))
      assert.is_false(hasSpecialExitLock(rB2, 0, "enter gate"))
    end)

    it("lockSpecialExit returns nil and a message for a non-existent command", function()
      local ok, err = lockSpecialExit(rB2, 0, "no such command", true)
      assert.is_nil(ok)
      assert.is_string(err)
    end)

    it("hasSpecialExitLock returns nil and a message for a non-existent command", function()
      local ok, err = hasSpecialExitLock(rB2, 0, "no such command")
      assert.is_nil(ok)
      assert.is_string(err)
    end)
  end)

  describe("Tests doors", function()
    it("setDoor is read back by getDoors", function()
      assert.is_true(setDoor(rSandA, "e", 2))
      assert.are.equal(2, getDoors(rSandA)["e"])
      setDoor(rSandA, "e", 0)
    end)

    it("setDoor rejects an out-of-range door type with nil and a message", function()
      local ok, err = setDoor(rSandA, "e", 9)
      assert.is_nil(ok)
      assert.is_string(err)
    end)

    it("setDoor returns nil and a message for a direction with no exit", function()
      local ok, err = setDoor(rSandA, "w", 1)
      assert.is_nil(ok)
      assert.is_string(err)
    end)

    it("getDoors returns nil and a message for an unknown room", function()
      local doors, err = getDoors(missingRoomId)
      assert.is_nil(doors)
      assert.is_string(err)
    end)
  end)

  describe("Tests custom exit lines", function()
    it("addCustomLine is read back by getCustomLines1 and removed by removeCustomLine", function()
      assert.is_true(addCustomLine(rSandA, {{2, 2, 0}}, "e", "dash line", {10, 20, 30}, true))
      local lines = getCustomLines1(rSandA)
      assert.is_table(lines["e"])
      assert.are.equal("dash line", lines["e"]["attributes"]["style"])
      assert.is_true(lines["e"]["attributes"]["arrow"])
      assert.is_true(removeCustomLine(rSandA, "e"))
      assert.is_nil(getCustomLines1(rSandA)["e"])
    end)

    it("getCustomLines uses 0-based point indexing for compatibility", function()
      addCustomLine(rSandA, {{2, 2, 0}}, "e", "solid line", {1, 2, 3}, false)
      local lines = getCustomLines(rSandA)
      assert.is_table(lines["e"])
      assert.is_not_nil(lines["e"]["points"][0])
      removeCustomLine(rSandA, "e")
    end)

    it("getCustomLines names every line style back", function()
      -- the 0-based form spells the styles out in a switch of its own, so it can
      -- drift from the 1-based one above without either being noticed
      for _, style in ipairs({"solid line", "dot line", "dash line", "dash dot line", "dash dot dot line"}) do
        assert.is_true(addCustomLine(rSandA, {{2, 2, 0}}, "e", style, {0, 0, 0}, false), style)
        assert.are.equal(style, getCustomLines(rSandA)["e"]["attributes"]["style"], style)
        assert.is_true(removeCustomLine(rSandA, "e"))
      end
    end)

    it("addCustomLine takes each of the twelve short direction names", function()
      local shortNames = {"n", "ne", "e", "se", "s", "sw", "w", "nw", "up", "down", "in", "out"}
      local longNames = {"north", "northeast", "east", "southeast", "south", "southwest",
                         "west", "northwest", "up", "down", "in", "out"}
      local hub = createRoomID(); addRoom(hub); setRoomArea(hub, areaAlpha)
      local targets = {}
      finally(function()
        deleteRoom(hub)
        for _, id in ipairs(targets) do deleteRoom(id) end
      end)

      for index, long in ipairs(longNames) do
        local target = createRoomID(); addRoom(target); setRoomArea(target, areaAlpha)
        targets[#targets + 1] = target
        assert.is_true(setExit(hub, target, long), long)
        assert.is_true(addCustomLine(hub, {{index, index, 0}}, shortNames[index], "solid line", {0, 0, 0}, false),
                       shortNames[index])
      end

      local lines = getCustomLines1(hub)
      for index, short in ipairs(shortNames) do
        assert.is_table(lines[short], short)
        assert.are.equal(index, lines[short].points[1][1], short)
      end
    end)

    it("addCustomLine refuses every short direction name a room has no exit in", function()
      local lonely = createRoomID(); addRoom(lonely); setRoomArea(lonely, areaAlpha)
      finally(function() deleteRoom(lonely) end)

      for _, short in ipairs({"n", "ne", "e", "se", "s", "sw", "w", "nw", "up", "down", "in", "out"}) do
        local ok, err = addCustomLine(lonely, {{1, 1, 0}}, short, "solid line", {0, 0, 0}, false)
        assert.is_nil(ok, short)
        assert.is_truthy(err:find("does not have an exit in a direction", 1, true), err)
      end
    end)

    it("addCustomLine rejects a direction the room has no exit for", function()
      local ok, err = addCustomLine(rSandA, {{1, 1, 0}}, "w", "solid line", {0, 0, 0}, false)
      assert.is_nil(ok)
      assert.is_string(err)
    end)

    it("addCustomLine draws a line to a target given as a room number", function()
      assert.is_true(addCustomLine(rSandA, rSandB, "e", "solid line", {0, 0, 0}, false))
      assert.is_table(getCustomLines1(rSandA)["e"])
      removeCustomLine(rSandA, "e")
    end)

    it("addCustomLine rejects an empty coordinate table (Issue #5272 crash guard)", function()
      local ok, err = addCustomLine(rSandA, {{}}, "e", "solid line", {0, 0, 0}, false)
      assert.is_nil(ok)
      assert.is_string(err)
    end)

    it("addCustomLine rejects a coordinate outside the range of room coordinates", function()
      for _, point in ipairs({{math.huge, 2, 0}, {2, -math.huge, 0}, {2, 2, 0 / 0}, {1e308, 2, 0}, {2, -2147483649, 0}, {2, 2, 2147483648}}) do
        local ok, err = addCustomLine(rSandA, {{2, 2, 0}, point}, "e", "solid line", {0, 0, 0}, false)
        assert.is_nil(ok)
        assert.is_truthy(err:find("is outside the range of room coordinates", 1, true), err)
        assert.is_nil(getCustomLines1(rSandA)["e"])
      end
    end)

    it("addCustomLine accepts a point at either end of the range of room coordinates", function()
      assert.is_true(addCustomLine(rSandA, {{-2147483648, 2147483647, 0}, {2147483647, -2147483648, 0}}, "e", "solid line", {0, 0, 0}, false))
      assert.are.equal(2, #getCustomLines1(rSandA)["e"].points)
      assert.is_true(removeCustomLine(rSandA, "e"))
    end)

    it("addCustomLine rejects a target room in a different area", function()
      local ok, err = addCustomLine(rSandA, rB1, "e", "solid line", {0, 0, 0}, false)
      assert.is_nil(ok)
      assert.is_string(err)
    end)

    it("addCustomLine rejects an invalid line style", function()
      local ok, err = addCustomLine(rSandA, {{2, 2, 0}}, "e", "wiggly line", {0, 0, 0}, false)
      assert.is_nil(ok)
      assert.are.equal('line style must be "solid line", "dot line", "dash line", "dash dot line" or "dash dot dot line", got "wiggly line"', err)
    end)

    it("addCustomLine rejects an out-of-range colour component", function()
      local ok, err = addCustomLine(rSandA, {{2, 2, 0}}, "e", "solid line", {256, 0, 0}, false)
      assert.is_nil(ok)
      assert.is_string(err)
    end)

    it("addCustomLine refuses a colour table missing its red, green or blue entry", function()
      local cases = {
        {{}, "red", 1},
        {{12}, "green", 2},
        {{0, 255}, "blue", 3},
        {{0, 255, alpha = 128}, "blue", 3},
        {{[1] = 0, [2] = 255, [5] = 9}, "blue", 3},
        {{255, nil, 0, 7}, "green", 2},
        {{r = 255, g = 128, b = 0}, "red", 1},
      }
      for _, case in ipairs(cases) do
        local ok, err = addCustomLine(rSandA, {{2, 2, 0}}, "e", "solid line", case[1], false)
        assert.is_nil(ok)
        assert.are.equal(("the color table in the fifth argument has no %s color component (item #%d) but red, green and blue are all needed"):format(case[2], case[3]), err)
      end
      assert.is_nil(getCustomLines1(rSandA)["e"])
    end)

    it("addCustomLine takes the first three entries of a longer colour table as red, green and blue", function()
      assert.is_true(addCustomLine(rSandA, {{2, 2, 0}}, "e", "solid line", {10, 20, 30, 128}, false))
      assert.are.same({10, 20, 30}, getCustomLines1(rSandA)["e"]["attributes"]["color"])
      assert.is_true(removeCustomLine(rSandA, "e"))
    end)

    it("addCustomLine hard-errors when the second argument is neither number nor table", function()
      assert.has_error(function() addCustomLine(rSandA, "notvalid", "e", "solid line", {0, 0, 0}, false) end)
    end)

    it("getCustomLines1 names every line style back", function()
      -- the reader turns each stored Qt pen style back into a name of its own,
      -- and only two of the five are written anywhere else in this file
      for _, style in ipairs({"solid line", "dot line", "dash line", "dash dot line", "dash dot dot line"}) do
        assert.is_true(addCustomLine(rSandA, {{2, 2, 0}}, "e", style, {0, 0, 0}, false), style)
        assert.are.equal(style, getCustomLines1(rSandA)["e"]["attributes"]["style"], style)
        assert.is_true(removeCustomLine(rSandA, "e"))
      end
    end)

    it("addCustomLine hard-errors when a point in the coordinate list is not a table", function()
      local ok, err = pcall(addCustomLine, rSandA, {{1, 1, 0}, 7}, "e", "solid line", {0, 0, 0}, false)
      assert.is_false(ok)
      assert.is_truthy(tostring(err):find("table item index #2 type", 1, true), tostring(err))
    end)

    it("addCustomLine hard-errors and names the coordinate that is not a number", function()
      for index, name in ipairs({"x", "y", "z"}) do
        local point = {0, 0, 0}
        point[index] = "not a number"
        local ok, err = pcall(addCustomLine, rSandA, {point}, "e", "solid line", {0, 0, 0}, false)
        assert.is_false(ok, name)
        assert.is_truthy(tostring(err):find(("as the %s-coordinate"):format(name), 1, true), tostring(err))
      end
    end)

    it("getCustomLines1 returns nil and a message for an unknown room", function()
      local lines, err = getCustomLines1(missingRoomId)
      assert.is_nil(lines)
      assert.is_string(err)
    end)
  end)

  describe("Tests custom environment colours", function()
    it("setCustomEnvColor is read back by getCustomEnvColorTable", function()
      assert.is_true(setCustomEnvColor(500, 11, 22, 33, 44))
      local colors = getCustomEnvColorTable()
      assert.is_table(colors[500])
      assert.are.equal(11, colors[500][1])
      assert.are.equal(22, colors[500][2])
      assert.are.equal(33, colors[500][3])
      assert.are.equal(44, colors[500][4])
    end)

    it("setCustomEnvColor for IDs 257-272 also updates the profile ANSI colour (documented sync)", function()
      -- Since Mudlet 4.20 setting 257-272 deliberately mutates the profile's
      -- mapper colours; getCustomEnvColorTable reflects the stored value. This
      -- is profile state that outlives even deleteMap, so restore it from a
      -- finally() hook: a failed assertion below must not leave the persistent
      -- self-test profile stuck on the test colour for later runs.
      local before = getCustomEnvColorTable()[257]
      finally(function()
        setCustomEnvColor(257, before[1], before[2], before[3], before[4])
      end)
      assert.is_true(setCustomEnvColor(257, 1, 2, 3, 255))
      local colors = getCustomEnvColorTable()
      assert.are.equal(1, colors[257][1])
      assert.are.equal(2, colors[257][2])
      assert.are.equal(3, colors[257][3])
    end)

    it("setCustomEnvColor returns nil and a message for an out-of-range component", function()
      local ok, err = setCustomEnvColor(501, 256, 0, 0)
      assert.is_nil(ok)
      assert.is_string(err)
    end)

    it("setCustomEnvColor names whichever colour component was out of range", function()
      local ok, green = setCustomEnvColor(501, 0, 256, 0)
      assert.is_nil(ok)
      assert.is_truthy(green:find("green color component 256", 1, true), green)

      local blue
      ok, blue = setCustomEnvColor(501, 0, 0, -1)
      assert.is_nil(ok)
      assert.is_truthy(blue:find("blue color component -1", 1, true), blue)

      local alpha
      ok, alpha = setCustomEnvColor(501, 0, 0, 0, 300)
      assert.is_nil(ok)
      assert.is_truthy(alpha:find("alpha color component 300", 1, true), alpha)
    end)
  end)

  describe("Tests map labels", function()
    local labelId

    it("createMapLabel returns a numeric label ID", function()
      labelId = createMapLabel(areaAlpha, "MapperSpecLabel", 0, 0, 0, 255, 255, 255, 0, 0, 0)
      assert.is_number(labelId)
      assert.is_true(labelId >= 0)
    end)

    it("getMapLabels lists the label by ID and text", function()
      local labels = getMapLabels(areaAlpha)
      assert.is_table(labels)
      assert.are.equal("MapperSpecLabel", labels[labelId])
    end)

    it("getMapLabels with full error reporting still lists the labels of a known area", function()
      assert.are.equal("MapperSpecLabel", getMapLabels(areaAlpha, true)[labelId])
    end)

    it("getMapLabels returns an empty table for an unknown area by default", function()
      local labels = getMapLabels(missingAreaId)
      assert.is_table(labels)
      assert.is_nil(next(labels))
    end)

    it("getMapLabels with full error reporting returns nil and a message for an unknown area", function()
      local labels, err = getMapLabels(missingAreaId, true)
      assert.is_nil(labels)
      assert.are.equal(string.format("areaID %d does not exist", missingAreaId), err)
    end)

    it("getMapLabel returns the properties of a label looked up by ID", function()
      local label = getMapLabel(areaAlpha, labelId)
      assert.is_table(label)
      assert.are.equal("MapperSpecLabel", label.Text)
    end)

    it("getMapLabel returns nil and a message for an unknown area", function()
      local label, err = getMapLabel(missingAreaId, 0)
      assert.is_nil(label)
      assert.is_string(err)
    end)

    -- An XPM can be written from a spec as text; a "None" colour makes it a
    -- transparent one, the yardstick for a label that drew nothing.
    local function writeXpm(path, transparent)
      local image = assert(io.open(path, "w"))
      local colours = transparent and '"a c None",\n"b c None",\n' or '"a c #ff0000",\n"b c #0000ff",\n'
      image:write('/* XPM */\nstatic char * spec_xpm[] = {\n"2 2 2 1",\n' .. colours .. '"ab",\n"ba"};\n')
      image:close()
    end

    it("createMapImageLabel returns nil and a message for an image it cannot read", function()
      local missing = getMudletHomeDir() .. "/nonexistent.png"
      local garbage = getMudletHomeDir() .. "/mapper_spec_garbage.png"
      local empty = getMudletHomeDir() .. "/mapper_spec_empty.png"
      local labelsBefore = getMapLabels(areaAlpha)
      finally(function()
        for id in pairs(getMapLabels(areaAlpha)) do
          if labelsBefore[id] == nil then
            deleteMapLabel(areaAlpha, id)
          end
        end
        os.remove(garbage)
        os.remove(empty)
      end)
      os.remove(missing)
      local file = assert(io.open(garbage, "w"))
      file:write("not an image")
      file:close()
      assert(io.open(empty, "w")):close()
      for _, path in ipairs({missing, garbage, empty}) do
        local id, err = createMapImageLabel(areaAlpha, path, 0, 0, 0, 10, 10, 30.0, true)
        assert.is_nil(id, path)
        assert.are.equal(("image file '%s' could not be read"):format(path), err)
      end
      assert.are.same(labelsBefore, getMapLabels(areaAlpha))
    end)

    it("createMapImageLabel returns -1 for an unknown area, whatever the image", function()
      local imagePath = getMudletHomeDir() .. "/mapper_spec_unknown_area_label.xpm"
      writeXpm(imagePath)
      finally(function() os.remove(imagePath) end)
      assert.are.equal(-1, createMapImageLabel(missingAreaId, imagePath, 0, 0, 0, 10, 10, 30.0, true))
      assert.are.equal(-1, createMapImageLabel(missingAreaId, getMudletHomeDir() .. "/nonexistent.png", 0, 0, 0, 10, 10, 30.0, true))
    end)

    it("createMapImageLabel names the temporary argument when it is not a boolean", function()
      local ok, err = pcall(createMapImageLabel, areaAlpha, "", 0, 0, 0, 10, 10, 30.0, true, "yes")
      assert.is_false(ok)
      assert.truthy(err:find("bad argument #10 type (temporary as boolean", 1, true), err)
    end)

    -- Reads the width and height from the IHDR chunk of a base64-encoded PNG
    local function pngSize(base64)
      local alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/"
      local bytes = {}
      for i = 1, 32, 4 do
        local n = 0
        for j = i, i + 3 do
          n = n * 64 + alphabet:find(base64:sub(j, j), 1, true) - 1
        end
        bytes[#bytes + 1] = math.floor(n / 65536) % 256
        bytes[#bytes + 1] = math.floor(n / 256) % 256
        bytes[#bytes + 1] = n % 256
      end
      local function uint32(at)
        return ((bytes[at] * 256 + bytes[at + 1]) * 256 + bytes[at + 2]) * 256 + bytes[at + 3]
      end
      return uint32(17), uint32(21)
    end

    it("createMapImageLabel keeps the image of a huge label to a bounded size", function()
      local imagePath = getMudletHomeDir() .. "/mapper_spec_huge_label.xpm"
      local blankPath = getMudletHomeDir() .. "/mapper_spec_huge_blank_label.xpm"
      writeXpm(imagePath)
      writeXpm(blankPath, true)
      -- 10000 by 2000 pixels at this zoom, over the 4096 x 4096 pixel budget
      local id, blankId
      finally(function()
        if id then
          deleteMapLabel(areaAlpha, id)
        end
        if blankId then
          deleteMapLabel(areaAlpha, blankId)
        end
        os.remove(imagePath)
        os.remove(blankPath)
      end)
      id = assert(createMapImageLabel(areaAlpha, imagePath, 0, 0, 0, 1000, 200, 10.0, true))
      blankId = assert(createMapImageLabel(areaAlpha, blankPath, 0, 0, 0, 1000, 200, 10.0, true))
      local label = getMapLabel(areaAlpha, id)
      assert.are_not.equal(getMapLabel(areaAlpha, blankId).Pixmap, label.Pixmap)
      assert.are.same({1000, 200}, {label.Width, label.Height})
      local width, height = pngSize(label.Pixmap)
      local message = string.format("the label's image is %d x %d", width, height)
      assert.is_true(width * height < 4100 * 4100, message)
      assert.is_true(math.abs(width / height - 5) < 0.01, message)
    end)

    it("createMapImageLabel draws an ordinary label at its full size", function()
      local imagePath = getMudletHomeDir() .. "/mapper_spec_ordinary_label.xpm"
      writeXpm(imagePath)
      local id
      finally(function()
        if id then
          deleteMapLabel(areaAlpha, id)
        end
        os.remove(imagePath)
      end)
      id = assert(createMapImageLabel(areaAlpha, imagePath, 0, 0, 0, 10, 4, 30.0, true))
      assert.are.same({300, 120}, {pngSize(getMapLabel(areaAlpha, id).Pixmap)})
    end)

    it("getMapLabel returns nil and a message for a labelID the area has not got", function()
      local label, err = getMapLabel(areaAlpha, 999999)
      assert.is_nil(label)
      assert.is_truthy(err:find("does not exist in area", 1, true), err)
    end)

    it("getMapLabel returns nil and a message for a negative labelID", function()
      local label, err = getMapLabel(areaAlpha, -1)
      assert.is_nil(label)
      assert.is_truthy(err:find("it must be zero or greater", 1, true), err)
    end)

    it("getMapLabel returns an empty table for an area that has no labels", function()
      local labels = getMapLabel(areaGamma, 0)
      assert.is_table(labels)
      assert.is_nil(next(labels))
    end)

    it("getMapLabel looked up by text returns every label carrying it", function()
      local first = createMapLabel(areaBeta, "MapperSpecShared", 0, 0, 0, 255, 255, 255, 0, 0, 0)
      local second = createMapLabel(areaBeta, "MapperSpecShared", 1, 1, 0, 255, 255, 255, 0, 0, 0)
      local other = createMapLabel(areaBeta, "MapperSpecOther", 2, 2, 0, 255, 255, 255, 0, 0, 0)
      finally(function()
        for _, id in ipairs({first, second, other}) do deleteMapLabel(areaBeta, id) end
      end)

      -- the text form answers with a table keyed by label id, unlike the id
      -- form which answers with the one label's properties
      local labels = getMapLabel(areaBeta, "MapperSpecShared")
      assert.is_table(labels)
      assert.is_table(labels[first])
      assert.are.equal("MapperSpecShared", labels[first].Text)
      assert.are.same({1, 1, 0}, {labels[second].X, labels[second].Y, labels[second].Z})
      assert.is_nil(labels[other])
    end)

    it("createMapLabel takes the lowest label id that is free", function()
      local area = addAreaName("MapperSpecLabelIds")
      finally(function() deleteArea(area) end)
      local function create()
        return createMapLabel(area, "MapperSpecId", 0, 0, 0, 255, 255, 255, 0, 0, 0, 30, 10)
      end

      assert.are.same({0, 1, 2, 3}, {create(), create(), create(), create()})
      deleteMapLabel(area, 1)
      assert.are.equal(1, create())
      assert.are.equal(4, create())
      deleteMapLabel(area, 0)
      deleteMapLabel(area, 2)
      assert.are.same({0, 2, 5}, {create(), create(), create()})
      deleteMapLabel(area, 5)
      deleteMapLabel(area, 4)
      assert.are.equal(4, create())
    end)

    it("getMapLabel hard-errors when the label is neither a number nor a string", function()
      assert.has_error(function() getMapLabel(areaAlpha, true) end)
    end)

    it("deleteMapLabel removes the label from getMapLabels", function()
      deleteMapLabel(areaAlpha, labelId)
      assert.is_nil(getMapLabels(areaAlpha)[labelId])
    end)
  end)

  describe("Tests room user data", function()
    it("setRoomUserData is read back by getRoomUserData", function()
      assert.is_true(setRoomUserData(rSandA, "colour", "blue"))
      assert.are.equal("blue", getRoomUserData(rSandA, "colour"))
    end)

    it("getRoomUserData returns an empty string for a missing key in back-compat mode", function()
      assert.are.equal("", getRoomUserData(rSandA, "no-such-key"))
    end)

    it("getRoomUserData returns nil and a message for a missing key with full error reporting", function()
      local value, err = getRoomUserData(rSandA, "no-such-key", true)
      assert.is_nil(value)
      assert.is_string(err)
    end)

    it("getRoomUserData returns an empty string for an unknown room in back-compat mode", function()
      assert.are.equal("", getRoomUserData(missingRoomId, "colour"))
    end)

    it("getRoomUserData returns nil and a message for an unknown room with full error reporting", function()
      local value, err = getRoomUserData(missingRoomId, "colour", true)
      assert.is_nil(value)
      assert.are.equal(string.format("number %d is not a valid roomID", missingRoomId), err)
    end)

    it("getRoomUserDataKeys lists the keys of a room", function()
      setRoomUserData(rSandB, "alpha", "1")
      setRoomUserData(rSandB, "beta", "2")
      local keys = getRoomUserDataKeys(rSandB)
      assert.is_table(keys)
      local set = {}
      for _, k in pairs(keys) do set[k] = true end
      assert.is_true(set["alpha"])
      assert.is_true(set["beta"])
    end)

    it("getAllRoomUserData returns the whole key/value map", function()
      local data = getAllRoomUserData(rSandB)
      assert.is_table(data)
      assert.are.equal("1", data["alpha"])
    end)

    it("clearRoomUserDataItem removes a single key", function()
      setRoomUserData(rSandB, "toremove", "x")
      assert.is_true(clearRoomUserDataItem(rSandB, "toremove"))
      assert.is_false(clearRoomUserDataItem(rSandB, "toremove"))
    end)

    it("clearRoomUserData empties the room and returns false when already empty", function()
      local id = createRoomID(); addRoom(id); setRoomArea(id, areaAlpha)
      setRoomUserData(id, "k", "v")
      assert.is_true(clearRoomUserData(id))
      assert.is_nil(next(getAllRoomUserData(id)))
      assert.is_false(clearRoomUserData(id))
      deleteRoom(id)
    end)

    it("setRoomUserData returns nil and a message for an unknown room", function()
      local ok, err = setRoomUserData(missingRoomId, "k", "v")
      assert.is_nil(ok)
      assert.is_string(err)
    end)

    it("searchRoomUserData with no arguments lists all room-data keys", function()
      setRoomUserData(rSandA, "searchable", "yes")
      local keys = searchRoomUserData()
      assert.is_table(keys)
      local set = {}
      for _, k in pairs(keys) do set[k] = true end
      assert.is_true(set["searchable"])
    end)

    it("searchRoomUserData with a key and value returns the matching room IDs", function()
      setRoomUserData(rSandA, "team", "red")
      local rooms = searchRoomUserData("team", "red")
      assert.is_table(rooms)
      local set = {}
      for _, id in pairs(rooms) do set[id] = true end
      assert.is_true(set[rSandA])
    end)

    it("searchRoomUserData with only a key lists that key's values once each, in order", function()
      local shared = createRoomID(); addRoom(shared); setRoomArea(shared, areaAlpha)
      finally(function() deleteRoom(shared) end)
      setRoomUserData(rSandA, "banner", "zulu")
      setRoomUserData(rSandB, "banner", "alpha")
      -- a second room carrying a value already seen, so a form that listed one
      -- entry per room rather than per value is caught
      setRoomUserData(shared, "banner", "alpha")

      assert.are.same({"alpha", "zulu"}, searchRoomUserData("banner"))
    end)

    it("searchRoomUserData returns every room carrying the value, in id order", function()
      local shared = createRoomID(); addRoom(shared); setRoomArea(shared, areaAlpha)
      finally(function() deleteRoom(shared) end)
      setRoomUserData(rSandB, "flag", "alpha")
      setRoomUserData(shared, "flag", "alpha")

      local expected = {rSandB, shared}
      table.sort(expected)
      assert.are.same(expected, searchRoomUserData("flag", "alpha"))
    end)
  end)

  describe("Tests room name offset and visibility", function()
    -- these three wrap the room.ui_nameOffset / room.ui_showName user data
    -- keys the map renderer reads, so the round trip is the observable effect
    after_each(function()
      clearRoomUserDataItem(rSandA, "room.ui_nameOffset")
      clearRoomUserDataItem(rSandA, "room.ui_showName")
    end)

    it("getRoomNameOffset returns zeroes for a room that has never been offset", function()
      assert.are.same({0, 0}, {getRoomNameOffset(rSandA)})
    end)

    it("setRoomNameOffset round-trips an x and y shift", function()
      setRoomNameOffset(rSandA, 3, 4)
      assert.are.same({3, 4}, {getRoomNameOffset(rSandA)})
      assert.are.equal("3 4", getRoomUserData(rSandA, "room.ui_nameOffset"))
    end)

    it("setRoomNameOffset stores only the y shift when x is zero", function()
      setRoomNameOffset(rSandA, 0, 5)
      assert.are.equal("5", getRoomUserData(rSandA, "room.ui_nameOffset"))
      assert.are.same({0, 5}, {getRoomNameOffset(rSandA)})
    end)

    it("getRoomNameOffset reads a legacy single value as the y shift", function()
      setRoomUserData(rSandA, "room.ui_nameOffset", "7")
      assert.are.same({0, 7}, {getRoomNameOffset(rSandA)})
    end)

    it("setRoomNameVisible writes the flag the renderer looks for", function()
      setRoomNameVisible(rSandA, true)
      assert.are.equal("1", getRoomUserData(rSandA, "room.ui_showName"))
      setRoomNameVisible(rSandA, false)
      assert.are.equal("0", getRoomUserData(rSandA, "room.ui_showName"))
    end)

    it("all three reject arguments of the wrong type", function()
      assert.has_error(function() getRoomNameOffset("1") end)
      assert.has_error(function() setRoomNameOffset(rSandA, "1", 1) end)
      assert.has_error(function() setRoomNameOffset(rSandA, 1, "1") end)
      assert.has_error(function() setRoomNameVisible(rSandA, "yes") end)
    end)

    it("getRoomNameOffset keeps the sign of a negative shift", function()
      setRoomNameOffset(rSandA, -3, -4)
      assert.are.equal("-3 -4", getRoomUserData(rSandA, "room.ui_nameOffset"))
      assert.are.same({-3, -4}, {getRoomNameOffset(rSandA)})
    end)

    it("getRoomNameOffset keeps the sign of a mixed pair", function()
      setRoomNameOffset(rSandA, -3, 4)
      assert.are.same({-3, 4}, {getRoomNameOffset(rSandA)})
      setRoomNameOffset(rSandA, 3, -4)
      assert.are.same({3, -4}, {getRoomNameOffset(rSandA)})
    end)

    it("getRoomNameOffset keeps the sign of a lone negative y shift", function()
      -- x == 0 makes setRoomNameOffset store the y shift on its own, which is
      -- the one-value branch of the reader
      setRoomNameOffset(rSandA, 0, -5)
      assert.are.equal("-5", getRoomUserData(rSandA, "room.ui_nameOffset"))
      assert.are.same({0, -5}, {getRoomNameOffset(rSandA)})
    end)

    it("getRoomNameOffset keeps the sign of a fractional offset", function()
      -- T2DMap reads the same user data with QString::toDouble(), so the Lua
      -- getter has to accept everything the renderer does
      setRoomUserData(rSandA, "room.ui_nameOffset", "-1.5 -2.5")
      assert.are.same({-1.5, -2.5}, {getRoomNameOffset(rSandA)})
    end)
  end)

  describe("Tests area user data", function()
    it("setAreaUserData is read back by getAreaUserData", function()
      assert.is_true(setAreaUserData(areaAlpha, "climate", "temperate"))
      assert.are.equal("temperate", getAreaUserData(areaAlpha, "climate"))
    end)

    it("getAllAreaUserData returns the whole key/value map", function()
      setAreaUserData(areaAlpha, "climate", "temperate")
      local data = getAllAreaUserData(areaAlpha)
      assert.is_table(data)
      assert.are.equal("temperate", data["climate"])
    end)

    it("getAreaUserData returns nil and a message for a missing key", function()
      local value, err = getAreaUserData(areaAlpha, "no-such-key")
      assert.is_nil(value)
      assert.is_string(err)
    end)

    it("setAreaUserData rejects an empty key with nil and a message", function()
      local ok, err = setAreaUserData(areaAlpha, "", "value")
      assert.is_nil(ok)
      assert.is_string(err)
    end)

    it("clearAreaUserDataItem removes a single key", function()
      setAreaUserData(areaBeta, "toremove", "x")
      assert.is_true(clearAreaUserDataItem(areaBeta, "toremove"))
      assert.is_false(clearAreaUserDataItem(areaBeta, "toremove"))
    end)

    it("clearAreaUserData empties the area and returns false when already empty", function()
      setAreaUserData(areaGamma, "k", "v")
      assert.is_true(clearAreaUserData(areaGamma))
      assert.is_nil(next(getAllAreaUserData(areaGamma)))
      assert.is_false(clearAreaUserData(areaGamma))
    end)

    it("searchAreaUserData with a key and value returns the matching area IDs", function()
      setAreaUserData(areaBeta, "region", "north")
      local areas = searchAreaUserData("region", "north")
      assert.is_table(areas)
      local set = {}
      for _, id in pairs(areas) do set[id] = true end
      assert.is_true(set[areaBeta])
    end)

    it("getAllAreaUserData returns nil and a message for an unknown area", function()
      local data, err = getAllAreaUserData(missingAreaId)
      assert.is_nil(data)
      assert.is_string(err)
    end)

    it("searchAreaUserData with no arguments lists every area-data key once, in order", function()
      setAreaUserData(areaAlpha, "spec-zulu", "1")
      setAreaUserData(areaBeta, "spec-alpha", "1")
      -- the same key on a second area, so a form that listed one entry per area
      -- rather than per key is caught
      setAreaUserData(areaGamma, "spec-alpha", "2")

      local keys = searchAreaUserData()
      assert.is_table(keys)
      local seen = {}
      for i, key in ipairs(keys) do
        seen[key] = (seen[key] or 0) + 1
        if i > 1 then
          assert.is_true(keys[i - 1] < key, table.concat(keys, ", "))
        end
      end
      assert.are.equal(1, seen["spec-alpha"])
      assert.are.equal(1, seen["spec-zulu"])
    end)

    it("searchAreaUserData with only a key lists that key's values once each, in order", function()
      setAreaUserData(areaAlpha, "spec-region", "zulu")
      setAreaUserData(areaBeta, "spec-region", "alpha")
      setAreaUserData(areaGamma, "spec-region", "alpha")

      assert.are.same({"alpha", "zulu"}, searchAreaUserData("spec-region"))
    end)

    it("searchAreaUserData returns every area carrying the value, in id order", function()
      setAreaUserData(areaBeta, "spec-flag", "alpha")
      setAreaUserData(areaGamma, "spec-flag", "alpha")

      local expected = {areaBeta, areaGamma}
      table.sort(expected)
      assert.are.same(expected, searchAreaUserData("spec-flag", "alpha"))
    end)
  end)

  describe("Tests map user data", function()
    it("setMapUserData is read back by getMapUserData", function()
      assert.is_true(setMapUserData("mapper.spec.key", "value"))
      assert.are.equal("value", getMapUserData("mapper.spec.key"))
    end)

    it("getMapUserData returns nil and a message for a missing key", function()
      local value, err = getMapUserData("mapper.spec.missing")
      assert.is_nil(value)
      assert.is_string(err)
    end)

    it("setMapUserData rejects an empty key with nil and a message", function()
      local ok, err = setMapUserData("", "value")
      assert.is_nil(ok)
      assert.is_string(err)
    end)

    it("getAllMapUserData includes a set key", function()
      setMapUserData("mapper.spec.all", "here")
      local data = getAllMapUserData()
      assert.is_table(data)
      assert.are.equal("here", data["mapper.spec.all"])
    end)

    it("clearMapUserDataItem removes a single key", function()
      setMapUserData("mapper.spec.item", "x")
      assert.is_true(clearMapUserDataItem("mapper.spec.item"))
      assert.is_false(clearMapUserDataItem("mapper.spec.item"))
    end)

    it("clearMapUserData wipes all map user data and reports it had data", function()
      setMapUserData("mapper.spec.clearall", "x")
      assert.is_true(clearMapUserData())
      assert.is_nil(getAllMapUserData()["mapper.spec.clearall"])
    end)

    -- The map draws every room name in the font under the map's room.ui_nameFont
    -- key; a map info contributor is asked again on every paint, so it counts them
    describe("repaints the map when the room name font changes", function()
      local nameFont = "Sans,11,-1,5,50,0,0,0,0,0"
      local paints, painted

      local function waitForPaint(ms)
        local waitedMs = 0
        while paints == 0 and waitedMs < ms do
          pumpEvents(5)
          waitedMs = waitedMs + 5
        end
        return paints > 0
      end

      before_each(function()
        paints = 0
        assert.is_true(registerMapInfo("MapperSpecNameFontPaints", function()
          paints = paints + 1
          return ""
        end))
        assert.is_true(enableMapInfo("MapperSpecNameFontPaints"))
        assert.is_true(centerview(rA1))
        -- Asserted in each test, not here: mudlet-headless never paints the map, and
        -- CI can list a failing test as known but not a failing hook
        painted = waitForPaint(5000)
        -- let the paints this set off settle, so only the change under test is counted
        pumpEvents(100)
        paints = 0
      end)

      after_each(function()
        killMapInfo("MapperSpecNameFontPaints")
        clearMapUserDataItem("room.ui_nameFont")
      end)

      it("in setMapUserData", function()
        assert.is_true(painted, "the map was never painted")
        assert.is_true(setMapUserData("room.ui_nameFont", nameFont))
        assert.is_true(waitForPaint(1000))
      end)

      it("in clearMapUserDataItem", function()
        assert.is_true(painted, "the map was never painted")
        setMapUserData("room.ui_nameFont", nameFont)
        pumpEvents(100)
        paints = 0
        assert.is_true(clearMapUserDataItem("room.ui_nameFont"))
        assert.is_true(waitForPaint(1000))
      end)

      it("in clearMapUserData", function()
        assert.is_true(painted, "the map was never painted")
        setMapUserData("room.ui_nameFont", nameFont)
        pumpEvents(100)
        paints = 0
        assert.is_true(clearMapUserData())
        assert.is_true(waitForPaint(1000))
      end)
    end)
  end)

  describe("Tests user data keys and values that contain a NUL", function()
    local key, otherKey, value = "spec\0nul\0key", "spec\0nul\0other", "before\0after\0"

    it("round-trips through setAreaUserData and getAreaUserData", function()
      finally(function()
        clearAreaUserDataItem(areaAlpha, key)
        clearAreaUserDataItem(areaAlpha, otherKey)
      end)
      assert.is_true(setAreaUserData(areaAlpha, key, value))
      assert.is_true(setAreaUserData(areaAlpha, otherKey, "other"))
      assert.are.equal(value, getAreaUserData(areaAlpha, key))
      assert.are.equal("other", getAreaUserData(areaAlpha, otherKey))
      assert.is_nil(getAreaUserData(areaAlpha, "spec"))
      assert.are.equal(value, getAllAreaUserData(areaAlpha)[key])
      assert.is_truthy(table.contains(searchAreaUserData(), key))
      assert.are.same({value}, searchAreaUserData(key))
      assert.are.same({areaAlpha}, searchAreaUserData(key, value))
      assert.is_true(clearAreaUserDataItem(areaAlpha, key))
      assert.is_nil(getAreaUserData(areaAlpha, key))
    end)

    it("round-trips through setMapUserData and getMapUserData", function()
      finally(function()
        clearMapUserDataItem(key)
        clearMapUserDataItem(otherKey)
      end)
      assert.is_true(setMapUserData(key, value))
      assert.is_true(setMapUserData(otherKey, "other"))
      assert.are.equal(value, getMapUserData(key))
      assert.are.equal("other", getMapUserData(otherKey))
      assert.is_nil(getMapUserData("spec"))
      assert.are.equal(value, getAllMapUserData()[key])
      assert.is_true(clearMapUserDataItem(key))
      assert.is_nil(getMapUserData(key))
    end)

    it("round-trips through setRoomUserData and getRoomUserData", function()
      finally(function()
        clearRoomUserDataItem(rSandA, key)
        clearRoomUserDataItem(rSandA, otherKey)
      end)
      assert.is_true(setRoomUserData(rSandA, key, value))
      assert.is_true(setRoomUserData(rSandA, otherKey, "other"))
      assert.are.equal(value, getRoomUserData(rSandA, key))
      assert.are.equal("other", getRoomUserData(rSandA, otherKey))
      assert.are.equal("", getRoomUserData(rSandA, "spec"))
      assert.are.equal(value, getAllRoomUserData(rSandA)[key])
      assert.is_truthy(table.contains(getRoomUserDataKeys(rSandA), key))
      assert.is_truthy(table.contains(searchRoomUserData(), key))
      assert.are.same({value}, searchRoomUserData(key))
      assert.are.same({rSandA}, searchRoomUserData(key, value))
      assert.is_true(clearRoomUserDataItem(rSandA, key))
      assert.are.equal("", getRoomUserData(rSandA, key))
    end)
  end)

  describe("Tests user data keys and values given as numbers", function()
    it("stores them as strings through every user data function", function()
      finally(function()
        clearAreaUserDataItem(areaAlpha, "4242")
        clearMapUserDataItem("4242")
        clearRoomUserDataItem(rSandA, "4242")
      end)
      assert.is_true(setAreaUserData(areaAlpha, 4242, 17))
      assert.are.equal("17", getAreaUserData(areaAlpha, 4242))
      assert.are.equal("17", getAllAreaUserData(areaAlpha)["4242"])
      assert.are.same({"17"}, searchAreaUserData(4242))
      assert.is_true(clearAreaUserDataItem(areaAlpha, 4242))

      assert.is_true(setMapUserData(4242, 17))
      assert.are.equal("17", getMapUserData(4242))
      assert.are.equal("17", getAllMapUserData()["4242"])
      assert.is_true(clearMapUserDataItem(4242))

      assert.is_true(setRoomUserData(rSandA, 4242, 17))
      assert.are.equal("17", getRoomUserData(rSandA, 4242))
      assert.are.equal("17", getAllRoomUserData(rSandA)["4242"])
      assert.are.same({"17"}, searchRoomUserData(4242))
      assert.are.same({rSandA}, searchRoomUserData(4242, 17))
      assert.is_true(clearRoomUserDataItem(rSandA, 4242))
    end)
  end)

  describe("Tests collision detection", function()
    it("getCollisionLocationsInArea reports coordinates shared by rooms", function()
      local a = createRoomID(); addRoom(a); setRoomArea(a, areaGamma); setRoomCoordinates(a, 7, 7, 7)
      local b = createRoomID(); addRoom(b); setRoomArea(b, areaGamma); setRoomCoordinates(b, 7, 7, 7)
      local collisions = getCollisionLocationsInArea(areaGamma)
      assert.is_table(collisions)
      local found = false
      for _, coordinate in pairs(collisions) do
        if coordinate[1] == 7 and coordinate[2] == 7 and coordinate[3] == 7 then
          found = true
        end
      end
      assert.is_true(found)
      deleteRoom(a); deleteRoom(b)
    end)

    it("getCollisionLocationsInArea returns nil and a message for an unknown area", function()
      local collisions, err = getCollisionLocationsInArea(missingAreaId)
      assert.is_nil(collisions)
      assert.is_string(err)
    end)
  end)

  describe("Tests pathfinding with getPath", function()
    after_each(function()
      -- Guarantee a clean routing graph even if an assertion above failed.
      setExitWeightFilter(nil)
      setExitWeight(rA1, "east", 0)
      lockExit(rA1, "east", false)
      for _, id in ipairs({rA2, rB1, rB2, rG1, rSandA, rSandB}) do
        lockRoom(id, false)
      end
    end)

    it("finds the shortest route and fills the speedwalk globals", function()
      local ok, weight = getPath(rA1, rA3)
      assert.is_true(ok)
      assert.are.equal(2, weight)
      assert.are.same({"e", "e"}, speedWalkDir)
      assert.are.same({tostring(rA2), tostring(rA3)}, speedWalkPath)
    end)

    it("routes across an area boundary", function()
      local ok = getPath(rA1, rB2)
      assert.is_true(ok)
      assert.are.same({"e", "e", "up", "e"}, speedWalkDir)
      assert.are.same({tostring(rA2), tostring(rA3), tostring(rB1), tostring(rB2)}, speedWalkPath)
    end)

    it("routes through a special exit using its command as the direction", function()
      local ok = getPath(rB2, rG1)
      assert.is_true(ok)
      assert.are.same({"enter gate"}, speedWalkDir)
      assert.are.same({tostring(rG1)}, speedWalkPath)
    end)

    it("returns false, -1 and a message when no path exists", function()
      local ok, weight, err = getPath(rA1, rSandA)
      assert.is_false(ok)
      assert.are.equal(-1, weight)
      assert.is_string(err)
    end)

    it("takes the short cut when the start and the target are the same room", function()
      local ok, weight = getPath(rA1, rA1)
      assert.is_true(ok)
      assert.are.equal(0, weight)
      assert.are.same({}, speedWalkPath)
      assert.are.same({}, speedWalkDir)
    end)

    it("gives up when the start room itself is locked", function()
      lockRoom(rA1, true)
      finally(function() lockRoom(rA1, false) end)
      -- a locked room is left out of the routing graph altogether, which is a
      -- different refusal from the reroute around a locked room in the middle
      assert.is_false(getPath(rA1, rA3))
    end)

    it("gives up when the target room itself is locked", function()
      lockRoom(rA3, true)
      finally(function() lockRoom(rA3, false) end)
      assert.is_false(getPath(rA1, rA3))
    end)

    it("finds a route out of a room whose only exit is any one of the twelve", function()
      local directions = {"north", "south", "west", "east", "up", "down",
                          "northeast", "northwest", "southeast", "southwest", "in", "out"}
      -- the search gives up before it starts unless the start room has a usable
      -- exit, and that check spells out one direction per branch
      local area = addAreaName("MapperSpecSoleExitArea")
      local rooms = {}
      finally(function()
        for _, id in ipairs(rooms) do deleteRoom(id) end
        deleteArea(area)
      end)

      for _, direction in ipairs(directions) do
        local from = createRoomID(); addRoom(from); setRoomArea(from, area)
        local to = createRoomID(); addRoom(to); setRoomArea(to, area)
        rooms[#rooms + 1] = from
        rooms[#rooms + 1] = to
        assert.is_true(setExit(from, to, direction), direction)
        assert.is_true(getPath(from, to), direction)
        assert.are.same({tostring(to)}, speedWalkPath, direction)
      end
    end)

    it("looks past a locked special exit for a usable one when there are no normal exits", function()
      local area = addAreaName("MapperSpecSpecialOnlyArea")
      local from = createRoomID(); addRoom(from); setRoomArea(from, area)
      local to = createRoomID(); addRoom(to); setRoomArea(to, area)
      finally(function()
        deleteRoom(from); deleteRoom(to)
        deleteArea(area)
      end)

      -- both commands reach the target, and they are walked in sorted order, so
      -- a search that took no notice of the lock would answer with the locked one
      assert.is_true(addSpecialExit(from, to, "a locked way"))
      assert.is_true(lockSpecialExit(from, to, "a locked way", true))
      assert.is_true(addSpecialExit(from, to, "b open way"))

      assert.is_true(getPath(from, to))
      assert.are.same({"b open way"}, speedWalkDir)
    end)

    it("gives up when every special exit out of the start room is locked", function()
      local area = addAreaName("MapperSpecAllLockedArea")
      local from = createRoomID(); addRoom(from); setRoomArea(from, area)
      local to = createRoomID(); addRoom(to); setRoomArea(to, area)
      finally(function()
        deleteRoom(from); deleteRoom(to)
        deleteArea(area)
      end)

      assert.is_true(addSpecialExit(from, to, "slip past"))
      assert.is_true(lockSpecialExit(from, to, "slip past", true))

      assert.is_false(getPath(from, to))
    end)

    it("returns nil and a message for an invalid source roomID", function()
      local ok, err = getPath(missingRoomId, rA3)
      assert.is_nil(ok)
      assert.is_string(err)
    end)

    it("reroutes when an exit weight makes the short route expensive", function()
      setExitWeight(rA1, "east", 100)
      local ok = getPath(rA1, rA3)
      assert.is_true(ok)
      assert.are.same({"s", "e", "n"}, speedWalkDir)
      assert.are.same({tostring(rA4), tostring(rA5), tostring(rA3)}, speedWalkPath)
    end)

    it("reroutes around a locked room", function()
      lockRoom(rA2, true)
      local ok = getPath(rA1, rA3)
      assert.is_true(ok)
      assert.are.same({tostring(rA4), tostring(rA5), tostring(rA3)}, speedWalkPath)
    end)

    it("leads nowhere through exits into a locked room", function()
      -- the graph build finds an exit's target among the rooms it indexed, which leave out locked
      -- ones, so a lookup falling back to the first index would wire these exits to an unrelated
      -- room; two sources, as one of them may be that first room
      local area = addAreaName("MapperSpecLockedTargetArea")
      local from = createRoomID(); addRoom(from); setRoomArea(from, area)
      local from2 = createRoomID(); addRoom(from2); setRoomArea(from2, area)
      local locked = createRoomID(); addRoom(locked); setRoomArea(locked, area)
      finally(function()
        deleteRoom(from); deleteRoom(from2); deleteRoom(locked)
        deleteArea(area)
      end)
      assert.is_true(setExit(from, locked, "east"))
      assert.is_true(addSpecialExit(from, locked, "climb the wall"))
      assert.is_true(setExit(from2, locked, "west"))
      assert.is_true(lockRoom(locked, true))

      local reached = {}
      for _, source in ipairs({from, from2}) do
        for id in pairs(getRooms()) do
          if id ~= source and getPath(source, id) then
            reached[#reached + 1] = source .. "->" .. id
          end
        end
      end
      assert.are.same({}, reached)
    end)

    for _, clearsItself in ipairs({false, true}) do
      local name = "leads nowhere through an exit into a room the exit weight filter locks"
      it(clearsItself and name .. ", then clears itself" or name, function()
        -- the filter runs during the graph build, after the rooms were indexed
        local area = addAreaName("MapperSpecFilterLockArea")
        local from = createRoomID(); addRoom(from); setRoomArea(from, area)
        local north = createRoomID(); addRoom(north); setRoomArea(north, area)
        local east = createRoomID(); addRoom(east); setRoomArea(east, area)
        finally(function()
          setExitWeightFilter(nil)
          deleteRoom(from); deleteRoom(north); deleteRoom(east)
          deleteArea(area)
        end)
        assert.is_true(setExit(from, north, "north"))
        assert.is_true(setExit(from, east, "east"))
        -- the build offers a room's north exit before its east one
        setExitWeightFilter(function(roomId, exitCommand)
          if roomId == from and exitCommand == "n" then
            lockRoom(east, true)
            if clearsItself then
              setExitWeightFilter(nil)
            end
          end
        end)

        -- the search that builds the graph, so the lock lands mid-build
        assert.is_false(getPath(from, east))
        assert.is_true(roomLocked(east))
        assert.is_true(getPath(from, north))
      end)
    end

    it("keeps its routing graph when a room is set to the area it is already in", function()
      -- the filter only runs while the graph is being rebuilt
      local builds = 0
      setExitWeightFilter(function() builds = builds + 1 end)
      assert.is_true(getPath(rA1, rA3))
      builds = 0
      assert.is_true(setRoomArea(rA2, areaAlpha))
      assert.is_true(setRoomArea({rA1, rA3}, "MapperSpecAlpha"))
      assert.is_true(getPath(rA1, rA3))
      assert.are.equal(0, builds)
      assert.are.equal(areaAlpha, getRoomArea(rA2))

      -- moving a room to another area still rebuilds it, as the filter may route by area
      local moved = createRoomID(); addRoom(moved)
      finally(function() deleteRoom(moved) end)
      -- a new room says it is in -1 before that area holds it, so this must still file it
      assert.is_true(table.contains(getAreaRooms1(-1) or {}, moved))
      setRoomArea(moved, areaAlpha)
      assert.is_true(getPath(rA1, rA3))
      builds = 0
      assert.is_true(setRoomArea(moved, areaBeta))
      assert.is_true(getPath(rA1, rA3))
      assert.is_true(builds > 0)
    end)

    it("reroutes around a locked exit", function()
      lockExit(rA1, "east", true)
      local ok = getPath(rA1, rA3)
      assert.is_true(ok)
      assert.are.same({tostring(rA4), tostring(rA5), tostring(rA3)}, speedWalkPath)
    end)

    it("honours an exit weight filter that blocks every exit", function()
      setExitWeightFilter(function() return "block" end)
      local ok = getPath(rA1, rA3)
      assert.is_false(ok)
    end)

    it("honours an exit weight filter that overrides a weight to reroute", function()
      setExitWeightFilter(function(roomId) if roomId == rA2 then return 100000 end end)
      local ok = getPath(rA1, rA3)
      assert.is_true(ok)
      assert.are.same({tostring(rA4), tostring(rA5), tostring(rA3)}, speedWalkPath)
    end)

    it("treats an exit weight filter returning false as a block", function()
      setExitWeightFilter(function() return false end)
      assert.is_false(getPath(rA1, rA3))
    end)

    it("ignores an exit weight filter returning true", function()
      -- true is not a weight and not the "block" string either, so it is
      -- dropped rather than being read as a block of some sort. Dropping it
      -- leaves the default route, so the call count is what separates that
      -- from a filter that was never consulted at all.
      local calls = 0
      setExitWeightFilter(function() calls = calls + 1; return true end)
      local ok = getPath(rA1, rA3)
      assert.is_true(calls > 0, "the exit weight filter was never called")
      assert.is_true(ok)
      assert.are.same({tostring(rA2), tostring(rA3)}, speedWalkPath)
    end)

    it("clamps an exit weight filter's weight up to one", function()
      -- a weight of zero would let A* cross the map for nothing. The east exit
      -- is made dear enough that the unfiltered search prefers the three hop
      -- south route, so a clamp to one - and only a clamp to one - brings the
      -- two hop route back at a cost of two.
      assert.is_true(setExitWeight(rA1, "east", 50))
      assert.is_true(getPath(rA1, rA3))
      assert.are.same({tostring(rA4), tostring(rA5), tostring(rA3)}, speedWalkPath)

      setExitWeightFilter(function() return 0 end)
      local ok, weight = getPath(rA1, rA3)
      assert.is_true(ok)
      assert.are.same({tostring(rA2), tostring(rA3)}, speedWalkPath)
      assert.are.equal(2, weight)
    end)

    it("clamps an exit weight filter's weight down to what an int can hold", function()
      -- a weight past INT_MAX would wrap round to a cheap, or negative, exit
      setExitWeightFilter(function(roomId) if roomId == rA2 then return 1e18 end end)
      local ok = getPath(rA1, rA3)
      assert.is_true(ok)
      assert.are.same({tostring(rA4), tostring(rA5), tostring(rA3)}, speedWalkPath)
    end)

    it("keeps routing around a locked room when an exit weight filter returns a weight", function()
      lockRoom(rA2, true)
      setExitWeightFilter(function() return 1 end)
      local ok = getPath(rA1, rA3)
      assert.is_true(ok)
      assert.are.same({tostring(rA4), tostring(rA5), tostring(rA3)}, speedWalkPath)
    end)

    it("keeps routing around a locked exit when an exit weight filter returns a weight", function()
      lockExit(rA1, "east", true)
      setExitWeightFilter(function() return 1 end)
      local ok = getPath(rA1, rA3)
      assert.is_true(ok)
      assert.are.same({tostring(rA4), tostring(rA5), tostring(rA3)}, speedWalkPath)
    end)

    it("keeps a locked special exit out of a route when an exit weight filter returns a weight", function()
      assert.is_true(lockSpecialExit(rB2, 0, "enter gate", true))
      finally(function() lockSpecialExit(rB2, 0, "enter gate", false) end)
      setExitWeightFilter(function() return 1 end)
      assert.is_false(getPath(rA1, rG1))
    end)

    it("setExitWeightFilter hard-errors on an argument that is not a function", function()
      assert.has_error(function() setExitWeightFilter("block") end)
    end)

    -- The filter runs while the graph is being built from raw room pointers, so
    -- freeing a room from it would leave the build reading freed memory.
    it("refuses to delete rooms or areas, or replace the map, from inside an exit weight filter", function()
      local victim = createRoomID()
      addRoom(victim)
      setRoomArea(victim, areaAlpha)
      setRoomCoordinates(victim, 0, -5, 0)
      setExit(victim, rA1, "north")
      finally(function()
        setExitWeightFilter(nil)
        deleteRoom(victim)
      end)

      local refusals
      setExitWeightFilter(function(roomId)
        if roomId == victim and not refusals then
          -- missing ids and files, so a guard that stops refusing fails here
          -- rather than taking the shared fixture with it
          refusals = {
            deleteRoom = {deleteRoom(missingRoomId)},
            deleteArea = {deleteArea(missingAreaId)},
            deleteMap = {deleteMap()},
            loadMap = {loadMap(getMudletHomeDir() .. "/no_such_map.xml")},
            loadJsonMap = {loadJsonMap(getMudletHomeDir() .. "/no_such_map.json")},
          }
        end
      end)

      assert.is_true(getPath(rA1, rA3))
      assert.is_table(refusals, "the exit weight filter never saw the victim room")
      for name, result in pairs(refusals) do
        assert.is_nil(result[1], name .. " was not refused")
        assert.is_truthy(result[2]:find("exit weight filter or map info callback", 1, true), name .. ": " .. tostring(result[2]))
      end
      assert.is_true(roomExists(victim))
      assert.is_true(roomExists(rG1))
      assert.are.same({tostring(rA2), tostring(rA3)}, speedWalkPath)
    end)

    -- A nested search would rebuild the graph the outer one is still walking,
    -- and run the filter again for every exit in it.
    it("refuses to find a path from inside an exit weight filter", function()
      local entered, inner = false, nil
      setExitWeightFilter(function()
        if not entered then
          entered = true
          inner = {getPath(rA1, rA3)}
        end
      end)

      assert.is_true(getPath(rA1, rA3))
      assert.are.same({tostring(rA2), tostring(rA3)}, speedWalkPath)
      assert.is_table(inner, "the exit weight filter never ran")
      assert.is_nil(inner[1])
      assert.is_truthy(inner[2]:find("from inside an exit weight filter", 1, true), tostring(inner[2]))
    end)

    it("refuses to speedwalk from inside an exit weight filter", function()
      -- already there, so a gotoRoom that is not refused has nothing to send
      assert.is_true(centerview(rA3))
      local entered, inner = false, nil
      setExitWeightFilter(function()
        if not entered then
          entered = true
          inner = {gotoRoom(rA3)}
        end
      end)

      assert.is_true(getPath(rA1, rA3))
      assert.is_table(inner, "the exit weight filter never ran")
      assert.is_nil(inner[1])
      assert.is_truthy(inner[2]:find("from inside an exit weight filter", 1, true), tostring(inner[2]))
    end)

    -- Both filters below edit what the build has already read, so only a second build sees it
    it("routes through a room the exit weight filter unlocks mid-build", function()
      lockRoom(rA2, true)
      local unlocked = false
      setExitWeightFilter(function()
        if not unlocked then
          unlocked = true
          lockRoom(rA2, false)
        end
      end)

      local ok, weight = getPath(rA1, rA3)
      assert.is_true(unlocked, "the exit weight filter never ran")
      assert.is_true(ok)
      assert.are.equal(2, weight)
      assert.are.same({tostring(rA2), tostring(rA3)}, speedWalkPath)
    end)

    it("uses an exit weight the exit weight filter sets mid-build", function()
      local weighted = false
      setExitWeightFilter(function(roomId)
        if roomId == rA1 and not weighted then
          weighted = true
          setExitWeight(rA1, "east", 10)
        end
      end)

      local ok, weight = getPath(rA1, rA3)
      assert.is_true(weighted, "the exit weight filter never saw rA1")
      assert.is_true(ok)
      assert.are.equal(3, weight)
      assert.are.same({tostring(rA4), tostring(rA5), tostring(rA3)}, speedWalkPath)
    end)

    -- The filter only runs during a graph build, once per exit, so its calls tell how many builds ran
    local function filterCallsPerBuild()
      local calls = 0
      setExitWeightFilter(function() calls = calls + 1 end)
      getPath(rA1, rA3)
      assert.is_true(calls > 0, "the exit weight filter never ran")
      return calls
    end

    it("does not rebuild the graph for exit weight filter edits that change nothing", function()
      local from = createRoomID()
      addRoom(from); setRoomArea(from, areaAlpha); setRoomCoordinates(from, 0, -6, 0)
      local to = createRoomID()
      addRoom(to); setRoomArea(to, areaAlpha); setRoomCoordinates(to, 1, -6, 0)
      finally(function()
        setExitWeightFilter(nil)
        deleteRoom(from); deleteRoom(to)
      end)
      local function edit()
        setExit(from, to, "east")
        setExitWeight(from, "east", 5)
        setRoomWeight(to, 3)
        addSpecialExit(from, to, "jump")
      end
      edit()
      assert.is_true(setExit(from, to, "east"))
      local perBuild = filterCallsPerBuild()
      local calls = 0
      setExitWeightFilter(function()
        calls = calls + 1
        edit()
      end)

      assert.is_true(getPath(from, to))
      assert.are.equal(perBuild, calls)
    end)

    it("rebuilds the graph only once more for an exit weight filter that edits on every build", function()
      local perBuild = filterCallsPerBuild()
      local calls, weight = 0, 1
      setExitWeightFilter(function()
        calls = calls + 1
        weight = 3 - weight
        setExitWeight(rA1, "east", weight)
      end)

      assert.is_true(getPath(rA1, rA3))
      assert.are.equal(2 * perBuild, calls)
      local callsBuilding = calls
      assert.is_true(getPath(rA1, rA3))
      assert.are.equal(callsBuilding, calls)
    end)

    it("routes around a room whose weight went up after the last search", function()
      assert.is_true(getPath(rA1, rA3))
      finally(function() setRoomWeight(rA2, 1) end)
      setRoomWeight(rA2, 10)

      local ok, weight = getPath(rA1, rA3)
      assert.is_true(ok)
      assert.are.equal(3, weight)
      assert.are.same({tostring(rA4), tostring(rA5), tostring(rA3)}, speedWalkPath)
    end)

    it("routes through an exit setExit re-points after the last search", function()
      assert.is_true(getPath(rA1, rA3))
      finally(function() setExit(rA1, rA2, "east") end)
      assert.is_true(setExit(rA1, rA3, "east"))

      local ok, weight = getPath(rA1, rA3)
      assert.is_true(ok)
      assert.are.equal(1, weight)
      assert.are.same({tostring(rA3)}, speedWalkPath)
    end)

    -- Every case above edits the map first, so its first search is on a graph
    -- that has just been rebuilt. These four do not, which is what puts them on
    -- the state findPath() carries from one search to the next.

    it("does not inherit the previous search's state", function()
      local firstOk = getPath(rA1, rA3)
      assert.is_true(firstOk)
      assert.are.same({tostring(rA2), tostring(rA3)}, speedWalkPath)

      -- Reversed, so the second search has to better the rooms the first one
      -- had already settled rather than reaching fresh ones.
      local ok, weight = getPath(rA3, rA1)
      assert.is_true(ok)
      assert.are.equal(2, weight)
      assert.are.same({"w", "w"}, speedWalkDir)
      assert.are.same({tostring(rA2), tostring(rA1)}, speedWalkPath)
    end)

    it("does not inherit the state of a search that found nothing", function()
      -- Giving up means settling every room reachable from the start, so this
      -- leaves behind the largest amount of state a search on this map can.
      local failedOk = getPath(rA1, rSandA)
      assert.is_false(failedOk)

      local ok, weight = getPath(rA1, rA3)
      assert.is_true(ok)
      assert.are.equal(2, weight)
      assert.are.same({tostring(rA2), tostring(rA3)}, speedWalkPath)
    end)

    it("does not reuse the old room numbering after the graph is rebuilt", function()
      local firstOk = getPath(rA1, rB2)
      assert.is_true(firstOk)

      -- Locking rooms drops them from the graph, so the rooms left are
      -- renumbered and the numbers the search above recorded no longer name the
      -- rooms they did. Fewer rooms than before is the case that matters: a
      -- surviving number can then be past the end of the state itself.
      for _, id in ipairs({rA2, rB1, rB2, rG1, rSandA, rSandB}) do
        lockRoom(id, true)
      end

      local ok, weight = getPath(rA1, rA3)
      assert.is_true(ok)
      assert.are.equal(3, weight)
      assert.are.same({tostring(rA4), tostring(rA5), tostring(rA3)}, speedWalkPath)
    end)
  end)

  describe("Tests pathfinding where the weights disagree with the coordinates", function()
    -- A* is steered by straight-line distance to the target but pays in exit
    -- weights, and nothing makes the two agree. rX sits right beside the target
    -- and is reached early over a costly exit; the cheap way to it only turns up
    -- later, through rY, which is the wrong way entirely as the crow flies. The
    -- route through rZ is there to be beaten: it wins unless the better price
    -- for rX is carried forward to the target.
    local areaWeighted
    local rWStart, rX, rY, rZ, rWGoal

    setup(function()
      areaWeighted = addAreaName("MapperSpecWeighted")

      local function makeRoom(x, y)
        local id = createRoomID()
        addRoom(id)
        setRoomArea(id, areaWeighted)
        setRoomCoordinates(id, x, y, 0)
        return id
      end

      rWGoal = makeRoom(0, 0)
      rX = makeRoom(1, 0)
      rZ = makeRoom(0, 10)
      rY = makeRoom(0, 20)
      rWStart = makeRoom(0, 30)

      -- One-way throughout, so the graph is exactly the one the weights
      -- describe and no return exit offers a cheaper way round.
      setExit(rWStart, rX, "southeast"); setExitWeight(rWStart, "southeast", 10)
      setExit(rWStart, rZ, "southwest"); setExitWeight(rWStart, "southwest", 5)
      setExit(rWStart, rY, "south"); setExitWeight(rWStart, "south", 1)
      setExit(rY, rX, "southeast"); setExitWeight(rY, "southeast", 1)
      setExit(rZ, rWGoal, "south"); setExitWeight(rZ, "south", 20)
      setExit(rX, rWGoal, "west"); setExitWeight(rX, "west", 20)
    end)

    teardown(function()
      for _, id in ipairs({rWStart, rX, rY, rZ, rWGoal}) do
        deleteRoom(id)
      end
      deleteArea("MapperSpecWeighted")
    end)

    it("takes the cheapest route even though a nearer room was settled first", function()
      local ok, weight = getPath(rWStart, rWGoal)
      assert.is_true(ok)
      assert.are.equal(22, weight)
      assert.are.same({tostring(rY), tostring(rX), tostring(rWGoal)}, speedWalkPath)
    end)
  end)

  describe("Tests gotoRoom argument contract", function()
    it("returns nil and a message for an invalid target room", function()
      local ok, err = gotoRoom(missingRoomId)
      assert.is_nil(ok)
      assert.is_string(err)
    end)

    it("returns nil and a message when no path leads to the target", function()
      -- Set the player room to an isolated sandbox room so the target is
      -- unreachable and no speedwalk command is ever sent.
      centerview(rSandA)
      -- gotoRoom reports the no-path failure with false + message (it uses
      -- warnArgumentValue's useFalseInsteadofNil form), unlike the invalid-room
      -- case above which returns nil + message.
      local ok, err = gotoRoom(rA1)
      assert.is_false(ok)
      assert.are.equal("no path found from current room to room with id " .. rA1, err)
    end)

    it("says so when the player has no current room to walk from", function()
      local gone = createRoomID()
      addRoom(gone)
      setRoomArea(gone, getRoomArea(rSandA))
      centerview(gone)
      deleteRoom(gone)
      finally(function() centerview(rA1) end)
      local ok, err = gotoRoom(rA1)
      assert.is_false(ok)
      assert.are.equal("the player does not have a valid roomID set, so there is no current room to walk from", err)
    end)
  end)

  describe("Tests player room and centering", function()
    it("centerview sets the player room that getPlayerRoom reads back", function()
      assert.is_true(centerview(rA1))
      assert.are.equal(rA1, getPlayerRoom())
    end)

    it("centerview returns nil and a message for an unknown room", function()
      local ok, err = centerview(missingRoomId)
      assert.is_nil(ok)
      assert.is_string(err)
    end)
  end)

  describe("Tests the 3D map view setting", function()
    -- Read only: showing the 3D view brings up a GL context, which the leak job
    -- cannot have - see Other_spec's getConfig and setConfig round-trips
    it("getConfig reports the 3D view hidden while the mapper shows its 2D map", function()
      assert.is_false(getConfig("show3dMapView"))
    end)
  end)

  describe("Tests the 3D map perspective functions", function()
    -- Only a build with the 3D mapper has them. These run with the 2D map showing;
    -- zz_Mapper3DView_spec.lua tries them with the modern 3D view open
    if not setMapPerspective then
      pending("setMapPerspective and shiftMapPerspective need a Mudlet built with the 3D mapper")
      return
    end

    it("setMapPerspective returns nil and a message while the 2D map is showing", function()
      local ok, err = setMapPerspective(2, 45, 270)
      assert.is_nil(ok)
      assert.are.equal("the modern 3D map view is not showing", err)
    end)

    it("shiftMapPerspective returns nil and a message while the 2D map is showing", function()
      local ok, err = shiftMapPerspective(10, 10, 0)
      assert.is_nil(ok)
      assert.are.equal("the modern 3D map view is not showing", err)
    end)

    it("both refuse numbers that are not finite, in any argument", function()
      for _, bad in ipairs({0 / 0, math.huge, -math.huge}) do
        for position = 1, 3 do
          local args = {2, 45, 270}
          args[position] = bad
          local ok, err = setMapPerspective(unpack(args))
          assert.is_nil(ok)
          assert.is_truthy(err:find("finite", 1, true), err)
          args = {0, 0, 0}
          args[position] = bad
          ok, err = shiftMapPerspective(unpack(args))
          assert.is_nil(ok)
          assert.is_truthy(err:find("finite", 1, true), err)
        end
      end
    end)

    it("both raise an error for an argument that is not a number", function()
      assert.has_error(function() setMapPerspective("far", 45, 270) end)
      assert.has_error(function() shiftMapPerspective(1, nil, 0) end)
    end)

    it("neither moves nor zooms the 2D map", function()
      assert.is_true(centerview(rA1))
      local zoom = getMapZoom(areaAlpha)
      setMapPerspective(0.5, 10, 0)
      shiftMapPerspective(30, 30, 30)
      assert.are.equal(zoom, getMapZoom(areaAlpha))
      assert.are.equal(rA1, getPlayerRoom())
      assert.is_false(getConfig("show3dMapView"))
    end)
  end)

  describe("Tests map zoom", function()
    it("setMapZoom is read back by getMapZoom for a given area", function()
      assert.is_true(setMapZoom(15, areaAlpha))
      assert.are.equal(15, getMapZoom(areaAlpha))
    end)

    it("getMapZoom returns nil and a message for an unknown area", function()
      local zoom, err = getMapZoom(missingAreaId)
      assert.is_nil(zoom)
      assert.is_string(err)
    end)

    it("a new area starts at the default zoom of 20", function()
      local areaId = addAreaName("MapperSpecZoomDefault")
      finally(function() deleteArea(areaId) end)
      assert.are.equal(20, getMapZoom(areaId))
    end)

    it("setMapZoom refuses a zoom below 3 and accepts 3", function()
      local before = getMapZoom(areaAlpha)
      finally(function() setMapZoom(before, areaAlpha) end)

      local ok, err = setMapZoom(2.9, areaAlpha)
      assert.is_nil(ok)
      assert.is_truthy(err:find("it must be at least 3", 1, true), err)
      assert.are.equal(before, getMapZoom(areaAlpha))

      assert.is_true(setMapZoom(3, areaAlpha))
      assert.are.equal(3, getMapZoom(areaAlpha))
    end)

    it("setMapZoom refuses a zoom that is not a finite number", function()
      local before = getMapZoom(areaAlpha)
      for _, zoom in ipairs({0 / 0, math.huge, -math.huge}) do
        local ok, err = setMapZoom(zoom, areaAlpha)
        assert.is_nil(ok)
        assert.is_truthy(err:find("it must be a finite number", 1, true), err)
        assert.are.equal(before, getMapZoom(areaAlpha))
      end
    end)

    -- centerview() only asks for the move: TMap::updateArea() defers the repaint
    -- that takes the mapper to the new area onto a zero timer, so the
    -- no-argument getMapZoom() keeps answering with the old area until the
    -- event loop gets a turn. Waiting for the value rather than for a fixed
    -- pause keeps a loaded machine from reading the old area and calling it a
    -- regression; a wrong implementation still fails, on the timeout.
    local function zoomAfterAreaSwitch(expected)
      local waitedMs = 0
      while getMapZoom() ~= expected and waitedMs < 5000 do
        pumpEvents(5)
        waitedMs = waitedMs + 5
      end
      return getMapZoom()
    end

    it("getMapZoom with no area at all reports the area the mapper is showing", function()
      local before = getMapZoom(areaBeta)
      finally(function()
        centerview(rA1)
        zoomAfterAreaSwitch(getMapZoom(areaAlpha))
        setMapZoom(before, areaBeta)
      end)
      assert.are_not.equal(11, before)
      assert.is_true(setMapZoom(11, areaBeta))
      -- the mapper is showing Alpha, so the no-argument form has to be
      -- answering with Beta's zoom because centerview moved it and not
      -- because Beta's zoom is what it answers with anyway
      assert.are_not.equal(11, getMapZoom())

      assert.is_true(centerview(rB1))
      assert.are.equal(11, zoomAfterAreaSwitch(11))
    end)
  end)

  describe("Tests the map background and room exit colours", function()
    local originalBackground, originalRoomExits

    setup(function()
      originalBackground = {getMapBackgroundColor()}
      originalRoomExits = {getMapRoomExitsColor()}
    end)

    teardown(function()
      setMapBackgroundColor(unpack(originalBackground))
      setMapRoomExitsColor(unpack(originalRoomExits))
    end)

    it("setMapBackgroundColor is read back by getMapBackgroundColor", function()
      assert.is_true(setMapBackgroundColor(12, 34, 56, 78))
      assert.are.same({12, 34, 56, 78}, {getMapBackgroundColor()})
    end)

    it("a background set without an alpha is opaque", function()
      assert.is_true(setMapBackgroundColor(12, 34, 56, 78))
      assert.is_true(setMapBackgroundColor(9, 8, 7))
      assert.are.same({9, 8, 7, 255}, {getMapBackgroundColor()})
    end)

    it("setMapRoomExitsColor is read back by getMapRoomExitsColor", function()
      -- three components, not four: the exit colour carries no alpha either way
      assert.is_true(setMapRoomExitsColor(21, 43, 65))
      assert.are.same({21, 43, 65}, {getMapRoomExitsColor()})
    end)

    it("a component outside 0-255 is refused and changes nothing", function()
      assert.is_true(setMapBackgroundColor(10, 20, 30, 40))
      local rejected = {{-1, 20, 30}, {10, 256, 30}, {10, 20, -5}, {10, 20, 30, 300}}
      for _, components in ipairs(rejected) do
        local ok, err = setMapBackgroundColor(unpack(components))
        assert.is_nil(ok)
        assert.is_string(err)
        assert.is_truthy(err:find("needs to be between 0-255", 1, true), err)
      end
      assert.are.same({10, 20, 30, 40}, {getMapBackgroundColor()})

      assert.is_true(setMapRoomExitsColor(11, 22, 33))
      local exitsOk, exitsErr = setMapRoomExitsColor(11, 22, 999)
      assert.is_nil(exitsOk)
      assert.is_string(exitsErr)
      assert.are.same({11, 22, 33}, {getMapRoomExitsColor()})
    end)

    it("a component that is not a number hard-errors", function()
      assert.has_error(function() setMapBackgroundColor("red", 0, 0) end)
      assert.has_error(function() setMapRoomExitsColor(0, "green", 0) end)
    end)

    it("a component too large for an int hard-errors rather than wrapping", function()
      -- getVerifiedInt() refuses a Lua number that will not fit an int, which is
      -- a separate refusal from the type check above and from the 0-255 range
      -- check: without it the value would be truncated into range and silently
      -- accepted.
      local ok, err = pcall(function() setMapBackgroundColor(2 ^ 40, 0, 0) end)
      assert.is_false(ok)
      assert.is_truthy(tostring(err):find("integer over/under-flow", 1, true), tostring(err))
    end)
  end)

  describe("Tests setDefaultAreaVisible", function()
    -- Opened here as well as in the outer setup: the success branch needs the
    -- mapper widget, and busted can be asked to shuffle these blocks.
    setup(function()
      assert.is_true(openMapWidget())
    end)

    -- The flag itself has no Lua readback: TMap::mShowDefaultArea is read by
    -- the mapper's area list, the map view's painting and the preferences
    -- checkbox, and by no Lua function other than this setter's own fixup.
    -- What a spec can hold onto is therefore the call's own contract.
    teardown(function()
      setDefaultAreaVisible(true)
    end)

    it("reports success while the mapper widget is up", function()
      assert.is_true(setDefaultAreaVisible(false))
      -- and again the other way, which must also report success. This does not
      -- reach the combo box fixup inside: that needs the 2D map parked on the
      -- default area, and the fixture's rooms are all in named ones.
      assert.is_true(setDefaultAreaVisible(true))
    end)

    it("hard-errors when its argument is not a boolean", function()
      assert.has_error(function() setDefaultAreaVisible("yes") end)
      assert.has_error(function() setDefaultAreaVisible() end)
    end)
  end)

  describe("Tests createMapper argument contract", function()
    it("hard-errors when the required coordinate arguments are missing", function()
      assert.has_error(function() createMapper() end)
    end)

    it("refuses with false while the map widget is on screen", function()
      assert.is_true(openMapWidget())
      local ok, message = createMapper(0, 0, 300, 300)
      assert.is_false(ok)
      assert.are.equal("cannot create mapper. Do you already use a map window?", message)
    end)
  end)

  describe("Tests secondary map views", function()
    it("createMapView, getMapViewIds, getMapViewInfo and closeMapView round-trip", function()
      local viewId = createMapView(areaBeta)
      assert.is_number(viewId)
      assert.is_true(viewId > 0)

      local ids = getMapViewIds()
      local set = {}
      for _, id in pairs(ids) do set[id] = true end
      assert.is_true(set[viewId])

      local info = getMapViewInfo(viewId)
      assert.is_table(info)
      assert.are.equal(areaBeta, info.areaId)
      assert.is_number(info.zoom)
      assert.is_number(info.zLevel)
      assert.is_number(info.centeredRoomId)

      assert.is_true(closeMapView(viewId))
    end)

    it("createMapView with no area opens on the player's area and level", function()
      local playerRoom = getPlayerRoom()
      finally(function() if playerRoom then centerview(playerRoom) end end)
      assert.is_true(centerview(rB1))
      local viewId = createMapView()
      finally(function() closeMapView(viewId) end)

      local info = getMapViewInfo(viewId)
      assert.are.equal(areaBeta, info.areaId)
      assert.are.equal(1, info.zLevel)
    end)

    it("closeAllMapViews reports how many views it closed", function()
      createMapView(areaAlpha)
      createMapView(areaBeta)
      local count = closeAllMapViews()
      assert.is_number(count)
      assert.is_true(count >= 2)
    end)

    it("getMapViewInfo returns nil and a message for an unknown view", function()
      local info, err = getMapViewInfo(987654)
      assert.is_nil(info)
      assert.is_string(err)
    end)

    it("centerview centres a view of its own and leaves the player where they are", function()
      local viewId = createMapView(areaBeta)
      finally(function() closeMapView(viewId) end)
      local playerRoom = getPlayerRoom()
      assert.are_not.equal(rB2, playerRoom)

      assert.is_true(centerview(rB2, viewId))
      assert.are.equal(rB2, getMapViewInfo(viewId).centeredRoomId)
      assert.are.equal(playerRoom, getPlayerRoom())
    end)

    it("setMapZoom through a view stores the zoom on the area the view is showing", function()
      local viewId = createMapView(areaBeta)
      local before = getMapZoom(areaBeta)
      finally(function()
        closeMapView(viewId)
        setMapZoom(before, areaBeta)
      end)
      -- the view ignores the areaID it is handed and uses the area it is on,
      -- so the proof is the main mapper reading that area's zoom back
      assert.are_not.equal(17, before)
      assert.is_true(setMapZoom(17, areaAlpha, viewId))
      assert.are.equal(17, getMapZoom(areaBeta))
      assert.is_number(getMapZoom(areaBeta, viewId))
    end)

    it("setMapZoom through a view refuses a zoom below the minimum", function()
      local viewId = createMapView(areaBeta)
      local before = getMapZoom(areaBeta)
      finally(function() closeMapView(viewId) end)

      local ok, err = setMapZoom(0.5, areaBeta, viewId)
      assert.is_nil(ok)
      assert.is_truthy(err:find("it must be at least", 1, true), err)
      assert.are.equal(before, getMapZoom(areaBeta))

      ok, err = setMapZoom(math.huge, areaBeta, viewId)
      assert.is_nil(ok)
      assert.is_truthy(err:find("it must be a finite number", 1, true), err)
      assert.are.equal(before, getMapZoom(areaBeta))
    end)

    it("the view forms of centerview, setMapZoom and getMapZoom report a view that is not there", function()
      local ok, err = centerview(rB1, 987654)
      assert.is_nil(ok)
      assert.is_truthy(err:find("view 987654 not found", 1, true), err)

      ok, err = setMapZoom(7, areaBeta, 987654)
      assert.is_nil(ok)
      assert.is_truthy(err:find("view 987654 not found", 1, true), err)

      ok, err = getMapZoom(areaBeta, 987654)
      assert.is_nil(ok)
      assert.is_truthy(err:find("view 987654 not found", 1, true), err)
    end)
  end)

  describe("Tests registered map info", function()
    it("registerMapInfo makes the label appear in getMapInfo and killMapInfo removes it", function()
      assert.is_true(registerMapInfo("MapperSpecInfo", function() return "info", false, false end))
      assert.is_not_nil(getMapInfo()["MapperSpecInfo"])
      assert.is_true(killMapInfo("MapperSpecInfo"))
      assert.is_nil(getMapInfo()["MapperSpecInfo"])
    end)

    it("killMapInfo returns nil and a message for an unknown label", function()
      local ok, err = killMapInfo("NoSuchMapInfoLabel")
      assert.is_nil(ok)
      assert.is_string(err)
    end)

    -- Contributors only run from inside the mapper's paint, and only with a
    -- player room to report on, so wait for a paint to reach the callback.
    local function paintUntil(done)
      assert.is_true(centerview(rA1))
      updateMap()
      local waitedMs = 0
      while not done() and waitedMs < 5000 do
        pumpEvents(5)
        waitedMs = waitedMs + 5
      end
      return done()
    end

    -- The paint holds raw room and area pointers across the callbacks, so
    -- freeing either from one would leave the paint reading freed memory.
    it("refuses to delete rooms or areas, or replace the map, from inside a map info callback", function()
      local refusals
      assert.is_true(registerMapInfo("MapperSpecWipe", function()
        if not refusals then
          refusals = {
            deleteRoom = {deleteRoom(missingRoomId)},
            deleteArea = {deleteArea(missingAreaId)},
            deleteMap = {deleteMap()},
            loadMap = {loadMap(getMudletHomeDir() .. "/no_such_map.xml")},
          }
        end
        return "wipe"
      end))
      finally(function() killMapInfo("MapperSpecWipe") end)
      assert.is_true(enableMapInfo("MapperSpecWipe"))

      assert.is_true(paintUntil(function() return refusals ~= nil end), "the map info callback never ran")
      for name, result in pairs(refusals) do
        assert.is_nil(result[1], name .. " was not refused")
        assert.is_truthy(result[2]:find("exit weight filter or map info callback", 1, true), name .. ": " .. tostring(result[2]))
      end
      assert.is_true(roomExists(rA1))
      assert.is_true(roomExists(rA2))
    end)

    -- The paint walking a reallocated list reads freed memory but rarely faults,
    -- so this only fails reliably under AddressSanitizer.
    it("survives a map info callback that registers and kills contributors while the map is painted", function()
      local churned = false
      assert.is_true(registerMapInfo("MapperSpecChurn", function()
        if not churned then
          churned = true
          -- enough appends to make the contributor list reallocate under the paint
          for i = 1, 32 do
            registerMapInfo("MapperSpecChurn" .. i, function() return "" end)
          end
          killMapInfo("MapperSpecChurn")
        end
        return "churn"
      end))
      -- registered after the churning one so the paint's walk over the contributor
      -- names goes on past the reallocation; it needs no enabling, as every name is read
      assert.is_true(registerMapInfo("MapperSpecChurnTail", function() return "tail" end))
      finally(function()
        killMapInfo("MapperSpecChurn")
        killMapInfo("MapperSpecChurnTail")
        for i = 1, 32 do
          killMapInfo("MapperSpecChurn" .. i)
        end
      end)
      assert.is_true(enableMapInfo("MapperSpecChurn"))

      assert.is_true(paintUntil(function() return churned end), "the map info callback never ran")
      local info = getMapInfo()
      assert.is_nil(info["MapperSpecChurn"])
      assert.is_not_nil(info["MapperSpecChurn32"])
    end)

    it("runs a map info callback registered from a coroutine on the main Lua state", function()
      local ranInCoroutine
      local co = coroutine.create(function()
        registerMapInfo("MapperSpecCoroutine", function()
          ranInCoroutine = coroutine.running() ~= nil
          return "coroutine"
        end)
        coroutine.yield()
      end)
      assert.is_true(coroutine.resume(co))
      finally(function()
        killMapInfo("MapperSpecCoroutine")
        coroutine.resume(co)
      end)
      assert.is_true(enableMapInfo("MapperSpecCoroutine"))

      assert.is_true(paintUntil(function() return ranInCoroutine ~= nil end), "the map info callback never ran")
      assert.is_false(ranInCoroutine)
    end)
  end)

  describe("Tests area image export", function()
    -- The save runs on a pool thread and a failure is only reported through
    -- the event loop, so the wait pumps events rather than just polling
    local function waitUntil(condition, timeoutMilliseconds)
      local waited = 0
      while waited < timeoutMilliseconds do
        if condition() then
          return true
        end
        pumpEvents(50)
        waited = waited + 50
      end
      return condition() and true or false
    end

    local function exportPath(name)
      return getMudletHomeDir() .. "/" .. name
    end

    -- Windows has no chmod to hand
    local function chmod(mode, path)
      if getOS() ~= "windows" then
        os.execute("chmod " .. mode .. " '" .. path .. "'")
      end
    end

    -- Removes the files first, so one left by an earlier run cannot stand in
    -- for the one under test; returns a check that they have all been written
    -- and a clean-up for the test's finally()
    local function expectExports(names)
      local function removeAll()
        for _, name in ipairs(names) do
          os.remove(exportPath(name))
        end
      end
      removeAll()
      for _, name in ipairs(names) do
        assert.is_false(io.exists(exportPath(name)), "a stale " .. name .. " could not be removed")
      end
      -- The file appears as soon as the save opens it, so look for the PNG
      -- signature it starts with and the IEND chunk the save writes last
      local function written()
        for _, name in ipairs(names) do
          local file = io.open(exportPath(name), "rb")
          local contents = file and file:read("*a")
          if file then
            file:close()
          end
          if not contents or contents:sub(1, 8) ~= "\137PNG\r\n\26\n" or contents:sub(-8) ~= "IEND\174B`\130" then
            return false
          end
        end
        return true
      end
      return written, removeAll
    end

    -- Joined without separators because a long path wraps across console lines.
    -- Counted after a marker line, not from a line number: a full buffer drops
    -- lines from its top, which renumbers the rest.
    local function mainConsoleCountAfter(marker, text)
      local lines = table.concat(getLines("main", 0, getLastLineNumber("main") + 1), "")
      local markerAt = lines:find(marker, 1, true)
      if not markerAt then
        return 0
      end
      local recent = lines:sub(markerAt + #marker)
      local count, from = 0, 1
      while true do
        local at = recent:find(text, from, true)
        if not at then
          return count
        end
        count = count + 1
        from = at + #text
      end
    end

    it("exportAreaImage returns true for a valid area (the file is written asynchronously)", function()
      local written, removeAll = expectExports({"mapper_spec_export.png"})
      finally(removeAll)
      assert.is_true(exportAreaImage(areaAlpha, exportPath("mapper_spec_export.png")))
      assert.is_true(waitUntil(written, 5000))
    end)

    it("exportAreaImage returns nil and a message for an unknown area", function()
      local ok, err = exportAreaImage(missingAreaId, getMudletHomeDir() .. "/unused.png")
      assert.is_nil(ok)
      assert.is_string(err)
    end)

    it("exportAreaImage takes a nil areaID when the player is in a room", function()
      local written, removeAll = expectExports({"mapper_spec_export_player.png"})
      finally(removeAll)
      assert.is_true(centerview(rA1))
      assert.is_true(exportAreaImage(nil, exportPath("mapper_spec_export_player.png")))
      assert.is_true(waitUntil(written, 5000))
    end)

    it("exportAreaImage takes a single z level", function()
      local written, removeAll = expectExports({"mapper_spec_export_z0.png"})
      finally(removeAll)
      assert.is_true(exportAreaImage(areaAlpha, exportPath("mapper_spec_export_z0.png"), 0))
      assert.is_true(waitUntil(written, 5000))
    end)

    -- One export per z level, all in flight at once: this crashed on the shared
    -- watcher (#10393) and wrote the wrong levels from a freed zLevels list
    it("exportAreaImage takes true for every z level at once", function()
      local area = addAreaName("MapperSpecExportLevels")
      local written, removeAll = expectExports({
        "mapper_spec_export_levels_level_0.png",
        "mapper_spec_export_levels_level_1.png",
        "mapper_spec_export_levels_level_2.png",
      })
      finally(function()
        removeAll()
        deleteArea(area)
      end)
      for z = 0, 2 do
        local id = createRoomID()
        addRoom(id)
        setRoomArea(id, area)
        setRoomCoordinates(id, 0, 0, z)
      end
      assert.is_true(exportAreaImage(area, exportPath("mapper_spec_export_levels.png"), true))
      assert.is_true(waitUntil(written, 5000))
    end)

    -- Crashed Mudlet when the first save had finished but not reported back
    -- (#10393); MapAreaImageExportTest pins that ordering, this spec cannot
    it("exportAreaImage can be called twice in a row", function()
      local written, removeAll = expectExports({"mapper_spec_export_a.png", "mapper_spec_export_b.png"})
      finally(removeAll)
      assert.is_true(exportAreaImage(areaAlpha, exportPath("mapper_spec_export_a.png")))
      assert.is_true(exportAreaImage(areaAlpha, exportPath("mapper_spec_export_b.png")))
      assert.is_true(waitUntil(written, 5000))
    end)

    it("exportAreaImage reports a save that failed against that export alone", function()
      local written, removeAll = expectExports({"mapper_spec_export_ok.png"})
      finally(removeAll)
      -- a name longer than file systems allow passes the checks made before the save
      local badPath = exportPath(string.rep("n", 300) .. ".png")
      -- Not the last few lines: the generic mapper prints its help on a timer
      -- after the map opens, which can push the report out of them
      local marker = "mapper spec failed-save marker " .. tostring({})
      echo("main", marker .. "\n")
      assert.is_true(exportAreaImage(areaAlpha, badPath))
      assert.is_true(exportAreaImage(areaAlpha, exportPath("mapper_spec_export_ok.png")))
      assert.is_true(waitUntil(written, 5000))
      assert.is_true(waitUntil(function() return mainConsoleCountAfter(marker, "Failed to save image to ") > 0 end, 5000))
      -- Best effort: gives the good export time to report as well, before
      -- checking that only the bad one did
      pumpEvents(500)
      assert.are.equal(1, mainConsoleCountAfter(marker, "Failed to save image to "))
      assert.are.equal(1, mainConsoleCountAfter(marker, "Failed to save image to " .. badPath))
    end)

    it("exportAreaImage returns false and a message for an empty file name", function()
      local ok, err = exportAreaImage(areaAlpha, "")
      assert.is_false(ok)
      assert.are.equal("No file name given", err)
    end)

    it("exportAreaImage returns false and a message for a directory that is not there", function()
      local missingDirectory = exportPath("mapper_spec_no_such_dir")
      assert.is_nil(lfs.attributes(missingDirectory), "the spec needs a directory nothing has made")
      for _, path in ipairs({missingDirectory .. "/unsaved.png", missingDirectory .. "/"}) do
        local ok, err = exportAreaImage(areaAlpha, path)
        assert.is_false(ok)
        assert.are.equal("Directory " .. missingDirectory .. " does not exist", err)
      end
      assert.is_nil(lfs.attributes(missingDirectory))
    end)

    it("exportAreaImage returns false and a message for a path that is a directory", function()
      local directory = exportPath("mapper_spec_export_dir")
      local function entries()
        local found = {}
        for name in lfs.dir(directory) do
          if name ~= "." and name ~= ".." then
            found[#found + 1] = name
          end
        end
        return found
      end
      finally(function()
        for _, name in ipairs(entries()) do
          os.remove(directory .. "/" .. name)
        end
        lfs.rmdir(directory)
      end)
      -- a file left under this name by an aborted run would otherwise fail every run after it
      os.remove(directory)
      assert.is_true(lfs.mkdir(directory) or lfs.attributes(directory, "mode") == "directory")
      for _, call in ipairs({{directory}, {directory .. "/"}, {directory .. "/", true}}) do
        local ok, err = exportAreaImage(areaAlpha, unpack(call))
        assert.is_false(ok)
        assert.is_truthy(err:find("is a directory", 1, true), err)
      end
      -- "<directory>/" has no base name, so an export of every z level would write "_level_0.png" there
      pumpEvents(500)
      assert.are.same({}, entries())
    end)

    -- Only the files made from the name are written, so a directory or a
    -- read-only file under the name itself is no reason to refuse
    it("exportAreaImage of every z level checks the files it writes, not the name they are made from", function()
      local area = addAreaName("MapperSpecExportTemplate")
      local directory = exportPath("mapper_spec_export_template_dir")
      local file = exportPath("mapper_spec_export_template_file.png")
      local written, removeAll = expectExports({
        "mapper_spec_export_template_dir_level_0.png",
        "mapper_spec_export_template_dir_level_1.png",
        "mapper_spec_export_template_file_level_0.png",
        "mapper_spec_export_template_file_level_1.png",
      })
      finally(function()
        removeAll()
        lfs.rmdir(directory)
        chmod("0644", file)
        os.remove(file)
        deleteArea(area)
      end)
      for z = 0, 1 do
        local id = createRoomID()
        addRoom(id)
        setRoomArea(id, area)
        setRoomCoordinates(id, 0, 0, z)
      end
      os.remove(directory)
      assert.is_true(lfs.mkdir(directory) or lfs.attributes(directory, "mode") == "directory")
      chmod("0644", file)
      io.open(file, "w"):close()
      chmod("0444", file)
      assert.is_true(exportAreaImage(area, directory, true))
      assert.is_true(exportAreaImage(area, file, true))
      assert.is_true(waitUntil(written, 5000))
    end)

    it("exportAreaImage of every z level writes none of them when one is refused", function()
      local area = addAreaName("MapperSpecExportRefusedLevel")
      local base = exportPath("mapper_spec_export_refused")
      local levelZero, levelOne = base .. "_level_0.png", base .. "_level_1.png"
      finally(function()
        chmod("0644", levelOne)
        os.remove(levelOne)
        os.remove(levelZero)
        deleteArea(area)
      end)
      if getOS() == "windows" then
        pending("chmod is not available on Windows")
        return
      end
      for z = 0, 1 do
        local id = createRoomID()
        addRoom(id)
        setRoomArea(id, area)
        setRoomCoordinates(id, 0, 0, z)
      end
      os.remove(levelZero)
      chmod("0644", levelOne)
      io.open(levelOne, "w"):close()
      chmod("0444", levelOne)
      local probe = io.open(levelOne, "a")
      if probe then
        probe:close()
        pending("this user can write to a read-only file, as root can")
        return
      end
      local ok, err = exportAreaImage(area, base .. ".png", true)
      assert.is_false(ok)
      assert.are.equal("Failed to export Z level 1: File " .. levelOne .. " is not writable", err)
      pumpEvents(500)
      assert.is_false(io.exists(levelZero))
    end)

    it("exportAreaImage returns false and a message when the directory is a file", function()
      local file = exportPath("mapper_spec_export_plain_file")
      finally(function() os.remove(file) end)
      os.remove(file)
      io.open(file, "w"):close()
      local ok, err = exportAreaImage(areaAlpha, file .. "/unsaved.png")
      assert.is_false(ok)
      assert.are.equal(file .. " is not a directory", err)
    end)

    describe("with a target it may not write", function()
      -- Windows is left out: there the directory check is skipped, and chmod is not to hand
      local onWindows = getOS() == "windows"
      local readOnly = exportPath("mapper_spec_export_read_only")
      local function skipUnlessEnforced()
        if onWindows then
          pending("chmod and the directory check are not available on Windows")
          return true
        end
        local probe = io.open(readOnly .. "/probe", "w")
        if probe then
          probe:close()
          os.remove(readOnly .. "/probe")
          pending("this user can write to a read-only directory, as root can")
          return true
        end
        return false
      end
      before_each(function()
        if onWindows then
          return
        end
        os.execute("chmod 0755 '" .. readOnly .. "'")
        -- what a run killed before after_each leaves behind
        os.execute("chmod 0644 '" .. readOnly .. "/existing.png'")
        os.remove(readOnly .. "/existing.png")
        os.remove(readOnly)
        assert.is_true(lfs.mkdir(readOnly) or lfs.attributes(readOnly, "mode") == "directory")
        io.open(readOnly .. "/existing.png", "w"):close()
        os.execute("chmod 0444 '" .. readOnly .. "/existing.png'")
        os.execute("chmod 0555 '" .. readOnly .. "'")
      end)
      after_each(function()
        if onWindows then
          return
        end
        os.execute("chmod 0755 '" .. readOnly .. "'")
        os.execute("chmod 0644 '" .. readOnly .. "/existing.png'")
        os.remove(readOnly .. "/existing.png")
        os.remove(readOnly .. "/unsaved.png")
        lfs.rmdir(readOnly)
      end)

      it("exportAreaImage returns false and a message for a directory it may not write to", function()
        if skipUnlessEnforced() then
          return
        end
        local ok, err = exportAreaImage(areaAlpha, readOnly .. "/unsaved.png")
        assert.is_false(ok)
        assert.are.equal("Directory " .. readOnly .. " is not writable", err)
        pumpEvents(500)
        assert.is_false(io.exists(readOnly .. "/unsaved.png"))
      end)

      it("exportAreaImage returns false and a message for a file it may not overwrite", function()
        if skipUnlessEnforced() then
          return
        end
        local ok, err = exportAreaImage(areaAlpha, readOnly .. "/existing.png")
        assert.is_false(ok)
        assert.are.equal("File " .. readOnly .. "/existing.png is not writable", err)
      end)
    end)

    it("exportAreaImage returns false and a message for an image format it cannot write", function()
      local ok, err = exportAreaImage(areaAlpha, exportPath("mapper_spec_export.notanimageformat"))
      assert.is_false(ok)
      assert.is_truthy(err:find("notanimageformat", 1, true), err)
    end)

    -- The first two exports are the control: with nothing changed they must match,
    -- or the difference after setRoomChar() would prove nothing
    it("exportAreaImage draws a room's symbol", function()
      local names = {"mapper_spec_symbol_a.png", "mapper_spec_symbol_b.png", "mapper_spec_symbol_c.png"}
      local area = addAreaName("MapperSpecExportSymbol")
      local _, removeAll = expectExports(names)
      finally(function()
        removeAll()
        deleteArea(area)
      end)
      local room = createRoomID()
      addRoom(room)
      setRoomArea(room, area)
      setRoomCoordinates(room, 0, 0, 0)

      local function export(name)
        local written = expectExports({name})
        assert.is_true(exportAreaImage(area, exportPath(name)))
        assert.is_true(waitUntil(written, 5000))
        pumpEvents(100)
        local file = io.open(exportPath(name), "rb")
        local contents = file:read("*a")
        file:close()
        return contents
      end

      local first = export(names[1])
      assert.are.equal(first, export(names[2]))
      setRoomChar(room, "W")
      assert.are_not.equal(first, export(names[3]))
    end)

    it("exportAreaImage rejects false where a z level or true is wanted", function()
      local ok, err = exportAreaImage(areaAlpha, getMudletHomeDir() .. "/unused.png", false)
      assert.is_nil(ok)
      assert.is_truthy(err:find("must be true to export all Z levels", 1, true), err)
    end)
  end)

  -- Selection functions require a mouse-driven selection that Lua cannot make,
  -- and audit/updateMap have no directly observable return; only their argument
  -- contracts and safe no-op paths are pinned here.
  describe("Tests selection, audit and repaint contracts", function()
    it("getMapSelection returns an empty table when nothing is selected", function()
      local selection = getMapSelection()
      assert.is_table(selection)
      assert.is_nil(selection.center)
    end)

    it("clearMapSelection returns false when there is no selection to clear", function()
      assert.is_false(clearMapSelection())
    end)

    it("auditAreas runs without error", function()
      assert.has_no.errors(function() auditAreas() end)
    end)

    it("updateMap runs without error", function()
      assert.has_no.errors(function() updateMap() end)
    end)
  end)

end)

-- Each spec builds its rooms in an area of its own, which after_each deletes
-- along with them, so none of them can see another's exits or weights.
describe("Tests route weights and extreme coordinates on a scratch area", function()
  local areaName = "MapperSpecScratch"
  local area

  local function room(x, y, z)
    local id = createRoomID()
    assert.is_true(addRoom(id))
    assert.is_true(setRoomArea(id, area))
    assert.is_true(setRoomCoordinates(id, x, y, z or 0))
    return id
  end

  setup(function()
    assert.is_true(openMapWidget())
  end)

  before_each(function()
    local err
    area, err = addAreaName(areaName)
    assert.is_number(area, err)
  end)

  after_each(function()
    setExitWeightFilter(nil)
    assert.is_true(deleteArea(areaName))
  end)

  it("getPath reports route weights exactly beyond what a float can hold", function()
    local ids = {}
    for i = 1, 4 do
      ids[i] = room(i, 0)
    end
    for i = 1, 3 do
      setExit(ids[i], ids[i + 1], "east")
      setExit(ids[i + 1], ids[i], "west")
    end
    local function weigh(from, to)
      local ok, weight = getPath(from, to)
      assert.is_true(ok)
      return {weight, table.concat(speedWalkWeight, ",")}
    end

    setExitWeight(ids[1], "east", 16777217)
    assert.are.same({16777217, "16777217"}, weigh(ids[1], ids[2]))
    setExitWeight(ids[1], "east", 2147483647)
    assert.are.same({2147483647, "2147483647"}, weigh(ids[1], ids[2]))
    for i = 1, 3 do
      setExitWeight(ids[i], "east", 1000000000)
    end
    assert.are.same({3000000000, "1000000000,1000000000,1000000000"}, weigh(ids[1], ids[4]))
    setExitWeight(ids[1], "east", 2147483647)
    setExitWeight(ids[2], "east", 2147483647)
    -- 0 hands the exit back to the weight of the room it leads to, which is 1
    setExitWeight(ids[3], "east", 0)
    assert.are.same({4294967295, "2147483647,2147483647,1"}, weigh(ids[1], ids[4]))
    -- past what an unsigned 32-bit total holds, so it only passes if the sum is 64-bit
    setExitWeight(ids[3], "east", 2147483647)
    assert.are.same({6442450941, "2147483647,2147483647,2147483647"}, weigh(ids[1], ids[4]))
  end)

  it("names each step by the exit the latest route graph took", function()
    local start, middle, goal = room(0, 0), room(1, 0), room(2, 0)
    setExit(start, middle, "east")
    assert.is_true(addSpecialExit(start, middle, "portal"))
    assert.is_true(setExitWeight(start, "portal", 5))
    setExit(middle, goal, "east")
    local function walk()
      local ok, weight = getPath(start, goal)
      return {ok, weight, table.concat(speedWalkDir, ","), table.concat(speedWalkPath, ",")}
    end
    local path = middle .. "," .. goal

    assert.are.same({true, 2, "e,e", path}, walk())
    assert.is_true(setExitWeight(start, "east", 9))
    assert.are.same({true, 6, "portal,e", path}, walk())
    setExit(start, -1, "east")
    assert.is_true(setExitWeight(start, "portal", 1))
    assert.are.same({true, 2, "portal,e", path}, walk())
    assert.is_true(removeSpecialExit(start, "portal"))
    setExit(start, goal, "north")
    assert.are.same({true, 1, "n", tostring(goal)}, walk())
    assert.is_true(deleteRoom(middle))
    assert.are.same({true, 1, "n", tostring(goal)}, walk())
  end)

  -- Negating y for the area's span index overflows here; only a UBSan build
  -- reports that, so MapCoordinateLimitTest checks where the index files the room.
  it("moves and routes to a room at the most negative coordinate an int holds", function()
    local r1, r2 = room(0, 0), room(1, 1)
    setExit(r1, r2, "north")
    setExit(r2, r1, "south")
    assert.is_true(setRoomCoordinates(r1, 0, -2147483648, 0))
    assert.is_true(setRoomCoordinates(r1, 0, 5, 0))
    assert.is_true(setRoomCoordinates(r1, -2147483648, 0, 0))
    assert.is_true(getPath(r2, r1))
    assert.are.same({"s"}, speedWalkDir)
  end)

  -- INT_MIN - INT_MAX overflows an int, so measuring the distance between these
  -- rooms in ints is undefined; only a UBSan build reports that.
  it("routes by weight between rooms an int's whole range apart", function()
    local start, a, b, goal = room(1, 0), room(0, 2147483647), room(0, 0), room(0, -2147483648)
    setExit(start, a, "north")
    setExit(a, goal, "east")
    setExit(start, b, "west")
    setExit(b, goal, "south")
    setExitWeight(start, "north", 10)
    setExitWeight(a, "east", 10)
    setExitWeight(start, "west", 1)
    setExitWeight(b, "south", 1)
    local ok, weight = getPath(start, goal)
    assert.are.same({true, 2, {"w", "s"}}, {ok, weight, speedWalkDir})
  end)

  -- A northeast step moves sqrt(2) on the map for a cost of 1, and the east
  -- rooms are drawn on top of the goal, as stacked interiors are: a heuristic
  -- read straight off the coordinates rates the longer route the closer one.
  it("finds the shortest route when a longer one runs through rooms drawn on the goal", function()
    local start, goal = room(0, 0), room(10, 10)
    local previous = start
    for i = 1, 9 do
      local nextRoom = room(i, i)
      setExit(previous, nextRoom, "northeast")
      previous = nextRoom
    end
    setExit(previous, goal, "northeast")
    previous = start
    for _ = 1, 11 do
      local nextRoom = room(10, 10)
      setExit(previous, nextRoom, "east")
      previous = nextRoom
    end
    setExit(previous, goal, "east")

    local ok, weight = getPath(start, goal)
    assert.are.same({true, 10}, {ok, weight})
    assert.are.same({"ne", "ne", "ne", "ne", "ne", "ne", "ne", "ne", "ne", "ne"}, speedWalkDir)
  end)

  -- Moving a room does not rebuild the route graph, so a heuristic scaled to the
  -- graph has to keep to the coordinates the graph was built from.
  it("keeps to the shortest route after rooms move without the route graph being rebuilt", function()
    local start, goal = room(0, 0), room(10, 10)
    local diagonal = {}
    local previous = start
    for i = 1, 9 do
      diagonal[i] = room(i, i)
      setExit(previous, diagonal[i], "northeast")
      previous = diagonal[i]
    end
    setExit(previous, goal, "northeast")
    previous = start
    for i = 1, 11 do
      local nextRoom = room(math.min(i, 10), math.min(i, 10))
      setExit(previous, nextRoom, "east")
      previous = nextRoom
    end
    setExit(previous, goal, "east")
    assert.are.same({true, 10}, {getPath(start, goal)})

    for i = 1, 9 do
      assert.is_true(setRoomCoordinates(diagonal[i], 1000, 1000, 0))
    end
    local ok, weight = getPath(start, goal)
    assert.are.same({true, 10}, {ok, weight})
    assert.are.equal(10, #speedWalkDir)

    -- a rebuild has to take the new coordinates and the scale they imply together
    assert.is_true(setRoomWeight(start, 2))
    ok, weight = getPath(start, goal)
    assert.are.same({true, 10}, {ok, weight})
    assert.are.equal(10, #speedWalkDir)
  end)

  -- The portal crosses most of the map for the cost of one step, so the
  -- heuristic must allow for it from the room before it, not just from the start.
  it("takes a cheap exit across the map partway along the shortest route", function()
    local start, beforePortal, goal = room(0, 0), room(1, 0), room(21, 0)
    setExit(start, beforePortal, "east")
    assert.is_true(addSpecialExit(beforePortal, goal, "portal"))
    local previous = room(21, 0)
    assert.is_true(addSpecialExit(start, previous, "dig"))
    for _ = 1, 3 do
      local nextRoom = room(21, 0)
      setExit(previous, nextRoom, "up")
      previous = nextRoom
    end
    setExit(previous, goal, "east")

    local ok, weight = getPath(start, goal)
    assert.are.same({true, 2, {"e", "portal"}}, {ok, weight, speedWalkDir})
  end)

  -- Another area's coordinates have nothing to do with this one's, but an exit
  -- into it is still an edge the heuristic has to allow for.
  it("takes a cheap exit into another area partway along the shortest route", function()
    local farAreaName = "MapperSpecScratchFar"
    local farArea, err = addAreaName(farAreaName)
    assert.is_number(farArea, err)
    finally(function()
      deleteArea(farAreaName)
    end)
    local function farRoom()
      local id = room(21, 0)
      assert.is_true(setRoomArea(id, farArea))
      return id
    end
    local start, beforeStairs, goal = room(0, 0), room(1, 0), farRoom()
    setExit(start, beforeStairs, "east")
    setExit(beforeStairs, goal, "up")
    local previous = farRoom()
    setExit(start, previous, "in")
    for _ = 1, 3 do
      local nextRoom = farRoom()
      setExit(previous, nextRoom, "north")
      previous = nextRoom
    end
    setExit(previous, goal, "east")

    local ok, weight = getPath(start, goal)
    assert.are.same({true, 2, {"e", "up"}}, {ok, weight, speedWalkDir})
  end)

  -- The portal is cheap only by its exit weight, which the heuristic has to go
  -- by rather than the weight of the room it leads to.
  it("allows for an exit made cheap by its weight across the map", function()
    local start, beforePortal, goal = room(0, 0), room(1, 0), room(101, 0)
    local detour = room(101, 0)
    assert.is_true(setRoomWeight(beforePortal, 3))
    assert.is_true(setRoomWeight(goal, 100))
    assert.is_true(setRoomWeight(detour, 50))
    setExit(start, beforePortal, "east")
    assert.is_true(addSpecialExit(beforePortal, goal, "portal"))
    assert.is_true(setExitWeight(beforePortal, "portal", 1))
    assert.is_true(addSpecialExit(start, detour, "dig"))
    assert.is_true(setExitWeight(start, "dig", 5))
    setExit(detour, goal, "east")
    assert.is_true(setExitWeight(detour, "east", 1))

    local ok, weight = getPath(start, goal)
    assert.are.same({true, 4, {"e", "portal"}}, {ok, weight, speedWalkDir})
  end)
end)

-- closeMapWidget() has to leave the profile in a state that is distinguishable
-- from "the map widget is open", or every map window function keeps answering
-- for a widget the script just put away.
--
-- The map dock has no window name, so windowVisible() cannot reach it and these
-- specs read the state through the map window functions instead. That works
-- because TMainConsole::mapWidget() derives its answer from the dock's own
-- hidden state: drop the hide() out of TMainConsole::hideMapWidget() and the
-- two specs below that assert the closed answers fail.
describe("Tests the open and closed states of the map widget", function()
  setup(function()
    assert.is_true(openMapWidget())
  end)

  teardown(function()
    -- back to a right-docked, open widget: the position loop below leaves it
    -- docked at the bottom otherwise, which shrinks the main console for
    -- everything that runs after this file
    openMapWidget("r")
    resetMapWindowTitle()
  end)

  before_each(function()
    openMapWidget()
  end)

  it("refuses a docking area it does not know, naming the ones it does", function()
    local ok, message = openMapWidget("middle")
    assert.is_nil(ok)
    assert.are.equal([[docking option "middle" not available. available docking options are "t" top, "b" bottom, "r" right, "l" left and "f" floating]], message)
  end)

  -- companion guard rather than a guard for the bug: closeMapWidget() reported
  -- "already closed" before this was fixed too. It is here so that a fix which
  -- stopped distinguishing the two calls would be caught.
  it("reports the widget as closed once, and as already closed after that", function()
    assert.is_true(closeMapWidget())
    local closed, message = closeMapWidget()
    assert.is_nil(closed)
    assert.are.equal("map widget already closed", message)
  end)

  it("stops setMapWindowTitle from retitling a widget that was closed", function()
    assert.is_true(setMapWindowTitle("still open"))
    assert.is_true(closeMapWidget())
    local set, message = setMapWindowTitle("closed already")
    assert.is_nil(set)
    assert.are.equal("no floating/dockable type map window found", message)
  end)

  it("makes the map window getters agree with setMapWindowTitle", function()
    assert.is_true(closeMapWidget())
    local title, titleMessage = getMapWindowTitle()
    assert.is_nil(title)
    local x, geometryMessage = getMapWidgetGeometry()
    assert.is_nil(x)
    -- same wording from all three, so a script can test one and trust the rest
    assert.are.equal("no floating/dockable type map window found", titleMessage)
    assert.are.equal("no floating/dockable type map window found", geometryMessage)
  end)

  it("hands the widget back on reopen", function()
    setMapWindowTitle("before the close")
    assert.is_true(closeMapWidget())
    assert.is_true(openMapWidget())
    -- the same dock comes back rather than a fresh one, so its title survives
    assert.are.equal("before the close", getMapWindowTitle())
    assert.are.equal(4, select("#", getMapWidgetGeometry()))
    assert.is_true(setMapWindowTitle("after the reopen"))
    assert.are.equal("after the reopen", getMapWindowTitle())
  end)

  it("reopens from every docking position", function()
    for _, position in ipairs({"f", "l", "r", "t", "b"}) do
      assert.is_true(closeMapWidget())
      assert.is_true(openMapWidget(position), "could not reopen the map widget at " .. position)
      assert.is_string(getMapWindowTitle())
    end
  end)

  -- With the panel hidden the dock's own controls are only about 50 pixels across, which is all Qt gives
  -- a dock it has no size for
  describe("docks the map at a usable size", function()
    local windows = {"mapperSpecDock1", "mapperSpecDock2", "mapperSpecDock3"}
    local resizeRequired = os.getenv("MUDLET_TEST_REQUIRE_WINDOW_RESIZE") ~= nil
    local panelShown, consoleWidth, consoleHeight
    local roomy = false

    -- setMainWindowSize() sizes the whole window and getMainWindowSize() reads the console, so the
    -- request is corrected by however much came back short
    local function setConsoleSize(width, height)
      local requestedWidth, requestedHeight = width, height
      for _ = 1, 4 do
        setMainWindowSize(requestedWidth, requestedHeight)
        pumpEvents(100)
        local gotWidth, gotHeight = getMainWindowSize()
        if gotWidth == width and gotHeight == height then
          return
        end
        requestedWidth, requestedHeight = requestedWidth + width - gotWidth, requestedHeight + height - gotHeight
      end
    end

    -- One slow pass of the event loop can use up a fixed pumpEvents() before the next pass gives the map its size.
    -- Each use follows a fixed wait, as until the first pass the map keeps the size of the area it left.
    local function waitUntil(condition)
      for _ = 1, 100 do
        if condition() then
          return
        end
        assert.is_true(pumpEvents(50))
      end
    end

    local function consoleRoomy()
      local width, height = getMainWindowSize()
      return width >= 1100 and height >= 800
    end

    local function consoleTall()
      local _, height = getMainWindowSize()
      return height >= 800
    end

    local function mapWidth()
      local _, _, width = getMapWidgetGeometry()
      return width
    end

    local function mapHeight()
      local _, _, _, height = getMapWidgetGeometry()
      return height
    end

    -- the console and the map docked beside it fill a window 1280 pixels wide again
    local function windowWide()
      return getMainWindowSize() + mapWidth() > 1200
    end

    -- Measured with the map closed, so the console has the whole width
    before_each(function()
      if not os.getenv("MUDLET_TEST_MODE") then
        return
      end
      panelShown = getConfig("mapperPanelVisible")
      assert.is_true(setConfig("mapperPanelVisible", false))
      assert.is_true(closeMapWidget())
      pumpEvents(100)
      consoleWidth, consoleHeight = getMainWindowSize()
      -- Qt keeps about 700 by 450 pixels for the console and gives the dock only what is left
      setMainWindowSize(1280, 900)
      pumpEvents(200)
      -- only where it must grow, as elsewhere the window may never get there
      if resizeRequired then
        waitUntil(consoleRoomy)
      end
      roomy = consoleRoomy()
    end)

    after_each(function()
      if not os.getenv("MUDLET_TEST_MODE") then
        return
      end
      for _, windowName in ipairs(windows) do
        deleteMiniConsole(windowName)
      end
      closeMapWidget()
      setConsoleSize(consoleWidth, consoleHeight)
      setConfig("mapperPanelVisible", panelShown)
    end)

    local function ready()
      if not os.getenv("MUDLET_TEST_MODE") then
        pending("the dock is only laid out once pumpEvents() runs")
        return false
      end
      if not roomy then
        assert.is_false(resizeRequired, "MUDLET_TEST_REQUIRE_WINDOW_RESIZE is set, but the main window did not grow")
        pending("the main window could not be made big enough to show the map's size")
        return false
      end
      return true
    end

    local function assertDocksUsably(position)
      assert.is_true(openMapWidget(position))
      assert.is_true(pumpEvents(200))
      local across = (position == "t" or position == "b") and "tall" or "wide"
      local depth = across == "tall" and mapHeight or mapWidth
      waitUntil(function()
        return depth() > 150
      end)
      assert.is_true(depth() > 150, "map docked at " .. position .. " is only " .. depth() .. " pixels " .. across)
    end

    -- Docks that shared an area and left it leave Qt nothing but its minimum to give the next one
    local function useAndLeave(area)
      for _, windowName in ipairs(windows) do
        assert.is_true(openUserWindow(windowName, false, false, area))
      end
      assert.is_true(pumpEvents(200))
      for _, windowName in ipairs(windows) do
        assert.is_true(deleteMiniConsole(windowName))
      end
      assert.is_true(pumpEvents(200))
    end

    -- A squeeze that misses would leave the spec passing without testing anything, so CI must not skip it
    local function cannotSqueeze(message)
      assert.is_false(resizeRequired, message)
      pending(message)
    end

    -- the console's minimum width is all that holds the map narrower than its size hint
    local function squeezeMap(windowWidth, atMost, atLeast)
      -- The console's minimum follows its font and the foot's controls, so no one window width leaves the map between
      -- the two on every platform: come down to it in steps smaller than the room between them
      local width
      for wider = atLeast and 320 or 0, 0, -40 do
        setMainWindowSize(windowWidth + wider, 900)
        pumpEvents(200)
        if wider == 0 then
          waitUntil(function()
            return mapWidth() <= atMost
          end)
        end
        width = mapWidth()
        if width <= atMost then
          break
        end
      end
      if width > atMost then
        cannotSqueeze("the console left the map " .. width .. " pixels in a narrow window, so it cannot be squeezed")
        return nil
      end
      -- at its minimum, showing it again grows the map whatever the spec is testing
      if atLeast and width < atLeast then
        cannotSqueeze("the console left the map only " .. width .. " pixels in a narrow window, its minimum")
        return nil
      end
      return width
    end

    it("in each docking area", function()
      if not ready() then
        return
      end
      for _, position in ipairs({"l", "t", "b", "r"}) do
        assertDocksUsably(position)
      end
    end)

    it("where other docks were", function()
      if not ready() then
        return
      end
      assert.is_true(openMapWidget("l"))
      useAndLeave("right")
      assertDocksUsably("r")
    end)

    -- Qt gives the map back the depth it last had in an area
    it("along the top where it was squeezed before", function()
      if not ready() then
        return
      end
      assert.is_true(openMapWidget("t"))
      assert.is_true(pumpEvents(200))
      setMainWindowSize(1280, 200)
      assert.is_true(pumpEvents(200))
      waitUntil(function()
        return mapHeight() < 150
      end)
      local squeezed = mapHeight()
      if squeezed >= 150 then
        cannotSqueeze("the main window kept the map " .. squeezed .. " pixels tall, so it cannot be squeezed")
        return
      end
      assert.is_true(openMapWidget("r"))
      assert.is_true(pumpEvents(200))
      setMainWindowSize(1280, 900)
      assert.is_true(pumpEvents(200))
      -- docked along the top of a window still short, the map would keep that depth as the window grew
      waitUntil(consoleTall)
      assertDocksUsably("t")
    end)

    -- A move is acted on once the layout has run, by when a script may have hidden the map again
    it("when moved and hidden before it was laid out", function()
      if not ready() then
        return
      end
      assert.is_true(openMapWidget("l"))
      assert.is_true(pumpEvents(200))
      local squeezed = squeezeMap(860, 300, 100)
      if not squeezed then
        return
      end
      assert.is_true(openMapWidget("r"))
      assert.is_true(pumpEvents(200))
      setMainWindowSize(1280, 900)
      assert.is_true(pumpEvents(200))
      waitUntil(windowWide)
      assert.is_true(openMapWidget("l"))
      assert.is_true(closeMapWidget())
      assert.is_true(pumpEvents(200))
      assert.is_true(openMapWidget())
      assert.is_true(pumpEvents(200))
      waitUntil(function()
        return mapWidth() > squeezed
      end)
      assert.is_true(mapWidth() > squeezed, "the map came back " .. mapWidth() .. " pixels wide, as the left area last was")
    end)

    describe("with a saved window layout", function()
      local configurationDirectory = getMudletHomeDir():match("^(.*)/profiles/[^/]*$")
      local layoutFiles = {
        configurationDirectory .. "/windowLayout.dat",
        configurationDirectory .. "/windowLayoutGeometry.dat",
      }
      local contentsBefore = {}

      setup(function()
        for _, path in ipairs(layoutFiles) do
          local handle = io.open(path, "rb")
          if handle then
            contentsBefore[path] = handle:read("*a")
            handle:close()
          end
        end
      end)

      -- the shared files the next Mudlet start reads its layout from
      teardown(function()
        for _, path in ipairs(layoutFiles) do
          if contentsBefore[path] then
            local handle = assert(io.open(path, "wb"))
            handle:write(contentsBefore[path])
            handle:close()
          else
            os.remove(path)
          end
        end
      end)

      -- A hidden user window keeps the area in the saved layout, which restores it empty
      it("when shown in an area the layout left empty", function()
        if not ready() then
          return
        end
        assert.is_true(openMapWidget("r"))
        assert.is_true(pumpEvents(200))
        assert.is_true(closeMapWidget())
        assert.is_true(openUserWindow(windows[1], false, false, "right"))
        assert.is_true(pumpEvents(200))
        assert.is_true(hideWindow(windows[1]))
        assert.is_true(pumpEvents(200))
        assert.is_true(saveWindowLayout())
        assert.is_true(loadWindowLayout())
        assert.is_true(pumpEvents(200))
        assert.is_true(openMapWidget())
        assert.is_true(pumpEvents(200))
        waitUntil(function()
          return mapWidth() > 150
        end)
        assert.is_true(mapWidth() > 150, "the map shown after the layout loaded is only " .. mapWidth() .. " pixels wide")
      end)

      it("when the layout shows it at its minimum", function()
        if not ready() then
          return
        end
        assert.is_true(openMapWidget("r"))
        assert.is_true(pumpEvents(200))
        if not squeezeMap(700, 100) then
          return
        end
        assert.is_true(saveWindowLayout())
        setMainWindowSize(1280, 900)
        assert.is_true(pumpEvents(200))
        waitUntil(windowWide)
        assert.is_true(closeMapWidget())
        assert.is_true(pumpEvents(200))
        assert.is_true(loadWindowLayout())
        assert.is_true(pumpEvents(200))
        assert.is_true(openMapWidget())
        assert.is_true(pumpEvents(200))
        waitUntil(function()
          return mapWidth() > 150
        end)
        assert.is_true(mapWidth() > 150, "the map the layout showed is only " .. mapWidth() .. " pixels wide")
      end)

      it("but keeps the width the layout gave it", function()
        if not ready() then
          return
        end
        assert.is_true(openMapWidget("r"))
        assert.is_true(pumpEvents(200))
        local saved = squeezeMap(860, 300, 100)
        if not saved then
          return
        end
        assert.is_true(saveWindowLayout())
        setMainWindowSize(1280, 900)
        assert.is_true(pumpEvents(200))
        assert.is_true(loadWindowLayout())
        assert.is_true(pumpEvents(200))
        assert.are.equal(saved, mapWidth(), "loading the layout resized the map")

        assert.is_true(closeMapWidget())
        assert.is_true(openMapWidget())
        assert.is_true(pumpEvents(200))
        assert.are.equal(saved, mapWidth(), "showing the map again resized it")
        assert.is_true(openMapWidget("r"))
        assert.is_true(pumpEvents(200))
        assert.are.equal(saved, mapWidth(), "docking the map where it already was resized it")
      end)

      -- As one saved on a bigger screen is: Qt fits it to the whole screen, leaving its title bar above the top
      it("fits a floating map bigger than the screen below the screen's top", function()
        if not os.getenv("MUDLET_TEST_MODE") then
          pending("the dock is only placed once pumpEvents() runs")
          return
        end
        local huge = 20000
        assert.is_true(openMapWidget(50, 50, huge, huge))
        assert.is_true(pumpEvents(200))
        assert.is_true(saveWindowLayout())
        assert.is_true(loadWindowLayout())
        assert.is_true(pumpEvents(200))
        local x, y, width, height = getMapWidgetGeometry()
        assert.is_true(width < huge and height < huge, "the layout did not shrink the map to the screen, so nothing was tested")
        assert.is_true(x >= 0, "the map's left edge is off the screen, at " .. x)
        -- Where the window manager frames a floating dock its position is the frame's, title bar included, which may
        -- touch the screen's top; where Qt frames it the position is the dock's own, a title bar's height below that
        if getOS() == "windows" or getOS() == "mac" then
          assert.is_true(y >= 0, "the map's title bar is above the screen's top, at " .. y)
        else
          assert.is_true(y > 0, "the map's top is at " .. y .. ", leaving no room on the screen for its title bar")
        end
      end)
    end)
  end)

  -- moveMapWidget/resizeMapWidget are openMapWidget in disguise, so they reopen
  -- a closed widget rather than failing the way the getters do. Pinned because
  -- it is the one place where the map functions do not agree about the state.
  it("lets moveMapWidget and resizeMapWidget reopen a closed widget", function()
    assert.is_true(closeMapWidget())
    resizeMapWidget(640, 480)
    local _, _, width, height = getMapWidgetGeometry()
    assert.are.same({640, 480}, {width, height})

    assert.is_true(closeMapWidget())
    moveMapWidget(120, 130)
    assert.are.equal(4, select("#", getMapWidgetGeometry()))
  end)

  -- Neither of these can be reached from Lua, so they are recorded rather than
  -- covered: the dock's own title bar close button and mudlet's map toolbar
  -- button both hide the same dock, and TMainConsole::mapWidget() reads the
  -- dock's hidden state so that it follows them without either having to know.
  pending("the map dock's title bar close button leaves the map window functions reporting no map window - needs GUI automation")

  pending("the map toolbar button handing the map to a main window dock leaves the map window functions reporting no map window - needs GUI automation")
end)

-- deleteMap wipes the whole map, so it lives in its own block that runs after
-- the shared-fixture tests and builds its own throwaway rooms.
describe("Tests deleteMap", function()
  it("removes every room from the map", function()
    local a = createRoomID(); addRoom(a)
    local b = createRoomID(); addRoom(b)
    assert.is_true(roomExists(a))
    assert.is_true(deleteMap())
    assert.is_false(roomExists(a))
    assert.is_false(roomExists(b))
    assert.is_nil(next(getRooms()))
  end)
end)

describe("Tests getCollisionLocationsInArea on a scratch area", function()
  local areaName = "MapperSpecCollisions"
  local area

  local function room(x, y, z)
    local id = createRoomID()
    addRoom(id)
    setRoomArea(id, area)
    setRoomCoordinates(id, x, y, z or 0)
    return id
  end

  setup(function()
    assert.is_true(openMapWidget())
  end)

  before_each(function()
    area = assert(addAreaName(areaName))
  end)

  after_each(function()
    deleteArea(areaName)
  end)

  it("getCollisionLocationsInArea lists each shared location once, ordered by z, y and x", function()
    room(5, 1, 0); room(5, 1, 0); room(5, 1, 0)
    room(-2, 1, 0); room(-2, 1, 0)
    room(0, 0, 3); room(0, 0, 3)
    room(1, 1, 0)
    room(5, 2, 0)
    -- y comes before -2,1 and 5,1 but x comes after, so sorting by x before y would fail
    room(9, 0, 0); room(9, 0, 0)
    -- stacked over 5,2,0 and next to it in (z, y, x) order: a check that skipped z would report it
    room(5, 2, 1)
    -- enough x in one row that hash order all but never comes out ascending
    for _, x in ipairs({7, -3, 12, 0, 100, -50, 4, 33}) do room(x, 0, 2); room(x, 0, 2) end
    assert.are.same({
      {9, 0, 0}, {-2, 1, 0}, {5, 1, 0},
      {-50, 0, 2}, {-3, 0, 2}, {0, 0, 2}, {4, 0, 2}, {7, 0, 2}, {12, 0, 2}, {33, 0, 2}, {100, 0, 2},
      {0, 0, 3}
    }, getCollisionLocationsInArea(area))
  end)
end)

-- saveMap/loadMap replace the whole map, so this block runs last, after
-- deleteMap has already emptied it, and puts back whatever it found: the map is
-- shared with everything that runs after this file.
describe("Tests saveMap and loadMap", function()
  local specDirectory = debug.getinfo(1, "S").source:match("^@(.*)[/\\]")
  assert(specDirectory, "Mapper_spec.lua has to be run from a file so that it can find its fixtures")
  local fixtureMap = specDirectory .. "/fixtures/maps/minimal-map.xml"

  -- Scratch names inside the self-test profile that nothing else writes. A run
  -- that died between the setup below and its teardown leaves them behind, and
  -- the backup one would then be a map from a different run, so they are
  -- cleared on the way in rather than trusted.
  local mapDirectory = getMudletHomeDir() .. "/map"
  local backupPath = mapDirectory .. "/mapper_spec_backup.dat"
  local savePath = mapDirectory .. "/mapper_spec_roundtrip.dat"
  local brokenXmlPath = getMudletHomeDir() .. "/mapper_spec_broken.xml"
  local notAMapXmlPath = getMudletHomeDir() .. "/mapper_spec_notamap.xml"
  local notXmlPath = getMudletHomeDir() .. "/mapper_spec_notxml.xml"

  local function readFile(path)
    local file = assert(io.open(path, "rb"))
    local data = file:read("*a")
    file:close()
    return data
  end

  local function writeFile(path, data)
    local file = assert(io.open(path, "wb"))
    file:write(data)
    file:close()
  end

  -- saveMap() with no arguments writes a timestamped file of its own choosing,
  -- so the only way to clear up after it is to spot what appeared
  local function mapFiles()
    local files = {}
    for entry in lfs.dir(mapDirectory) do
      if entry:lower():match("%.dat$") then
        files[entry] = true
      end
    end
    return files
  end

  local function removeNewMapFiles(before)
    for entry in pairs(mapFiles()) do
      if not before[entry] then
        os.remove(mapDirectory .. "/" .. entry)
      end
    end
  end

  -- three rooms in one area, carrying a value for every kind of room data the
  -- binary format stores separately, so a round-trip that dropped one shows up
  local roomA, roomB, roomC
  local function buildMap()
    deleteMap()
    local area = addAreaName("MapperSpecSaveArea")
    roomA, roomB, roomC = createRoomID(), nil, nil
    addRoom(roomA)
    roomB = createRoomID(); addRoom(roomB)
    roomC = createRoomID(); addRoom(roomC)
    for _, id in ipairs({roomA, roomB, roomC}) do
      setRoomArea(id, area)
    end
    setRoomCoordinates(roomA, 0, 0, 0)
    setRoomCoordinates(roomB, 3, -4, 5)
    setRoomCoordinates(roomC, 1, 1, 1)
    setRoomName(roomA, "Saved Room A")
    setRoomName(roomB, "Saved Room B")
    setRoomEnv(roomB, 42)
    setRoomWeight(roomB, 7)
    setExit(roomA, roomB, "east")
    setExit(roomB, roomA, "west")
    addSpecialExit(roomB, roomC, "squeeze through")
    setDoor(roomA, "e", 2)
    setRoomUserData(roomA, "spec key", "spec value")
    setRoomIDbyHash(roomA, "mapperSpecSavedHash")
    -- the room symbol is stored as a number below format version 19 and as a
    -- string from 19 up, and the custom environment colours are their own
    -- section, so both are here for the versioned round-trip below
    setRoomChar(roomB, "X")
    setCustomEnvColor(42, 10, 20, 30, 255)
    return area
  end

  local function assertMapRestored()
    assert.is_true(roomExists(roomA))
    assert.is_true(roomExists(roomB))
    assert.are.equal("Saved Room A", getRoomName(roomA))
    assert.are.equal("Saved Room B", getRoomName(roomB))
    assert.are.same({3, -4, 5}, {getRoomCoordinates(roomB)})
    assert.are.equal(42, getRoomEnv(roomB))
    assert.are.equal(7, getRoomWeight(roomB))
    assert.are.equal(roomB, getRoomExits(roomA)["east"])
    assert.are.equal(roomC, getSpecialExitsSwap(roomB)["squeeze through"])
    assert.are.equal(2, getDoors(roomA)["e"])
    assert.are.equal("spec value", getRoomUserData(roomA, "spec key"))
    assert.are.equal(roomA, getRoomIDbyHash("mapperSpecSavedHash"))
    assert.are.equal("MapperSpecSaveArea", getRoomAreaName(getRoomArea(roomA)))
    assert.are.equal("X", getRoomChar(roomB))
    assert.are.same({10, 20, 30, 255}, getCustomEnvColorTable()[42])
  end

  setup(function()
    os.remove(backupPath)
    os.remove(savePath)
    os.remove(brokenXmlPath)
    os.remove(notAMapXmlPath)
    os.remove(notXmlPath)
    -- snapshot whatever map the rest of the suite left behind, so that the
    -- teardown can hand it back untouched
    assert.is_true(saveMap(backupPath), "the map to be replaced could not be saved first")
  end)

  teardown(function()
    assert.is_true(loadMap(backupPath), "the map this block replaced could not be put back")
    -- loadMap shows the mapper wherever it last was; the block above this one
    -- guarantees an open, right-docked widget to everything that follows, so
    -- put that back rather than leaving it wherever the loads left it
    openMapWidget("r")
    os.remove(backupPath)
    os.remove(savePath)
    os.remove(brokenXmlPath)
    os.remove(notAMapXmlPath)
    os.remove(notXmlPath)
  end)

  describe("Tests the saveMap argument contract", function()
    it("hard-errors on a save location that is not a string", function()
      -- a table rather than a number: Lua coerces a number to a string, and
      -- saveMap takes it, writing a map file named after the number
      assert.has_error(function() saveMap({}) end)
    end)

    it("hard-errors on a format version that is not a number", function()
      assert.has_error(function() saveMap(savePath, "twenty") end)
    end)

    it("reports failure rather than raising when the file cannot be written", function()
      -- false means the save failed: saveMap answers with success, not with an
      -- error flag, which is worth pinning because it reads the other way round
      assert.is_false(saveMap("/nosuchdirectory/mapper_spec.dat"))
    end)

    it("refuses a format version this Mudlet cannot write", function()
      finally(function()
        -- a refused save leaves the map flagged as unsaved, which puts a
        -- warning on the mapper for every spec that runs after this one
        saveMap(savePath)
        os.remove(savePath)
      end)
      assert.is_false(saveMap(savePath, 9999))
    end)

    it("refuses a format version older than this Mudlet can write", function()
      finally(function()
        saveMap(savePath)
        os.remove(savePath)
      end)
      -- 16 is one below the oldest format this Mudlet writes, and a refusal
      -- has to be as flat as the one for a version that is too new
      assert.is_false(saveMap(savePath, 16))
      assert.is_false(saveMap(savePath, -1))
    end)

    it("resolves a relative location against the profile directory", function()
      -- and not against the directory Mudlet happens to have been started in,
      -- which for a spec run is the build or source tree
      local relative = "mapper_spec_relative.dat"
      local function clear()
        os.remove(getMudletHomeDir() .. "/" .. relative)
        os.remove(relative)
      end
      clear()
      finally(clear)

      assert.is_true(saveMap(relative))
      assert.is_true(io.exists(getMudletHomeDir() .. "/" .. relative))
      assert.is_false(io.exists(relative))
      -- and loadMap has to look in the same place, or a map saved under a bare
      -- name cannot be loaded back under it
      assert.is_true(loadMap(relative))
    end)

    it("resolves a number the same way, Lua having made a name out of it", function()
      local numbered = "42"
      local function clear()
        os.remove(getMudletHomeDir() .. "/" .. numbered)
        os.remove(numbered)
      end
      clear()
      finally(clear)

      assert.is_true(saveMap(42))
      assert.is_true(io.exists(getMudletHomeDir() .. "/" .. numbered))
      assert.is_false(io.exists(numbered))
    end)
  end)

  -- saveMap() hands the file 256 KiB at a time, so this map runs over several of
  -- those, and one string in it is longer than a whole one
  it("saves a map larger than its write buffer whole", function()
    local path = mapDirectory .. "/mapper_spec_large.dat"
    finally(function() os.remove(path) end)
    deleteMap()
    local area = addAreaName("MapperSpecLargeArea")
    local rooms = {}
    for i = 1, 2000 do
      local id = createRoomID()
      addRoom(id)
      setRoomArea(id, area)
      setRoomCoordinates(id, i % 50, math.floor(i / 50), 0)
      setRoomName(id, "room " .. i .. " " .. string.rep("é", 80))
      rooms[i] = id
    end
    local big = string.rep("x", 300000)
    setMapUserData("mapper spec big", big)

    assert.is_true(saveMap(path))
    local saved = readFile(path)
    assert.is_true(#saved > 1024 * 1024)
    assert.is_true(saveMap(path))
    assert.is_true(saved == readFile(path), "saving the same map twice wrote different files")

    deleteMap()
    assert.is_true(loadMap(path))
    assert.is_true(big == getMapUserData("mapper spec big"), "the longest string did not survive the round trip")
    assert.are.equal(#rooms, table.size(getRooms()))
    for i, id in ipairs(rooms) do
      assert.are.equal("room " .. i .. " " .. string.rep("é", 80), getRoomName(id))
    end
  end)

  -- Careful with the order of anything added here: a map document that will
  -- not parse has emptied the map first (TMap::readXmlMapFile clears before it
  -- parses), so it leaves no map behind for the next spec. A file that is not
  -- a map document at all is refused before the clear, and a binary map file
  -- that cannot be read leaves the loaded map alone.
  describe("Tests the loadMap argument contract", function()
    it("hard-errors on a path that is not a string", function()
      assert.has_error(function() loadMap({}) end)
    end)

    local function keeperMap(areaName)
      deleteMap()
      local area = addAreaName(areaName)
      local rooms = {}
      for i = 1, 17 do
        local id = createRoomID()
        addRoom(id)
        setRoomArea(id, area)
        setRoomCoordinates(id, i, 0, 0)
        setRoomName(id, "room number " .. i)
        rooms[i] = id
      end
      return rooms, area
    end

    local function assertKept(rooms, area, firstName)
      assert.are.equal(#rooms, table.size(getRooms()))
      assert.are.equal(firstName, getRoomName(rooms[1]))
      assert.are.equal(area, getRoomArea(rooms[#rooms]))
      assert.are.equal("room number " .. #rooms, getRoomName(rooms[#rooms]))
    end

    -- The profile's own map files, and those of earlier specs, go aside for
    -- the length of a spec that needs every file in the folder to be its own
    local function onlyTheseMapFiles()
      local aside = getMudletHomeDir() .. "/mapper_spec_map_aside"
      lfs.mkdir(aside)
      local moved = {}
      local function putBack()
        local failed = {}
        for _, entry in ipairs(moved) do
          local ok, message = os.rename(aside .. "/" .. entry, mapDirectory .. "/" .. entry)
          if not ok then
            failed[#failed + 1] = message
          end
        end
        moved = {}
        lfs.rmdir(aside)
        assert(#failed == 0, "map files left in " .. aside .. ": " .. table.concat(failed, "; "))
      end
      local entries = {}
      for entry in lfs.dir(mapDirectory) do
        if lfs.attributes(mapDirectory .. "/" .. entry, "mode") == "file" then
          entries[#entries + 1] = entry
        end
      end
      for _, entry in ipairs(entries) do
        local ok, message = os.rename(mapDirectory .. "/" .. entry, aside .. "/" .. entry)
        if not ok then
          putBack()
          error(message)
        end
        moved[#moved + 1] = entry
      end
      return putBack
    end

    it("returns false for a binary map file that is not there, keeping the loaded map", function()
      local rooms, area = keeperMap("MapperSpecMissingFileKeepArea")

      assert.is_false(loadMap(mapDirectory .. "/nosuchmapfile.dat"))

      assertKept(rooms, area, "room number 1")
    end)

    -- A binary map file opens with its format version as a four byte big endian
    -- int, which is all the files written by this carry: the reader gives up on
    -- the version alone and never reaches the rest.
    local function writeBinaryMapVersion(path, version)
      writeFile(path, string.char(0, 0, math.floor(version / 256), version % 256))
    end

    it("refuses a binary map file whose format version makes no sense", function()
      local path = getMudletHomeDir() .. "/mapper_spec_bogus_version.dat"
      finally(function() os.remove(path) end)
      writeBinaryMapVersion(path, 0)

      assert.is_false(loadMap(path))
    end)

    it("refuses a binary map file written by a newer Mudlet, keeping the loaded map", function()
      local path = getMudletHomeDir() .. "/mapper_spec_future_version.dat"
      finally(function() os.remove(path) end)
      local rooms, area = keeperMap("MapperSpecFutureVersionKeepArea")
      -- inside the 1 to 127 range that passes for a version, but beyond the
      -- highest format this Mudlet knows how to read
      writeBinaryMapVersion(path, 127)

      assert.is_false(loadMap(path))

      assertKept(rooms, area, "room number 1")
    end)

    it("keeps the loaded map when a binary map file cannot be read (#10394)", function()
      local path = getMudletHomeDir() .. "/mapper_spec_unreadable.dat"
      finally(function() os.remove(path) end)
      local rooms, area = keeperMap("MapperSpecUnreadableKeepArea")
      writeBinaryMapVersion(path, 0)

      assert.is_false(loadMap(path))

      assertKept(rooms, area, "room number 1")
    end)

    it("keeps a temporary map label when a binary map file cannot be read", function()
      local path = getMudletHomeDir() .. "/mapper_spec_unreadable.dat"
      finally(function() os.remove(path) end)
      local _, area = keeperMap("MapperSpecUnreadableLabelArea")
      local temporaryId = createMapLabel(area, "Temporary", 1, 1, 0, 255, 255, 255, 0, 0, 0,
                                         30.0, 50, true, true, "", 255, 50, true)
      writeBinaryMapVersion(path, 0)

      assert.is_false(loadMap(path))

      assert.are.equal("Temporary", getMapLabels(area)[temporaryId])
    end)

    it("falls back to the next newest map file when the newest is cut short", function()
      local olderPath = mapDirectory .. "/mapper_spec_older_whole.dat"
      local newerPath = getMudletHomeDir() .. "/mapper_spec_newer_whole.dat"
      local newestPath = mapDirectory .. "/mapper_spec_newest_cut_short.dat"
      finally(function()
        os.remove(olderPath)
        os.remove(newerPath)
        os.remove(newestPath)
      end)
      local rooms, area = keeperMap("MapperSpecNewestCutShortArea")
      assert.is_true(saveMap(olderPath))
      -- the newest file is of a map of its own, so that reading what there is
      -- of it cannot pass for the older one
      setRoomName(rooms[1], "Only In The Newest File")
      assert.is_true(saveMap(newerPath))
      local data = readFile(newerPath)
      writeFile(newestPath, data:sub(1, #data - 3))
      -- ahead of any other file in the folder, the cut one first
      assert.is_true(lfs.touch(olderPath, os.time() + 60, os.time() + 60))
      assert.is_true(lfs.touch(newestPath, os.time() + 120, os.time() + 120))
      deleteMap()

      -- with no file named, loadMap() looks for the newest one, as at profile start
      assert.is_true(loadMap())

      assertKept(rooms, area, "room number 1")
    end)

    it("replaces the map user data when the newest map file is a JSON one", function()
      local jsonPath = mapDirectory .. "/mapper_spec_newest.json"
      finally(function() os.remove(jsonPath) end)
      local rooms, area = keeperMap("MapperSpecNewestJsonArea")
      setMapUserData("mapper.spec.in.the.file", "from the file")
      assert.is_true(saveJsonMap(jsonPath))
      assert.is_true(lfs.touch(jsonPath, os.time() + 120, os.time() + 120))
      clearMapUserData()
      setMapUserData("mapper.spec.only.in.the.loaded.map", "from the loaded map")

      assert.is_true(loadMap())

      assertKept(rooms, area, "room number 1")
      assert.are.equal("from the file", getMapUserData("mapper.spec.in.the.file"))
      assert.is_nil(getMapUserData("mapper.spec.only.in.the.loaded.map"))
    end)

    it("replaces the map user data on falling back past a JSON map file that will not parse", function()
      local olderPath = mapDirectory .. "/mapper_spec_older_whole.json"
      local newestPath = mapDirectory .. "/mapper_spec_newest_broken.json"
      finally(function()
        os.remove(olderPath)
        os.remove(newestPath)
      end)
      local rooms, area = keeperMap("MapperSpecOlderJsonArea")
      setMapUserData("mapper.spec.in.the.file", "from the file")
      assert.is_true(saveJsonMap(olderPath))
      writeFile(newestPath, "{ this is not JSON")
      assert.is_true(lfs.touch(olderPath, os.time() + 60, os.time() + 60))
      assert.is_true(lfs.touch(newestPath, os.time() + 120, os.time() + 120))
      clearMapUserData()
      setMapUserData("mapper.spec.only.in.the.loaded.map", "from the loaded map")

      assert.is_true(loadMap())

      assertKept(rooms, area, "room number 1")
      assert.are.equal("from the file", getMapUserData("mapper.spec.in.the.file"))
      assert.is_nil(getMapUserData("mapper.spec.only.in.the.loaded.map"))
    end)

    it("keeps the map user data when the only map file is a JSON one that will not parse", function()
      local brokenPath = mapDirectory .. "/mapper_spec_only_broken.json"
      local putBack = onlyTheseMapFiles()
      finally(function()
        os.remove(brokenPath)
        putBack()
      end)
      local rooms, area = keeperMap("MapperSpecOnlyBrokenJsonArea")
      clearMapUserData()
      setMapUserData("mapper.spec.in.the.loaded.map", "from the loaded map")
      writeFile(brokenPath, "{ this is not JSON")

      assert.is_false(loadMap())

      assertKept(rooms, area, "room number 1")
      assert.are.equal("from the loaded map", getMapUserData("mapper.spec.in.the.loaded.map"))
    end)

    it("refuses a binary map file cut short, keeping the loaded map", function()
      local wholePath = getMudletHomeDir() .. "/mapper_spec_whole.dat"
      local cutPath = getMudletHomeDir() .. "/mapper_spec_cut_short.dat"
      finally(function()
        os.remove(wholePath)
        os.remove(cutPath)
      end)
      local rooms, area = keeperMap("MapperSpecCutShortKeepArea")
      clearMapUserData()
      setMapUserData("mapper.spec.key", "in the file")
      assert.is_true(saveMap(wholePath))
      local data = readFile(wholePath)
      -- so that only the map from before the load can pass, not the file's
      setRoomName(rooms[1], "Only In The Loaded Map")
      setMapUserData("mapper.spec.key", "only in the loaded map")
      setCustomEnvColor(300, 10, 20, 30, 255)
      centerview(rooms[5])

      -- one cut inside the header, one inside the last room
      for _, length in ipairs({40, #data - 3}) do
        writeFile(cutPath, data:sub(1, length))

        assert.is_false(loadMap(cutPath), "cut to " .. length .. " bytes")
        assertKept(rooms, area, "Only In The Loaded Map")
        assert.are.equal("only in the loaded map", getMapUserData("mapper.spec.key"))
        assert.are.same({10, 20, 30, 255}, getCustomEnvColorTable()[300])
        assert.are.equal(rooms[5], getPlayerRoom())
      end
    end)

    -- #10678: a format version below 4 reads the rest of the file as rooms
    it("refuses a binary map file whose format version was changed to 3, keeping the loaded map", function()
      local wholePath = getMudletHomeDir() .. "/mapper_spec_whole.dat"
      local patchedPath = getMudletHomeDir() .. "/mapper_spec_version_three.dat"
      finally(function()
        os.remove(wholePath)
        os.remove(patchedPath)
      end)
      local rooms, area = keeperMap("MapperSpecVersionThreeKeepArea")
      assert.is_true(saveMap(wholePath))
      setRoomName(rooms[1], "Only In The Loaded Map")
      writeFile(patchedPath, string.char(0, 0, 0, 3) .. readFile(wholePath):sub(5))

      assert.is_false(loadMap(patchedPath))

      assertKept(rooms, area, "Only In The Loaded Map")
    end)

    -- The main window pumps the event loop as a JSON export goes, to repaint its
    -- progress dialog, which runs timers - and whatever they load - in the middle of it
    local function loadDuringJsonExport(load)
      local exportPath = getMudletHomeDir() .. "/mapper_spec_export_under_load.json"
      local loadResult = "never ran"
      local timer = tempTimer(0, function()
        loadResult = load()
      end)
      local exported, message = saveJsonMap(exportPath)
      -- An export that never pumped would leave the load to fire in a later spec
      killTimer(timer)
      os.remove(exportPath)
      if loadResult == "never ran" then
        pending("with no main window a JSON export runs no event loop, so nothing can load a map during it")
      end
      return exported, message, loadResult
    end

    it("lets a JSON export finish past a binary map file it refused", function()
      local wholePath = getMudletHomeDir() .. "/mapper_spec_whole.dat"
      local cutPath = getMudletHomeDir() .. "/mapper_spec_cut_short.dat"
      finally(function()
        os.remove(wholePath)
        os.remove(cutPath)
      end)
      local rooms, area = keeperMap("MapperSpecExportPastRefusedArea")
      assert.is_true(saveMap(wholePath))
      local data = readFile(wholePath)
      writeFile(cutPath, data:sub(1, #data - 3))

      local exported, message, loaded = loadDuringJsonExport(function() return loadMap(cutPath) end)

      assert.is_false(loaded)
      assert.is_true(exported, message)
      assertKept(rooms, area, "room number 1")
    end)

    it("does not fall back past a newest JSON map file refused because a JSON export is running", function()
      local olderPath = mapDirectory .. "/mapper_spec_older_whole.dat"
      local newestPath = mapDirectory .. "/mapper_spec_newest_while_exporting.json"
      finally(function()
        os.remove(olderPath)
        os.remove(newestPath)
      end)
      local rooms, area = keeperMap("MapperSpecNewestJsonWhileExportingArea")
      setRoomName(rooms[1], "Only In The Older File")
      assert.is_true(saveMap(olderPath))
      assert.is_true(saveJsonMap(newestPath))
      assert.is_true(lfs.touch(olderPath, os.time() + 60, os.time() + 60))
      assert.is_true(lfs.touch(newestPath, os.time() + 120, os.time() + 120))
      setRoomName(rooms[1], "room number 1")

      local exported, message, loaded = loadDuringJsonExport(function() return loadMap() end)

      assert.is_false(loaded)
      assert.is_true(exported, message)
      assertKept(rooms, area, "room number 1")
      local lineCount = getLineCount("main")
      local console = table.concat(getLines("main", math.max(0, lineCount - 10), lineCount), "\n")
      assert.is_truthy(console:find("No older map file will be tried instead.", 1, true), console)
    end)

    it("returns nil and a message naming the missing XML file", function()
      local ok, message = loadMap(mapDirectory .. "/nosuchmapfile.xml")
      assert.is_nil(ok)
      assert.is_string(message)
      assert.is_truthy(message:find("was not found", 1, true))
      assert.is_truthy(message:find("nosuchmapfile.xml", 1, true))
    end)

    -- the XML import resolves a bare name against the profile directory the
    -- same way saveMap and loadMap do, so the message has to name where it
    -- really looked and not the directory Mudlet happens to have been started
    -- in, which for a spec run is the build or source tree
    it("resolves a bare XML name against the profile directory", function()
      local bare = "mapper_spec_norelative.xml"
      local resolved = getMudletHomeDir() .. "/" .. bare
      assert.is_false(io.exists(resolved), "the spec needs a name nothing has written")

      local ok, message = loadMap(bare)
      assert.is_nil(ok)
      assert.is_string(message)
      assert.is_truthy(message:find(resolved, 1, true), message)
    end)

    it("returns nil and a message for an XML file it cannot parse", function()
      local file = assert(io.open(brokenXmlPath, "w"))
      file:write("<map><areas><area id=\"1\" name=\"unterminated\">")
      file:close()

      local ok, message = loadMap(brokenXmlPath)
      assert.is_nil(ok)
      assert.is_string(message)
      assert.is_truthy(message:find("failure to import XML map file", 1, true))
    end)

    it("refuses an XML file that holds no map, keeping the one that is loaded", function()
      -- what a game with no map to offer answers a map download with: a page
      -- saying so, which is well-formed XML full of elements the map reader
      -- does not know. Every one of them parses, so the reader used to count
      -- that as a successful import - of nothing, over the loaded map.
      local file = assert(io.open(notAMapXmlPath, "w"))
      file:write("<html><body>Not found</body></html>")
      file:close()

      deleteMap()
      local keeper = createRoomID()
      addRoom(keeper)
      assert.is_true(roomExists(keeper))

      local ok, message = loadMap(notAMapXmlPath)
      assert.is_nil(ok)
      assert.is_string(message)
      assert.is_truthy(message:find("does not contain a map", 1, true))
      assert.is_true(roomExists(keeper), "the loaded map was thrown away for a file that holds no map")
    end)

    -- a damaged map file, as against somebody else's document: both are refused before
    -- the map is cleared, but a player whose own map will not parse needs to be told
    -- that rather than that the file was never a map
    it("refuses a file that is not XML at all, keeping the one that is loaded", function()
      local file = assert(io.open(notXmlPath, "w"))
      file:write("garbage")
      file:close()

      deleteMap()
      local keeper = createRoomID()
      addRoom(keeper)
      assert.is_true(roomExists(keeper))

      local ok, message = loadMap(notXmlPath)
      assert.is_nil(ok)
      assert.is_string(message)
      assert.is_truthy(message:find("damaged or unreadable", 1, true))
      assert.is_falsy(message:find("does not contain a map", 1, true))
      assert.is_true(roomExists(keeper), "the loaded map was thrown away for a file that is not XML")
    end)

    -- this one passes the up-front check that the file holds a map, so it is
    -- only found to be damaged once the import has read some rooms from it
    it("keeps the loaded map when an XML map turns out to be damaged part way through", function()
      local file = assert(io.open(brokenXmlPath, "w"))
      file:write([[<map><areas><area id="9001" name="Half Read Area"/></areas><rooms>]]
        .. [[<room id="9001" area="9001" title="Half Read Room"><coord x="0" y="0" z="0"/></room>]]
        .. [[<room id="9002" area="9001"]])
      file:close()

      buildMap()
      setMapUserData("mapper spec key", "mapper spec value")
      centerview(roomA)

      local ok, message = loadMap(brokenXmlPath)
      assert.is_nil(ok)
      assert.is_truthy(message:find("failure to import XML map file", 1, true))
      assert.is_false(roomExists(9001), "rooms read from the damaged file were kept")
      assertMapRestored()
      assert.are.equal("mapper spec value", getMapUserData("mapper spec key"))
      assert.are.equal(roomA, getPlayerRoom())
    end)
  end)

  describe("Tests the saveMap and loadMap round-trip", function()
    it("puts every kind of room data back exactly as it was saved", function()
      buildMap()
      assert.is_true(saveMap(savePath))

      -- wipe the lot, so that a loadMap which did nothing at all cannot pass
      deleteMap()
      assert.is_false(roomExists(roomA))

      assert.is_true(loadMap(savePath))
      assertMapRestored()
    end)

    it("leaves the live area user data alone when saving", function()
      deleteMap()
      local area = addAreaName("MapperSpecSaveAreaDataArea")
      local room = createRoomID(); addRoom(room); setRoomArea(room, area)
      assert.is_true(setAreaUserData(area, "area.key", "mine"))
      assert.is_true(setMapZoom(33, area))
      local labelId = createMapLabel(area, "Label", 0, 0, 0, 255, 255, 255, 0, 0, 0,
                                     30.0, 12, true, false, "Bitstream Vera Sans", 255, 50, false, 255, 255, 0)
      assert.is_true(labelId >= 0)

      assert.is_true(saveMap(savePath))
      assert.are.same({["area.key"] = "mine"}, getAllAreaUserData(area))

      assert.is_true(loadMap(savePath))
      assert.are.same({["area.key"] = "mine"}, getAllAreaUserData(area))
      assert.are.equal(33, getMapZoom(area))
    end)

    it("leaves the live room user data alone when saving a room border", function()
      deleteMap()
      local area = addAreaName("MapperSpecSaveRoomBorderArea")
      local room = createRoomID(); addRoom(room); setRoomArea(room, area)
      assert.is_true(setRoomBorderColor(room, 40, 50, 60, 255))
      assert.is_true(setRoomBorderThickness(room, 3))
      assert.is_true(setRoomUserData(room, "ukey", "uval"))

      assert.is_true(saveMap(savePath))
      assert.are.same({ukey = "uval"}, getAllRoomUserData(room))

      assert.is_true(loadMap(savePath))
      assert.are.same({ukey = "uval"}, getAllRoomUserData(room))
      assert.are.same({40, 50, 60, 255}, {getRoomBorderColor(room)})
      assert.are.equal(3, getRoomBorderThickness(room))
    end)

    it("refuses a script's own value for a room border key, which a save would replace", function()
      deleteMap()
      local area = addAreaName("MapperSpecRoomBorderKeyArea")
      local room = createRoomID(); addRoom(room); setRoomArea(room, area)
      assert.is_true(setRoomBorderThickness(room, 3))

      for _, key in ipairs({"room.ui_borderColor", "room.ui_borderThickness"}) do
        local ok, err = setRoomUserData(room, key, "9")
        assert.is_nil(ok)
        assert.is_truthy(err:find(key, 1, true))
      end

      assert.are.same({}, getAllRoomUserData(room))
      assert.are.equal(3, getRoomBorderThickness(room))
    end)

    it("names the missing room before the reserved key in setRoomUserData", function()
      deleteMap()
      local ok, err = setRoomUserData(999999, "room.ui_borderColor", "x")
      assert.is_nil(ok)
      assert.is_truthy(err:find("999999 is not a valid roomID", 1, true))
    end)

    it("lists each entrance into a room once after a reload", function()
      buildMap()
      assert.are.same({roomA}, getAllRoomEntrances(roomB))

      assert.is_true(saveMap(savePath))
      deleteMap()
      assert.is_true(loadMap(savePath))
      assert.are.same({roomA}, getAllRoomEntrances(roomB))
    end)

    -- a save carries its labels' fonts and outline colours, and below format
    -- 21 the area's zoom, as extra area user data that only the file should see
    it("leaves the live area user data alone when it saves", function()
      local area = buildMap()
      assert.is_true(setAreaUserData(area, "climate", "temperate"))
      local labelId = createMapLabel(area, "Saved Label", 0, 0, 0, 255, 255, 255, 0, 0, 0,
                                     30.0, 50, true, true, "", 255, 50, false)
      assert.is_true(labelId >= 0, "the label whose keys this checks was never made")

      -- pinned below 21 so the zoom key stays covered whatever the default is
      assert.is_true(saveMap(savePath, 20))
      assert.are.same({climate = "temperate"}, getAllAreaUserData(area))
    end)

    it("drops label keys a map file holds for labels that no longer exist", function()
      -- see fixtures/maps/README.md for what the file holds
      assert.is_true(loadMap(specDirectory .. "/fixtures/maps/stale-label-keys.dat"))
      local area = getAreaTable()["StaleLabelKeysArea"]
      assert.is_number(area)

      assert.are.same({climate = "temperate"}, getAllAreaUserData(area))
      assert.are.equal("Kept Label", getMapLabels(area)[0])
    end)

    it("drops hash entries a map file holds for a missing room or an empty hash", function()
      -- see fixtures/maps/README.md for what the file holds
      assert.is_true(loadMap(specDirectory .. "/fixtures/maps/phantom-room-hashes.dat"))
      assert.is_false(roomExists(999999))
      assert.are.equal(-1, getRoomIDbyHash("phantom-hash"))
      assert.is_nil(getRoomHashByID(999999))
      assert.are.equal(-1, getRoomIDbyHash(""))
      assert.is_nil(getRoomHashByID(1))
      assert.are.equal(2, getRoomIDbyHash("real-hash"))
      assert.are.equal("real-hash", getRoomHashByID(2))
    end)

    it("replaces what is on the map rather than merging into it", function()
      buildMap()
      saveMap(savePath)

      local strayArea = addAreaName("MapperSpecStrayArea")
      local stray = createRoomID()
      addRoom(stray)
      setRoomArea(stray, strayArea)

      assert.is_true(loadMap(savePath))
      assert.is_false(roomExists(stray))
      assert.is_nil(getAreaTable()["MapperSpecStrayArea"])
      assertMapRestored()
    end)

    it("round-trips through the oldest format version Mudlet still writes", function()
      buildMap()
      assert.is_true(saveMap(savePath, 17))
      deleteMap()

      assert.is_true(loadMap(savePath))
      -- everything, including the room symbol, which version 17 writes as a
      -- number where 19 and up write a string: the older spelling has to come
      -- back as the same character
      assertMapRestored()
    end)

    -- below format 21 the save puts the zoom and a named label font in the file's
    -- copy of the area user data, so a save that writes the live data loses both
    it("brings an area's zoom and a label's font back from the file", function()
      local jsonPath = getMudletHomeDir() .. "/mapper_spec_label_font.json"
      finally(function() os.remove(jsonPath) end)
      -- no Lua getter reads a label's font back, but the JSON export writes it
      local function exportedFont()
        assert.is_true(saveJsonMap(jsonPath))
        local file = assert(io.open(jsonPath, "r"))
        local exported = json_to_value(file:read("*a"))
        file:close()
        for _, exportedArea in ipairs(exported.areas) do
          for _, label in ipairs(exportedArea.labels or {}) do
            if label.text == "Font Label" then
              return label.font
            end
          end
        end
      end
      local area = buildMap()
      assert.is_true(setAreaUserData(area, "climate", "temperate"))
      assert.is_true(setMapZoom(13, area))
      assert.is_true(createMapLabel(area, "Font Label", 0, 0, 0, 255, 255, 255, 0, 0, 0,
                                    30.0, 12, true, true, "DejaVu Sans", 255, 50, false) >= 0)
      local font = exportedFont()
      assert.are.equal("DejaVu Sans", font and font.family)
      assert.are.equal(12, font.pointSize)

      assert.is_true(saveMap(savePath, 20))
      assert.are.same({climate = "temperate"}, getAllAreaUserData(area))
      deleteMap()
      assert.is_true(loadMap(savePath))
      area = getAreaTable()["MapperSpecSaveArea"]

      assert.are.equal(13, getMapZoom(area))
      assert.are.same({climate = "temperate"}, getAllAreaUserData(area))
      assert.are.same(font, exportedFont())
    end)

    it("saves into the profile's own map folder when given no path", function()
      local before = mapFiles()
      finally(function() removeNewMapFiles(before) end)

      buildMap()
      assert.is_true(saveMap())

      local added = 0
      for entry in pairs(mapFiles()) do
        if not before[entry] then
          added = added + 1
        end
      end
      -- the name it picks is a timestamp to the second, so a second save
      -- inside the same second would land on the same file rather than a new
      -- one; what matters is that it wrote into the profile at all
      assert.is_true(added >= 1, "saveMap() with no path should write a map file of its own")
    end)

    it("restores the profile's most recent map when given no path", function()
      local before = mapFiles()
      finally(function() removeNewMapFiles(before) end)

      buildMap()
      -- the other map files in this folder also hold a buildMap() map, so mark
      -- this one: loadMap() picks the newest file and has to pick this one
      setRoomName(roomC, "Only In The Newest Save")
      assert.is_true(saveMap())
      deleteMap()

      assert.is_true(loadMap())
      assertMapRestored()
      assert.are.equal("Only In The Newest Save", getRoomName(roomC))
    end)
  end)

  -- CI/wasm-headless-smoke.js checks the 32-bit browser build against the same
  -- files; fixtures/maps/README.md says what they hold and how to remake them
  describe("Tests the cross-platform map fixtures", function()
    local fixtureDirectory = specDirectory .. "/fixtures/maps"
    local fixturePath = fixtureDirectory .. "/cross-platform-map.dat"
    local goldenPath = fixtureDirectory .. "/cross-platform-map.json"
    local jsonPath = getMudletHomeDir() .. "/mapper_spec_cross_platform.json"

    -- cross-platform-map-v<N>.dat is at a format newer than the default that this Mudlet can save
    local newerVersions = {}
    for entry in lfs.dir(fixtureDirectory) do
      local version = entry:match("^cross%-platform%-map%-v(%d+)%.dat$")
      if version then
        newerVersions[#newerVersions + 1] = tonumber(version)
      end
    end
    table.sort(newerVersions)

    local normalised = dofile(fixtureDirectory .. "/normalise-map-json.lua")

    local remake = "; if intended, remake the files as src/mudlet-lua/tests/fixtures/maps/README.md says"
    local function itInEnglish(name, test)
      it(name, function()
        if mudlet.translations.interfacelanguage ~= "en_US" then
          pending("the JSON holds the en_US names of the default and unnamed areas")
          return
        end
        test()
      end)
    end

    local function assertExportIsGolden(what, golden)
      finally(function() os.remove(jsonPath) end)
      assert.is_true(saveJsonMap(jsonPath))
      local exported = normalised(readFile(jsonPath))
      local nextGoldenLine = (readFile(golden) .. "\n"):gmatch("([^\n]*)\n")
      local lineNumber = 0
      for line in (exported .. "\n"):gmatch("([^\n]*)\n") do
        lineNumber = lineNumber + 1
        local goldenLine = nextGoldenLine()
        if line ~= goldenLine then
          error(string.format("the JSON export of %s differs from %s at line %d: %q where it has %q%s",
                              what, golden, lineNumber, line, tostring(goldenLine), remake))
        end
      end
      if nextGoldenLine() ~= nil then
        error(string.format("the JSON export of %s ends at line %d, before %s does%s",
                            what, lineNumber, golden, remake))
      end
    end

    local function formatVersion(path)
      -- QDataStream writes the leading int32 big-endian
      local b1, b2, b3, b4 = readFile(path):byte(1, 4)
      return ((b1 * 256 + b2) * 256 + b3) * 256 + b4
    end

    itInEnglish("loads to the JSON export it was committed with", function()
      assert.is_true(loadMap(fixturePath))
      assertExportIsGolden(fixturePath, goldenPath)
    end)

    itInEnglish("is at the format version this Mudlet saves by default, and loads back from that save", function()
      assert.is_true(loadMap(fixturePath))
      assert.is_true(saveMap(savePath))
      assert.are.equal(formatVersion(savePath), formatVersion(fixturePath), "the default map format version changed" .. remake)

      deleteMap()
      assert.is_true(loadMap(savePath))
      assertExportIsGolden("this Mudlet's save of " .. fixturePath, goldenPath)
    end)

    -- The routes the smoke test asks the browser build for, of each map it loads
    local function assertFixtureRoutes(path)
      assert.is_true(loadMap(path))
      local function route(from, to)
        local ok, weight = getPath(from, to)
        return ok and table.concat(speedWalkDir, ",") .. " weighing " .. weight or "no route"
      end
      assert.are.equal("up,s,w weighing 3", route(4, 1))
      -- 3's down exit is locked
      assert.are.equal("no route", route(1, 4))
      -- room 5 is locked
      assert.are.equal("no route", route(4, 5))
      assert.is_true(lockExit(3, "d", false))
      assert.is_true(lockRoom(5, false))
      -- across the weighted exit, the weighted room and the special exit
      assert.are.equal("e,n,down,climb down the well weighing 12", route(1, 5))
      -- locked past the start room, where findPath() leaves the lock to the graph
      assert.is_true(lockSpecialExit(4, 5, "climb down the well", true))
      assert.are.equal("no route", route(1, 5))
      assert.is_true(lockSpecialExit(4, 5, "climb down the well", false))
      -- 5's special exit is locked
      assert.are.equal("no route", route(5, 4))
      -- of two routes to 3, the cheaper, not the one with fewer steps
      assert.is_true(setExit(1, 3, "ne"))
      assert.is_true(setExitWeight(1, "ne", 5))
      assert.are.equal("e,n weighing 4", route(1, 3))
      assert.is_true(setExitWeight(1, "ne", 3))
      assert.are.equal("ne weighing 3", route(1, 3))
    end

    it("gives the routes the smoke test asks the browser build for", function()
      assertFixtureRoutes(fixturePath)
    end)

    for _, version in ipairs(newerVersions) do
      local newerName = string.format("%s/cross-platform-map-v%d", fixtureDirectory, version)
      local newerPath, newerGoldenPath = newerName .. ".dat", newerName .. ".json"
      itInEnglish(string.format("loads cross-platform-map-v%d.dat to its JSON export, and back from a save at format %d",
                                version, version), function()
        assert.are.equal(version, formatVersion(newerPath), newerPath .. " is not at the format its name gives")
        assert.is_true(loadMap(newerPath))
        assertExportIsGolden(newerPath, newerGoldenPath)
        assert.is_true(saveMap(savePath, version))

        deleteMap()
        assert.is_true(loadMap(savePath))
        assertExportIsGolden("this Mudlet's save of " .. newerPath, newerGoldenPath)
      end)

      it(string.format("gives cross-platform-map-v%d.dat the routes the smoke test asks the browser build for",
                       version), function()
        assertFixtureRoutes(newerPath)
      end)
    end

    it("covers the newest format version this Mudlet can save", function()
      local newer = math.max(formatVersion(fixturePath), unpack(newerVersions)) + 1
      assert.is_true(loadMap(fixturePath))
      finally(function()
        -- loading puts back the save version a save at another one keeps, and saving clears the unsaved flag a
        -- refused save leaves, which puts a warning on the mapper for every spec that runs after this one
        loadMap(fixturePath)
        saveMap(savePath)
        os.remove(savePath)
      end)
      assert.is_false(saveMap(savePath, newer), string.format("this Mudlet can save map format %d, newer than the "
        .. "fixtures: add a fixture at that version as src/mudlet-lua/tests/fixtures/maps/README.md says", newer))
    end)
  end)

  -- QDataStream hands a list's length prefix straight to QList::reserve(), so
  -- one flipped byte in a binary map asked for gigabytes (#10689). The memory
  -- is never touched, so it never becomes resident: VmPeak is where it shows.
  describe("Tests loadMap on a binary map with a corrupt list length", function()
    local corruptPath = getMudletHomeDir() .. "/mapper_spec_corrupt_length.dat"
    -- /proc/self/status counts in KiB
    local gibibyteKiB = 1024 * 1024
    local allowedRise = gibibyteKiB / 4

    local function memoryKiB()
      local status = io.open("/proc/self/status", "r")
      if not status then
        return nil
      end
      local text = status:read("*a")
      status:close()
      return tonumber(text:match("VmPeak:%s*(%d+)")), tonumber(text:match("VmSize:%s*(%d+)"))
    end

    -- big endian, as QDataStream writes it
    local function int32(n)
      return string.char(math.floor(n / 16777216) % 256, math.floor(n / 65536) % 256, math.floor(n / 256) % 256, n % 256)
    end

    -- Saves the map and writes a copy with the top byte of the length the
    -- marker starts with set to `highByte`; the marker has to occur exactly once
    local function writeCorruptCopy(marker, highByte, version)
      if version then
        assert.is_true(saveMap(savePath, version))
      else
        assert.is_true(saveMap(savePath))
      end
      local data = readFile(savePath)
      local at = data:find(marker, 1, true)
      assert.is_truthy(at, "the marker is not in the saved map")
      assert.is_nil(data:find(marker, at + 1, true), "the marker is in the saved map more than once")
      writeFile(corruptPath, data:sub(1, at - 1) .. string.char(highByte) .. data:sub(at + 1))
    end

    -- Loads the corrupt copy, asserting that VmPeak did not rise by anything
    -- like the `requestKiB` its length asks for
    local function assertCorruptLengthIsNotReserved(marker, highByte, requestKiB, version)
      if not memoryKiB() then
        pending("needs VmPeak from /proc/self/status")
        return
      end
      writeCorruptCopy(marker, highByte, version)
      -- the intact file first: whatever a first load maps in for good is then
      -- already counted, and it has to load for the corrupt one to mean anything
      assert.is_true(loadMap(savePath), "the uncorrupted map did not load")

      local peakBefore, sizeBefore = memoryKiB()
      -- VmPeak only rises once VmSize passes the old peak, so a request that
      -- would not get there cannot be seen
      if peakBefore - sizeBefore + allowedRise >= requestKiB then
        pending("VmPeak is already too far above VmSize to show the request")
        return
      end
      loadMap(corruptPath)
      local rise = memoryKiB() - peakBefore
      assert.is_true(rise < allowedRise, "loading asked for " .. rise .. " KiB more")
    end

    local function assertCorruptCopyLoadsQuickly()
      local started = os.clock()
      loadMap(corruptPath)
      local took = os.clock() - started
      assert.is_true(took < 5, "loading took " .. took .. " seconds of CPU")
    end

    local function oneRoomMap(z)
      deleteMap()
      local area = addAreaName("MapperSpecCorruptLengthArea")
      local room = createRoomID()
      addRoom(room)
      setRoomArea(room, area)
      setRoomCoordinates(room, 3, 5, z)
      return room, area
    end

    local function roomWithExitNorth()
      local room, area = oneRoomMap(0)
      local exitRoom = createRoomID()
      addRoom(exitRoom)
      setRoomArea(exitRoom, area)
      setRoomCoordinates(exitRoom, 3, 6, 0)
      setExit(room, exitRoom, "n")
      return room
    end

    after_each(function()
      os.remove(corruptPath)
    end)

    it("does not reserve memory for an area's z level list on a length alone", function()
      oneRoomMap(7777)
      -- the level list, then the area exits, of which there are none: the
      -- per-level extents that come later carry the level too, but no zero
      local marker = int32(1) .. int32(7777) .. int32(0)
      -- 0x1b000001 levels of four bytes each
      assertCorruptLengthIsNotReserved(marker, 0x1b, 1.6 * gibibyteKiB)
    end)

    -- the length, then the codes for out, in and down
    local threeDirections = int32(3) .. int32(12) .. int32(11) .. int32(10)

    it("does not reserve memory for a room's exit lock list on a length alone", function()
      local room = oneRoomMap(0)
      lockExit(room, "out", true)
      lockExit(room, "in", true)
      lockExit(room, "down", true)
      assertCorruptLengthIsNotReserved(threeDirections, 0x1b, 1.6 * gibibyteKiB)
    end)

    it("does not reserve memory for a room's exit stub list on a length alone", function()
      local room = oneRoomMap(0)
      setExitStub(room, "out", true)
      setExitStub(room, "in", true)
      setExitStub(room, "down", true)
      assertCorruptLengthIsNotReserved(threeDirections, 0x1b, 1.6 * gibibyteKiB)
    end)

    -- before format 18 an area's rooms were a list, which reserves, not a set
    it("does not reserve memory for an older format's area room list on a length alone", function()
      local room = oneRoomMap(7777)
      assertCorruptLengthIsNotReserved(int32(1) .. int32(room) .. int32(1) .. int32(7777), 0x1b, 1.6 * gibibyteKiB, 17)
    end)

    -- the points of a custom line are a list inside a map, which QDataStream
    -- reads without giving the caller a look at the inner length
    it("does not reserve memory for a custom line's points on a length alone", function()
      local room = roomWithExitNorth()
      assert.is_true(addCustomLine(room, {{4321.25, 7, 0}}, "n", "solid line", {255, 0, 0}, false))
      -- one point, whose x is the double 4321.25; 0x07000001 points of sixteen bytes each
      assertCorruptLengthIsNotReserved(int32(1) .. "\64\176\225\64\0\0\0\0", 0x07, 1.6 * gibibyteKiB)
    end)

    it("does not reserve memory for a custom line's points in an older format", function()
      local room = roomWithExitNorth()
      assert.is_true(addCustomLine(room, {{4321.25, 7, 0}}, "n", "solid line", {255, 0, 0}, false))
      assertCorruptLengthIsNotReserved(int32(1) .. "\64\176\225\64\0\0\0\0", 0x07, 1.6 * gibibyteKiB, 19)
    end)

    it("does not reserve memory for a custom line's colour in an older format on a length alone", function()
      local room = roomWithExitNorth()
      assert.is_true(addCustomLine(room, {{0, 7, 0}}, "n", "solid line", {201, 202, 203}, false))
      -- before format 20 a line's colour was a list of its three components
      assertCorruptLengthIsNotReserved(int32(3) .. int32(201) .. int32(202) .. int32(203), 0x1b, 1.6 * gibibyteKiB, 19)
    end)

    -- Without a status check the area count alone drives the loop, which
    -- keeps making areas after the file has run out: 16 million of them took
    -- longer than ten minutes
    it("stops reading areas once the file has run out", function()
      oneRoomMap(0)
      -- the count of two areas, the default area's id and its empty room list
      writeCorruptCopy(int32(2) .. "\255\255\255\255" .. int32(0), 0x01)
      assertCorruptCopyLoadsQuickly()
    end)
  end)

  describe("Tests loadMap importing an XML map", function()
    -- the fixture's own IDs, so that a load which quietly did nothing cannot
    -- be mistaken for a successful import
    local importedRoomA, importedRoomB = 4001, 4002

    before_each(function()
      deleteMap()
      assert.is_true(loadMap(fixtureMap))
    end)

    it("creates the rooms the file describes", function()
      assert.is_true(roomExists(importedRoomA))
      assert.is_true(roomExists(importedRoomB))
      assert.are.equal("Import Room One", getRoomName(importedRoomA))
      assert.are.equal("Import Room Two", getRoomName(importedRoomB))
    end)

    it("puts the rooms in the area the file names", function()
      assert.are.equal(4001, getAreaTable()["Mapper Spec Import Area"])
      assert.are.equal(4001, getRoomArea(importedRoomA))
      assert.are.equal(4001, getRoomArea(importedRoomB))
    end)

    it("reads the coordinates and the environment of each room", function()
      assert.are.same({0, 0, 0}, {getRoomCoordinates(importedRoomA)})
      assert.are.same({1, 2, 3}, {getRoomCoordinates(importedRoomB)})
      assert.are.equal(169, getRoomEnv(importedRoomA))
      assert.are.equal(170, getRoomEnv(importedRoomB))
    end)

    it("reads normal exits, doors and IRE-style special exits", function()
      assert.are.equal(importedRoomB, getRoomExits(importedRoomA)["east"])
      assert.are.equal(importedRoomA, getRoomExits(importedRoomB)["west"])
      assert.are.equal(2, getDoors(importedRoomB)["w"])
      -- an exit with no direction but a command is how IRE maps spell a
      -- special exit, and it has to arrive as one
      assert.are.equal(importedRoomB, getSpecialExitsSwap(importedRoomA)["enter gate"])
    end)

    it("turns a hidden exit into a locked door", function()
      -- IRE maps mark an exit the player cannot see with hidden="1" rather than
      -- with a door type, and it arrives as door type 3, a locked door
      assert.are.equal(importedRoomA, getRoomExits(importedRoomB)["north"])
      assert.are.equal(3, getDoors(importedRoomB)["n"])
    end)

    it("turns a room feature into room user data", function()
      assert.are.equal("true", getRoomUserData(importedRoomA, "feature-shop"))
    end)

    -- TMap::mEnvColors has no Lua getter, but a JSON export writes it out
    it("maps each environment the file declares, and nothing else", function()
      local jsonPath = getMudletHomeDir() .. "/mapper_spec_xml_environments.json"
      finally(function() os.remove(jsonPath) end)
      assert.is_true(saveJsonMap(jsonPath))
      local document = yajl.to_value(readFile(jsonPath))
      assert.are.same({["169"] = 8}, document.envToColorMapping)
    end)

    it("keeps the entrances of a room whose ID a later room in the file reuses", function()
      local duplicatePath = getMudletHomeDir() .. "/mapper_spec_duplicate.xml"
      finally(function() os.remove(duplicatePath) end)
      local file = assert(io.open(duplicatePath, "w"))
      file:write([[<?xml version="1.0" encoding="UTF-8"?>
<map>
  <areas><area id="4001" name="Mapper Spec Duplicate Area"/></areas>
  <rooms>
    <room id="4001" area="4001"><coord x="0" y="0" z="0"/><exit direction="north" target="4002"/></room>
    <room id="4002" area="4001"><coord x="0" y="1" z="0"/></room>
    <room id="4003" area="4001"><coord x="1" y="0" z="0"/></room>
    <room id="4001" area="4001"><coord x="0" y="0" z="0"/><exit special="1" command="jump" target="4003"/></room>
  </rooms>
</map>
]])
      file:close()

      -- the second 4001 is refused, but reading its special exit must not
      -- have dropped the entrance the first one recorded
      assert.is_true(loadMap(duplicatePath))
      assert.are.equal(4002, getRoomExits(4001)["north"])
      assert.are.same({4001}, getAllRoomEntrances(4002))
    end)

    it("reads the rooms and areas that come after the environments", function()
      local reorderedPath = getMudletHomeDir() .. "/mapper_spec_environments_first.xml"
      finally(function() os.remove(reorderedPath) end)
      writeFile(reorderedPath, [[<?xml version="1.0" encoding="UTF-8"?>
<map>
  <environments>
    <environment id="169" color="8"/>
  </environments>
  <areas><area id="4001" name="Mapper Spec Environments First Area"/></areas>
  <rooms>
    <room id="4001" area="4001" title="After The Environments" environment="169"><coord x="0" y="0" z="0"/></room>
  </rooms>
</map>
]])

      assert.is_true(loadMap(reorderedPath))
      assert.are.equal("After The Environments", getRoomName(importedRoomA))
      assert.are.equal(4001, getAreaTable()["Mapper Spec Environments First Area"])
    end)

    it("keeps the names of areas that share a name, told apart by a suffix", function()
      local sharedPath = getMudletHomeDir() .. "/mapper_spec_shared_area_names.xml"
      finally(function() os.remove(sharedPath) end)
      local file = assert(io.open(sharedPath, "w"))
      file:write([[<?xml version="1.0" encoding="UTF-8"?>
<map>
  <areas>
    <area id="4101" name="Mapper Spec Song City"/>
    <area id="4102" name="Mapper Spec Song City"/>
    <area id="4103" name="Mapper Spec Song City"/>
  </areas>
  <rooms>
    <room id="4101" area="4101"><coord x="0" y="0" z="0"/></room>
    <room id="4102" area="4102"><coord x="0" y="0" z="0"/></room>
    <room id="4103" area="4103"><coord x="0" y="0" z="0"/></room>
  </rooms>
</map>
]])
      file:close()

      assert.is_true(loadMap(sharedPath))
      local names = getAreaTableSwap()
      assert.are.equal("Mapper Spec Song City", names[4101])
      assert.are.equal("Mapper Spec Song City_001", names[4102])
      assert.are.equal("Mapper Spec Song City_002", names[4103])
    end)

    it("throws away the map that was there before the import", function()
      local stray = createRoomID()
      addRoom(stray)
      assert.is_true(loadMap(fixtureMap))
      assert.is_false(roomExists(stray))
    end)
  end)

  -- A real IRE map at full size - 22,854 rooms over 379 areas. Routing is the
  -- one part of the mapper whose behaviour a small map cannot describe: the
  -- distance heuristic is scaled by whichever exit spans the most map per unit
  -- of weight, a one-way exit only matters when there is a second way round,
  -- and an exit weight only reroutes when there is something to reroute onto. See
  -- fixtures/maps/README.md for the map's provenance and shape.
  describe("Tests pathfinding over a full-sized IRE map", function()
    local archivePath = specDirectory .. "/fixtures/maps/achaea-map.zip"
    local extractedPath = getMudletHomeDir() .. "/achaea-map.xml"
    local mapRooms, mapAreas = 22854, 379

    -- Every id below is load-bearing for the reason its name gives, so none of
    -- them can be swapped for another room that merely also exists.
    local ashtanWorkshop, cyreneBellTower = 107, 1192   -- 96 steps, 7 areas apart
    local riparium, blackrock = 6595, 18690             -- the map's long diagonal
    local mhaldorRoom, eleusisRoom = 4417, 2377         -- no route: different components
    local cliffTop, cliffFoot = 1201, 9326              -- "down" is one-way
    local hillside, nimick = 1432, 20646                -- joined by a hidden exit
    local nimickDetour = 43                             -- steps round it when it is shut
    local overshotFrom, overshotTo = 747, 42            -- an overestimate routes these a step long

    -- speedWalkDir spells a direction short and getRoomExits spells it long,
    -- so walking one against the other needs the two put side by side
    local exitDirectionFor = {n = "north", ne = "northeast", e = "east", se = "southeast",
                              s = "south", sw = "southwest", w = "west", nw = "northwest",
                              up = "up", down = "down", ["in"] = "in", out = "out"}

    -- A route of the right length is still wrong if its steps do not join up,
    -- which comparing lengths alone would not notice.
    local function routeIsWalkable(from)
      local current = from
      for step, direction in ipairs(speedWalkDir) do
        local expected = tonumber(speedWalkPath[step])
        local exits = getRoomExits(current)
        if exits[exitDirectionFor[direction] or direction] ~= expected then
          return false, ("step %d: %s does not lead from room %d to room %s"):format(step, direction, current, tostring(expected))
        end
        current = expected
      end
      return true
    end

    -- Two different libraries answer to the global `zip`: Mudlet asks for
    -- lua-zip (brimworks) first and falls back to luazip (Kepler), and only
    -- the latter's entry:read() takes io.read's "*a". brimworks wants a byte
    -- count and raises "number expected, got string" for anything else, so
    -- read in fixed chunks, which both understand, until one comes back empty.
    local function readEntry(entry)
      local chunks = {}
      while true do
        local chunk = entry:read(1024 * 1024)
        if not chunk or chunk == "" then
          break
        end
        chunks[#chunks + 1] = chunk
      end
      return table.concat(chunks)
    end

    local function areasVisited()
      local seen, count = {}, 0
      for _, id in ipairs(speedWalkPath) do
        local area = getRoomArea(tonumber(id))
        if not seen[area] then
          seen[area] = true
          count = count + 1
        end
      end
      return count
    end

    setup(function()
      -- zip is only defined when Mudlet preloaded the module, and lua-zip is a
      -- required rock on every platform, so a nil here is a broken environment
      -- rather than a reason to skip the block
      assert.is_table(zip, "the lua-zip module is missing, so the map fixture cannot be unpacked")
      local archive, openError = zip.open(archivePath)
      assert(archive, ("could not open %s: %s"):format(archivePath, tostring(openError)))
      local entry = assert(archive:open("achaea-map.xml"), "achaea-map.zip does not hold achaea-map.xml")
      local document = readEntry(entry)
      entry:close()
      archive:close()
      local out = assert(io.open(extractedPath, "wb"))
      out:write(document)
      out:close()

      deleteMap()
      assert.is_true(loadMap(extractedPath))
      -- an import that quietly did nothing would leave every route below
      -- failing for a reason that has nothing to do with routing
      local rooms = 0
      for _ in pairs(getRooms()) do rooms = rooms + 1 end
      assert.are.equal(mapRooms, rooms)
      local areas = 0
      for _ in pairs(getAreaTable()) do areas = areas + 1 end
      -- every area the file lists, those sharing a name included, and the Default Area
      assert.are.equal(mapAreas + 1, areas)
    end)

    teardown(function()
      os.remove(extractedPath)
    end)

    after_each(function()
      -- leave the graph as the setup built it even if an assertion above
      -- stopped a spec before its own clean-up
      setExitWeight(hillside, "east", 0)
      setRoomWeight(nimick, 1)
      lockExit(hillside, "east", false)
    end)

    it("walks a ninety-six step route across seven areas", function()
      local ok, weight = getPath(ashtanWorkshop, cyreneBellTower)
      assert.is_true(ok)
      assert.are.equal(96, weight)
      assert.are.equal(96, #speedWalkDir)
      assert.are.equal(96, #speedWalkPath)
      assert.are.equal(tostring(cyreneBellTower), speedWalkPath[#speedWalkPath])
      assert.is_true(routeIsWalkable(ashtanWorkshop))
      -- how many areas, and which rooms, depend on Qt's per-process hash seed
      -- ordering the graph's vertices (issue #10181), so only the crossing
      -- itself is pinned
      assert.is_true(areasVisited() > 1)
      assert.are_not.equal(getRoomArea(ashtanWorkshop), getRoomArea(cyreneBellTower))
    end)

    it("walks the map's long diagonal", function()
      local ok, weight = getPath(riparium, blackrock)
      assert.is_true(ok)
      assert.are.equal(186, weight)
      assert.are.equal(186, #speedWalkDir)
      assert.is_true(routeIsWalkable(riparium))
    end)

    it("reports no route between two rooms the game only joins by ship", function()
      -- both are ordinary city rooms; MMP has no way to spell the sailing that
      -- connects them, so the imported graph really is in separate pieces
      local ok, weight, message = getPath(mhaldorRoom, eleusisRoom)
      assert.is_false(ok)
      assert.are.equal(-1, weight)
      assert.is_string(message)
    end)

    it("uses a one-way exit in its own direction only", function()
      assert.are.equal(cliffFoot, getRoomExits(cliffTop)["down"])
      assert.is_nil(getRoomExits(cliffFoot)["up"])

      assert.is_true(getPath(cliffTop, cliffFoot))
      assert.are.same({"down"}, speedWalkDir)

      -- the way back exists but has to go the long way round
      assert.is_true(getPath(cliffFoot, cliffTop))
      assert.are.equal(6, #speedWalkDir)
      assert.is_true(routeIsWalkable(cliffFoot))
    end)

    it("routes through a hidden exit, which imports as a locked door", function()
      -- a door is a description of the exit, not a block on it: only lockExit
      -- keeps a route out, which is worth pinning because door type 3 reads
      -- like it would do the same
      assert.are.equal(3, getDoors(hillside)["e"])
      assert.is_true(getPath(hillside, nimick))
      assert.are.same({"e"}, speedWalkDir)
    end)

    it("takes the long way round once that exit is locked", function()
      lockExit(hillside, "east", true)
      local ok, weight = getPath(hillside, nimick)
      assert.is_true(ok)
      assert.are.equal(nimickDetour, weight)
      assert.are.equal(nimickDetour, #speedWalkDir)
      assert.is_true(routeIsWalkable(hillside))
    end)

    it("takes an exit weight over the detour only once it costs more than one", function()
      -- MMP carries no weights, so both routes cost their step count until a
      -- weight is set here, which is the only way to reach the comparison
      setExitWeight(hillside, "east", nimickDetour - 23)
      local ok, weight = getPath(hillside, nimick)
      assert.is_true(ok)
      assert.are.equal(nimickDetour - 23, weight)
      assert.are.same({"e"}, speedWalkDir)

      setExitWeight(hillside, "east", nimickDetour + 57)
      ok, weight = getPath(hillside, nimick)
      assert.is_true(ok)
      assert.are.equal(nimickDetour, weight)
      assert.are.equal(nimickDetour, #speedWalkDir)
      assert.is_true(routeIsWalkable(hillside))
    end)

    it("charges a room weight for arriving in the room", function()
      setRoomWeight(nimick, 100)
      local ok, weight = getPath(hillside, nimick)
      assert.is_true(ok)
      -- one step still, but it costs what the room asks rather than 1
      assert.are.same({"e"}, speedWalkDir)
      assert.are.equal(100, weight)
    end)

    -- A heuristic that overestimates comes back a step longer on both. The
    -- lengths are a breadth-first search's over the same imported graph.
    it("walks the shortest route where a coordinate heuristic overestimates", function()
      for _, case in ipairs({{from = overshotFrom, to = overshotTo, steps = 92}, {from = ashtanWorkshop, to = overshotTo, steps = 84}}) do
        local ok, weight = getPath(case.from, case.to)
        assert.is_true(ok)
        assert.are.equal(case.steps, weight, ("%d to %d"):format(case.from, case.to))
        assert.are.equal(case.steps, #speedWalkDir)
        assert.is_true(routeIsWalkable(case.from))
      end
    end)
  end)
end)

-- The JSON map format has a writer and a reader of its own, entirely separate
-- from the binary one, and an import always ends by auditing what it read. Like
-- the saveMap block above, this one replaces the whole map, so it saves what it
-- found and hands it back.
describe("Tests saveJsonMap and loadJsonMap", function()
  local mapDirectory = getMudletHomeDir() .. "/map"
  local backupPath = mapDirectory .. "/mapper_spec_json_backup.dat"
  local jsonPath = getMudletHomeDir() .. "/mapper_spec_roundtrip.json"
  local suffixlessPath = getMudletHomeDir() .. "/mapper_spec_suffixless"
  local notJsonPath = getMudletHomeDir() .. "/mapper_spec_notjson.json"
  -- nothing writes this one: it is the path the reader is asked for to be told
  -- it is not there, so a leftover of any kind would answer a different question
  local absentPath = getMudletHomeDir() .. "/mapper_spec_absent.json"

  local missingRoomId = 990000001
  local roomA, roomB

  local function removeScratchFiles()
    os.remove(jsonPath)
    os.remove(suffixlessPath)
    os.remove(suffixlessPath .. ".json")
    os.remove(notJsonPath)
    os.remove(absentPath)
  end

  setup(function()
    -- the saveJsonMap and loadJsonMap bindings both reach through the mapper
    -- widget, so they fail outright unless one has been built
    openMapWidget("r")
    os.remove(backupPath)
    removeScratchFiles()
    assert.is_true(saveMap(backupPath), "the map to be replaced could not be saved first")
  end)

  teardown(function()
    assert.is_true(loadMap(backupPath), "the map this block replaced could not be put back")
    -- an import shows the mapper wherever it last was, and everything after
    -- this file is entitled to an open, right-docked widget
    openMapWidget("r")
    os.remove(backupPath)
    removeScratchFiles()
  end)

  describe("Tests the saveJsonMap and loadJsonMap round-trip", function()
    -- two rooms carrying a value for every kind of room and exit data the JSON
    -- format stores separately, so a round-trip that dropped one shows up
    local function buildMap()
      deleteMap()
      local area = addAreaName("MapperSpecJsonArea")
      roomA = createRoomID(); addRoom(roomA); setRoomArea(roomA, area)
      roomB = createRoomID(); addRoom(roomB); setRoomArea(roomB, area)
      setRoomCoordinates(roomA, 0, 0, 0)
      setRoomCoordinates(roomB, 3, -4, 5)
      setRoomName(roomA, "Json Room A")
      setRoomEnv(roomA, 42)
      setRoomWeight(roomA, 7)
      setRoomHidden(roomA, true)
      lockRoom(roomA, true)
      setRoomChar(roomA, "J")
      setRoomCharColor(roomA, 11, 22, 33)
      setRoomBorderColor(roomA, 44, 55, 66)
      setRoomBorderThickness(roomA, 3)
      setRoomIDbyHash(roomA, "mapperSpecJsonHash")
      setRoomUserData(roomA, "json key", "json value")
      setExit(roomA, roomB, "east")
      setExitWeight(roomA, "east", 4)
      lockExit(roomA, "east", true)
      setDoor(roomA, "e", 3)
      addCustomLine(roomA, {{2, 3, 0}, {4, 5, 0}}, "e", "dash dot line", {10, 20, 30}, true)
      addSpecialExit(roomA, roomB, "squeeze through")
      setExitWeight(roomA, "squeeze through", 6)
      lockSpecialExit(roomA, roomB, "squeeze through", true)
      setDoor(roomA, "squeeze through", 1)
      setExitStub(roomA, "north", true)
      lockExit(roomA, "north", true)
    end

    local function roundTrip()
      assert.is_true(saveJsonMap(jsonPath))
      -- wipe the lot, so that an import which did nothing at all cannot pass
      deleteMap()
      assert.is_false(roomExists(roomA))
      assert.is_true(loadJsonMap(jsonPath))
    end

    it("replaces the map user data with the file's, as it does the rest of the map", function()
      buildMap()
      clearMapUserData()
      setMapUserData("mapper.spec.in.the.file", "from the file")
      assert.is_true(saveJsonMap(jsonPath))
      setMapUserData("mapper.spec.only.in.the.loaded.map", "from the loaded map")

      assert.is_true(loadJsonMap(jsonPath))

      assert.are.equal("from the file", getMapUserData("mapper.spec.in.the.file"))
      assert.is_nil(getMapUserData("mapper.spec.only.in.the.loaded.map"))
    end)

    it("puts every kind of room data back exactly as it was saved", function()
      buildMap()
      roundTrip()

      assert.is_true(roomExists(roomA))
      assert.is_true(roomExists(roomB))
      assert.are.equal("Json Room A", getRoomName(roomA))
      assert.are.same({3, -4, 5}, {getRoomCoordinates(roomB)})
      assert.are.equal("MapperSpecJsonArea", getRoomAreaName(getRoomArea(roomA)))
      assert.are.equal(42, getRoomEnv(roomA))
      assert.are.equal(7, getRoomWeight(roomA))
      assert.is_true(getRoomHidden(roomA))
      assert.is_true(roomLocked(roomA))
      assert.are.equal("J", getRoomChar(roomA))
      assert.are.same({11, 22, 33}, {getRoomCharColor(roomA)})
      assert.are.same({44, 55, 66, 255}, {getRoomBorderColor(roomA)})
      assert.are.equal(3, getRoomBorderThickness(roomA))
      assert.are.equal(roomA, getRoomIDbyHash("mapperSpecJsonHash"))
      assert.are.equal("json value", getRoomUserData(roomA, "json key"))
    end)

    it("puts every kind of exit data back exactly as it was saved", function()
      buildMap()
      roundTrip()

      assert.are.equal(roomB, getRoomExits(roomA)["east"])
      assert.are.equal(4, getExitWeights(roomA)["e"])
      assert.is_true(hasExitLock(roomA, "east"))
      assert.are.equal(3, getDoors(roomA)["e"])

      local line = getCustomLines1(roomA)["e"]
      assert.is_table(line)
      assert.are.equal("dash dot line", line.attributes.style)
      assert.is_true(line.attributes.arrow)
      assert.are.same({10, 20, 30}, line.attributes.color)
      assert.are.equal(2, #line.points)
      assert.are.equal(2, line.points[1][1])
      assert.are.equal(3, line.points[1][2])

      assert.are.equal(roomB, getSpecialExitsSwap(roomA)["squeeze through"])
      assert.are.equal(6, getExitWeights(roomA)["squeeze through"])
      assert.is_true(hasSpecialExitLock(roomA, roomB, "squeeze through"))
      assert.are.equal(1, getDoors(roomA)["squeeze through"])

      assert.are.same({1}, getExitStubs1(roomA))
      assert.is_true(hasExitLock(roomA, "north"))
    end)

    it("puts an exit back in each of the twelve directions", function()
      local directions = {"north", "northeast", "northwest", "east", "west", "south",
                          "southeast", "southwest", "up", "down", "in", "out"}
      deleteMap()
      local area = addAreaName("MapperSpecJsonDirectionArea")
      roomA = createRoomID(); addRoom(roomA); setRoomArea(roomA, area)
      -- a destination of its own per direction: pointing all twelve at one room
      -- would pin the set of directions but not the mapping, so a reader that
      -- swapped north for south would still pass
      local destinations = {}
      for _, direction in ipairs(directions) do
        local destination = createRoomID(); addRoom(destination); setRoomArea(destination, area)
        destinations[direction] = destination
        assert.is_true(setExit(roomA, destination, direction))
      end

      roundTrip()

      local exits = getRoomExits(roomA)
      for _, direction in ipairs(directions) do
        assert.are.equal(destinations[direction], exits[direction], direction)
      end
    end)

    it("puts every custom exit line style back", function()
      local styles = {"solid line", "dot line", "dash line", "dash dot line", "dash dot dot line"}
      -- one direction per style, so all five travel in the same file
      local directions = {"north", "east", "south", "west", "up"}
      local shortDirections = {"n", "e", "s", "w", "up"}

      deleteMap()
      local area = addAreaName("MapperSpecJsonStyleArea")
      roomA = createRoomID(); addRoom(roomA); setRoomArea(roomA, area)
      roomB = createRoomID(); addRoom(roomB); setRoomArea(roomB, area)
      for index, style in ipairs(styles) do
        assert.is_true(setExit(roomA, roomB, directions[index]))
        assert.is_true(addCustomLine(roomA, {{index, index, 0}}, shortDirections[index], style, {1, 2, 3}, index % 2 == 0))
      end

      roundTrip()

      local lines = getCustomLines1(roomA)
      for index, style in ipairs(styles) do
        local line = lines[shortDirections[index]]
        assert.is_table(line, style)
        assert.are.equal(style, line.attributes.style)
        assert.are.equal(index % 2 == 0, line.attributes.arrow, style)
      end
    end)

    it("puts a special exit's custom line, weight and lock back", function()
      deleteMap()
      local area = addAreaName("MapperSpecJsonSpecialLineArea")
      roomA = createRoomID(); addRoom(roomA); setRoomArea(roomA, area)
      roomB = createRoomID(); addRoom(roomB); setRoomArea(roomB, area)
      assert.is_true(addSpecialExit(roomA, roomB, "wriggle"))
      assert.is_true(addCustomLine(roomA, {{3, 4, 0}, {5, 6, 0}}, "wriggle", "dash line", {7, 8, 9}, true))
      assert.is_true(setExitWeight(roomA, "wriggle", 12))
      assert.is_true(lockSpecialExit(roomA, 0, "wriggle", true))

      roundTrip()

      local line = getCustomLines1(roomA)["wriggle"]
      assert.is_table(line)
      assert.are.equal("dash line", line.attributes.style)
      assert.is_true(line.attributes.arrow)
      assert.are.same({7, 8, 9}, line.attributes.color)
      assert.are.same({{3, 4, 0}, {5, 6, 0}}, line.points)
      assert.are.equal(12, getExitWeights(roomA)["wriggle"])
      assert.is_true(hasSpecialExitLock(roomA, 0, "wriggle"))
    end)

    it("puts every door state back on a normal and on a special exit", function()
      deleteMap()
      local area = addAreaName("MapperSpecJsonDoorArea")
      roomA = createRoomID(); addRoom(roomA); setRoomArea(roomA, area)
      roomB = createRoomID(); addRoom(roomB); setRoomArea(roomB, area)
      setExit(roomA, roomB, "north")
      setExit(roomA, roomB, "east")
      setExit(roomA, roomB, "south")
      setDoor(roomA, "n", 1)
      setDoor(roomA, "e", 2)
      setDoor(roomA, "s", 3)
      addSpecialExit(roomA, roomB, "wriggle")
      setDoor(roomA, "wriggle", 2)

      roundTrip()

      local doors = getDoors(roomA)
      assert.are.equal(1, doors["n"])
      assert.are.equal(2, doors["e"])
      assert.are.equal(3, doors["s"])
      assert.are.equal(2, doors["wriggle"])
    end)

    -- the eight compass directions are the ones whose long and short names differ
    it("puts a stub exit's door and lock back in each of the twelve directions", function()
      local directions = {{"north", "n"}, {"northeast", "ne"}, {"northwest", "nw"}, {"east", "e"},
                          {"west", "w"}, {"south", "s"}, {"southeast", "se"}, {"southwest", "sw"},
                          {"up", "up"}, {"down", "down"}, {"in", "in"}, {"out", "out"}}
      deleteMap()
      local area = addAreaName("MapperSpecJsonStubDoorArea")
      -- each direction has a door in one room and locks in the rooms set by its index's bits,
      -- so a door or lock that came back under another direction's name shows
      local rooms, expected, locked = {}, {}, {}
      for roomIndex = 1, 4 do
        local room = createRoomID(); addRoom(room); setRoomArea(room, area)
        rooms[roomIndex] = room
        expected[room], locked[room] = {}, {}
        for index, direction in ipairs(directions) do
          setExitStub(room, direction[1], true)
          if math.ceil(index / 3) == roomIndex then
            expected[room][direction[2]] = (index - 1) % 3 + 1
            assert.is_true(setDoor(room, direction[2], expected[room][direction[2]]), direction[1])
          end
          locked[room][direction[1]] = math.floor(index / 2 ^ (roomIndex - 1)) % 2 == 1
          if locked[room][direction[1]] then
            lockExit(room, direction[1], true)
          end
        end
      end
      roomA = rooms[1]

      roundTrip()

      for _, room in ipairs(rooms) do
        local doors = getDoors(room)
        for _, direction in ipairs(directions) do
          assert.are.equal(expected[room][direction[2]], doors[direction[2]], direction[1])
          assert.are.equal(locked[room][direction[1]], hasExitLock(room, direction[1]), direction[1])
        end
      end
    end)

    it("puts a custom environment colour back", function()
      deleteMap()
      local area = addAreaName("MapperSpecJsonEnvArea")
      roomA = createRoomID(); addRoom(roomA); setRoomArea(roomA, area)
      setRoomEnv(roomA, 501)
      -- an ID outside 257-272, which would sync to the profile's ANSI colours
      -- and survive the deleteMap inside roundTrip
      setCustomEnvColor(501, 10, 20, 30, 255)

      roundTrip()

      assert.are.same({10, 20, 30, 255}, getCustomEnvColorTable()[501])
    end)

    it("puts the player's room back", function()
      buildMap()
      assert.is_true(centerview(roomB))
      assert.is_true(saveJsonMap(jsonPath))
      deleteMap()
      -- so only the import can put the player back there
      assert.are_not.equal(roomB, getPlayerRoom())

      assert.is_true(loadJsonMap(jsonPath))

      assert.are.equal(roomB, getPlayerRoom())
    end)

    it("puts a symbol font scaling below one back, rather than rounding it away", function()
      deleteMap()
      local area = addAreaName("MapperSpecJsonScalingArea")
      roomA = createRoomID(); addRoom(roomA); setRoomArea(roomA, area)
      local savedScaling = getConfig("mapSymbolFontScaling")
      finally(function() setConfig("mapSymbolFontScaling", savedScaling) end)

      -- the scaling is not room or area data, so deleteMap leaves it alone and
      -- roundTrip cannot show it moving. Moving it somewhere else between the
      -- two halves is what makes the value that comes back the file's own.
      setConfig("mapSymbolFontScaling", 0.5)
      assert.is_true(saveJsonMap(jsonPath))
      setConfig("mapSymbolFontScaling", 2.0)
      assert.is_true(loadJsonMap(jsonPath))

      assert.are.equal(0.5, getConfig("mapSymbolFontScaling"))
    end)

    -- earlier Qt 6 builds saved the symbol font back at Black (900), and
    -- nothing offers a weight, so picking a family has to undo it
    it("puts the symbol font back to normal weight when a family is picked", function()
      deleteMap()
      local area = addAreaName("MapperSpecJsonSymbolWeightArea")
      roomA = createRoomID(); addRoom(roomA); setRoomArea(roomA, area)
      local original = getConfig("mapSymbolFont")
      finally(function() setConfig("mapSymbolFont", original) end)

      local weightPattern = '("mapSymbolFontDetails": "[^,"]*,[^,"]*,[^,"]*,[^,"]*,)(%d+)'
      local function savedMap()
        assert.is_true(saveJsonMap(jsonPath))
        local file = assert(io.open(jsonPath, "rb"))
        local text = file:read("*a")
        file:close()
        return text
      end
      local function savedWeight()
        local _, weight = savedMap():match(weightPattern)
        return weight
      end
      local damaged, count = savedMap():gsub(weightPattern, "%1900", 1)
      assert.are.equal(1, count, "no symbol font weight found in the saved map")
      local function loadDamaged()
        local file = assert(io.open(jsonPath, "wb"))
        file:write(damaged)
        file:close()
        assert.is_true(loadJsonMap(jsonPath))
        assert.are.equal("900", savedWeight())
      end

      local names = {}
      for name in pairs(getAvailableFonts()) do
        names[#names + 1] = name
      end
      table.sort(names)
      local otherFont
      for _, name in ipairs(names) do
        if name ~= original then
          otherFont = name
          break
        end
      end
      assert.is_string(otherFont)

      -- the family already in use, which is all a player has to pick
      loadDamaged()
      assert.is_true(setConfig("mapSymbolFont", original))
      assert.are.equal("400", savedWeight())

      loadDamaged()
      assert.is_true(setConfig("mapSymbolFont", otherFont))
      assert.are.equal("400", savedWeight())
    end)

    it("puts a text map label back with its position, size, colours and flags", function()
      deleteMap()
      local area = addAreaName("MapperSpecJsonLabelArea")
      roomA = createRoomID(); addRoom(roomA); setRoomArea(roomA, area)
      -- the long argument form, so that the zoom, font, showOnTop and scaling
      -- settings are all away from their defaults and a reader that ignored the
      -- file and rebuilt a default label could not pass
      local labelId = createMapLabel(area, "Json Label", 3, -4, 5, 250, 240, 230, 20, 30, 40,
                                     20.0, 24, false, false, "Bitstream Vera Sans", 200, 100)
      assert.is_true(labelId >= 0)
      local before = getMapLabel(area, labelId)
      assert.is_false(before.OnTop)
      assert.is_true(before.Scaling)

      roundTrip()

      local after = getMapLabel(area, labelId)
      assert.is_table(after)
      assert.are.equal("Json Label", after.Text)
      assert.are.same({3, -4, 5}, {after.X, after.Y, after.Z})
      assert.are.equal(before.Width, after.Width)
      assert.are.equal(before.Height, after.Height)
      assert.is_false(after.OnTop)
      assert.is_true(after.Scaling)
      assert.are.same(before.FgColor, after.FgColor)
      assert.are.same(before.BgColor, after.BgColor)
    end)

    it("puts an image map label's picture back", function()
      -- XPM so that the fixture image can be written from the spec as text; the
      -- exporter re-encodes whatever it finds as base64 PNG either way
      local imagePath = getMudletHomeDir() .. "/mapper_spec_label.xpm"
      local image = assert(io.open(imagePath, "w"))
      image:write('/* XPM */\nstatic char * spec_xpm[] = {\n"2 2 2 1",\n' ..
                  '"a c #ff0000",\n"b c #0000ff",\n"ab",\n"ba"};\n')
      image:close()
      finally(function() os.remove(imagePath) end)

      deleteMap()
      local area = addAreaName("MapperSpecJsonImageLabelArea")
      roomA = createRoomID(); addRoom(roomA); setRoomArea(roomA, area)
      -- a label made from a transparent image is a transparent rectangle of the
      -- same size, so it is the yardstick for "the picture actually came back":
      -- the encoded PNG drops its unused alpha channel on the way back in, so the
      -- two encodings of the same picture are not comparable byte for byte
      local blankPath = getMudletHomeDir() .. "/mapper_spec_blank_label.xpm"
      local blank = assert(io.open(blankPath, "w"))
      blank:write('/* XPM */\nstatic char * spec_xpm[] = {\n"2 2 1 1",\n"a c None",\n"aa",\n"aa"};\n')
      blank:close()
      finally(function() os.remove(blankPath) end)
      local blankId = assert(createMapImageLabel(area, blankPath, 0, 0, 3, 4, 5, 10.0, true))
      local labelId = assert(createMapImageLabel(area, imagePath, 1, 2, 3, 4, 5, 10.0, true))
      assert.is_true(labelId >= 0)
      local before = getMapLabel(area, labelId)
      assert.are_not.equal(getMapLabel(area, blankId).Pixmap, before.Pixmap)

      roundTrip()

      local after = getMapLabel(area, labelId)
      assert.is_table(after)
      assert.are_not.equal(getMapLabel(area, blankId).Pixmap, after.Pixmap)
      assert.are.same({1, 2, 3}, {after.X, after.Y, after.Z})
      assert.are.equal(4, after.Width)
      assert.are.equal(5, after.Height)
    end)

    it("leaves a temporary map label out of the exported file", function()
      deleteMap()
      local area = addAreaName("MapperSpecJsonTemporaryLabelArea")
      roomA = createRoomID(); addRoom(roomA); setRoomArea(roomA, area)
      local keptId = createMapLabel(area, "Kept", 0, 0, 0, 255, 255, 255, 0, 0, 0,
                                    30.0, 50, true, true, "", 255, 50, false)
      local temporaryId = createMapLabel(area, "Temporary", 1, 1, 0, 255, 255, 255, 0, 0, 0,
                                         30.0, 50, true, true, "", 255, 50, true)
      assert.is_not_nil(getMapLabels(area)[temporaryId])

      roundTrip()

      assert.are.equal("Kept", getMapLabels(area)[keptId])
      assert.is_nil(getMapLabels(area)[temporaryId])
    end)

    it("puts map user data back exactly as it was saved", function()
      deleteMap()
      local area = addAreaName("MapperSpecJsonMapDataArea")
      roomA = createRoomID(); addRoom(roomA); setRoomArea(roomA, area)
      clearMapUserData()
      assert.is_true(setMapUserData("mapper.spec.json", "kept"))

      assert.is_true(saveJsonMap(jsonPath))
      deleteMap()
      -- deleteMap leaves the map's user data alone, so it has to be wiped by
      -- hand or the import has nothing to prove
      clearMapUserData()
      assert.is_nil(getMapUserData("mapper.spec.json"))
      assert.is_true(loadJsonMap(jsonPath))

      assert.are.equal("kept", getMapUserData("mapper.spec.json"))
    end)

    it("puts area user data back exactly as it was saved", function()
      deleteMap()
      local area = addAreaName("MapperSpecJsonAreaDataArea")
      roomA = createRoomID(); addRoom(roomA); setRoomArea(roomA, area)
      assert.is_true(setAreaUserData(area, "climate", "temperate"))
      assert.is_true(setAreaUserData(area, "ruler", "nobody"))

      roundTrip()

      assert.are.same({climate = "temperate", ruler = "nobody"}, getAllAreaUserData(area))
    end)

    local function rewriteExport(edit)
      assert.is_true(saveJsonMap(jsonPath))
      local file = assert(io.open(jsonPath, "r"))
      local document = yajl.to_value(file:read("*a"))
      file:close()
      edit(document)
      file = assert(io.open(jsonPath, "w"))
      file:write(yajl.to_string(document))
      file:close()
      deleteMap()
      assert.is_true(loadJsonMap(jsonPath))
    end

    it("takes the binary format's fallbacks out of the user data of a file that has them", function()
      deleteMap()
      local area = addAreaName("MapperSpecJsonLeakedKeysArea")
      roomA = createRoomID(); addRoom(roomA); setRoomArea(roomA, area)
      assert.is_true(setAreaUserData(area, "climate", "temperate"))
      assert.is_true(setRoomUserData(roomA, "kind", "cave"))
      rewriteExport(function(document)
        for _, exportedArea in ipairs(document.areas) do
          if exportedArea.id == area then
            exportedArea.userData["system.fallback_map2DZoom"] = "27"
            exportedArea.userData["system.labelOutlineColor_77"] = "1|2|3|255"
            exportedArea.userData["system.labelFont_78"] = "Sans|10|50|0"
            for _, room in ipairs(exportedArea.rooms) do
              -- a border cleared after the save that wrote these, as every
              -- exporter that wrote them also wrote a "border" object
              room.border = nil
              room.userData["room.ui_borderColor"] = "#ff0a141e"
              room.userData["room.ui_borderThickness"] = "4"
            end
          end
        end
      end)

      assert.are.same({climate = "temperate"}, getAllAreaUserData(area))
      assert.are.equal(27, getMapZoom(area))
      assert.are.same({kind = "cave"}, getAllRoomUserData(roomA))
      assert.is_nil(getRoomBorderColor(roomA))
      assert.is_nil(getRoomBorderThickness(roomA))
    end)

    it("renames all but the lowest id of areas that share a name in the file, as a binary map load does", function()
      deleteMap()
      local alpha = addAreaName("MapperSpecJsonSameName")
      local beta = addAreaName("MapperSpecJsonOtherName")
      local gamma = addAreaName("MapperSpecJsonThirdName")
      rewriteExport(function(document)
        local areas = {}
        -- last to first, so that it is the id and not the order in the file that keeps the name
        for index = #document.areas, 1, -1 do
          local exportedArea = document.areas[index]
          if exportedArea.id == beta or exportedArea.id == gamma then
            exportedArea.name = "MapperSpecJsonSameName"
          end
          areas[#areas + 1] = exportedArea
        end
        document.areas = areas
      end)

      local names = getAreaTableSwap()
      assert.are.equal("MapperSpecJsonSameName", names[alpha])
      assert.are.equal("MapperSpecJsonSameName_001", names[beta])
      assert.are.equal("MapperSpecJsonSameName_002", names[gamma])
      assert.are.equal(gamma, getAreaTable()["MapperSpecJsonSameName_002"])
    end)

    it("leaves the name of an area alone when it only matches the default area a file without one is given", function()
      deleteMap()
      local defaultName = getAreaTableSwap()[-1]
      local area = addAreaName("MapperSpecJsonDefaultNameClash")
      rewriteExport(function(document)
        local areas = {}
        for _, exportedArea in ipairs(document.areas) do
          if exportedArea.id ~= -1 then
            if exportedArea.id == area then
              exportedArea.name = defaultName
            end
            areas[#areas + 1] = exportedArea
          end
        end
        document.areas = areas
      end)

      assert.are.equal(defaultName, getAreaTableSwap()[area])
      assert.are.equal(defaultName, getAreaTableSwap()[-1])
    end)

    it("reports each renamed area under its own id when a file already uses a suffixed name", function()
      deleteMap()
      local first = addAreaName("MapperSpecJsonSuffixed")
      local second = addAreaName("MapperSpecJsonSuffixedSecond")
      local third = addAreaName("MapperSpecJsonSuffixedThird")
      local logPath = getMudletHomeDir() .. "/log/errors.txt"
      local function readLog()
        local file = io.open(logPath, "r")
        if not file then
          return ""
        end
        local text = file:read("*a")
        file:close()
        return text
      end
      local logSize = #readLog()
      rewriteExport(function(document)
        for _, exportedArea in ipairs(document.areas) do
          if exportedArea.id == second then
            exportedArea.name = "MapperSpecJsonSuffixed"
          elseif exportedArea.id == third then
            exportedArea.name = "MapperSpecJsonSuffixed_001"
          end
        end
      end)

      local names = getAreaTableSwap()
      assert.are.equal("MapperSpecJsonSuffixed", names[first])
      assert.are.equal("MapperSpecJsonSuffixed_001", names[second])
      assert.are.equal("MapperSpecJsonSuffixed_002", names[third])
      local report = readLog():sub(logSize + 1)
      local function areaSection(id)
        local start = report:find(("Area id: %d "):format(id), 1, true)
        assert.is_truthy(start, report)
        local finish = report:find("Area id: ", start + 1, true) or report:find("Room issues", start, true)
        return report:sub(start, finish)
      end
      assert.is_truthy(areaSection(second):find('old name: "MapperSpecJsonSuffixed", new name: "MapperSpecJsonSuffixed_001"', 1, true), report)
      assert.is_falsy(areaSection(second):find('old name: "MapperSpecJsonSuffixed_001"', 1, true), report)
      assert.is_truthy(areaSection(third):find('old name: "MapperSpecJsonSuffixed_001", new name: "MapperSpecJsonSuffixed_002"', 1, true), report)
    end)

    it("gives a label the outline color an older export keeps for it in the area's user data", function()
      deleteMap()
      local area = addAreaName("MapperSpecJsonKeptLabelKeysArea")
      roomA = createRoomID(); addRoom(roomA); setRoomArea(roomA, area)
      local labelId = createMapLabel(area, "Label", 0, 0, 0, 255, 255, 255, 0, 0, 0,
                                     30.0, 12, true, false, "Bitstream Vera Sans", 255, 50, false)
      local outlineKey = "system.labelOutlineColor_" .. labelId
      rewriteExport(function(document)
        for _, exportedArea in ipairs(document.areas) do
          if exportedArea.id == area then
            -- an older export has no outline color field on the label
            for _, label in ipairs(exportedArea.labels or {}) do
              label.outlineColor = nil
            end
            exportedArea.userData = exportedArea.userData or {}
            exportedArea.userData[outlineKey] = "1|2|3|255"
            -- the label's own "font" object says what its font is
            exportedArea.userData["system.labelFont_" .. labelId] = "Other Font|20|700|1"
          end
        end
      end)

      assert.are.same({}, getAllAreaUserData(area))
      -- no Lua call reads a label's outline color or font, but a binary save
      -- writes both, as UTF-16 strings, into the area's user data in the file
      local datPath = mapDirectory .. "/mapper_spec_json_label.dat"
      finally(function() os.remove(datPath) end)
      assert.is_true(saveMap(datPath))
      local file = assert(io.open(datPath, "rb"))
      local data = file:read("*a")
      file:close()
      local function savedValue(key)
        local _, keyEnd = data:find((key:gsub(".", "\0%0")), 1, true)
        if not keyEnd then
          return nil
        end
        local b1, b2, b3, b4 = data:byte(keyEnd + 1, keyEnd + 4)
        local length = ((b1 * 256 + b2) * 256 + b3) * 256 + b4
        return (data:sub(keyEnd + 5, keyEnd + 4 + length):gsub("%z(.)", "%1"))
      end
      assert.are.equal("1|2|3|255", savedValue(outlineKey))
      assert.are.equal("Bitstream Vera Sans|12|", savedValue("system.labelFont_" .. labelId):match("^[^|]+|%d+|"))
    end)

    it("leaves out a stale border thickness in the user data of a file with a border object", function()
      deleteMap()
      local area = addAreaName("MapperSpecJsonStaleBorderArea")
      roomA = createRoomID(); addRoom(roomA); setRoomArea(roomA, area)
      assert.is_true(setRoomBorderColor(roomA, 40, 50, 60, 255))
      rewriteExport(function(document)
        for _, exportedArea in ipairs(document.areas) do
          for _, room in ipairs(exportedArea.rooms or {}) do
            if room.id == roomA then
              room.userData = room.userData or {}
              room.userData["room.ui_borderThickness"] = "4"
            end
          end
        end
      end)

      assert.are.same({40, 50, 60, 255}, {getRoomBorderColor(roomA)})
      assert.is_nil(getRoomBorderThickness(roomA))
      assert.is_nil(getAllRoomUserData(roomA)["room.ui_borderThickness"])
    end)

    it("leaves out the label keys a binary save keeps as area user data", function()
      deleteMap()
      local area = addAreaName("MapperSpecJsonLabelKeysArea")
      roomA = createRoomID(); addRoom(roomA); setRoomArea(roomA, area)
      assert.is_true(setAreaUserData(area, "climate", "temperate"))
      -- what a JSON file exported from a map those keys had got into holds
      assert.is_true(setAreaUserData(area, "system.labelFont_99", "Sans|10|50|0"))
      assert.is_true(setAreaUserData(area, "system.labelOutlineColor_99", "1|2|3|255"))
      assert.is_true(setAreaUserData(area, "system.fallback_map2DZoom", "20"))
      -- a label read from a file can have a negative id
      assert.is_true(setAreaUserData(area, "system.labelOutlineColor_-1", "4|5|6|255"))
      -- not the label ids a save writes, so a script's own keys
      assert.is_true(setAreaUserData(area, "system.labelFont_default", "kept"))
      assert.is_true(setAreaUserData(area, "system.labelFont_007", "kept"))
      assert.is_true(setAreaUserData(area, "system.labelOutlineColor_+5", "kept"))

      roundTrip()

      assert.are.same({climate = "temperate", ["system.labelFont_default"] = "kept", ["system.labelFont_007"] = "kept",
                       ["system.labelOutlineColor_+5"] = "kept"},
                      getAllAreaUserData(area))
    end)

    it("keeps a label's own outline color over a script's key for it, as a binary save does", function()
      deleteMap()
      local area = addAreaName("MapperSpecJsonScriptOutlineKeyArea")
      roomA = createRoomID(); addRoom(roomA); setRoomArea(roomA, area)
      local labelId = createMapLabel(area, "Label", 0, 0, 0, 255, 255, 255, 0, 0, 0,
                                     30.0, 12, true, false, "Bitstream Vera Sans", 255, 50, false)
      local outlineKey = "system.labelOutlineColor_" .. labelId
      assert.is_true(setAreaUserData(area, outlineKey, "255|0|0|255"))

      roundTrip()

      assert.are.same({}, getAllAreaUserData(area))
      local datPath = mapDirectory .. "/mapper_spec_json_script_outline.dat"
      finally(function() os.remove(datPath) end)
      assert.is_true(saveMap(datPath))
      local file = assert(io.open(datPath, "rb"))
      local data = file:read("*a")
      file:close()
      assert.is_nil(data:find(("255|0|0|255"):gsub(".", "\0%0"), 1, true))
    end)

    it("puts a translucent room border and environment colour back with their alpha", function()
      deleteMap()
      local area = addAreaName("MapperSpecJsonAlphaArea")
      roomA = createRoomID(); addRoom(roomA); setRoomArea(roomA, area)
      assert.is_true(setRoomBorderColor(roomA, 44, 55, 66, 128))
      setRoomEnv(roomA, 502)
      -- outside 257-272, for the same reason as the opaque one above
      setCustomEnvColor(502, 11, 22, 33, 44)

      roundTrip()

      assert.are.same({44, 55, 66, 128}, {getRoomBorderColor(roomA)})
      assert.are.same({11, 22, 33, 44}, getCustomEnvColorTable()[502])
    end)

    local function readExport()
      assert.is_true(saveJsonMap(jsonPath))
      local file = assert(io.open(jsonPath, "r"))
      local document = yajl.to_value(file:read("*a"))
      file:close()
      return document
    end

    local function writeImport(document)
      local file = assert(io.open(jsonPath, "w"))
      file:write(yajl.to_string(document))
      file:close()
      deleteMap()
      assert.is_true(loadJsonMap(jsonPath))
    end

    local function exportedRoom(document, roomId)
      for _, exportedArea in ipairs(document.areas) do
        for _, room in ipairs(exportedArea.rooms or {}) do
          if room.id == roomId then
            return room
          end
        end
      end
      error("room " .. tostring(roomId) .. " is not in the exported document")
    end

    local function importBorder(key, value)
      deleteMap()
      local area = addAreaName("MapperSpecJsonBorderValueArea")
      roomA = createRoomID(); addRoom(roomA); setRoomArea(roomA, area)
      assert.is_true(setRoomBorderColor(roomA, 44, 55, 66, 128))
      local document = readExport()
      exportedRoom(document, roomA).border = {[key] = value}
      writeImport(document)
    end

    it("keeps a colour whose alpha in the file is out of range, as opaque", function()
      -- 1e20 and -1e20 are beyond the range of an int as well as of an alpha
      for _, outOfRange in ipairs({256, -1, 1e20, -1e20}) do
        importBorder("color32RGBA", {44, 55, 66, outOfRange})

        assert.are.same({44, 55, 66, 255}, {getRoomBorderColor(roomA)}, "alpha " .. outOfRange)
      end
    end)

    it("drops a colour whose red, green or blue in the file is out of range", function()
      for _, color in ipairs({{300, 55, 66, 128}, {44, -1, 66, 128}, {44, 55, 1e20, 128}}) do
        importBorder("color32RGBA", color)

        assert.are.same({}, {getRoomBorderColor(roomA)}, table.concat(color, ","))
      end
      importBorder("color24RGB", {44, 55, 256})
      assert.are.same({}, {getRoomBorderColor(roomA)})
    end)

    it("reads a colour array one value short or long for its key as opaque", function()
      importBorder("color32RGBA", {10, 20, 30})
      assert.are.same({10, 20, 30, 255}, {getRoomBorderColor(roomA)})

      importBorder("color24RGB", {10, 20, 30, 128})
      assert.are.same({10, 20, 30, 255}, {getRoomBorderColor(roomA)})
    end)

    -- no Lua getter returns the alpha of these, so the second export shows it
    it("puts the alpha back on a label, room symbol and custom line colour", function()
      deleteMap()
      local area = addAreaName("MapperSpecJsonAlphaOtherArea")
      roomA = createRoomID(); addRoom(roomA); setRoomArea(roomA, area)
      roomB = createRoomID(); addRoom(roomB); setRoomArea(roomB, area)
      setExit(roomA, roomB, "east")
      setRoomChar(roomA, "J")
      setRoomCharColor(roomA, 11, 22, 33)
      assert.is_true(addCustomLine(roomA, roomB, "e", "solid line", {1, 2, 3}, false))
      createMapLabel(area, "MapperSpecJsonAlphaLabel", 1, 1, 0, 200, 100, 50, 5, 6, 7, 30, 10, true, false, "Bitstream Vera Sans Mono", 90, 50)
      local document = readExport()
      -- neither setter takes an alpha
      local room = exportedRoom(document, roomA)
      room.symbol.color24RGB = nil
      room.symbol.color32RGBA = {11, 22, 33, 77}
      for _, exit in ipairs(room.exits) do
        if exit.customLine then
          exit.customLine.color24RGB = nil
          exit.customLine.color32RGBA = {1, 2, 3, 77}
        end
      end
      writeImport(document)

      local reexported = readExport()
      room = exportedRoom(reexported, roomA)
      assert.are.same({11, 22, 33, 77}, room.symbol.color32RGBA)
      local lineColor
      for _, exit in ipairs(room.exits) do
        lineColor = lineColor or (exit.customLine and exit.customLine.color32RGBA)
      end
      assert.are.same({1, 2, 3, 77}, lineColor)
      local label
      for _, exportedArea in ipairs(reexported.areas) do
        for _, candidate in ipairs(exportedArea.labels or {}) do
          if candidate.text == "MapperSpecJsonAlphaLabel" then
            label = candidate
          end
        end
      end
      assert.is_table(label)
      assert.are.same({200, 100, 50, 90}, label.colors[1].color32RGBA)
      assert.are.same({5, 6, 7, 50}, label.colors[2].color32RGBA)
    end)

    it("puts the alpha back on the player room outer and inner colours", function()
      deleteMap()
      local area = addAreaName("MapperSpecJsonAlphaPlayerRoomArea")
      roomA = createRoomID(); addRoom(roomA); setRoomArea(roomA, area)
      local document = readExport()
      -- an import also hands these colours to the profile's preferences
      local originalColors = document.playerRoomColors
      finally(function()
        local restore = readExport()
        restore.playerRoomColors = originalColors
        writeImport(restore)
      end)
      document.playerRoomColors = {{color32RGBA = {10, 20, 30, 77}}, {color32RGBA = {40, 50, 60, 77}}}
      writeImport(document)

      local reexported = readExport()
      assert.are.same({10, 20, 30, 77}, reexported.playerRoomColors[1].color32RGBA)
      assert.are.same({40, 50, 60, 77}, reexported.playerRoomColors[2].color32RGBA)
    end)

    it("replaces the map user data of the map it replaces", function()
      deleteMap()
      local area = addAreaName("MapperSpecJsonMapDataReplacedArea")
      roomA = createRoomID(); addRoom(roomA); setRoomArea(roomA, area)
      clearMapUserData()
      finally(clearMapUserData)
      assert.is_true(setMapUserData("mapper.spec.exported", "A"))
      assert.is_true(saveJsonMap(jsonPath))

      deleteMap()
      clearMapUserData()
      assert.is_true(setMapUserData("mapper.spec.replaced", "B"))
      assert.are.same({["mapper.spec.replaced"] = "B"}, getAllMapUserData())
      assert.is_true(loadJsonMap(jsonPath))

      assert.are.same({["mapper.spec.exported"] = "A"}, getAllMapUserData())
    end)

    it("empties the map user data when the file has none", function()
      deleteMap()
      local area = addAreaName("MapperSpecJsonNoMapDataArea")
      roomA = createRoomID(); addRoom(roomA); setRoomArea(roomA, area)
      clearMapUserData()
      finally(clearMapUserData)
      -- an export with no map user data leaves the field out altogether
      assert.is_true(saveJsonMap(jsonPath))
      local file = assert(io.open(jsonPath, "r"))
      local exported = file:read("*a")
      file:close()
      assert.is_nil(yajl.to_value(exported).userData)

      deleteMap()
      assert.is_true(setMapUserData("mapper.spec.replaced", "B"))
      assert.is_true(loadJsonMap(jsonPath))

      assert.are.same({}, getAllMapUserData())
      end)

    local function exportedLabels(area)
      assert.is_true(saveJsonMap(jsonPath))
      local file = assert(io.open(jsonPath, "r"))
      local document = yajl.to_value(file:read("*a"))
      file:close()
      for _, exportedArea in ipairs(document.areas) do
        if exportedArea.id == area then
          local labels = {}
          for _, label in ipairs(exportedArea.labels or {}) do
            labels[label.id] = label
          end
          return labels
        end
      end
      error("area " .. tostring(area) .. " is not in the exported document")
    end

    -- getMapLabel() reports neither the outline nor the font, so they are
    -- read from what a second export makes of the imported labels
    it("puts a map label's outline colour back, and no font on a label that had none", function()
      deleteMap()
      local area = addAreaName("MapperSpecJsonLabelOutlineArea")
      roomA = createRoomID(); addRoom(roomA); setRoomArea(roomA, area)
      local outlinedId = createMapLabel(area, "Outlined", 0, 0, 0, 255, 255, 255, 0, 0, 0,
                                        30.0, 12, true, false, "Bitstream Vera Sans", 255, 50, false, 255, 255, 0)
      local fontlessId = createMapLabel(area, "Fontless", 1, 1, 0, 255, 255, 255, 0, 0, 0,
                                        30.0, 12, true, false, "", 255, 50, false)
      local before = exportedLabels(area)
      assert.is_nil(before[fontlessId].font)

      roundTrip()

      local after = exportedLabels(area)
      assert.is_table(after[outlinedId].outlineColor)
      assert.are.same({255, 255, 0}, after[outlinedId].outlineColor.color24RGB)
      assert.are.equal("Bitstream Vera Sans", after[outlinedId].font.family)
      assert.is_nil(after[fontlessId].font)
    end)

    local function rewriteExportedArea(area, edit)
      assert.is_true(saveJsonMap(jsonPath))
      local file = assert(io.open(jsonPath, "r"))
      local document = yajl.to_value(file:read("*a"))
      file:close()
      for _, exportedArea in ipairs(document.areas) do
        if exportedArea.id == area then
          exportedArea.userData = exportedArea.userData or {}
          edit(exportedArea)
        end
      end
      file = assert(io.open(jsonPath, "w"))
      file:write(yajl.to_string(document))
      file:close()
      deleteMap()
      assert.is_true(loadJsonMap(jsonPath))
    end

    it("takes a label's outline colour from the area user data of a file that has it only there", function()
      deleteMap()
      local area = addAreaName("MapperSpecJsonLabelFallbackArea")
      roomA = createRoomID(); addRoom(roomA); setRoomArea(roomA, area)
      local labelId = createMapLabel(area, "Fallback", 0, 0, 0, 255, 255, 255, 0, 0, 0,
                                     30.0, 12, true, false, "", 255, 50, false)
      -- an older Mudlet's export after a binary save: outline colours only in
      -- the area user data, beside a font key left over from a deleted label
      rewriteExportedArea(area, function(exportedArea)
        for _, label in ipairs(exportedArea.labels) do
          label.outlineColor = nil
        end
        exportedArea.userData["system.labelOutlineColor_" .. labelId] = "0|128|255|255"
        exportedArea.userData["system.labelFont_" .. labelId] = "Bitstream Vera Sans|12|400|0"
      end)

      local after = exportedLabels(area)
      assert.are.same({0, 128, 255}, after[labelId].outlineColor.color24RGB)
      -- every writer leaves "font" out exactly when the label has none, so a
      -- font key beside such a label belonged to an earlier one with its id
      assert.is_nil(after[labelId].font)
      assert.is_nil(getAllAreaUserData(area)["system.labelOutlineColor_" .. labelId])
      assert.is_nil(getAllAreaUserData(area)["system.labelFont_" .. labelId])
    end)

    it("takes a label's outline colour from the area user data when the file's own is unreadable", function()
      deleteMap()
      local area = addAreaName("MapperSpecJsonLabelBadOutlineArea")
      roomA = createRoomID(); addRoom(roomA); setRoomArea(roomA, area)
      local labelId = createMapLabel(area, "Unreadable", 0, 0, 0, 255, 255, 255, 0, 0, 0,
                                     30.0, 12, true, false, "Bitstream Vera Sans", 255, 50, false, 0, 128, 255)
      rewriteExportedArea(area, function(exportedArea)
        for _, label in ipairs(exportedArea.labels) do
          label.outlineColor = {color24RGB = {255, 255}}
        end
        exportedArea.userData["system.labelOutlineColor_" .. labelId] = "255|0|0|255"
      end)

      assert.are.same({255, 0, 0}, exportedLabels(area)[labelId].outlineColor.color24RGB)
      assert.is_nil(getAllAreaUserData(area)["system.labelOutlineColor_" .. labelId])
    end)

    it("keeps a label without a font fontless through a binary save and load", function()
      local binaryPath = getMudletHomeDir() .. "/mapper_spec_label_fontless.dat"
      finally(function() os.remove(binaryPath) end)
      deleteMap()
      local area = addAreaName("MapperSpecBinaryFontlessLabelArea")
      roomA = createRoomID(); addRoom(roomA); setRoomArea(roomA, area)
      local fontedId = createMapLabel(area, "Fonted", 0, 0, 0, 255, 255, 255, 0, 0, 0,
                                      30.0, 12, true, false, "Bitstream Vera Sans", 255, 50, false)
      local fontlessId = createMapLabel(area, "Fontless", 1, 1, 0, 255, 255, 255, 0, 0, 0,
                                        30.0, 12, true, false, "", 255, 50, false)
      assert.is_true(saveMap(binaryPath))
      deleteMap()
      assert.is_true(loadMap(binaryPath))

      local after = exportedLabels(area)
      assert.are.equal("Bitstream Vera Sans", after[fontedId].font.family)
      assert.is_nil(after[fontlessId].font)
    end)

    it("does not give a deleted label's font to a later label given its id", function()
      local binaryPath = getMudletHomeDir() .. "/mapper_spec_label_reused_id.dat"
      finally(function() os.remove(binaryPath) end)
      deleteMap()
      local area = addAreaName("MapperSpecJsonLabelReusedIdArea")
      roomA = createRoomID(); addRoom(roomA); setRoomArea(roomA, area)
      local deletedId = createMapLabel(area, "Deleted", 0, 0, 0, 255, 255, 255, 0, 0, 0,
                                       30.0, 12, true, false, "Bitstream Vera Sans", 255, 50, false)
      assert.is_true(saveMap(binaryPath))
      deleteMapLabel(area, deletedId)
      local reusedId = createMapLabel(area, "Fontless", 0, 0, 0, 255, 255, 255, 0, 0, 0,
                                      30.0, 12, true, false, "", 255, 50, false)
      assert.are.equal(deletedId, reusedId)

      roundTrip()

      assert.is_nil(exportedLabels(area)[reusedId].font)
    end)

    it("puts each area's 2D map zoom back", function()
      deleteMap()
      local zooms = {MapperSpecJsonZoomA = 33, MapperSpecJsonZoomB = 44.5, MapperSpecJsonZoomC = 1234}
      local areas = {}
      for name, zoom in pairs(zooms) do
        local area = addAreaName(name)
        local room = createRoomID(); addRoom(room); setRoomArea(room, area)
        roomA = room
        assert.is_true(setMapZoom(zoom, area))
        areas[name] = area
      end

      roundTrip()

      for name, zoom in pairs(zooms) do
        assert.are.equal(zoom, getMapZoom(areas[name]), name)
      end
    end)

    it("keeps an area's default zoom over a script's legacy fallback key, as a binary save does", function()
      deleteMap()
      local area = addAreaName("MapperSpecJsonZoomScriptKey")
      roomA = createRoomID(); addRoom(roomA); setRoomArea(roomA, area)
      assert.is_true(setAreaUserData(area, "system.fallback_map2DZoom", "50"))

      roundTrip()

      assert.are.equal(20, getMapZoom(area))
    end)

    describe("an area's 2D map zoom in an edited JSON file", function()
      local editedPath = getMudletHomeDir() .. "/mapper_spec_zoom_edited.json"

      after_each(function()
        os.remove(editedPath)
      end)

      -- exports one area at zoom 33, swaps its zoom2D member for replacement, imports that
      local function importWithZoom(replacement)
        deleteMap()
        local area = addAreaName("MapperSpecJsonZoomEdited")
        local room = createRoomID(); addRoom(room); setRoomArea(room, area)
        assert.is_true(setMapZoom(33, area))
        assert.is_true(saveJsonMap(jsonPath))
        local file = assert(io.open(jsonPath, "r"))
        local text = file:read("*a")
        file:close()
        local edited, count = text:gsub(',%s*"zoom2D": 33', replacement)
        assert.are.equal(1, count, "the export should hold the area's zoom2D member")
        file = assert(io.open(editedPath, "w"))
        file:write(edited)
        file:close()
        deleteMap()
        assert.is_true(loadJsonMap(editedPath))
        return area
      end

      it("is the default zoom when the area has no zoom2D member", function()
        assert.are.equal(20, getMapZoom(importWithZoom("")))
      end)

      it("is refused below the mapper's minimum zoom", function()
        assert.are.equal(20, getMapZoom(importWithZoom(', "zoom2D": 1')))
      end)

      it("is ignored when it is not a number", function()
        assert.are.equal(20, getMapZoom(importWithZoom(', "zoom2D": "33"')))
      end)

      -- a format 20 binary save by Mudlet 5.0.1 or older put this key into the
      -- live area user data, so that build's JSON export carried it
      it("is taken from the legacy fallback user data key of an older export", function()
        local area = importWithZoom(', "userData": {"system.fallback_map2DZoom": "33"}')
        assert.are.equal(33, getMapZoom(area))
        assert.is_nil(getAllAreaUserData(area)["system.fallback_map2DZoom"])
      end)

      it("is the zoom2D member when the file also holds the legacy fallback key", function()
        local area = importWithZoom(', "zoom2D": 44, "userData": {"system.fallback_map2DZoom": "33"}')
        assert.are.equal(44, getMapZoom(area))
      end)
    end)
  end)

  describe("Tests the saveJsonMap and loadJsonMap argument contract", function()
    it("appends the .json suffix to a destination that lacks one", function()
      assert.is_true(saveJsonMap(suffixlessPath))
      local written = io.open(suffixlessPath .. ".json", "r")
      assert.is_not_nil(written, "saveJsonMap should have added the suffix itself")
      written:close()
      assert.is_nil(io.open(suffixlessPath, "r"))
    end)

    it("makes the profile's map folder when saving with no destination (#5955)", function()
      local movedMapDirectory = getMudletHomeDir() .. "/mapper_spec_map_moved"
      assert.are.equal("directory", lfs.attributes(mapDirectory, "mode"), "the block's backup folder has gone missing")
      assert.is_nil(lfs.attributes(movedMapDirectory), "a previous run left the moved map folder behind")
      assert(os.rename(mapDirectory, movedMapDirectory))
      finally(function()
        if lfs.attributes(mapDirectory, "mode") == "directory" then
          -- the names come out first: removing while lfs.dir walks the folder
          -- can skip an entry, and a leftover would strand the rename below
          local written = {}
          for entry in lfs.dir(mapDirectory) do
            if entry ~= "." and entry ~= ".." then
              written[#written + 1] = mapDirectory .. "/" .. entry
            end
          end
          for _, path in ipairs(written) do
            assert(os.remove(path))
          end
          assert(lfs.rmdir(mapDirectory))
        end
        assert(os.rename(movedMapDirectory, mapDirectory))
      end)

      assert.is_nil(lfs.attributes(mapDirectory))
      assert.is_true(saveJsonMap())
      assert.are.equal("directory", lfs.attributes(mapDirectory, "mode"))
    end)

    it("reports failure rather than raising when the file cannot be written", function()
      local ok, err = saveJsonMap("/nosuchdirectory/mapper_spec.json")
      assert.is_nil(ok)
      assert.is_string(err)
    end)

    it("hard-errors on a destination that is not a string", function()
      local ok, err = pcall(saveJsonMap, {})
      assert.is_false(ok)
      assert.is_truthy(tostring(err):find("saveJsonMap: bad argument #1 type", 1, true), tostring(err))
    end)

    it("returns nil and a message for an empty import path", function()
      local ok, err = loadJsonMap("")
      assert.is_nil(ok)
      assert.is_truthy(err:find("a non-empty path and file name", 1, true), err)
    end)

    it("returns nil and a message for a file that is not there", function()
      local ok, err = loadJsonMap(absentPath)
      assert.is_nil(ok)
      assert.is_truthy(err:find("could not open file", 1, true), err)
    end)

    it("returns nil and a message for a file that is not JSON at all", function()
      local file = assert(io.open(notJsonPath, "w"))
      file:write("this is not JSON")
      file:close()
      local ok, err = loadJsonMap(notJsonPath)
      assert.is_nil(ok)
      assert.is_truthy(err:find("could not parse file", 1, true), err)
    end)

    it("returns nil and a message for JSON that carries no format version", function()
      local file = assert(io.open(notJsonPath, "w"))
      file:write('{"areas": []}')
      file:close()
      local ok, err = loadJsonMap(notJsonPath)
      assert.is_nil(ok)
      assert.is_truthy(err:find("no format version detected", 1, true), err)
    end)

    it("returns nil and a message for a format version it cannot read", function()
      local file = assert(io.open(notJsonPath, "w"))
      file:write('{"formatVersion": 2, "areas": []}')
      file:close()
      local ok, err = loadJsonMap(notJsonPath)
      assert.is_nil(ok)
      assert.is_truthy(err:find("invalid format version \"2.000\" detected", 1, true), err)
    end)

    it("returns nil and a message for JSON that holds no areas", function()
      local file = assert(io.open(notJsonPath, "w"))
      file:write('{"formatVersion": 1}')
      file:close()
      local ok, err = loadJsonMap(notJsonPath)
      assert.is_nil(ok)
      assert.is_truthy(err:find("no areas detected", 1, true), err)
    end)
  end)

  -- Every import ends in an audit that repairs data no mapper call can produce,
  -- so these plant the fault into an exported file and read it back in. The stub
  -- door and lock test plants valid data rather than a fault, so it pins the
  -- reader's handling of a stub's door and lock apart from the writer's.
  describe("Tests the audit of an imported JSON map", function()
    local function buildMap()
      deleteMap()
      local area = addAreaName("MapperSpecJsonAuditArea")
      roomA = createRoomID(); addRoom(roomA); setRoomArea(roomA, area)
      roomB = createRoomID(); addRoom(roomB); setRoomArea(roomB, area)
      setExit(roomA, roomB, "east")
      setExit(roomA, roomB, "west")
      addSpecialExit(roomA, roomB, "squeeze through")
      setExitStub(roomA, "north", true)
    end

    local function findRoom(document, roomId)
      for _, area in ipairs(document.areas) do
        for _, room in ipairs(area.rooms or {}) do
          if room.id == roomId then
            return room
          end
        end
      end
      error("room " .. tostring(roomId) .. " is not in the exported document")
    end

    local function findExit(room, name)
      for _, exit in ipairs(room.exits or {}) do
        if exit.name == name then
          return exit
        end
      end
      error('the exported room has no exit named "' .. tostring(name) .. '"')
    end

    local function reimportWith(plantFault)
      assert.is_true(saveJsonMap(jsonPath))
      local file = assert(io.open(jsonPath, "r"))
      local document = yajl.to_value(file:read("*a"))
      file:close()
      plantFault(document)
      file = assert(io.open(jsonPath, "w"))
      file:write(yajl.to_string(document))
      file:close()

      deleteMap()
      assert.is_false(roomExists(roomA))
      assert.is_true(loadJsonMap(jsonPath))
    end

    it("turns an exit to a room that is not in the file into a stub", function()
      buildMap()
      reimportWith(function(document)
        findExit(findRoom(document, roomA), "east").exitId = missingRoomId
      end)

      assert.is_nil(getRoomExits(roomA)["east"])
      -- the west exit was left alone, so the east one went for its own reason
      assert.are.equal(roomB, getRoomExits(roomA)["west"])
      local stubs = {}
      for _, code in pairs(getExitStubs1(roomA)) do stubs[code] = true end
      assert.is_true(stubs[4]) -- DIR_EAST
      assert.are.equal(tostring(missingRoomId), getRoomUserData(roomA, "audit.made_stub_of_valid_but_missing_exit.4"))
    end)

    it("removes a special exit to a room that is not in the file", function()
      buildMap()
      reimportWith(function(document)
        findExit(findRoom(document, roomA), "squeeze through").exitId = missingRoomId
      end)

      assert.is_nil(getSpecialExitsSwap(roomA)["squeeze through"])
      assert.are.equal(roomB, getRoomExits(roomA)["east"])
      assert.are.equal(tostring(missingRoomId),
                       getRoomUserData(roomA, "audit.removed_valid_but_missing_special_exit.squeeze through"))
    end)

    it("does not leave the lock of a special exit it removes behind", function()
      buildMap()
      addSpecialExit(roomA, roomB, "crawl under")
      assert.is_true(lockSpecialExit(roomA, roomB, "squeeze through", true))
      -- the control: a locked special exit that stays
      assert.is_true(lockSpecialExit(roomA, roomB, "crawl under", true))
      reimportWith(function(document)
        findExit(findRoom(document, roomA), "squeeze through").exitId = missingRoomId
      end)

      assert.is_nil(getSpecialExitsSwap(roomA)["squeeze through"])
      assert.is_true(hasSpecialExitLock(roomA, roomB, "crawl under"))
      -- a new exit that reuses the command starts out unlocked
      assert.is_true(addSpecialExit(roomA, roomB, "squeeze through"))
      assert.is_false(hasSpecialExitLock(roomA, roomB, "squeeze through"))
    end)

    it("rebuilds an area whose name is empty in the file around the rooms that claim it", function()
      buildMap()
      local area = getRoomArea(roomA)
      assert.is_true(setAreaUserData(area, "mapper.spec.kept", "yes"))
      local labelId = createMapLabel(area, "MapperSpecBlankAreaLabel", 2, -3, 0, 255, 255, 255, 0, 0, 0,
                                     30.0, 50, true, true, "", 255, 50, false)
      assert.is_true(labelId >= 0)
      reimportWith(function(document)
        for _, exportedArea in ipairs(document.areas) do
          if exportedArea.id == area then
            exportedArea.name = ""
          end
        end
      end)

      assert.are.equal(area, getRoomArea(roomA))
      assert.are.equal(area, getRoomArea(roomB))
      assert.are.same({["mapper.spec.kept"] = "yes"}, getAllAreaUserData(area))
      local label = getMapLabel(area, labelId)
      assert.is_table(label)
      assert.are.equal("MapperSpecBlankAreaLabel", label.Text)
      assert.are.same({2, -3, 0}, {label.X, label.Y, label.Z})
      local name = getAreaTableSwap()[area]
      assert.is_string(name)
      assert.are_not.equal("", name)
    end)

    it("names an area whose name is empty even when the file gives no name for unnamed areas", function()
      buildMap()
      local area = getRoomArea(roomA)
      assert.is_true(setAreaUserData(area, "mapper.spec.kept", "yes"))
      reimportWith(function(document)
        document.anonymousAreaName = nil
        for _, exportedArea in ipairs(document.areas) do
          if exportedArea.id == area then
            exportedArea.name = ""
          end
        end
      end)

      assert.are.same({["mapper.spec.kept"] = "yes"}, getAllAreaUserData(area))
      assert.are_not.equal("", getAreaTableSwap()[area] or "")
    end)

    it("does not give an area whose name is empty the name of a later area in the file", function()
      deleteMap()
      local blankArea = addAreaName("MapperSpecJsonBlankFirstArea")
      local namedArea = addAreaName("MapperSpecJsonNamedLaterArea")
      roomA = createRoomID(); addRoom(roomA); setRoomArea(roomA, blankArea)
      roomB = createRoomID(); addRoom(roomB); setRoomArea(roomB, namedArea)
      assert.is_true(setAreaUserData(blankArea, "mapper.spec.kept", "yes"))
      local namedAreaName
      reimportWith(function(document)
        -- the blank one first, ahead of the area holding the name it would get
        table.sort(document.areas, function(a, b) return a.id == blankArea and b.id ~= blankArea end)
        if (document.anonymousAreaName or "") == "" then
          document.anonymousAreaName = "Unnamed Area"
        end
        namedAreaName = document.anonymousAreaName
        for _, exportedArea in ipairs(document.areas) do
          if exportedArea.id == blankArea then
            exportedArea.name = ""
          elseif exportedArea.id == namedArea then
            exportedArea.name = document.anonymousAreaName
          end
        end
      end)

      local names = getAreaTableSwap()
      assert.are.same({["mapper.spec.kept"] = "yes"}, getAllAreaUserData(blankArea))
      assert.are.equal(namedAreaName, names[namedArea])
      assert.is_string(names[blankArea])
      assert.are_not.equal(names[blankArea], names[namedArea])
    end)

    it("gives each of several areas whose names are empty a name of its own", function()
      deleteMap()
      local firstArea = addAreaName("MapperSpecJsonBlankFirst")
      local secondArea = addAreaName("MapperSpecJsonBlankSecond")
      roomA = createRoomID(); addRoom(roomA); setRoomArea(roomA, firstArea)
      roomB = createRoomID(); addRoom(roomB); setRoomArea(roomB, secondArea)
      assert.is_true(setAreaUserData(firstArea, "mapper.spec.which", "first"))
      assert.is_true(setAreaUserData(secondArea, "mapper.spec.which", "second"))
      local unnamedAreaName
      reimportWith(function(document)
        unnamedAreaName = document.anonymousAreaName
        for _, exportedArea in ipairs(document.areas) do
          if exportedArea.id == firstArea or exportedArea.id == secondArea then
            exportedArea.name = ""
          end
        end
      end)

      assert.are.same({["mapper.spec.which"] = "first"}, getAllAreaUserData(firstArea))
      assert.are.same({["mapper.spec.which"] = "second"}, getAllAreaUserData(secondArea))
      local names = getAreaTableSwap()
      assert.are_not.equal(names[firstArea], names[secondArea])
      for _, area in ipairs({firstArea, secondArea}) do
        assert.are.equal(unnamedAreaName, names[area]:sub(1, #unnamedAreaName))
      end
    end)

    it("keeps the default area's own name when its name is empty in the file", function()
      buildMap()
      local defaultAreaName = getAreaTableSwap()[-1]
      reimportWith(function(document)
        local found = false
        for _, exportedArea in ipairs(document.areas) do
          if exportedArea.id == -1 then
            exportedArea.name = ""
            found = true
          end
        end
        assert.is_true(found, "the export has no default area to blank")
      end)

      assert.are.equal(defaultAreaName, getAreaTableSwap()[-1])
      assert.are.equal(-1, getAreaTable()[defaultAreaName])
    end)

    it("does not give the default area a name another area in the file has when its own is empty", function()
      buildMap()
      local area = getRoomArea(roomA)
      local defaultAreaName = getAreaTableSwap()[-1]
      local unnamedAreaName
      reimportWith(function(document)
        unnamedAreaName = document.anonymousAreaName
        local found = false
        for _, exportedArea in ipairs(document.areas) do
          if exportedArea.id == -1 then
            exportedArea.name = ""
            found = true
          elseif exportedArea.id == area then
            exportedArea.name = document.defaultAreaName
          end
        end
        assert.is_true(found, "the export has no default area to blank")
      end)

      local names = getAreaTableSwap()
      assert.are.equal(defaultAreaName, names[area])
      assert.are.equal(unnamedAreaName, names[-1]:sub(1, #unnamedAreaName))
    end)

    it("keeps the default area's name when the file does not give one", function()
      buildMap()
      local defaultAreaName = getAreaTableSwap()[-1]
      reimportWith(function(document)
        document.defaultAreaName = nil
      end)

      -- the area -1 in the file still carries its name, so only a new map shows the one the import settled on
      deleteMap()
      assert.are.equal(defaultAreaName, getAreaTableSwap()[-1])
    end)

    it("deleteArea refuses the default area by the name it was read with, not by the usual default name", function()
      buildMap()
      local area = getRoomArea(roomA)
      local usualDefaultName
      reimportWith(function(document)
        usualDefaultName = document.defaultAreaName
        for _, exportedArea in ipairs(document.areas) do
          if exportedArea.id == -1 then
            exportedArea.name = "MapperSpecJsonRenamedDefaultArea"
          elseif exportedArea.id == area then
            exportedArea.name = usualDefaultName
          end
        end
      end)
      assert.are.equal("MapperSpecJsonRenamedDefaultArea", getAreaTableSwap()[-1])
      assert.are.equal(area, getAreaTable()[usualDefaultName])

      local ok, err = deleteArea("MapperSpecJsonRenamedDefaultArea")
      assert.is_nil(ok)
      assert.is_truthy(err:find("you can't delete the default area", 1, true), err)
      assert.are.equal(-1, getAreaTable()["MapperSpecJsonRenamedDefaultArea"])

      assert.is_true(deleteArea(usualDefaultName))
      assert.is_nil(getAreaTableSwap()[area])
    end)

    for _, position in ipairs({"after", "before"}) do
      it("keeps a named area when the file also lists its id with no name " .. position .. " it", function()
        buildMap()
        local area = getRoomArea(roomA)
        assert.is_true(setAreaUserData(area, "mapper.spec.kept", "yes"))
        reimportWith(function(document)
          for index, exportedArea in ipairs(document.areas) do
            if exportedArea.id == area then
              table.insert(document.areas, position == "after" and #document.areas + 1 or index, {id = area, name = ""})
              break
            end
          end
        end)

        assert.are.equal("MapperSpecJsonAuditArea", getAreaTableSwap()[area])
        assert.are.same({["mapper.spec.kept"] = "yes"}, getAllAreaUserData(area))
        assert.are.equal(area, getRoomArea(roomA))
        assert.are.equal(area, getRoomArea(roomB))
      end)
    end

    local function readMapErrorLog()
      local file = io.open(getMudletHomeDir() .. "/log/errors.txt", "r")
      if not file then
        return ""
      end
      local text = file:read("*a")
      file:close()
      return text
    end

    -- unless on-screen map reporting is on, the console only names the report
    -- the details went to, so they are read from the report itself
    local function reimportReporting(plantFault)
      local logSize = #readMapErrorLog()
      local consoleLine = getLastLineNumber("main")
      reimportWith(plantFault)
      local console = table.concat(getLines("main", consoleLine, getLastLineNumber("main") + 1), ""):gsub("%s", "")
      local title = ('"Importing JSON map "%s" at'):format(jsonPath):gsub("%s", "")
      assert.is_truthy(console:find(title, 1, true), "the console does not point at the import's report: " .. console)
      -- every fault planted here leaves an exit into the dropped room, so the
      -- audit's warning about it shows whether on-screen reporting is on
      assert.are.equal(console:find("butthatroomdoesnotexist", 1, true) ~= nil, console:find("morethanoneroom", 1, true) ~= nil,
                       "the dropped room's warning does not follow the on-screen reporting setting: " .. console)
      local report = readMapErrorLog():sub(logSize + 1)
      assert.is_truthy(report:find(('Importing JSON map "%s" at'):format(jsonPath), 1, true), report)
      return report
    end

    it("reports a room whose id another room in the file already has", function()
      buildMap()
      local firstArea = getRoomArea(roomA)
      local secondArea = addAreaName("MapperSpecJsonAuditSecondArea")
      setRoomArea(roomB, secondArea)
      setRoomName(roomA, "MapperSpecJsonFirstOfTwo")
      setRoomName(roomB, "MapperSpecJsonSecondOfTwo")
      local report = reimportReporting(function(document)
        table.sort(document.areas, function(a, b) return a.id == firstArea and b.id ~= firstArea end)
        findRoom(document, roomB).id = roomA
      end)

      assert.are.equal(1, table.size(getRooms()))
      assert.are.same({}, searchRoom("MapperSpecJsonSecondOfTwo"))
      assert.are.equal("MapperSpecJsonFirstOfTwo", getRoomName(roomA))
      assert.are.equal(firstArea, getRoomArea(roomA))
      local expected = ("more than one room with id %d, so the one in area %d has been left out"):format(roomA, secondArea)
      assert.is_truthy(report:find(expected, 1, true), report)
    end)

    it("reports a room left out for having no valid id without naming one", function()
      buildMap()
      local area = getRoomArea(roomA)
      setRoomName(roomA, "MapperSpecJsonFirstWithoutId")
      local report = reimportReporting(function(document)
        local first, second = findRoom(document, roomA), findRoom(document, roomB)
        first.id = nil
        second.id = tostring(second.id)
      end)

      assert.are.equal(1, table.size(getRooms()))
      assert.are.equal(1, table.size(searchRoom("MapperSpecJsonFirstWithoutId")))
      assert.is_truthy(report:find(("more than one room without a valid id, so one in area %d has been left out"):format(area), 1, true), report)
      assert.is_falsy(report:find("with id 0", 1, true), report)
    end)

    it("does not claim a second room with id 0 when the room kept has no id", function()
      buildMap()
      local area = getRoomArea(roomA)
      setRoomName(roomA, "MapperSpecJsonKeptWithoutId")
      local report = reimportReporting(function(document)
        findRoom(document, roomA).id = nil
        findRoom(document, roomB).id = 0
      end)

      assert.are.equal(1, table.size(getRooms()))
      assert.are.equal(1, table.size(searchRoom("MapperSpecJsonKeptWithoutId")))
      assert.is_truthy(report:find(("more than one room without a valid id, so one in area %d has been left out"):format(area), 1, true), report)
      assert.is_falsy(report:find("with id 0", 1, true), report)
    end)

    it("drops a special exit whose target id is below one before the audit sees it", function()
      buildMap()
      reimportWith(function(document)
        findExit(findRoom(document, roomA), "squeeze through").exitId = 0
      end)

      assert.is_nil(getSpecialExitsSwap(roomA)["squeeze through"])
      -- the reader refuses the exit outright, so unlike an exit to a room that
      -- is merely absent the audit never runs and leaves no note behind
      assert.are.equal("", getRoomUserData(roomA, "audit.removed_valid_but_missing_special_exit.squeeze through"))
      assert.are.equal(roomB, getRoomExits(roomA)["east"])
    end)

    it("drops a normal exit whose target id is below one before the audit sees it", function()
      buildMap()
      reimportWith(function(document)
        findExit(findRoom(document, roomA), "east").exitId = 0
      end)

      assert.is_nil(getRoomExits(roomA)["east"])
      -- unlike an exit to a room that is merely absent, the reader refuses
      -- this one outright, so no stub is made and no note is left behind
      assert.are.same({1}, getExitStubs1(roomA))
      assert.are.equal("", getRoomUserData(roomA, "audit.made_stub_of_invalid_exit.4"))
      assert.are.equal(roomB, getRoomExits(roomA)["west"])
    end)

    it("reads a custom line with no style or arrow as a plain solid line", function()
      buildMap()
      reimportWith(function(document)
        findExit(findRoom(document, roomA), "east").customLine = {
          coordinates = {{1.5, 2.5}},
          color24RGB = {7, 8, 9}
        }
      end)

      local line = getCustomLines1(roomA)["e"]
      assert.are.equal("solid line", line.attributes.style)
      assert.is_false(line.attributes.arrow)
      assert.are.same({7, 8, 9}, line.attributes.color)
      assert.are.same({1.5, 2.5}, {line.points[1][1], line.points[1][2]})

      -- getCustomLines1() answers "solid line" and false for a line with no
      -- style or arrow stored at all, which the 2D map would draw with no pen,
      -- so look for the stored values where format 19 writes them: the arrow
      -- (a zero byte) just before the colour map, and the style as a string
      local function int32(value)
        return string.char(math.floor(value / 16777216) % 256, math.floor(value / 65536) % 256,
                           math.floor(value / 256) % 256, value % 256)
      end
      local function qstring(text)
        return int32(#text * 2) .. text:gsub(".", "\0%0")
      end
      local function occurrences(data, wanted)
        local count, position = 0, 1
        while true do
          local first, last = data:find(wanted, position, true)
          if not first then
            return count
          end
          count, position = count + 1, last + 1
        end
      end
      local binaryPath = getMudletHomeDir() .. "/map/mapper_spec_line_v19.dat"
      finally(function() os.remove(binaryPath) end)
      assert.is_true(saveMap(binaryPath, 19))
      local file = assert(io.open(binaryPath, "rb"))
      local data = file:read("*a")
      file:close()
      -- older formats upper-case the normal exit keys
      assert.are.equal(1, occurrences(data, qstring("E") .. "\0" .. int32(1) .. qstring("E") .. int32(3) .. int32(7) .. int32(8) .. int32(9)))
      assert.are.equal(1, occurrences(data, qstring("E") .. qstring("solid line")))
    end)

    it("drops a stub that stands in the same direction as a real exit", function()
      buildMap()
      reimportWith(function(document)
        local room = findRoom(document, roomA)
        room.stubExits[#room.stubExits + 1] = {name = "east"}
        room.stubExits[#room.stubExits + 1] = {name = "south"}
      end)

      local stubs = {}
      for _, code in pairs(getExitStubs1(roomA)) do stubs[code] = true end
      assert.are.equal(roomB, getRoomExits(roomA)["east"])
      assert.is_nil(stubs[4]) -- DIR_EAST, dropped because the exit outranks it
      -- the south stub has no exit to give way to, so it is the control
      assert.is_true(stubs[6]) -- DIR_SOUTH
      assert.is_true(stubs[1]) -- DIR_NORTH
    end)

    it("ignores a stub exit named as a special exit command", function()
      buildMap()
      reimportWith(function(document)
        local room = findRoom(document, roomA)
        room.stubExits[#room.stubExits + 1] = {name = "squeeze through"}
      end)

      -- a stub in a direction Mudlet has no code for is skipped rather than
      -- stored as DIR_OTHER
      assert.are.same({1}, getExitStubs1(roomA))
      assert.are.equal(roomB, getSpecialExitsSwap(roomA)["squeeze through"])
    end)

    it("drops a door of a type it does not know and keeps the exit", function()
      buildMap()
      assert.is_true(addSpecialExit(roomA, roomB, "crawl under"))
      reimportWith(function(document)
        local room = findRoom(document, roomA)
        -- a normal exit, a special exit and a stub each read their door
        -- through the same code
        findExit(room, "east").door = "ajar"
        findExit(room, "squeeze through").door = "ajar"
        room.stubExits[1].door = "ajar"
        -- the controls, read from the same file
        findExit(room, "west").door = "closed"
        findExit(room, "crawl under").door = "open"
      end)

      assert.are.equal(roomB, getRoomExits(roomA)["east"])
      assert.are.equal(roomB, getSpecialExitsSwap(roomA)["squeeze through"])
      assert.are.same({1}, getExitStubs1(roomA))
      local doors = getDoors(roomA)
      assert.is_nil(doors["e"])
      assert.is_nil(doors["squeeze through"])
      assert.is_nil(doors["n"])
      assert.are.equal(2, doors["w"])
      assert.are.equal(1, doors["crawl under"])
    end)

    it("keeps a door and a lock that a stub exit carries", function()
      buildMap()
      reimportWith(function(document)
        local room = findRoom(document, roomA)
        room.stubExits[1].door = "closed"
        room.stubExits[1].locked = true
      end)

      assert.are.same({1}, getExitStubs1(roomA))
      assert.are.equal(2, getDoors(roomA)["n"])
      assert.is_true(hasExitLock(roomA, "north"))
    end)

    it("reads a room weight below one as one", function()
      buildMap()
      reimportWith(function(document)
        findRoom(document, roomA).weight = -3
        findRoom(document, roomB).weight = 0
      end)

      assert.are.equal(1, getRoomWeight(roomA))
      assert.are.equal(1, getRoomWeight(roomB))
      -- a zero cost step trips an assertion in the route builder of debug builds
      local ok, weight = getPath(roomA, roomB)
      assert.is_true(ok)
      assert.are.equal(1, weight)
    end)
  end)

  describe("Tests pathfinding in a map read by loadJsonMap", function()
    it("routes over the loaded map rather than the one it replaced", function()
      deleteMap()
      local area = addAreaName("MapperSpecJsonPathArea")
      local rooms = {}
      for x = 0, 2 do
        local id = createRoomID()
        addRoom(id); setRoomArea(id, area); setRoomCoordinates(id, x, 0, 0)
        rooms[#rooms + 1] = id
      end
      setExit(rooms[1], rooms[2], "east"); setExit(rooms[2], rooms[1], "west")
      setExit(rooms[2], rooms[3], "east"); setExit(rooms[3], rooms[2], "west")
      assert.is_true(saveJsonMap(jsonPath))

      -- build the routing graph for a map that differs from the file, and do
      -- not deleteMap() before the import, as that would discard the graph
      setExit(rooms[1], -1, "east")
      assert.is_false(getPath(rooms[1], rooms[3]))
      assert.is_true(loadJsonMap(jsonPath))

      local ok, weight = getPath(rooms[1], rooms[3])
      assert.is_true(ok)
      assert.are.equal(2, weight)
      assert.are.same({"e", "e"}, speedWalkDir)
      assert.are.same({tostring(rooms[2]), tostring(rooms[3])}, speedWalkPath)
    end)
  end)

  -- 257 to 272 are the profile's sixteen ANSI map colours, which every map
  -- loader puts back over whatever the file holds
  describe("Tests environments 257 to 272 in a map read by loadJsonMap", function()
    local function reimportWith(edit)
      assert.is_true(saveJsonMap(jsonPath))
      local file = assert(io.open(jsonPath, "r"))
      local document = yajl.to_value(file:read("*a"))
      file:close()
      edit(document)
      file = assert(io.open(jsonPath, "w"))
      file:write(yajl.to_string(document))
      file:close()
      assert.is_true(loadJsonMap(jsonPath))
    end

    it("keeps the profile's colours rather than the ones the file holds", function()
      deleteMap()
      local profileColours = getCustomEnvColorTable()
      local edited = false
      reimportWith(function(document)
        for _, entry in ipairs(document.customEnvColors) do
          if entry.id == 257 then
            entry.color24RGB = nil
            entry.color32RGBA = {0, 0, 0, 248}
            edited = true
          end
        end
      end)
      assert.is_true(edited, "the file held no environment 257 to change")
      assert.are.same(profileColours[257], getCustomEnvColorTable()[257])
    end)

    it("keeps the profile's colours when the file has no custom environment colours", function()
      deleteMap()
      local profileColours = getCustomEnvColorTable()
      reimportWith(function(document) document.customEnvColors = nil end)
      local colours = getCustomEnvColorTable() or {}
      for env = 257, 272 do
        assert.are.same(profileColours[env], colours[env], "environment " .. env)
      end
    end)
  end)
end)

-- Environment colours 257 to 272 are the profile's own copy of the map colour
-- set rather than map data, so the only way to prove one was written is to wipe
-- the map and watch TMap::mapClear() refill the slots from the profile. That
-- replaces the map, so this block runs last and puts back what it found.
describe("Tests the profile colour set behind setCustomEnvColor", function()
  local backupPath = getMudletHomeDir() .. "/map/mapper_spec_envcolour_backup.dat"

  setup(function()
    os.remove(backupPath)
    assert.is_true(saveMap(backupPath), "the map to be replaced could not be saved first")
  end)

  teardown(function()
    assert.is_true(loadMap(backupPath), "the map this block replaced could not be put back")
    openMapWidget("r")
    os.remove(backupPath)
  end)

  it("holds each of the sixteen colours where a wiped map picks it up again", function()
    local before = getCustomEnvColorTable()
    -- profile state outlives even deleteMap, so a failed assertion below must
    -- not leave the persistent self-test profile on the test colours
    finally(function()
      for id = 257, 272 do
        local colour = before[id]
        setCustomEnvColor(id, colour[1], colour[2], colour[3], colour[4])
      end
    end)

    for id = 257, 272 do
      -- every slot a different colour, so a slot written to the wrong profile
      -- colour is caught rather than matching by luck
      assert.is_true(setCustomEnvColor(id, id - 257, 100 + (id - 257), 200, 254))
    end
    deleteMap()

    local after = getCustomEnvColorTable()
    for id = 257, 272 do
      assert.are.same({id - 257, 100 + (id - 257), 200, 254}, after[id],
                      ("environment colour %d did not come back from the profile"):format(id))
    end
  end)
end)

describe("Tests the app-wide mapper options in getConfig and setConfig", function()
  setup(function()
    openMapWidget()
  end)

  -- setConfig takes map options only while a mapper exists, so the generic
  -- round-trip in Other_spec never reaches this one
  it("round-trips showUpperLowerLevels", function()
    local original = getConfig("showUpperLowerLevels")
    finally(function() setConfig("showUpperLowerLevels", original) end)

    assert.is_true(setConfig("showUpperLowerLevels", not original))
    assert.are.equal(not original, getConfig("showUpperLowerLevels"))
    assert.is_true(setConfig("showUpperLowerLevels", original))
    assert.are.equal(original, getConfig("showUpperLowerLevels"))
  end)

  it("round-trips mapStitchAreas, which is on unless turned off", function()
    local original = getConfig("mapStitchAreas")
    finally(function() setConfig("mapStitchAreas", original) end)

    assert.are.equal("boolean", type(original))
    assert.is_true(setConfig("mapStitchAreas", false))
    assert.is_false(getConfig("mapStitchAreas"))
    assert.is_false(getConfig().mapStitchAreas)
    assert.is_true(setConfig("mapStitchAreas", true))
    assert.is_true(getConfig("mapStitchAreas"))
  end)

  it("round-trips mapDeletedRoomExitsAsStubs, which is off unless turned on", function()
    local original = getConfig("mapDeletedRoomExitsAsStubs")
    finally(function() setConfig("mapDeletedRoomExitsAsStubs", original) end)

    assert.are.equal("boolean", type(original))
    assert.is_true(setConfig("mapDeletedRoomExitsAsStubs", true))
    assert.is_true(getConfig("mapDeletedRoomExitsAsStubs"))
    assert.is_true(getConfig().mapDeletedRoomExitsAsStubs)
    assert.is_true(setConfig("mapDeletedRoomExitsAsStubs", false))
    assert.is_false(getConfig("mapDeletedRoomExitsAsStubs"))
  end)
end)

describe("Tests the exits mapDeletedRoomExitsAsStubs leaves when a room is deleted", function()
  local areaName, otherAreaName = "DeletedRoomStubsSpec", "DeletedRoomStubsSpecOther"
  local areaId, otherAreaId, original

  local function newRoom(area)
    local id = createRoomID()
    assert.is_true(addRoom(id))
    setRoomArea(id, area)
    return id
  end

  local function sortedStubs(roomId)
    local stubs = getExitStubs1(roomId)
    table.sort(stubs)
    return stubs
  end

  before_each(function()
    original = getConfig("mapDeletedRoomExitsAsStubs")
    areaId = addAreaName(areaName)
    otherAreaId = addAreaName(otherAreaName)
  end)

  after_each(function()
    setConfig("mapDeletedRoomExitsAsStubs", original)
    deleteArea(areaName)
    if getAreaTable()[otherAreaName] then
      deleteArea(otherAreaName)
    end
  end)

  it("leaves the exits to a deleted room as stubs only while turned on, and a special exit to it never", function()
    for _, keep in ipairs({false, true}) do
      setConfig("mapDeletedRoomExitsAsStubs", keep)
      local from, to = newRoom(areaId), newRoom(areaId)
      setExit(from, to, 1)
      setExit(from, to, 9)
      addSpecialExit(from, to, "climb")

      deleteRoom(to)

      assert.are.same(keep and {1, 9} or {}, sortedStubs(from))
      assert.is_nil(next(getRoomExits(from)), "deleting a room left an exit to it")
      assert.is_nil(next(getSpecialExitsSwap(from)), "deleting a room left a special exit to it")
      deleteRoom(from)
    end
  end)

  it("leaves a bare stub, without the door, lock, weight and custom line of the exit it replaces", function()
    setConfig("mapDeletedRoomExitsAsStubs", true)
    local from, to = newRoom(areaId), newRoom(areaId)
    setExit(from, to, "s")
    setDoor(from, "s", 3)
    lockExit(from, "s", true)
    setExitWeight(from, "s", 7)
    assert.is_true(addCustomLine(from, {{0, -1, 0}}, "s", "dot line", {255, 0, 0}, true))
    addSpecialExit(from, to, "climb")
    lockSpecialExit(from, to, "climb", true)
    setExitWeight(from, "climb", 5)
    assert.is_true(addCustomLine(from, {{1, 1, 0}}, "climb", "dash line", {0, 255, 0}, false))
    assert.are.equal(3, getDoors(from).s)
    assert.is_true(hasExitLock(from, "s"))
    assert.are.equal(7, getExitWeights(from).s)
    assert.is_not_nil(getCustomLines(from).s)
    assert.is_not_nil(getCustomLines(from).climb)

    deleteRoom(to)

    assert.are.same({6}, sortedStubs(from))
    assert.is_nil(next(getDoors(from)), "the stub kept a door")
    assert.is_false(hasExitLock(from, "s"), "the stub kept a lock")
    assert.is_nil(next(getExitWeights(from)), "an exit weight was kept")
    assert.is_nil(next(getCustomLines(from)), "a custom line was kept")
    assert.is_nil(next(getSpecialExitsSwap(from)))

    local relinked = newRoom(areaId)
    setExit(from, relinked, "s")
    setExit(relinked, from, "n")
    assert.is_nil(getDoors(from).s)
    assert.is_false(hasExitLock(from, "s"))
    assert.is_true(getPath(from, relinked), "a lock left on the stub blocked the exit made in its place")
  end)

  it("removes rather than stubs the exits into an area that is deleted", function()
    setConfig("mapDeletedRoomExitsAsStubs", true)
    local from, to = newRoom(areaId), newRoom(otherAreaId)
    setExit(from, to, "n")

    deleteArea(otherAreaName)

    assert.are.same({}, sortedStubs(from))
    assert.is_nil(next(getRoomExits(from)))
  end)
end)

describe("Tests closing another profile that opened a map widget", function()
  local profilesDirectory = getMudletHomeDir():match("^(.*)[/\\]")
  local name = "mudlet-spec-map-widget-close"

  local function removeTree(path)
    if lfs.symlinkattributes(path, "mode") ~= "directory" then
      os.remove(path)
      return
    end
    for entry in lfs.dir(path) do
      if entry ~= "." and entry ~= ".." then
        removeTree(path .. "/" .. entry)
      end
    end
    lfs.rmdir(path)
  end

  -- Only a folder carrying this file was made by this spec, so a real profile
  -- that happens to share the name is never deleted
  local ownerMarker = profilesDirectory .. "/" .. name .. "/mudlet-spec-owned"

  local function removeOwnedProfile()
    if io.exists(ownerMarker) then
      removeTree(profilesDirectory .. "/" .. name)
    end
  end

  local function loaded()
    local entry = getProfiles()[name]
    return entry ~= nil and entry.loaded
  end

  local function waitUntil(condition)
    for _ = 1, 200 do
      if condition() then
        return true
      end
      pumpEvents(50)
    end
    return condition()
  end

  -- setupScript runs in the other profile before it opens its map widget
  local function openMapWidgetInAnotherProfileAndClose(setupScript)
    assert.is_true(lfs.attributes(profilesDirectory .. "/" .. name) == nil or io.exists(ownerMarker),
      "refusing to touch " .. profilesDirectory .. "/" .. name .. ", which this spec did not create")
    -- closing a profile saves the shared window layout beside the profiles
    -- directory, which the next Mudlet start reads, so put it back afterwards
    local configurationDirectory = profilesDirectory:match("^(.*)[/\\]")
    local layoutFiles = {
      configurationDirectory .. "/windowLayout.dat",
      configurationDirectory .. "/windowLayoutGeometry.dat",
    }
    local layoutBefore = {}
    for _, path in ipairs(layoutFiles) do
      local handle = io.open(path, "rb")
      if handle then
        layoutBefore[path] = handle:read("*a")
        handle:close()
      end
    end
    local opened
    local handler = registerAnonymousEventHandler("mudletSpecMapWidgetOpened", function(_, result)
      opened = result
    end)
    finally(function()
      killAnonymousEventHandler(handler)
      if loaded() then
        closeProfile(name)
      end
      waitUntil(function() return not loaded() end)
      removeOwnedProfile()
      for _, path in ipairs(layoutFiles) do
        if layoutBefore[path] then
          local handle = assert(io.open(path, "wb"))
          handle:write(layoutBefore[path])
          handle:close()
        else
          os.remove(path)
        end
      end
    end)

    -- left behind by a run that crashed or was killed
    removeOwnedProfile()
    assert.is_true(lfs.mkdir(profilesDirectory .. "/" .. name))
    io.open(ownerMarker, "w"):close()
    assert.is_true(lfs.mkdir(profilesDirectory .. "/" .. name .. "/current"))
    local file = assert(io.open(profilesDirectory .. "/" .. name .. "/current/2020-01-01#00-00-00.xml", "w"))
    file:write(table.concat({
      '<?xml version="1.0" encoding="UTF-8"?>',
      '<!DOCTYPE MudletPackage>',
      '<MudletPackage version="1.001">',
      '<HostPackage><Host></Host></HostPackage>',
      '<ScriptPackage>',
      '<Script isActive="yes" isFolder="no"><name>mudletSpecMapWidget</name><packageName></packageName>',
      '<script>' .. setupScript .. '\ntempTimer(0, function() raiseGlobalEvent("mudletSpecMapWidgetOpened", tostring(openMapWidget())) end)</script>',
      '<eventHandlerList/></Script>',
      '</ScriptPackage>',
      '</MudletPackage>',
    }, "\n"))
    file:close()

    assert.is_true(loadProfile(name, true))
    assert.is_true(waitUntil(function() return opened ~= nil end), "the other profile never opened its map widget")
    assert.equals("true", opened)
    assert.is_true(closeProfile(name))
    assert.is_true(waitUntil(function() return not loaded() end), "the other profile did not close")
    pumpEvents(500)
  end

  -- The new profile has no mapper script, so opening its map widget pops up the
  -- mapper script reminder dialog, which takes activation from the main window;
  -- the main window then remembers the closing profile's command line to give
  -- focus back to once it is active again
  it("survives the main window being activated again after the close", function()
    if not os.getenv("MUDLET_TEST_MODE") then
      pending("waiting for the other profile needs pumpEvents()")
      return
    end
    openMapWidgetInAnotherProfileAndClose("")
  end)

  -- Closing deletes the area list's popup before the list, and the list watches the popup's view;
  -- run this under UBSan to see a member call on the view while it is half destroyed
  it("closes a profile whose map lists nested areas", function()
    if not os.getenv("MUDLET_TEST_MODE") then
      pending("waiting for the other profile needs pumpEvents()")
      return
    end
    openMapWidgetInAnotherProfileAndClose([[
local parent = addAreaName("Nested parent")
local child = addAreaName("Nested child")
setAreaParent(child, parent)
addRoom(1)
setRoomArea(1, parent)
setRoomCoordinates(1, 0, 0, 0)
addRoom(2)
setRoomArea(2, child)
setRoomCoordinates(2, 0, 0, 0)
centerview(1)
]])
  end)
end)

describe("Tests hiding the mapper's built-in context menu items", function()
  after_each(function()
    for _, itemName in ipairs(getHiddenMapMenuItems()) do
      showMapMenuItem(itemName)
    end
  end)

  it("should list nothing as hidden to begin with", function()
    assert.are.same({}, getHiddenMapMenuItems())
  end)

  it("should list hidden items in alphabetical order", function()
    assert.is_true(hideMapMenuItem("switchMapMode"))
    assert.is_true(hideMapMenuItem("createLabel"))
    assert.is_true(hideMapMenuItem("setPlayerLocation"))
    assert.are.same({"createLabel", "setPlayerLocation", "switchMapMode"}, getHiddenMapMenuItems())
  end)

  it("should list an item hidden twice only once", function()
    hideMapMenuItem("deleteRoom")
    hideMapMenuItem("deleteRoom")
    assert.are.same({"deleteRoom"}, getHiddenMapMenuItems())
  end)

  it("should show a hidden item again and leave the others hidden", function()
    hideMapMenuItem("deleteRoom")
    hideMapMenuItem("moveRoom")
    assert.is_true(showMapMenuItem("deleteRoom"))
    assert.are.same({"moveRoom"}, getHiddenMapMenuItems())
  end)

  it("should accept showing an item that was never hidden", function()
    assert.is_true(showMapMenuItem("createRoom"))
    assert.are.same({}, getHiddenMapMenuItems())
  end)

  it("should refuse a name that is not a built-in item and say which are", function()
    local ok, err = hideMapMenuItem("noSuchItem")
    assert.is_nil(ok)
    assert.truthy(err:find('"setPlayerLocation"', 1, true))
    assert.truthy(err:find('got "noSuchItem"', 1, true))

    ok, err = showMapMenuItem("noSuchItem")
    assert.is_nil(ok)
    assert.truthy(err:find('got "noSuchItem"', 1, true))
    assert.are.same({}, getHiddenMapMenuItems())
  end)

  it("should not take the name of a script's own map event", function()
    addMapEvent("hideTestEvent", "myEvent", "", "Hide Test Event")
    local ok = hideMapMenuItem("hideTestEvent")
    removeMapEvent("hideTestEvent")
    assert.is_nil(ok)
  end)

  it("should raise an error when the item name is not a string", function()
    assert.has_error(function() hideMapMenuItem({}) end)
    assert.has_error(function() showMapMenuItem() end)
  end)
end)

describe("Tests setMapMenuPriority and getMapMenuPriority", function()
  local missing = "map menu entry doesn't exist"

  after_each(function()
    removeMapMenu("specPriorityMenu")
    removeMapEvent("specPriorityEvent")
    removeMapEvent("specPriorityMenu")
  end)

  it("should report 0 for an entry with no priority set", function()
    addMapMenu("specPriorityNeverSetMenu", "", "Spec priority menu")
    addMapEvent("specPriorityNeverSetEvent", "specPriorityEvent", "", "Spec priority event")
    finally(function()
      removeMapMenu("specPriorityNeverSetMenu")
      removeMapEvent("specPriorityNeverSetEvent")
    end)
    assert.equals(0, getMapMenuPriority("specPriorityNeverSetMenu"))
    assert.equals(0, getMapMenuPriority("specPriorityNeverSetEvent"))
  end)

  it("should give back the priority set on a menu or an event", function()
    addMapMenu("specPriorityMenu", "", "Spec priority menu")
    addMapEvent("specPriorityEvent", "specPriorityEvent", "specPriorityMenu", "Spec priority event")
    assert.is_true(setMapMenuPriority("specPriorityMenu", -3))
    assert.is_true(setMapMenuPriority("specPriorityEvent", 12))
    assert.equals(-3, getMapMenuPriority("specPriorityMenu"))
    assert.equals(12, getMapMenuPriority("specPriorityEvent"))
    assert.is_true(setMapMenuPriority("specPriorityEvent", 0))
    assert.equals(0, getMapMenuPriority("specPriorityEvent"))
  end)

  it("should take numbers as unique names, like addMapMenu and addMapEvent do", function()
    addMapMenu(4874, "", "Spec priority number menu")
    addMapEvent(48741, "specPriorityEvent", 4874, "Spec priority number event")
    finally(function()
      removeMapMenu(4874)
    end)
    assert.is_true(setMapMenuPriority(4874, 1))
    assert.is_true(setMapMenuPriority(48741, -1))
    assert.equals(1, getMapMenuPriority(4874))
    assert.equals(1, getMapMenuPriority("4874"))
    assert.equals(-1, getMapMenuPriority(48741))
  end)

  it("should share one priority between a menu and an event with the same unique name", function()
    addMapMenu("specPriorityMenu", "", "Spec priority menu")
    addMapEvent("specPriorityMenu", "specPriorityEvent", "", "Spec priority event")
    assert.is_true(setMapMenuPriority("specPriorityMenu", 4))
    removeMapMenu("specPriorityMenu")
    assert.equals(4, getMapMenuPriority("specPriorityMenu"))
  end)

  it("should keep a priority while its entry is removed and added again", function()
    addMapMenu("specPriorityMenu", "", "Spec priority menu")
    addMapEvent("specPriorityEvent", "specPriorityEvent", "specPriorityMenu", "Spec priority event")
    assert.is_true(setMapMenuPriority("specPriorityMenu", -2))
    assert.is_true(setMapMenuPriority("specPriorityEvent", 7))
    for _ = 1, 3 do
      removeMapMenu("specPriorityMenu")
      local ok, err = getMapMenuPriority("specPriorityEvent")
      assert.is_nil(ok)
      assert.equals(missing, err)
      addMapMenu("specPriorityMenu", "", "Spec priority menu")
      addMapEvent("specPriorityEvent", "specPriorityEvent", "specPriorityMenu", "Spec priority event")
      assert.equals(-2, getMapMenuPriority("specPriorityMenu"))
      assert.equals(7, getMapMenuPriority("specPriorityEvent"))
    end
  end)

  it("should return nil and a message for an entry that doesn't exist", function()
    local ok, err = setMapMenuPriority("specPriorityNeverAdded", 1)
    assert.is_nil(ok)
    assert.equals(missing, err)
    ok, err = getMapMenuPriority("specPriorityNeverAdded")
    assert.is_nil(ok)
    assert.equals(missing, err)
  end)

  it("should not store a priority it refused for an entry not added yet", function()
    finally(function()
      removeMapEvent("specPriorityLate")
    end)
    local ok, err = setMapMenuPriority("specPriorityLate", 5)
    assert.is_nil(ok)
    assert.equals(missing, err)
    addMapEvent("specPriorityLate", "specPriorityEvent", "", "Spec priority late event")
    assert.equals(0, getMapMenuPriority("specPriorityLate"))
  end)

  it("should not change a removed entry's priority when refusing to set it", function()
    finally(function()
      removeMapEvent("specPriorityRemoved")
    end)
    addMapEvent("specPriorityRemoved", "specPriorityEvent", "", "Spec priority removed event")
    assert.is_true(setMapMenuPriority("specPriorityRemoved", 2))
    removeMapEvent("specPriorityRemoved")
    local ok, err = setMapMenuPriority("specPriorityRemoved", 9)
    assert.is_nil(ok)
    assert.equals(missing, err)
    addMapEvent("specPriorityRemoved", "specPriorityEvent", "", "Spec priority removed event")
    assert.equals(2, getMapMenuPriority("specPriorityRemoved"))
  end)

  it("should leave the tables getMapMenus and getMapEvents return alone", function()
    addMapMenu("specPriorityMenu", "", "Spec priority menu")
    addMapEvent("specPriorityEvent", "specPriorityEvent", "specPriorityMenu", "Spec priority event")
    local menus, events = getMapMenus(), getMapEvents()
    assert.is_true(setMapMenuPriority("specPriorityEvent", -1))
    assert.are.same(menus, getMapMenus())
    assert.are.same(events, getMapEvents())
  end)

  it("should raise an error when the unique name is not a string", function()
    assert.error_matches(function() setMapMenuPriority({}, 1) end, "setMapMenuPriority: bad argument #1 type", nil, true)
    assert.error_matches(function() setMapMenuPriority() end, "setMapMenuPriority: bad argument #1 type", nil, true)
    assert.error_matches(function() getMapMenuPriority({}) end, "getMapMenuPriority: bad argument #1 type", nil, true)
    assert.error_matches(function() getMapMenuPriority() end, "getMapMenuPriority: bad argument #1 type", nil, true)
  end)

  it("should raise an error when the priority is not a number", function()
    addMapEvent("specPriorityEvent", "specPriorityEvent", "", "Spec priority event")
    assert.error_matches(function() setMapMenuPriority("specPriorityEvent") end, "setMapMenuPriority: bad argument #2 type", nil, true)
    assert.error_matches(function() setMapMenuPriority("specPriorityEvent", "high") end, "setMapMenuPriority: bad argument #2 type", nil, true)
    assert.error_matches(function() setMapMenuPriority("specPriorityEvent", 2^40) end, "setMapMenuPriority: integer over/under-flow in argument #2", nil, true)
  end)

  it("should refuse NaN, infinite and out-of-int-range priorities, and truncate fractions at the boundaries", function()
    addMapEvent("specPriorityEvent", "specPriorityEvent", "", "Spec priority event")
    for _, value in ipairs({0/0, math.huge, -math.huge, 2^31, -2^31 - 1}) do
      assert.error_matches(function() setMapMenuPriority("specPriorityEvent", value) end, "setMapMenuPriority: integer over/under-flow in argument #2", nil, true)
    end
    assert.is_true(setMapMenuPriority("specPriorityEvent", 2147483647.5))
    assert.equals(2147483647, getMapMenuPriority("specPriorityEvent"))
    assert.is_true(setMapMenuPriority("specPriorityEvent", -2147483648.5))
    assert.equals(-2147483648, getMapMenuPriority("specPriorityEvent"))
  end)
end)

describe("Tests getAreaExploration and getAreaConnections", function()
  local north, south, island, lonely
  local n1, n2, s1, s2, i1, l1
  local missingAreaId = 990000003

  setup(function()
    north = addAreaName("ExplorationSpecNorth")
    south = addAreaName("ExplorationSpecSouth")
    island = addAreaName("ExplorationSpecIsland")
    lonely = addAreaName("ExplorationSpecLonely")

    local function makeRoom(area, x)
      local id = createRoomID()
      addRoom(id)
      setRoomArea(id, area)
      setRoomCoordinates(id, x, 0, 0)
      return id
    end

    n1 = makeRoom(north, 0)
    n2 = makeRoom(north, 1)
    s1 = makeRoom(south, 0)
    s2 = makeRoom(south, 1)
    i1 = makeRoom(island, 0)
    l1 = makeRoom(lonely, 0)

    setExit(n1, n2, "east"); setExit(n2, n1, "west")
    setExit(n2, s1, "south"); setExit(s1, n2, "north")
    addSpecialExit(n1, s1, "climb down")
    setExit(s1, s2, "east"); setExit(s2, s1, "west")
    -- the only way to the island, and none back
    addSpecialExit(s2, i1, "row boat")

    setExitStub(n1, "north", true)
    setExitStub(n1, "up", true)
    setExitStub(s2, "down", true)
  end)

  teardown(function()
    for _, id in ipairs({n1, n2, s1, s2, i1, l1}) do
      deleteRoom(id)
    end
    for _, name in ipairs({"ExplorationSpecNorth", "ExplorationSpecSouth", "ExplorationSpecIsland", "ExplorationSpecLonely"}) do
      deleteArea(name)
    end
  end)

  describe("getAreaExploration", function()
    it("counts the area's rooms and the exits in it not mapped yet", function()
      assert.are.same({rooms = 2, openExits = 2, roomsWithOpenExits = {n1}}, getAreaExploration(north))
      assert.are.same({rooms = 2, openExits = 1, roomsWithOpenExits = {s2}}, getAreaExploration(south))
    end)

    it("finds nothing left to map in an area without exit stubs", function()
      assert.are.same({rooms = 1, openExits = 0, roomsWithOpenExits = {}}, getAreaExploration(island))
    end)

    it("returns nil and a message for an area that does not exist", function()
      local result, message = getAreaExploration(missingAreaId)
      assert.is_nil(result)
      assert.is_string(message)
    end)

    it("raises an error for an area ID that is not a number", function()
      assert.has_error(function() getAreaExploration("ExplorationSpecNorth") end)
    end)
  end)

  describe("getAreaConnections", function()
    it("lists each neighbouring area with the exits to it and the entrances from it, ordered by room", function()
      assert.are.same({
        [south] = {
          exits = {{from = n1, to = s1, exit = "climb down"}, {from = n2, to = s1, exit = "south"}},
          entrances = {{from = s1, to = n2, exit = "north"}},
        },
      }, getAreaConnections(north))
    end)

    it("shows a one-way link as exits on one side and entrances on the other", function()
      local fromSouth = getAreaConnections(south)
      assert.are.same({{from = s2, to = i1, exit = "row boat"}}, fromSouth[island].exits)
      assert.are.same({}, fromSouth[island].entrances)

      assert.are.same({
        [south] = {exits = {}, entrances = {{from = s2, to = i1, exit = "row boat"}}},
      }, getAreaConnections(island))
    end)

    it("leaves out exits between rooms of the same area", function()
      assert.is_nil(getAreaConnections(north)[north])
    end)

    it("lists no area whose only way in is a special exit with no name, which a map file can hold", function()
      local backupPath = getMudletHomeDir() .. "/exploration_spec_backup.dat"
      local jsonPath = getMudletHomeDir() .. "/exploration_spec_unnamed.json"
      -- loading replaces the whole map, so the one the rest of the suite uses is put back afterwards
      assert.is_true(saveMap(backupPath))
      finally(function()
        assert.is_true(loadMap(backupPath))
        os.remove(backupPath)
        os.remove(jsonPath)
      end)
      -- Lua refuses a special exit with no name, so it is renamed in the file
      assert.is_true(addSpecialExit(l1, i1, "explorationSpecUnnamed"))
      assert.is_true(saveJsonMap(jsonPath))
      local file = assert(io.open(jsonPath, "r"))
      local text = file:read("*a")
      file:close()
      local renamed, count = text:gsub('"explorationSpecUnnamed"', '""')
      assert.are.equal(1, count)
      file = assert(io.open(jsonPath, "w"))
      file:write(renamed)
      file:close()
      assert.is_true(loadJsonMap(jsonPath))

      assert.is_nil(getAreaConnections(island)[lonely])
    end)

    it("counts a link into the default area, whose ID is -1, on both sides", function()
      local pit = createRoomID()
      addRoom(pit)
      resetRoomArea(pit)
      finally(function()
        removeSpecialExit(s1, "fall")
        deleteRoom(pit)
      end)
      addSpecialExit(s1, pit, "fall")

      assert.are.same({{from = s1, to = pit, exit = "fall"}}, getAreaConnections(south)[-1].exits)
      -- Only the entry for this link: the default area is shared, and may link to other areas besides
      assert.are.same({exits = {}, entrances = {{from = s1, to = pit, exit = "fall"}}}, getAreaConnections(-1)[south])
    end)

    it("returns an empty table for an area with no links to others", function()
      assert.are.same({}, getAreaConnections(lonely))
    end)

    it("returns nil and a message for an area that does not exist", function()
      local result, message = getAreaConnections(missingAreaId)
      assert.is_nil(result)
      assert.is_string(message)
    end)
  end)
end)

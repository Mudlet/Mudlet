describe("Tests starting the generic mapper", function()
  if type(map) ~= "table" or type(map.start_mapping) ~= "function" then
    it("needs the generic mapper installed", function()
      pending("the generic mapper is not installed in this profile")
    end)
    return
  end

  -- map.set takes nil, but a table of saved values cannot hold one, hence the list
  local mapperState = {"mapping", "currentRoom", "currentArea", "currentName", "currentExits", "prevRoom", "prevName", "prevExits"}
  local defaultArea = "New area"
  local roomName = "Where the first map begins"
  local saved, savedHash, savedPlayerRoom, savedRooms, savedAreas

  local function makeRoom(areaId, name)
    local id = createRoomID()
    addRoom(id)
    setRoomArea(id, areaId)
    setRoomCoordinates(id, 0, 0, 0)
    setRoomName(id, name)
    return id
  end

  before_each(function()
    saved = {}
    for _, key in ipairs(mapperState) do
      saved[key] = map[key]
    end
    savedHash = map.prompt.hash
    savedPlayerRoom = getPlayerRoom()
    savedRooms = getRooms()
    savedAreas = getAreaTable()
    map.prompt.hash = nil
    map.set("mapping", false)
    map.set("currentRoom", nil)
    map.set("currentArea", nil)
    map.set("currentName", roomName)
    map.set("currentExits", {})
  end)

  after_each(function()
    for id in pairs(getRooms()) do
      if not savedRooms[id] then
        deleteRoom(id)
      end
    end
    for name, id in pairs(getAreaTable()) do
      if savedAreas[name] == nil then
        deleteArea(id)
      end
    end
    for _, key in ipairs(mapperState) do
      map.set(key, saved[key])
    end
    map.prompt.hash = savedHash
    if savedPlayerRoom and roomExists(savedPlayerRoom) then
      centerview(savedPlayerRoom)
    end
  end)

  describe("on an empty map", function()
    for _, areaName in ipairs({"", false}) do
      it(string.format("starts in a default area when given %s", areaName and "an empty name" or "no name"), function()
        assert.is_true(table.is_empty(getRooms()), "an earlier spec left rooms on the map")
        assert.has_no.errors(function()
          map.start_mapping(areaName or nil)
        end)
        assert.is_true(map.mapping)
        assert.are.equal(defaultArea:lower(), getRoomAreaName(map.currentArea):lower())
        assert.are.equal(map.currentArea, getRoomArea(map.currentRoom))
      end)
    end

    it("uses the area name it is given", function()
      local named = "genericMapperStartMappingSpec"
      map.start_mapping(named)
      assert.are.equal(getAreaTable()[named], map.currentArea)
    end)
  end)

  describe("after the map window's \"Create new map\"", function()
    local blankRoom

    -- what T2DMap::slot_newMap() leaves: one unnamed room in the default area
    before_each(function()
      assert.is_true(table.is_empty(getRooms()), "an earlier spec left rooms on the map")
      blankRoom = createRoomID()
      addRoom(blankRoom)
      resetRoomArea(blankRoom)
      setRoomCoordinates(blankRoom, 0, 0, 0)
      centerview(blankRoom)
    end)

    it("starts mapping as on an empty map", function()
      assert.has_no.errors(function()
        map.start_mapping(nil)
      end)
      assert.is_true(map.mapping)
      assert.are.equal(defaultArea:lower(), getRoomAreaName(map.currentArea):lower())
      assert.are.equal(roomName, getRoomName(map.currentRoom))
    end)

    it("replaces the blank room with the first mapped one", function()
      map.start_mapping("genericMapperStartMappingSpec")
      assert.are.equal(1, table.size(getRooms()))
      assert.are.equal(roomName, getRoomName(map.currentRoom))
      assert.are.equal(getAreaTable().genericMapperStartMappingSpec, getRoomArea(map.currentRoom))
    end)

    it("starts in the default area while the mapper still stands in the blank room", function()
      map.set("currentRoom", blankRoom)
      map.set("currentArea", -1)
      assert.has_no.errors(function()
        map.start_mapping(nil)
      end)
      assert.are.equal(1, table.size(getRooms()))
      assert.are.equal(defaultArea:lower(), getRoomAreaName(map.currentArea):lower())
      assert.are.equal(roomName, getRoomName(map.currentRoom))
    end)

    it("keeps the room once the player has named it", function()
      setRoomName(blankRoom, "A room I made myself")
      local ok, err = pcall(map.start_mapping, nil)
      assert.is_false(ok)
      assert.truthy(tostring(err):find("Not sure where you are", 1, true), tostring(err))
      assert.is_true(roomExists(blankRoom))
    end)

    it("keeps the room once the player has given it an exit stub", function()
      setExitStub(blankRoom, 1, true)
      assert.is_false(pcall(map.start_mapping, nil))
      assert.is_true(roomExists(blankRoom))
    end)

    it("keeps the room once the player has moved it into an area", function()
      setRoomArea(blankRoom, addAreaName("genericMapperStartMappingOwn"))
      assert.is_false(pcall(map.start_mapping, nil))
      assert.is_true(roomExists(blankRoom))
    end)

    it("keeps the room once the player has given it a symbol", function()
      setRoomChar(blankRoom, "X")
      assert.is_false(pcall(map.start_mapping, nil))
      assert.is_true(roomExists(blankRoom))
    end)

    it("keeps the room once the player has given it a special exit", function()
      addSpecialExit(blankRoom, blankRoom, "enter portal")
      assert.is_false(pcall(map.start_mapping, nil))
      assert.is_true(roomExists(blankRoom))
    end)

    for what, edit in pairs({
      ["a weight"] = function() setRoomWeight(blankRoom, 5) end,
      ["a lock"] = function() lockRoom(blankRoom, true) end,
      ["a border color"] = function() setRoomBorderColor(blankRoom, 255, 0, 0) end,
      ["a border thickness"] = function() setRoomBorderThickness(blankRoom, 3) end,
    }) do
      it("keeps the room once the player has given it " .. what, function()
        edit()
        assert.is_false(pcall(map.start_mapping, nil))
        assert.is_true(roomExists(blankRoom))
      end)
    end
  end)

  describe("on a map that already has rooms", function()
    local areaName = "genericMapperStartMappingExisting"
    local areaId, room

    before_each(function()
      areaId = addAreaName(areaName)
      room = makeRoom(areaId, roomName)
    end)

    it("keeps mapping in the current area when no name is given", function()
      map.set("currentRoom", room)
      map.set("currentArea", areaId)
      map.start_mapping(nil)
      assert.is_true(map.mapping)
      assert.are.equal(areaId, map.currentArea)
      assert.are.equal(areaId, getRoomArea(room))
      assert.are.equal(savedAreas[defaultArea], getAreaTable()[defaultArea])
    end)

    it("refuses to guess an area when it does not know where the player is", function()
      local ok, err = pcall(map.start_mapping, nil)
      assert.is_false(ok)
      assert.truthy(tostring(err):find("Not sure where you are", 1, true), tostring(err))
      assert.is_falsy(map.mapping)
      assert.are.equal(savedAreas[defaultArea], getAreaTable()[defaultArea])
      assert.are.equal(1, table.size(getAreaRooms(areaId)))
    end)
  end)

  describe("the quick start guide", function()
    local parseHelpText

    before_each(function()
      local index = 1
      while true do
        local name, value = debug.getupvalue(map.show_help, index)
        if not name or name == "parse_help_text" then
          parseHelpText = value
          break
        end
        index = index + 1
      end
      assert.is_function(parseHelpText)
    end)

    it("says what to do before a room has been seen", function()
      map.set("currentName", nil)
      map.set("currentExits", {})
      local text = parseHelpText(map.help.quick_start)
      assert.is_nil(text:find("()", 1, true), text)
      local _, count = text:gsub("not seen yet %- connect and look around", "")
      assert.are.equal(2, count, text)
    end)

    it("shows the room name and exits it has seen", function()
      map.set("currentName", "100% pure gold")
      map.set("currentExits", {"north", "south"})
      local text = parseHelpText(map.help.quick_start)
      assert.truthy(text:find("(100% pure gold)", 1, true), text)
      assert.truthy(text:find("(north south)", 1, true), text)
      assert.is_nil(text:find("not seen yet", 1, true), text)
    end)

    it("shows the exits of a room the mapper was placed in", function()
      map.set("currentName", roomName)
      map.set("currentExits", {north = 2, south = 3})
      local text = parseHelpText(map.help.quick_start)
      assert.truthy(text:find("(north south)", 1, true), text)
    end)
  end)
end)

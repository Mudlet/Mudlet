-- The map's data layer rather than its file formats: the room and area tables,
-- the exit members of a room and the per-area indexes that follow them around.
-- Every block builds and drops its own areas so the map handed to the rest of
-- the suite comes out as it went in.

describe("Tests the room and area database behind the map", function()

  local missingRoomId = 991000001

  local areaHome, areaAway
  local rHome1, rHome2, rHome3, rAway1

  local function makeRoom(area, x, y, z)
    local id = createRoomID()
    assert.is_true(addRoom(id))
    assert.is_true(setRoomArea(id, area))
    setRoomCoordinates(id, x, y, z)
    return id
  end

  local function listHas(list, wanted)
    for _, value in pairs(list) do
      if value == wanted then
        return true
      end
    end
    return false
  end

  local function countKeys(t)
    local n = 0
    for _ in pairs(t) do
      n = n + 1
    end
    return n
  end

  setup(function()
    areaHome = addAreaName("RoomDBSpecHome")
    areaAway = addAreaName("RoomDBSpecAway")

    rHome1 = makeRoom(areaHome, 0, 0, 0)
    rHome2 = makeRoom(areaHome, 1, 0, 0)
    rHome3 = makeRoom(areaHome, 2, 0, 0)
    rAway1 = makeRoom(areaAway, 0, 0, 7)

    setExit(rHome1, rHome2, "east"); setExit(rHome2, rHome1, "west")
    setExit(rHome2, rHome3, "east"); setExit(rHome3, rHome2, "west")
  end)

  teardown(function()
    for _, id in ipairs({rHome1, rHome2, rHome3, rAway1}) do
      deleteRoom(id)
    end
    deleteArea("RoomDBSpecHome")
    deleteArea("RoomDBSpecAway")
  end)

  describe("Tests deleting an area that still holds rooms", function()
    it("deleteArea takes the area's rooms and every exit leading into them", function()
      -- more than one room in the area, which is what puts the room database
      -- on its bulk-deletion path rather than the single-room one deleteRoom uses
      local area = addAreaName("RoomDBSpecDoomed")
      local doomedA = makeRoom(area, 0, 0, 8)
      local doomedB = makeRoom(area, 1, 0, 8)
      local outside = makeRoom(areaHome, 5, 5, 0)
      finally(function()
        deleteRoom(outside); deleteRoom(doomedA); deleteRoom(doomedB)
        deleteArea("RoomDBSpecDoomed")
      end)

      setExit(outside, doomedA, "north")
      addSpecialExit(outside, doomedB, "slip inside")
      setExit(doomedA, doomedB, "east")
      assert.are.equal(doomedA, getRoomExits(outside)["north"])
      assert.are.equal(doomedB, getSpecialExitsSwap(outside)["slip inside"])

      assert.is_true(deleteArea(area))

      assert.is_false(roomExists(doomedA))
      assert.is_false(roomExists(doomedB))
      assert.is_nil(getAreaTable()["RoomDBSpecDoomed"])
      assert.is_nil(getRoomExits(outside)["north"])
      assert.is_nil(getSpecialExitsSwap(outside)["slip inside"])
    end)

    it("deleteArea leaves the player nowhere when they stood in one of its rooms, as deleteRoom does", function()
      -- getPlayerRoom() needs an open map, which a spec file run on its own has not got yet
      assert.is_true(openMapWidget())
      local savedPlayerRoom = getPlayerRoom()
      local area = addAreaName("RoomDBSpecStoodIn")
      local standing = makeRoom(area, 0, 0, 10)
      local beside = makeRoom(area, 1, 0, 10)
      finally(function()
        deleteRoom(standing); deleteRoom(beside)
        deleteArea("RoomDBSpecStoodIn")
        if savedPlayerRoom and roomExists(savedPlayerRoom) then
          centerview(savedPlayerRoom)
        end
      end)

      centerview(standing)
      assert.are.equal(standing, getPlayerRoom())
      assert.is_true(deleteArea(area))

      assert.are.equal(0, getPlayerRoom())
    end)

    it("an area outlives the last of its rooms", function()
      local area = addAreaName("RoomDBSpecEmptied")
      local only = makeRoom(area, 0, 0, 9)
      finally(function() deleteRoom(only); deleteArea("RoomDBSpecEmptied") end)

      assert.are.same({only}, getAreaRooms1(area))
      assert.is_true(deleteRoom(only))
      assert.are.equal(area, getAreaTable()["RoomDBSpecEmptied"])
      assert.are.same({}, getAreaRooms1(area))
    end)

    it("deleting an area does not block the next one from getting a fresh ID", function()
      -- Area IDs resume from just past the last one handed out rather than
      -- reusing a hole left by a deleted area, since rescanning for the
      -- lowest free ID from scratch on every creation made bulk area
      -- creation quadratic in the area count.
      local recycled = addAreaName("RoomDBSpecRecycled")
      local above = addAreaName("RoomDBSpecAbove")
      finally(function()
        deleteArea("RoomDBSpecRecycled")
        deleteArea("RoomDBSpecAbove")
        deleteArea("RoomDBSpecReused")
      end)
      assert.is_true(above > recycled)

      assert.is_true(deleteArea(recycled))
      local reused = addAreaName("RoomDBSpecReused")
      assert.is_true(reused > above)
    end)

    it("deleting the area that was just handed the newest ID still gets a fresh one next time", function()
      -- Creating "above" before deleting "recycled" in the case above moves
      -- the hint past recycled's ID regardless of whether createNewAreaID()
      -- advances the hint itself or only the while loop does - so it can't
      -- tell the two apart. Deleting the just-made area before anything else
      -- is created can: nothing else has moved the hint down, so the next ID
      -- is only fresh if createNewAreaID() advanced past its own return value.
      local first = addAreaName("RoomDBSpecJustMade")
      finally(function()
        deleteArea("RoomDBSpecJustMade")
        deleteArea("RoomDBSpecMadeAfter")
      end)

      assert.is_true(deleteArea(first))
      local second = addAreaName("RoomDBSpecMadeAfter")
      assert.is_true(second > first)
    end)

    it("addAreaName does not take the ID of an area that only has a name", function()
      -- setAreaName on an unused ID makes an area with no TArea behind it
      -- until a room moves in, so the ID search must not go by TAreas alone
      local before = addAreaName("RoomDBSpecBeforeNameOnly")
      finally(function()
        deleteArea("RoomDBSpecBeforeNameOnly")
        deleteArea("RoomDBSpecNameOnly")
        deleteArea("RoomDBSpecAfterNameOnly")
      end)
      local nameOnlyId = before + 1
      while getAreaTableSwap()[nameOnlyId] do
        nameOnlyId = nameOnlyId + 1
      end
      assert.is_true(setAreaName(nameOnlyId, "RoomDBSpecNameOnly"))

      local after = addAreaName("RoomDBSpecAfterNameOnly")
      assert.are_not.equal(nameOnlyId, after)
      assert.are.equal(nameOnlyId, getAreaTable()["RoomDBSpecNameOnly"])
      assert.are.equal(after, getAreaTable()["RoomDBSpecAfterNameOnly"])
    end)
  end)

  describe("Tests room ID allocation", function()
    it("addRoom refuses an ID that is taken and leaves the room holding it alone", function()
      local id = createRoomID()
      assert.is_true(addRoom(id))
      finally(function() deleteRoom(id) end)

      setRoomName(id, "RoomDBSpec original")
      assert.is_false(addRoom(id))
      assert.are.equal("RoomDBSpec original", getRoomName(id))
    end)

    it("createRoomID hands back the number of a room that has been deleted", function()
      -- a room above the freed one, or handing out one past the highest number
      -- in use would answer this just as well as reusing the hole
      local recycled = createRoomID()
      assert.is_true(addRoom(recycled))
      local above = createRoomID()
      assert.is_true(addRoom(above))
      finally(function() deleteRoom(recycled); deleteRoom(above) end)
      assert.is_true(above > recycled)

      assert.are_not.equal(recycled, createRoomID())

      assert.is_true(deleteRoom(recycled))
      assert.are.equal(recycled, createRoomID())
    end)

    it("createRoomID answers a minimum with the first free number at or above it", function()
      local low = createRoomID()
      assert.is_true(addRoom(low))
      local middle = createRoomID()
      assert.is_true(addRoom(middle))
      local high = createRoomID()
      assert.is_true(addRoom(high))
      finally(function() deleteRoom(low); deleteRoom(middle); deleteRoom(high) end)
      assert.is_true(low < middle and middle < high)

      -- the hole, not one past the highest number in use
      assert.is_true(deleteRoom(middle))
      assert.are.equal(middle, createRoomID(low))

      -- and the hole at or above the minimum, not the one below it
      assert.is_true(deleteRoom(low))
      assert.are.equal(middle, createRoomID(middle))

      assert.are.equal(missingRoomId, createRoomID(missingRoomId))
    end)

    it("createRoomID refuses a minimum with no free number at or above it", function()
      local highest = 2147483647
      assert.is_true(addRoom(highest))
      finally(function() deleteRoom(highest) end)

      assert.are.same({nil, "no free room ID at or above 2147483647"}, {createRoomID(highest)})
      assert.are.equal(highest - 1, createRoomID(highest - 1))
    end)

    it("createRoomID still hands back a hole after a call with a minimum above it", function()
      local hole = createRoomID()
      assert.is_true(addRoom(hole))
      local above = createRoomID()
      assert.is_true(addRoom(above))
      finally(function() deleteRoom(hole); deleteRoom(above) end)

      assert.is_true(deleteRoom(hole))
      assert.are.equal(missingRoomId, createRoomID(missingRoomId))
      assert.are.equal(hole, createRoomID())
    end)

    it("createRoomID hands back the numbers of rooms removed with their area", function()
      local doomedArea = addAreaName("RoomDBSpecDoomed")
      local first = makeRoom(doomedArea, 0, 0, 0)
      local second = makeRoom(doomedArea, 1, 0, 0)
      local survivor = createRoomID()
      assert.is_true(addRoom(survivor))
      finally(function()
        deleteRoom(survivor); deleteRoom(first); deleteRoom(second)
        deleteArea("RoomDBSpecDoomed")
      end)
      assert.is_true(first < second and second < survivor)

      assert.is_true(deleteArea(doomedArea))
      assert.are.equal(first, createRoomID())
    end)

    it("createRoomID rejects a minimum below one", function()
      local ok, err = createRoomID(0)
      assert.is_nil(ok)
      assert.is_string(err)
    end)
  end)

  describe("Tests moving a room between areas", function()
    it("setRoomArea takes the room out of the room list of the area it left", function()
      local mover = makeRoom(areaHome, 7, 7, 0)
      finally(function() deleteRoom(mover) end)

      assert.is_true(listHas(getAreaRooms1(areaHome), mover))
      assert.is_false(listHas(getAreaRooms1(areaAway), mover))

      assert.is_true(setRoomArea(mover, areaAway))

      assert.is_false(listHas(getAreaRooms1(areaHome), mover))
      assert.is_true(listHas(getAreaRooms1(areaAway), mover))
    end)

    it("resetRoomArea hands the room over to the default area", function()
      local mover = makeRoom(areaHome, 8, 8, 0)
      finally(function() deleteRoom(mover) end)

      assert.is_true(listHas(getAreaRooms1(areaHome), mover))
      assert.is_false(listHas(getAreaRooms1(-1), mover))

      assert.is_true(resetRoomArea(mover))

      assert.is_false(listHas(getAreaRooms1(areaHome), mover))
      assert.is_true(listHas(getAreaRooms1(-1), mover))
    end)

    it("setRoomArea to the area a room is already in leaves it where it was", function()
      -- the move drops the room from its old area before adding it to the new
      -- one, and here those are the same area's indexes
      local stayer = makeRoom(areaHome, 6, 6, 0)
      finally(function() deleteRoom(stayer) end)

      assert.is_true(setRoomArea(stayer, areaHome))

      assert.is_true(listHas(getAreaRooms1(areaHome), stayer))
      assert.are.same({stayer}, getRoomsByPosition1(areaHome, 6, 6, 0))
    end)

    it("a room leaving an area turns its exits home into exits out of that area", function()
      local mover = makeRoom(areaHome, 3, 0, 0)
      finally(function()
        setExit(rHome3, -1, "east")
        deleteRoom(mover)
      end)

      setExit(rHome3, mover, "east"); setExit(mover, rHome3, "west")
      assert.is_false(listHas(getAreaExits(areaHome), rHome3))

      assert.is_true(setRoomArea(mover, areaAway))

      assert.is_true(listHas(getAreaExits(areaHome), rHome3))
      assert.is_true(listHas(getAreaExits(areaAway), mover))
    end)

    it("deleting a room drops it from its area's exit list", function()
      local leaver = makeRoom(areaAway, 5, 5, 7)
      finally(function() deleteRoom(leaver) end)

      setExit(leaver, rHome1, "up")
      assert.is_true(listHas(getAreaExits(areaAway), leaver))

      assert.is_true(deleteRoom(leaver))
      assert.is_false(listHas(getAreaExits(areaAway), leaver))
    end)
  end)

  describe("Tests room positions within an area", function()
    it("getRoomsByPosition1 lists every room stacked on one coordinate in ID order", function()
      -- more than a pair, because an area's room set iterates a pair in ID
      -- order of its own accord and so cannot show the sorting happening
      local area = addAreaName("RoomDBSpecStack")
      local stack = {}
      finally(function()
        for _, id in ipairs(stack) do
          deleteRoom(id)
        end
        deleteArea("RoomDBSpecStack")
      end)
      for _ = 1, 4 do
        stack[#stack + 1] = makeRoom(area, 4, 4, 0)
      end

      local ascending = {}
      for index, id in ipairs(stack) do
        ascending[index] = id
      end
      table.sort(ascending)
      assert.are.same(ascending, getRoomsByPosition1(area, 4, 4, 0))
    end)

    it("a room moved by setRoomCoordinates leaves the position it was at", function()
      local area = addAreaName("RoomDBSpecMoved")
      local mover = makeRoom(area, 1, 1, 0)
      finally(function() deleteRoom(mover); deleteArea("RoomDBSpecMoved") end)

      assert.are.same({mover}, getRoomsByPosition1(area, 1, 1, 0))
      assert.is_true(setRoomCoordinates(mover, 2, 2, 3))

      assert.are.same({}, getRoomsByPosition1(area, 1, 1, 0))
      assert.are.same({mover}, getRoomsByPosition1(area, 2, 2, 3))
    end)

    it("a room moved to another area is found by position only in the new one", function()
      local mover = makeRoom(areaHome, 9, 9, 0)
      finally(function() deleteRoom(mover) end)

      assert.are.same({mover}, getRoomsByPosition1(areaHome, 9, 9, 0))
      assert.is_true(setRoomArea(mover, areaAway))

      assert.are.same({}, getRoomsByPosition1(areaHome, 9, 9, 0))
      assert.are.same({mover}, getRoomsByPosition1(areaAway, 9, 9, 0))
    end)

    it("finds the same rooms as a walk of the area's own room list", function()
      -- getRoomsByPosition reads the per-cell index the 2D map draws from, so
      -- shake that index with every kind of edit and hold it to the rooms
      local area = addAreaName("RoomDBSpecGrid")
      local made = {}
      finally(function()
        for _, id in ipairs(made) do
          deleteRoom(id)
        end
        deleteArea("RoomDBSpecGrid")
      end)
      for i = 1, 24 do
        made[#made + 1] = makeRoom(area, i % 3, i % 4, i % 2)
      end
      setRoomCoordinates(made[1], 2, 3, 1)
      setRoomCoordinates(made[2], 5, 5, 5)
      setRoomArea(made[3], areaAway)
      deleteRoom(made[4])
      -- the same id coming back somewhere else must not answer for where it was
      local reused = made[5]
      deleteRoom(reused)
      assert.is_true(addRoom(reused))
      assert.is_true(setRoomArea(reused, area))
      setRoomCoordinates(reused, 7, 7, 0)

      local expected = {}
      for _, id in ipairs(getAreaRooms1(area)) do
        local x, y, z = getRoomCoordinates(id)
        local key = x .. "," .. y .. "," .. z
        expected[key] = expected[key] or {}
        table.insert(expected[key], id)
      end
      for z = 0, 5 do
        for x = 0, 7 do
          for y = 0, 7 do
            local want = expected[x .. "," .. y .. "," .. z] or {}
            table.sort(want)
            assert.are.same(want, getRoomsByPosition1(area, x, y, z), string.format("at %d,%d,%d", x, y, z))
          end
        end
      end
    end)
  end)

  describe("Tests exits that are taken away again", function()
    it("setExit with a roomID below one removes the exit and the entrance it made", function()
      local a = makeRoom(areaHome, 10, 0, 0)
      local b = makeRoom(areaHome, 11, 0, 0)
      finally(function() deleteRoom(a); deleteRoom(b) end)

      assert.is_true(setExit(a, b, "east"))
      assert.are.equal(b, getRoomExits(a)["east"])
      assert.is_true(listHas(getAllRoomEntrances(b), a))

      assert.is_true(setExit(a, -1, "east"))

      assert.is_nil(getRoomExits(a)["east"])
      assert.is_false(listHas(getAllRoomEntrances(b), a))
    end)

    it("setting a real exit clears the stub standing in its direction", function()
      local a = makeRoom(areaHome, 12, 0, 0)
      local b = makeRoom(areaHome, 13, 0, 0)
      finally(function() deleteRoom(a); deleteRoom(b) end)

      setExitStub(a, "east", true)
      assert.are.same({4}, getExitStubs1(a))

      assert.is_true(setExit(a, b, "east"))
      assert.are.same({}, getExitStubs1(a))
    end)

    it("setExitStub refuses a direction that already has an exit", function()
      local a = makeRoom(areaHome, 14, 0, 0)
      local b = makeRoom(areaHome, 15, 0, 0)
      finally(function() deleteRoom(a); deleteRoom(b) end)

      assert.is_true(setExit(a, b, "east"))
      setExitStub(a, "east", true)
      setExitStub(a, "west", true)
      -- the free direction shows a stub arrived, so the east one being missing
      -- is the exit turning it away rather than nothing having been asked for
      assert.are.same({5}, getExitStubs1(a))
    end)

    it("setExit refuses a destination room that is not there", function()
      local a = makeRoom(areaHome, 16, 0, 0)
      finally(function() deleteRoom(a) end)

      assert.is_false(setExit(a, missingRoomId, "east"))
      assert.is_nil(getRoomExits(a)["east"])
    end)

    local function dressExit(from, to, direction, short)
      assert.is_true(setExit(from, to, direction))
      assert.is_true(setExitWeight(from, direction, 5))
      assert.is_true(setDoor(from, short, 2))
      lockExit(from, direction, true)
      assert.is_true(addCustomLine(from, {{0.5, 0.5, 0}}, short, "dot line", {1, 2, 3}, false))
      assert.is_true(hasExitLock(from, direction))
    end

    local function assertUndressed(from, short, direction)
      assert.is_nil(getExitWeights(from)[short])
      assert.is_nil(getDoors(from)[short])
      assert.is_false(hasExitLock(from, direction))
      assert.is_nil((getCustomLines1(from) or {})[short])
    end

    it("setExit with a roomID below one takes the exit's weight, door, lock and custom line with it", function()
      local a = makeRoom(areaHome, 10, 2, 0)
      local b = makeRoom(areaHome, 11, 2, 0)
      finally(function() deleteRoom(a); deleteRoom(b) end)
      dressExit(a, b, "east", "e")
      -- the control: an exit that stays
      dressExit(a, b, "west", "w")

      assert.is_true(setExit(a, -1, "east"))

      assertUndressed(a, "e", "east")
      assert.are.equal(5, getExitWeights(a)["w"])
      assert.are.equal(2, getDoors(a)["w"])
      assert.is_true(hasExitLock(a, "west"))
      -- so an exit made there again starts out bare, and can be walked
      assert.is_true(setExit(a, b, "east"))
      assertUndressed(a, "e", "east")
      assert.is_true(getPath(a, b))
    end)

    it("deleting the room an exit leads to takes the exit's weight, door, lock and custom line with it", function()
      local a = makeRoom(areaHome, 12, 2, 0)
      local gone = makeRoom(areaHome, 13, 2, 0)
      local other = makeRoom(areaHome, 14, 2, 0)
      finally(function()
        deleteRoom(a); deleteRoom(other)
        if roomExists(gone) then deleteRoom(gone) end
      end)
      dressExit(a, gone, "east", "e")
      dressExit(a, other, "west", "w")

      assert.is_true(deleteRoom(gone))

      assert.is_nil(getRoomExits(a)["east"])
      assertUndressed(a, "e", "east")
      assert.are.equal(5, getExitWeights(a)["w"])
      assert.is_true(hasExitLock(a, "west"))
    end)
  end)

  describe("Tests special exit bookkeeping", function()
    it("addSpecialExit re-points a command that is already in use", function()
      local from = makeRoom(areaHome, 17, 0, 0)
      local was = makeRoom(areaHome, 18, 0, 0)
      local now = makeRoom(areaHome, 19, 0, 0)
      finally(function() deleteRoom(from); deleteRoom(was); deleteRoom(now) end)

      assert.is_true(addSpecialExit(from, was, "portal"))
      assert.are.equal(was, getSpecialExitsSwap(from)["portal"])

      assert.is_true(addSpecialExit(from, now, "portal"))

      local exits = getSpecialExitsSwap(from)
      assert.are.equal(now, exits["portal"])
      assert.are.equal(1, countKeys(exits))
      assert.is_false(listHas(getAllRoomEntrances(was), from))
      assert.is_true(listHas(getAllRoomEntrances(now), from))
    end)

    it("removeSpecialExit takes the door, the lock and the weight the command carried", function()
      local from = makeRoom(areaHome, 20, 0, 0)
      local to = makeRoom(areaHome, 21, 0, 0)
      finally(function() deleteRoom(from); deleteRoom(to) end)

      assert.is_true(addSpecialExit(from, to, "wriggle"))
      assert.is_true(setDoor(from, "wriggle", 2))
      assert.is_true(lockSpecialExit(from, to, "wriggle", true))
      assert.is_true(setExitWeight(from, "wriggle", 9))

      assert.is_true(removeSpecialExit(from, "wriggle"))

      assert.is_nil(getDoors(from)["wriggle"])
      assert.is_nil(getExitWeights(from)["wriggle"])
      -- the lock went with the command, so putting it back leaves it open
      assert.is_true(addSpecialExit(from, to, "wriggle"))
      assert.is_false(hasSpecialExitLock(from, to, "wriggle"))
    end)

    it("clearSpecialExits takes every command's door and lock with it", function()
      local from = makeRoom(areaHome, 22, 0, 0)
      local to = makeRoom(areaHome, 23, 0, 0)
      finally(function() deleteRoom(from); deleteRoom(to) end)

      assert.is_true(addSpecialExit(from, to, "one"))
      assert.is_true(addSpecialExit(from, to, "two"))
      assert.is_true(setDoor(from, "one", 3))
      assert.is_true(lockSpecialExit(from, to, "two", true))

      clearSpecialExits(from)

      assert.are.same({}, getSpecialExitsSwap(from))
      assert.is_nil(getDoors(from)["one"])
      assert.is_true(addSpecialExit(from, to, "two"))
      assert.is_false(hasSpecialExitLock(from, to, "two"))
    end)

    it("clearSpecialExits takes every command's weight with it", function()
      local from = makeRoom(areaHome, 22, 1, 0)
      local to = makeRoom(areaHome, 23, 1, 0)
      finally(function() deleteRoom(from); deleteRoom(to) end)

      assert.is_true(addSpecialExit(from, to, "heave"))
      assert.is_true(setExitWeight(from, "heave", 8))
      assert.are.equal(8, getExitWeights(from)["heave"])
      assert.is_true(addSpecialExit(from, to, "shove"))
      assert.is_true(setExitWeight(from, "shove", 5))

      clearSpecialExits(from)

      assert.is_nil(getExitWeights(from)["heave"])
      assert.is_nil(getExitWeights(from)["shove"])
      -- a new exit that reuses the command starts out unweighted
      assert.is_true(addSpecialExit(from, to, "heave"))
      assert.is_nil(getExitWeights(from)["heave"])
    end)

    -- A door, weight and custom line on "n", which a special exit of that name shares
    local function decorateNorth(room)
      assert.is_true(setDoor(room, "n", 2))
      assert.is_true(setExitWeight(room, "n", 7))
      assert.is_true(addCustomLine(room, {{0, 0.5, 0}}, "n", "dot line", {255, 0, 0}, false))
    end

    local function assertNorthDecorated(room)
      assert.are.equal(2, getDoors(room)["n"])
      assert.are.equal(7, getExitWeights(room)["n"])
      assert.is_table(getCustomLines(room)["n"])
    end

    it("removeSpecialExit leaves the door, weight and custom line of a normal exit it is named after", function()
      local from = makeRoom(areaHome, 34, 1, 0)
      local to = makeRoom(areaHome, 35, 1, 0)
      finally(function() deleteRoom(from); deleteRoom(to) end)

      assert.is_true(setExit(from, to, "n"))
      decorateNorth(from)
      assert.is_true(addSpecialExit(from, to, "n"))

      assert.is_true(removeSpecialExit(from, "n"))

      assert.are.equal(to, getRoomExits(from)["north"])
      assertNorthDecorated(from)
    end)

    it("clearSpecialExits leaves the door, weight and custom line of a normal exit a special exit is named after", function()
      local from = makeRoom(areaHome, 29, 1, 0)
      local to = makeRoom(areaHome, 30, 1, 0)
      finally(function() deleteRoom(from); deleteRoom(to) end)

      assert.is_true(setExit(from, to, "n"))
      decorateNorth(from)
      assert.is_true(addSpecialExit(from, to, "n"))

      clearSpecialExits(from)

      assert.are.equal(to, getRoomExits(from)["north"])
      assertNorthDecorated(from)
    end)

    it("deleting the room a special exit leads to leaves the door, weight and custom line of a normal exit it is named after", function()
      local from = makeRoom(areaHome, 31, 1, 0)
      local to = makeRoom(areaHome, 32, 1, 0)
      local gone = makeRoom(areaHome, 33, 1, 0)
      finally(function()
        deleteRoom(from); deleteRoom(to)
        if roomExists(gone) then deleteRoom(gone) end
      end)

      assert.is_true(setExit(from, to, "n"))
      decorateNorth(from)
      assert.is_true(addSpecialExit(from, gone, "n"))

      assert.is_true(deleteRoom(gone))

      assert.is_nil(getSpecialExitsSwap(from)["n"])
      assertNorthDecorated(from)
    end)

    it("removeSpecialExit leaves the door of a stub it is named after", function()
      local from = makeRoom(areaHome, 36, 1, 0)
      local to = makeRoom(areaHome, 37, 1, 0)
      finally(function() deleteRoom(from); deleteRoom(to) end)

      setExitStub(from, "s", true)
      assert.is_true(setDoor(from, "s", 3))
      assert.is_true(addSpecialExit(from, to, "s"))

      assert.is_true(removeSpecialExit(from, "s"))

      assert.are.equal(3, getDoors(from)["s"])
    end)

    it("clearSpecialExits takes the room off its area's list of exits", function()
      local from = makeRoom(areaHome, 27, 1, 0)
      local stayer = makeRoom(areaHome, 28, 1, 0)
      finally(function() deleteRoom(from); deleteRoom(stayer) end)

      assert.is_true(addSpecialExit(from, rAway1, "heave"))
      -- the control: a room whose special exit out of the area is left alone
      assert.is_true(addSpecialExit(stayer, rAway1, "heave"))
      assert.is_true(listHas(getAreaExits(areaHome), from))

      clearSpecialExits(from)

      assert.is_false(listHas(getAreaExits(areaHome), from))
      assert.is_true(listHas(getAreaExits(areaHome), stayer))
    end)

    it("deleting the room a special exit leads to takes the exit's weight with it", function()
      local from = makeRoom(areaHome, 24, 1, 0)
      local gone = makeRoom(areaHome, 25, 1, 0)
      local other = makeRoom(areaHome, 26, 1, 0)
      finally(function()
        deleteRoom(from); deleteRoom(other)
        if roomExists(gone) then deleteRoom(gone) end
      end)

      assert.is_true(addSpecialExit(from, gone, "heave"))
      assert.is_true(setExitWeight(from, "heave", 8))
      -- the control: a weighted special exit to a room that stays
      assert.is_true(addSpecialExit(from, other, "shove"))
      assert.is_true(setExitWeight(from, "shove", 5))

      assert.is_true(deleteRoom(gone))

      assert.is_nil(getSpecialExitsSwap(from)["heave"])
      assert.is_nil(getExitWeights(from)["heave"])
      assert.are.equal(5, getExitWeights(from)["shove"])
      assert.is_true(addSpecialExit(from, other, "heave"))
      assert.is_nil(getExitWeights(from)["heave"])
    end)
  end)

  describe("Tests a neighbour's other exits while a room it also has a special exit to is deleted", function()
    it("does not eat a neighbour's unrelated entrance during that neighbour's special-exit cleanup", function()
      -- Deleting victim makes __removeRoom() find neighbour among the rooms
      -- entering it, then call neighbour:removeAllSpecialExitsToRoom(victim),
      -- which rebuilds every one of neighbour's entranceMap entries from
      -- scratch via updateEntranceMap() - including the unrelated one this
      -- checks survives that rebuild rather than being dropped.
      local victim = makeRoom(areaHome, 25, 0, 0)
      local neighbour = makeRoom(areaHome, 26, 0, 0)
      local elsewhere = makeRoom(areaHome, 27, 0, 0)
      finally(function()
        deleteRoom(neighbour); deleteRoom(elsewhere)
        if roomExists(victim) then deleteRoom(victim) end
      end)

      assert.is_true(addSpecialExit(neighbour, victim, "slip through"))
      assert.is_true(setExit(neighbour, elsewhere, "north"))
      assert.is_true(listHas(getAllRoomEntrances(elsewhere), neighbour))

      assert.is_true(deleteRoom(victim))

      assert.is_nil(getSpecialExitsSwap(neighbour)["slip through"])
      assert.are.equal(elsewhere, getRoomExits(neighbour)["north"])
      assert.is_true(listHas(getAllRoomEntrances(elsewhere), neighbour))
    end)
  end)

  describe("Tests room and exit weights", function()
    it("a room weight below one is clamped to one", function()
      local id = makeRoom(areaHome, 24, 0, 0)
      finally(function() deleteRoom(id) end)

      assert.is_true(setRoomWeight(id, 5))
      assert.are.equal(5, getRoomWeight(id))

      assert.is_true(setRoomWeight(id, 0))
      assert.are.equal(1, getRoomWeight(id))

      assert.is_true(setRoomWeight(id, -8))
      assert.are.equal(1, getRoomWeight(id))
    end)

    it("setExitWeight recognises an exit in each of the twelve directions", function()
      -- the room stores every direction in a member of its own and the lookup
      -- that decides whether a direction has an exit spells all twelve out, so
      -- one weight per direction is what catches a direction wired to the wrong
      -- member
      local hub = makeRoom(areaHome, 40, 0, 0)
      local far = makeRoom(areaHome, 41, 0, 0)
      finally(function() deleteRoom(hub); deleteRoom(far) end)

      local directions = {
        {"north", "n"}, {"northeast", "ne"}, {"northwest", "nw"}, {"east", "e"},
        {"west", "w"}, {"south", "s"}, {"southeast", "se"}, {"southwest", "sw"},
        {"up", "up"}, {"down", "down"}, {"in", "in"}, {"out", "out"},
      }
      for index, pair in ipairs(directions) do
        assert.is_true(setExit(hub, far, pair[1]), pair[1])
        assert.is_true(setExitWeight(hub, pair[1], index), pair[1])
      end

      local weights = getExitWeights(hub)
      for index, pair in ipairs(directions) do
        assert.are.equal(index, weights[pair[2]], pair[2])
      end
    end)

    it("an exit weight stands in for the weight of the room it leads to", function()
      -- one route only, so the cost getPath reports is the cost of these two
      -- steps rather than a choice between routes
      local start = makeRoom(areaHome, 30, 0, 0)
      local heavy = makeRoom(areaHome, 31, 0, 0)
      local goal = makeRoom(areaHome, 32, 0, 0)
      finally(function() deleteRoom(start); deleteRoom(heavy); deleteRoom(goal) end)

      setExit(start, heavy, "east")
      setExit(heavy, goal, "east")
      assert.is_true(setRoomWeight(heavy, 50))

      local ok, cost = getPath(start, goal)
      assert.is_true(ok)
      assert.are.equal(51, cost)

      assert.is_true(setExitWeight(start, "east", 3))
      ok, cost = getPath(start, goal)
      assert.is_true(ok)
      assert.are.equal(4, cost)

      -- zero drops the exit weight rather than storing it, so the room's own
      -- weight is what the step costs again
      assert.is_true(setExitWeight(start, "east", 0))
      assert.is_nil(getExitWeights(start)["e"])
      ok, cost = getPath(start, goal)
      assert.is_true(ok)
      assert.are.equal(51, cost)
    end)
  end)
end)

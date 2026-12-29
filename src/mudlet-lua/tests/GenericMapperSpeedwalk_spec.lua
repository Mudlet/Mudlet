describe("Tests that the generic mapper handles a walk to the room the player is already in", function()
  if type(map) ~= "table" or type(map.speedwalk) ~= "function" then
    it("needs the generic mapper installed", function()
      pending("the generic mapper is not installed in this profile")
    end)
    return
  end

  local areaId, hereRoom, northRoom
  local savedCurrentRoom, savedPath, savedDir, savedPlayerRoom
  local echoes, sent

  local function makeRoom(name, y)
    local id = createRoomID()
    addRoom(id)
    setRoomArea(id, areaId)
    setRoomCoordinates(id, 0, y, 0)
    setRoomName(id, name)
    return id
  end

  before_each(function()
    savedCurrentRoom = map.currentRoom
    savedPath, savedDir = _G.speedWalkPath, _G.speedWalkDir
    savedPlayerRoom = getPlayerRoom()
    areaId = addAreaName("genericMapperSpeedwalkSpec")
    hereRoom = makeRoom("Speedwalk spec start", 0)
    northRoom = makeRoom("Speedwalk spec north", 1)
    setExit(hereRoom, northRoom, "n")
    map.set("currentRoom", hereRoom)
    echoes, sent = {}, {}
    stub(map, "echo", function(text, _, err)
      echoes[#echoes + 1] = {text = text, err = err}
    end)
    stub(_G, "send", function(command)
      sent[#sent + 1] = command
    end)
  end)

  after_each(function()
    map.echo:revert()
    send:revert()
    map.set("currentRoom", savedCurrentRoom)
    _G.speedWalkPath, _G.speedWalkDir = savedPath, savedDir
    if savedPlayerRoom and roomExists(savedPlayerRoom) then
      centerview(savedPlayerRoom)
    end
    deleteArea(areaId)
  end)

  it("says the player is already there when asked to speedwalk to the current room", function()
    map.speedwalk(hereRoom)
    assert.are.equal(1, #echoes)
    assert.are.equal("You are already in that room.", echoes[1].text)
    assert.is_falsy(echoes[1].err)
    assert.are.same({}, sent)
  end)

  it("says the player is already there when a paused walk is resumed at its goal", function()
    -- Mudlet fills speedWalkPath with room IDs as strings
    _G.speedWalkPath, _G.speedWalkDir = {tostring(hereRoom)}, {"n"}
    -- what map.resumeSpeedwalk() calls
    map.speedwalk(nil)
    assert.are.same({}, _G.speedWalkPath)
    assert.are.same({}, _G.speedWalkDir)
    assert.are.equal(1, #echoes)
    assert.are.equal("You are already in that room.", echoes[1].text)
    assert.is_falsy(echoes[1].err)
    assert.are.same({}, sent)
  end)

  it("says the player is already there when gotoRoom() is asked for the player's room", function()
    -- centerview() only sets the player room once a map widget has been opened
    if not centerview(hereRoom) then
      openMapWidget("r")
      centerview(hereRoom)
    end
    gotoRoom(hereRoom)
    assert.are.equal(1, #echoes)
    assert.are.equal("You are already in that room.", echoes[1].text)
    assert.is_falsy(echoes[1].err)
    assert.are.same({}, sent)
  end)

  it("says the player is already there when asked for a path to the current room's name", function()
    map.find_path("Speedwalk spec start")
    assert.are.equal(1, #echoes)
    assert.are.equal("You are already in Speedwalk spec start.", echoes[1].text)
    assert.is_falsy(echoes[1].err)
  end)

  it("still reports no path when speedwalking to a room it cannot reach", function()
    local isolatedRoom = makeRoom("Speedwalk spec isolated", 5)
    map.speedwalk(isolatedRoom)
    assert.are.equal(1, #echoes)
    assert.are.equal("No path to chosen room found.", echoes[1].text)
    assert.is_truthy(echoes[1].err)
    assert.are.same({}, sent)
  end)

  it("still reports no path when asked for a path to a room it cannot reach", function()
    makeRoom("Speedwalk spec isolated", 5)
    map.find_path("Speedwalk spec isolated")
    assert.are.equal(1, #echoes)
    assert.are.equal("No path found to Speedwalk spec isolated.", echoes[1].text)
    assert.is_truthy(echoes[1].err)
  end)

  it("names the area when the player is in the room asked for there", function()
    map.find_path("Speedwalk spec start", "genericMapperSpeedwalkSpec")
    assert.are.equal(1, #echoes)
    assert.are.equal("You are already in Speedwalk spec start in genericMapperSpeedwalkSpec.", echoes[1].text)
    assert.is_falsy(echoes[1].err)
  end)

  it("does not say the player is already there when the room asked for is in another area", function()
    local otherArea = addAreaName("genericMapperSpeedwalkSpecOther")
    local ok, err = pcall(function()
      local otherRoom = createRoomID()
      addRoom(otherRoom)
      setRoomArea(otherRoom, otherArea)
      setRoomName(otherRoom, "Speedwalk spec start")
      map.find_path("Speedwalk spec start", "genericMapperSpeedwalkSpecOther")
    end)
    deleteArea(otherArea)
    assert(ok, err)
    assert.are.equal(1, #echoes)
    assert.are.equal("No path found to Speedwalk spec start in genericMapperSpeedwalkSpecOther.", echoes[1].text)
    assert.is_truthy(echoes[1].err)
  end)

  it("still reports no path for a custom speedwalk to another room", function()
    _G.mudlet = _G.mudlet or {}
    local savedCustom, savedTo = mudlet.custom_speedwalk, _G.speedWalkTo
    mudlet.custom_speedwalk, _G.speedWalkTo = true, northRoom
    _G.speedWalkPath, _G.speedWalkDir = {}, {}
    local ok, err = pcall(doSpeedWalk)
    mudlet.custom_speedwalk, _G.speedWalkTo = savedCustom, savedTo
    assert(ok, err)
    assert.are.equal(1, #echoes)
    assert.are.equal("No path to chosen room found.", echoes[1].text)
    assert.is_truthy(echoes[1].err)
    assert.are.same({}, sent)
  end)

  it("says the player is already there for a custom speedwalk to the current room", function()
    _G.mudlet = _G.mudlet or {}
    local savedCustom, savedTo = mudlet.custom_speedwalk, _G.speedWalkTo
    mudlet.custom_speedwalk, _G.speedWalkTo = true, hereRoom
    _G.speedWalkPath, _G.speedWalkDir = {}, {}
    local ok, err = pcall(doSpeedWalk)
    mudlet.custom_speedwalk, _G.speedWalkTo = savedCustom, savedTo
    assert(ok, err)
    assert.are.equal(1, #echoes)
    assert.are.equal("You are already in that room.", echoes[1].text)
    assert.is_falsy(echoes[1].err)
  end)

  it("still gives the path to another room", function()
    map.find_path("Speedwalk spec north")
    assert.are.equal(1, #echoes)
    assert.are.equal("Path to Speedwalk spec north: n", echoes[1].text)
  end)

  it("still returns no tables for the current room when a script asks for them", function()
    local path, dirs = map.find_path("Speedwalk spec start", nil, true)
    assert.is_nil(path)
    assert.is_nil(dirs)
    assert.are.same({}, echoes)
  end)
end)

describe("Tests that the generic mapper's speedwalk controls act only on a walk under way", function()
  if type(map) ~= "table" or type(map.stopSpeedwalk) ~= "function" then
    it("needs the generic mapper installed", function()
      pending("the generic mapper is not installed in this profile")
    end)
    return
  end

  local walkEvents = {"sysSpeedwalkFinished", "sysSpeedwalkPaused", "sysSpeedwalkResumed", "sysSpeedwalkStopped"}
  local areaId, startRoom, middleRoom, endRoom
  local savedCurrentRoom, savedPath, savedDir, savedWait, savedDelay, savedTranslation
  local echoes, sent, raised, handlerIds

  local function makeRoom(x)
    local id = createRoomID()
    addRoom(id)
    setRoomArea(id, areaId)
    setRoomCoordinates(id, x, 0, 0)
    return id
  end

  local function echoed(text)
    for _, echo in ipairs(echoes) do
      if echo == text then
        return true
      end
    end
    return false
  end

  before_each(function()
    savedCurrentRoom = map.currentRoom
    savedPath, savedDir = _G.speedWalkPath, _G.speedWalkDir
    savedWait, savedDelay = map.configs.speedwalk_wait, map.configs.speedwalk_delay
    savedTranslation = map.configs.use_translation
    map.configs.use_translation = false
    areaId = addAreaName("genericMapperSpeedwalkControlsSpec")
    startRoom, middleRoom, endRoom = makeRoom(0), makeRoom(1), makeRoom(2)
    setExit(startRoom, middleRoom, "e")
    setExit(middleRoom, endRoom, "e")
    map.set("currentRoom", startRoom)
    echoes, sent, raised, handlerIds = {}, {}, {}, {}
    stub(map, "echo", function(text)
      echoes[#echoes + 1] = text
    end)
    stub(_G, "send", function(command)
      sent[#sent + 1] = command
    end)
    -- a walk an earlier spec left behind would answer for the one under test
    map.stopSpeedwalk()
    echoes = {}
    for _, name in ipairs(walkEvents) do
      handlerIds[#handlerIds + 1] = registerAnonymousEventHandler(name, function(event)
        raised[#raised + 1] = event
      end)
    end
  end)

  after_each(function()
    for _, id in ipairs(handlerIds) do
      killAnonymousEventHandler(id)
    end
    map.stopSpeedwalk()
    map.echo:revert()
    send:revert()
    map.configs.speedwalk_wait, map.configs.speedwalk_delay = savedWait, savedDelay
    map.configs.use_translation = savedTranslation
    map.set("currentRoom", savedCurrentRoom)
    _G.speedWalkPath, _G.speedWalkDir = savedPath, savedDir
    deleteArea(areaId)
  end)

  for _, name in ipairs({"pauseSpeedwalk", "resumeSpeedwalk", "stopSpeedwalk"}) do
    it("says nothing is walking when map." .. name .. "() is called before any getPath()", function()
      _G.speedWalkPath, _G.speedWalkDir = nil, nil
      local ok, err = pcall(map[name])
      assert(ok, err)
      assert.are.same({"Not currently speedwalking."}, echoes)
      assert.are.same({}, raised)
    end)

    it("says nothing is walking when map." .. name .. "() is called after a walk that sent every step at once", function()
      map.configs.speedwalk_wait, map.configs.speedwalk_delay = false, 0
      map.speedwalk(endRoom)
      assert.are.same({"e", "e"}, sent)
      assert.are.same({"sysSpeedwalkFinished"}, raised)
      raised, echoes = {}, {}
      map[name]()
      assert.are.same({"Not currently speedwalking."}, echoes)
      assert.are.same({}, raised)
    end)
  end

  it("leaves a path another script looked up alone when nothing is walking", function()
    assert.is_true(getPath(startRoom, endRoom))
    map.stopSpeedwalk()
    assert.are.same({"Not currently speedwalking."}, echoes)
    assert.are.same({}, raised)
    assert.are.same({"e", "e"}, _G.speedWalkDir)
  end)

  it("still pauses and stops a walk that goes a step at a time", function()
    map.configs.speedwalk_wait, map.configs.speedwalk_delay = true, 0
    map.speedwalk(endRoom)
    assert.are.same({"e"}, sent)
    map.pauseSpeedwalk()
    assert.are.same({"sysSpeedwalkPaused"}, raised)
    assert.is_true(echoed("Speedwalking paused."))
    map.stopSpeedwalk()
    assert.are.same({"sysSpeedwalkPaused", "sysSpeedwalkStopped"}, raised)
    assert.is_true(echoed("Speedwalking stopped."))
  end)

  it("still resumes a paused walk", function()
    map.configs.speedwalk_wait, map.configs.speedwalk_delay = true, 0
    map.speedwalk(endRoom)
    map.pauseSpeedwalk()
    stub(map, "find_me")
    -- the walk on is deferred to a timer that would outlive the test's rooms
    stub(_G, "tempTimer")
    local ok, err = pcall(map.resumeSpeedwalk)
    tempTimer:revert()
    map.find_me:revert()
    assert(ok, err)
    assert.are.same({"sysSpeedwalkPaused", "sysSpeedwalkResumed"}, raised)
    assert.is_true(echoed("Speedwalking resumed."))
  end)
end)

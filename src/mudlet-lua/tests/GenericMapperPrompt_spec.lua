describe("Tests that the generic mapper finds a game's prompt", function()
  local function upvalue(fn, name)
    local index = 1
    while true do
      local upvalueName, value = debug.getupvalue(fn, index)
      if not upvalueName then
        return nil
      end
      if upvalueName == name then
        return value, index
      end
      index = index + 1
    end
  end

  if type(map) ~= "table" or type(map.eventHandler) ~= "function" then
    it("needs the generic mapper installed", function()
      pending("the generic mapper is not installed in this profile")
    end)
    return
  end

  local grabLine = upvalue(map.eventHandler, "grab_line")
  local mapperState = {"mapping", "currentRoom", "currentArea", "currentName", "currentExits", "prevRoom", "prevName", "prevExits"}
  local saved, savedPrompt, savedPatterns, savedDefaultPatterns, dockWasShowing, savedCreateMapper

  local function forgetPartialPromptWarning()
    local _, index = upvalue(grabLine, "partial_prompt_warned")
    debug.setupvalue(grabLine, index, nil)
  end

  local function matchingPattern(text)
    for _, pattern in ipairs(map.defaults.prompt_test_patterns) do
      if text:match(pattern) then
        return pattern
      end
    end
  end

  -- prompts with hp/mp labels make the base UI dock itself and embed a mapper, which would
  -- leave the main console narrower and an unclosable map for every later spec
  setup(function()
    dockWasShowing = BaseUI ~= nil and BaseUI.container ~= nil and not BaseUI.container.hidden
    if BaseUI then
      savedCreateMapper = BaseUI.createMapper
      BaseUI.createMapper = function() end
    end
  end)

  teardown(function()
    if BaseUI then
      BaseUI.createMapper = savedCreateMapper
    end
    if BaseUI and not dockWasShowing and BaseUI.container and not BaseUI.container.hidden then
      BaseUI.container:hide()
      BaseUI.container:adjustBorder()
    end
  end)

  before_each(function()
    saved = {}
    for _, key in ipairs(mapperState) do
      saved[key] = map[key]
    end
    savedPrompt = map.save.prompt_pattern[map.character]
    -- without a saved config the mapper's list is the defaults table itself
    savedPatterns = map.configs.prompt_test_patterns
    savedDefaultPatterns = map.defaults.prompt_test_patterns
    map.defaults.prompt_test_patterns = {unpack(savedDefaultPatterns)}
    map.configs.prompt_test_patterns = {unpack(savedPatterns)}
    -- the mapper saves its configs to the profile, which would outlive the spec
    stub(table, "save")
    map.set("mapping", false)
    map.set("currentRoom", nil)
    map.set("currentName", nil)
    map.set("currentExits", nil)
    map.save.prompt_pattern[map.character] = nil
    forgetPartialPromptWarning()
  end)

  after_each(function()
    for _, key in ipairs(mapperState) do
      map.set(key, saved[key])
    end
    map.save.prompt_pattern[map.character] = savedPrompt
    map.configs.prompt_test_patterns = savedPatterns
    map.defaults.prompt_test_patterns = savedDefaultPatterns
    table.save:revert()
    forgetPartialPromptWarning()
  end)

  describe("the patterns 'find prompt' tries", function()
    local prompts = {
      "100hp 50mp >", "100hp 50mp>", "100hp 50mp 30mv >", "100h, 50m, 30mv >", "100H 50M 30V >",
      "100/100hp 50/50mp >", "100/100hp 50/50mn 30/30mv 0tnl >", "(100hp) (50mp) >", "100hp|50mp >",
      "H:100 M:50 >", "H:100/100 M:50/50 V:30/30 >", "hp 100 mp 50 >", "HP 100/100 SP 50/50 >",
      "Health: 100 Mana: 50 >", "Hp: 100(100) Mana: 50(50) >", "HP:100 MP:50 MV:30>",
      "<100hp 50mp>", "<100hp 100m 100mv> ", "[100/100hp 50/50mn 30/30mv 0qt 0tnl] >", "> ", "100hp>",
    }
    for _, prompt in ipairs(prompts) do
      it(string.format("match the whole of the prompt %q", prompt), function()
        local pattern = matchingPattern(prompt)
        assert.is_truthy(pattern, "no pattern matched")
        assert.are.equal("", string.trim((prompt:gsub(pattern, "", 1))))
      end)
    end

    -- the first patterns predate these and match some, such as "[ Exits: north ]", already
    local addedPatterns = {select(6, unpack(map.defaults.prompt_test_patterns))}
    local notPrompts = {
      "The Town Square", "Obvious exits: north, east.", "100 Main Street", "3rd Floor Landing",
      "Room 101", "Floor 2 > Lobby", "Level 3, Room 12", "A guard says: Move along > now",
      "You see 3 coins and 2 swords here.", "There are 2 exits: north and south", "You have 100 gold coins.",
      "Gate 4 - North Wall", "Score: 100 Rank: 5", "Sector 7G, Platform 9 3/4", "52/52 52/52Du står vid sjön.",
    }
    for _, text in ipairs(notPrompts) do
      it(string.format("do not take %q for a prompt", text), function()
        assert.is_true(#addedPatterns > 0)
        for _, pattern in ipairs(addedPatterns) do
          assert.is_nil(text:match(pattern), pattern)
        end
      end)
    end
  end)

  it("finds a bare hp and mp prompt when asked to", function()
    stub(_G, "send")
    stub(_G, "tempTimer")
    finally(function()
      send:revert()
      tempTimer:revert()
    end)
    map.find_prompt()
    feedTriggers("\n100hp 50mp >\n")
    assert.is_truthy(map.save.prompt_pattern[map.character], "no prompt pattern was set")
    assert.are.equal("", string.trim(("100hp 50mp >"):gsub(map.save.prompt_pattern[map.character], "", 1)))
  end)

  describe("with a pattern that matches only part of the prompt", function()
    local room = "\nThe Town Square\nA quiet square with a fountain.\nObvious exits: north, south\n100hp 50mp >\n"

    before_each(function()
      map.make_prompt_pattern("%d+hp")
    end)

    it("does not take the rest of the prompt for the room name", function()
      feedTriggers("\n100hp 50mp >\n" .. room)
      assert.are.equal("The Town Square", map.currentName)
      local exits = {unpack(map.currentExits)}
      table.sort(exits)
      assert.are.same({"north", "south"}, exits)
    end)

    it("does not take the rest of a prompt seen before the pattern was set for the room name", function()
      map.save.prompt_pattern[map.character] = "^%d+hp %d+mp >"
      feedTriggers("\n100hp 50mp >\n")
      map.make_prompt_pattern("%d+hp")
      feedTriggers(room)
      assert.are.equal("The Town Square", map.currentName)
    end)

    it("warns once that the pattern needs to cover the whole prompt", function()
      local echoes = {}
      local echo = spy.new(function(what) echoes[#echoes + 1] = what end)
      local realEcho = map.echo
      map.echo = echo
      finally(function() map.echo = realEcho end)
      feedTriggers("\n100hp 50mp >\n" .. room)
      local warnings = 0
      for _, what in ipairs(echoes) do
        if tostring(what):find("only matches part of the prompt", 1, true) then
          warnings = warnings + 1
          assert.truthy(what:find("50mp >", 1, true), what)
          assert.truthy(what:find("map prompt ^%d+hp.*>", 1, true), what)
        end
      end
      assert.are.equal(1, warnings)
    end)
  end)

  it("reads a room name the game puts on the prompt line", function()
    map.make_prompt_pattern("%d+hp %d+mp >")
    feedTriggers("\n100hp 50mp >The Town Square\nA quiet square with a fountain.\nObvious exits: north, south\n")
    assert.are.equal("The Town Square", map.currentName)
  end)

  describe("'map config prompt_test_patterns'", function()
    it("adds a pattern that is not in the list", function()
      local count = #map.configs.prompt_test_patterns
      map.setConfigs("prompt_test_patterns", "^HP%d+")
      assert.are.equal(count + 1, #map.configs.prompt_test_patterns)
      assert.are.equal("^HP%d+", map.configs.prompt_test_patterns[count + 1])
    end)

    it("removes a pattern that is already in the list", function()
      map.setConfigs("prompt_test_patterns", "^HP%d+")
      local count = #map.configs.prompt_test_patterns
      map.setConfigs("prompt_test_patterns", "^HP%d+")
      assert.are.equal(count - 1, #map.configs.prompt_test_patterns)
      assert.is_nil(table.index_of(map.configs.prompt_test_patterns, "^HP%d+"))
    end)
  end)
end)

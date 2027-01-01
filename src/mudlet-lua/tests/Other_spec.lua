describe("Tests Other.lua functions", function()

  describe("Tests the functionality of sendAll", function()
    -- sendAll and the speedwalk family below drive the real send() function.
    -- Offline (the self-test profile is not connected) send() is a no-op on the
    -- wire, so we spy on the real function (pass-through) rather than replacing
    -- it with a mock, and assert the actual dispatch it performs.

    it("should send one command if it is only given one parameter", function()
      local send = spy.on(_G, "send")
      sendAll("look")
      assert.spy(send).was.called(1)
      assert.spy(send).was.called_with("look", true)
      send:revert()
    end)

    it("should send multiple commands when given multiple string parameters", function()
      local send = spy.on(_G, "send")
      local commands = {
        "get gold from pouch",
        "buy potion",
        "put gold in pouch"
      }
      sendAll(unpack(commands))
      assert.spy(send).was.called(#commands)
      for _,command in ipairs(commands) do
        assert.spy(send).was.called_with(command, true)
      end
      send:revert()
    end)

    it("should pass along a final boolean argument of false to all sends", function()
      local send = spy.on(_G, "send")
      sendAll("get gold from pouch", "buy potion", "put gold in pouch", false)
      assert.spy(send).was.called(3)
      assert.spy(send).was.called_with("get gold from pouch", false)
      assert.spy(send).was.called_with("buy potion", false)
      assert.spy(send).was.called_with("put gold in pouch", false)
      send:revert()
    end)

    it("should pass along a final boolean argument of true to all sends", function()
      local send = spy.on(_G, "send")
      sendAll("get gold from pouch", "buy potion", "put gold in pouch", true)
      assert.spy(send).was.called(3)
      assert.spy(send).was.called_with("get gold from pouch", true)
      assert.spy(send).was.called_with("buy potion", true)
      assert.spy(send).was.called_with("put gold in pouch", true)
      send:revert()
    end)

    it("schedules a tempTimer per command instead of sending when the first argument is a delay", function()
      local send = spy.on(_G, "send")
      -- Wrap the real tempTimer (pass-through) purely to capture the ids it
      -- returns so we can cancel the scheduled timers; sendAll discards them.
      local scheduledIds = {}
      local realTempTimer = _G.tempTimer
      _G.tempTimer = function(...)
        local id = realTempTimer(...)
        scheduledIds[#scheduledIds + 1] = id
        return id
      end
      finally(function()
        _G.tempTimer = realTempTimer
        for _, id in ipairs(scheduledIds) do
          pcall(killTimer, id)
        end
        send:revert()
      end)

      sendAll(5, "north", "south")
      assert.spy(send).was_not_called()
      assert.equals(2, #scheduledIds)
    end)
  end)

  describe("Tests the functionality of sendCmdLine", function()
    -- sendCmdLine sets the active command line's text (no wire traffic to
    -- observe offline), which is readable back with getCmdLine. We clear the
    -- command line afterwards so no text is left behind.
    after_each(function()
      pcall(clearCmdLine)
    end)

    it("sets the command line text and returns true", function()
      assert.is_true(sendCmdLine("look"))
      assert.equals("look", getCmdLine())
    end)

    it("errors when given no argument", function()
      assert.has_error(function() sendCmdLine() end)
    end)

    it("errors when the argument is not a string", function()
      assert.has_error(function() sendCmdLine({}) end)
    end)
  end)

  describe("Tests the functionality of permGroup", function()
    -- permGroup creates *permanent* items, which have no public removal API and
    -- are written to disk when the profile saves. To verify the real dispatch
    -- and the documented default arguments without polluting the profile we use
    -- a parent that does not exist: each underlying perm* function marshals its
    -- arguments and then fails at the parent lookup before creating anything.
    local nonexistentParent = "permGroupSpecNonexistentParent"

    describe("dispatches to the correct underlying function with the documented defaults", function()
      -- A nonexistent parent lets us drive the real dispatch without polluting the
      -- profile: each perm* marshals its arguments and then raises at the parent
      -- lookup before creating anything. The spy is reverted immediately after the
      -- call (its recorded history survives revert) so cleanup happens even against
      -- the old raising code. Each test also confirms the failure surfaces as a
      -- false return rather than a raise.
      it("uses permTimer(name, parent, 0, '') for timers", function()
        local permTimer = spy.on(_G, "permTimer")
        local ok, created = pcall(permGroup, "permGroupSpecTimer", "timer", nonexistentParent)
        permTimer:revert()
        assert.spy(permTimer).was.called_with("permGroupSpecTimer", nonexistentParent, 0, "")
        assert.is_true(ok)
        assert.is_false(created)
      end)

      it("uses permSubstringTrigger(name, parent, {}, '') for triggers", function()
        local permSubstringTrigger = spy.on(_G, "permSubstringTrigger")
        local ok, created = pcall(permGroup, "permGroupSpecTrigger", "trigger", nonexistentParent)
        permSubstringTrigger:revert()
        assert.spy(permSubstringTrigger).was.called_with("permGroupSpecTrigger", nonexistentParent, {}, "")
        assert.is_true(ok)
        assert.is_false(created)
      end)

      it("uses permAlias(name, parent, '', '') for aliases", function()
        local permAlias = spy.on(_G, "permAlias")
        local ok, created = pcall(permGroup, "permGroupSpecAlias", "alias", nonexistentParent)
        permAlias:revert()
        assert.spy(permAlias).was.called_with("permGroupSpecAlias", nonexistentParent, "", "")
        assert.is_true(ok)
        assert.is_false(created)
      end)

      it("uses permKey(name, parent, -1, '') for keys", function()
        local permKey = spy.on(_G, "permKey")
        local ok, created = pcall(permGroup, "permGroupSpecKey", "key", nonexistentParent)
        permKey:revert()
        assert.spy(permKey).was.called_with("permGroupSpecKey", nonexistentParent, -1, "")
        assert.is_true(ok)
        assert.is_false(created)
      end)

      it("uses permScript(name, parent, '', '') for scripts", function()
        local permScript = spy.on(_G, "permScript")
        local ok, created = pcall(permGroup, "permGroupSpecScript", "script", nonexistentParent)
        permScript:revert()
        assert.spy(permScript).was.called_with("permGroupSpecScript", nonexistentParent, "", "")
        assert.is_true(ok)
        assert.is_false(created)
      end)

      it("defaults a missing parent to the top level", function()
        -- The documented two-argument form permGroup(name, type) turns a missing
        -- parent into "", which makes the underlying perm* succeed and create a
        -- real top-level item; stub it so nothing is written to the profile.
        local permTimer = stub(_G, "permTimer", 42)
        local created = permGroup("permGroupSpecDefaultParent", "timer")
        permTimer:revert()
        assert.stub(permTimer).was.called_with("permGroupSpecDefaultParent", "", 0, "")
        assert.is_true(created)
      end)
    end)

    describe("the state a new group is created in", function()
      -- What a group arrives as is not visible through a spy, so these need real
      -- items, and what they pin is the state *creation* leaves a group in. Lua
      -- cannot delete a permanent item, so take the first name no earlier run
      -- has used rather than reusing what one left behind: a group this build
      -- never made would be reporting the state some earlier build created it
      -- in, and an already-correct leftover would cover for creation code that
      -- had since broken. permGroup spells the key type "key" where exists()
      -- and isActive() spell it "keybind".
      --
      -- The search runs as far as it needs to: giving up would mean asserting
      -- over an old item or skipping the check, both of which leave this green
      -- while testing nothing. The bound only stops a broken exists() spinning
      -- forever, and reaching it raises rather than skips.
      local searchLimit = 100000

      local function group(groupType, itemType)
        local stem = "permGroupSpecState" .. groupType
        for index = 1, searchLimit do
          local name = ("%s%d"):format(stem, index)
          if exists(name, itemType) == 0 then
            assert.is_true(permGroup(name, groupType), "could not create the " .. groupType .. " group")
            return name
          end
        end
        error(("no free \"%s\" name in this profile after %d tries"):format(stem, searchLimit))
      end

      it("creates trigger groups enabled", function()
        assert.are.equal(1, isActive(group("trigger", "trigger"), "trigger"))
      end)

      it("creates alias groups enabled", function()
        assert.are.equal(1, isActive(group("alias", "alias"), "alias"))
      end)

      it("creates key groups enabled", function()
        assert.are.equal(1, isActive(group("key", "keybind"), "keybind"))
      end)

      -- permTimer() and permScript() create every item disabled, group or not,
      -- and permGroup() is documented as passing that on rather than papering
      -- over it: a timer group that started itself would fire whatever is put
      -- in it before the script that fills it has finished
      it("creates timer groups disabled", function()
        assert.are.equal(0, isActive(group("timer", "timer"), "timer"))
      end)

      it("creates script groups disabled", function()
        assert.are.equal(0, isActive(group("script", "script"), "script"))
      end)
    end)

    describe("reports failure instead of raising when creation fails", function()
      -- #9545: group_creation_functions checked `perm*(...) == -1`, but the perm*
      -- bindings raise a Lua error on failure (for example a missing parent)
      -- rather than returning -1, so permGroup could never honour its documented
      -- false-on-failure contract. It now pcalls the creation and returns false
      -- plus the underlying error message.
      it("returns false when the parent group does not exist", function()
        local created = permGroup("permGroupSpecOrphan", "timer", nonexistentParent)
        assert.is_false(created)
      end)

      it("returns the underlying error message alongside false", function()
        local created, err = permGroup("permGroupSpecOrphan", "timer", nonexistentParent)
        assert.is_false(created)
        assert.is_string(err)
        -- pin that the real underlying error (which names the missing parent)
        -- propagated, rather than coupling to any particular phrasing
        assert.is_truthy(err:find(nonexistentParent, 1, true))
      end)
    end)

    describe("reports success", function()
      -- Stub the underlying binding so no real permanent item is created (which
      -- would pollute the profile). A successful perm* returns an item id, and
      -- permGroup must surface that as a boolean true. Revert before asserting so
      -- the stub can never leak into later tests.
      it("returns true when the underlying creation succeeds", function()
        local permTimer = stub(_G, "permTimer", 42)
        local created = permGroup("permGroupSpecSuccess", "timer", "irrelevantParent")
        permTimer:revert()
        assert.stub(permTimer).was.called_with("permGroupSpecSuccess", "irrelevantParent", 0, "")
        assert.is_true(created)
      end)
    end)

    describe("error handling", function()
      it("should raise an error if name is not a string", function()
        assert.has_error(function()
          permGroup(123, "timer")
        end, "permGroup: need a name for the new thing")
      end)

      it("should raise an error if name is nil", function()
        assert.has_error(function()
          permGroup(nil, "timer")
        end, "permGroup: need a name for the new thing")
      end)

      it("should raise an error if itemtype is invalid", function()
        assert.has_error(function()
          permGroup("TestName", "invalid_type")
        end, "permGroup: invalid_type isn't a valid type")
      end)

      it("should raise an error if itemtype is nil", function()
        assert.has_error(function()
          permGroup("TestName", nil)
        end, "permGroup: nil isn't a valid type")
      end)
    end)
  end)

  describe("Tests the functionality of io.exists", function()
    it("should return true if the item exists", function()
      local item = getMudletHomeDir()
      assert.is_true(io.exists(item))
    end)

    it("should return false if the item does not exist", function()
      local item = getMudletHomeDir() .. math.random(10000)
      assert.is_false(io.exists(item))
    end)
  end)

  describe("Tests the functionality of xor", function()
    it("should return true if a is false and b is true", function()
      assert.is_true(xor(true, false))
    end)

    it("should return true if a is true and b is false", function()
      assert.is_true(xor(false,true))
    end)

    it("should return false if a is true and b is true", function()
      assert.is_false(xor(true, true))
    end)

    it("should return false if a is false and b is false", function()
      assert.is_false(xor(false, false))
    end)
  end)

  describe("Tests the functionality of speedwalking", function()
    -- speedwalk with no delay dispatches synchronously through the real send();
    -- the delayed form is covered by an immediate-contract test below and the
    -- speedwalk state machine (stop/pause/resume) has its own describe block.

    after_each(function()
      -- if the delayed-walk test's assertion fails before it cleans up, cancel
      -- the scheduled timer chain so it cannot fire during later tests
      pcall(stopSpeedwalk)
    end)

    it("Tests basic speedwalk() with chained directions", function()
      local send = spy.on(_G, "send")

      -- Will walk 16 times down, once southeast, once up. All in immediate succession.
      speedwalk('16d1se1u')
      assert.spy(send).was.called(18)
      assert.spy(send).was.called_with("d", true)
      assert.spy(send).was.called_with("se", true)
      assert.spy(send).was.called_with("u", true)
      assert.spy(send).was_not_called_with("e", true)
      send:revert()
    end)

    it("Tests basic speedwalk() with commas as separators", function()
      local send = spy.on(_G, "send")

      -- Will walk twice northeast, thrice east, twice north, once east. All in immediate succession.
      speedwalk('2ne,3e,2n,e')
      assert.spy(send).was.called(8)
      assert.spy(send).was.called_with("ne", true)
      assert.spy(send).was.called_with("e", true)
      assert.spy(send).was.called_with("n", true)
      send:revert()
    end)

    it("tests reverse speedwalk", function()
      local send = spy.on(_G, "send")

      speedwalk("5sw - 3s - 2n - w", true)
      -- Will walk backwards: east, twice south, thrice north, five times northeast. All in immediate succession.
      assert.spy(send).was.called(11)
      assert.spy(send).was.called_with("ne", true)
      assert.spy(send).was.called_with("n", true)
      assert.spy(send).was.called_with("s", true)
      assert.spy(send).was.called_with("e", true)
      assert.spy(send).was_not_called_with("w", true)
      send:revert()
    end)

    it("splits directions written without separators into one step each", function()
      local sent = {}
      local send = stub(_G, "send", function(command) sent[#sent + 1] = command end)
      finally(function() send:revert() end)

      speedwalk("nneeu")
      assert.are.same({"n", "ne", "e", "u"}, sent)

      sent = {}
      speedwalk("nneeu", true)
      assert.are.same({"d", "w", "sw", "s"}, sent)

      sent = {}
      speedwalk("2in, nout, 10e", true)
      assert.are.same({"w", "w", "w", "w", "w", "w", "w", "w", "w", "w", "in", "s", "out", "out"}, sent)

      sent = {}
      speedwalk("eewwen")
      assert.are.same({"e", "e", "w", "w", "e", "n"}, sent)

      sent = {}
      speedwalk("nu")
      assert.are.same({"n", "u"}, sent)

      sent = {}
      speedwalk("nu", true)
      assert.are.same({"d", "s"}, sent)
    end)

    it("walks each of the twelve directions back the opposite way", function()
      local sent = {}
      local send = stub(_G, "send", function(command) sent[#sent + 1] = command end)
      finally(function() send:revert() end)

      speedwalk("n, ne, e, se, s, sw, w, nw, u, d, in, out", true)
      assert.are.same({"in", "out", "u", "d", "se", "e", "ne", "n", "nw", "w", "sw", "s"}, sent)
    end)

    it("dispatches only the first step synchronously when a delay is given", function()
      local send = spy.on(_G, "send")

      -- With a delay the remaining steps are scheduled on tempTimers;
      -- only the first step happens synchronously.
      speedwalk("3w, 2ne, w, u", true, 1.25)
      assert.spy(send).was.called(1)

      -- Cancel the scheduled continuation so it does not fire during later tests.
      local stopped = stopSpeedwalk()
      assert.is_true(stopped)
      send:revert()
    end)
  end)

  describe("Tests the speedwalk state machine", function()
    -- stopSpeedwalk/pauseSpeedwalk/resumeSpeedwalk drive a shared upvalue state
    -- machine and raise sys* events (raiseEvent dispatches synchronously in
    -- process). We start a delayed speedwalk to enter the running state, then
    -- assert the control functions' return contracts and events without sleeps.

    after_each(function()
      -- stops a running or paused walk, so none survives into the next test
      pcall(stopSpeedwalk)
    end)

    it("stopSpeedwalk returns nil and a message when nothing is walking", function()
      local ok, err = stopSpeedwalk()
      assert.is_nil(ok)
      assert.equals("stopSpeedwalk(): no active speedwalk found", err)
    end)

    it("pauseSpeedwalk returns nil and a message when nothing is walking", function()
      local ok, err = pauseSpeedwalk()
      assert.is_nil(ok)
      assert.equals("pauseSpeedwalk(): no active speedwalk found", err)
    end)

    it("resumeSpeedwalk refuses to resume when there is no walklist", function()
      local ok, err = resumeSpeedwalk()
      assert.is_nil(ok)
      assert.equals("resumeSpeedwalk(): attempted to resume a speedwalk but no active speedwalk found", err)
    end)

    it("raises sysSpeedwalkStarted when a walk begins", function()
      local started = false
      local handler = registerAnonymousEventHandler("sysSpeedwalkStarted", function() started = true end)
      finally(function() killAnonymousEventHandler(handler) end)
      speedwalk("2n", false, 1)
      assert.is_true(started)
    end)

    it("raises sysSpeedwalkStopped when a running walk is stopped", function()
      local stopped = false
      local handler = registerAnonymousEventHandler("sysSpeedwalkStopped", function() stopped = true end)
      finally(function() killAnonymousEventHandler(handler) end)
      speedwalk("2n1e", false, 1)
      assert.is_true(stopSpeedwalk())
      assert.is_true(stopped)
    end)

    it("pause then resume raises the paused and resumed events, resuming dispatches the next step", function()
      local paused, resumed = false, false
      local hPause = registerAnonymousEventHandler("sysSpeedwalkPaused", function() paused = true end)
      local hResume = registerAnonymousEventHandler("sysSpeedwalkResumed", function() resumed = true end)
      finally(function()
        killAnonymousEventHandler(hPause)
        killAnonymousEventHandler(hResume)
      end)

      speedwalk("2n1e", false, 1)
      assert.is_true(pauseSpeedwalk())
      assert.is_true(paused)

      -- resuming sends the next queued step synchronously before re-scheduling
      local send = spy.on(_G, "send")
      finally(function() send:revert() end)
      assert.is_true(resumeSpeedwalk())
      assert.is_true(resumed)
      assert.spy(send).was.called(1)
    end)

    it("pauseSpeedwalk a second time returns nil and a message", function()
      speedwalk("2n1e", false, 1)
      assert.is_true(pauseSpeedwalk())
      local ok, err = pauseSpeedwalk()
      assert.is_nil(ok)
      assert.equals("pauseSpeedwalk(): no active speedwalk found", err)
    end)

    it("resumeSpeedwalk refuses to resume an already running speedwalk", function()
      speedwalk("2n1e", false, 1)
      local ok, err = resumeSpeedwalk()
      assert.is_nil(ok)
      assert.equals("resumeSpeedwalk(): attempted to resume an already running speedwalk", err)
    end)
  end)

  describe("Tests the events a speedwalk raises over its whole life", function()
    local speedwalkEvents = {"sysSpeedwalkStarted", "sysSpeedwalkFinished", "sysSpeedwalkPaused", "sysSpeedwalkResumed", "sysSpeedwalkStopped"}
    local seen, handlers, sent
    local realSend

    -- runs fn from the first sysDataSendRequest the given step raises, once
    local function onStep(step, fn)
      local steps = 0
      handlers[#handlers + 1] = registerAnonymousEventHandler("sysDataSendRequest", function()
        steps = steps + 1
        if steps == step then
          fn()
        end
      end)
    end

    -- runs fn from the first time eventName is raised, once
    local function onceOn(eventName, fn)
      local handled = false
      handlers[#handlers + 1] = registerAnonymousEventHandler(eventName, function()
        if not handled then
          handled = true
          fn()
        end
      end)
    end

    before_each(function()
      seen, handlers, sent = {}, {}, {}
      for _, eventName in ipairs(speedwalkEvents) do
        handlers[#handlers + 1] = registerAnonymousEventHandler(eventName, function(event) seen[#seen + 1] = event end)
      end
      realSend = _G.send
      _G.send = function(command, show) sent[#sent + 1] = command; return realSend(command, show) end
    end)

    after_each(function()
      _G.send = realSend
      for _, handler in ipairs(handlers) do
        killAnonymousEventHandler(handler)
      end
      pcall(stopSpeedwalk)
    end)

    it("raises sysSpeedwalkFinished after a walk with no delay", function()
      assert.is_true(speedwalk("2n1e"))
      assert.are.same({"n", "n", "e"}, sent)
      assert.are.same({"sysSpeedwalkStarted", "sysSpeedwalkFinished"}, seen)
    end)

    it("refuses a walk with no directions in it, without starting one", function()
      for _, walk in ipairs({"xyzzy", "", "5", ";;;", "0n"}) do
        for _, backwards in ipairs({false, true}) do
          for _, delay in ipairs({false, 0.01}) do
            local ok, err = speedwalk(walk, backwards, delay)
            assert.is_nil(ok, walk)
            assert.are.equal("speedwalk(): no directions found in the walk to take", err)
          end
        end
      end
      assert.are.same({}, sent)
      assert.are.same({}, seen)
    end)

    it("raises a bad argument error for directions that are not a string", function()
      assert.has_error(function() speedwalk(42) end, "speedwalk: bad argument #1 type (directions as string expected, got number!)")
      assert.has_error(function() speedwalk() end, "speedwalk: bad argument #1 type (directions as string expected, got nil!)")
    end)

    it("raises a bad argument error for a delay it cannot wait, without starting a walk", function()
      assert.has_error(function() speedwalk("3n", false, "fast") end, "speedwalk: bad argument #3 type (delay in seconds as number expected, got string!)")
      assert.has_error(function() speedwalk("3n", false, true) end, "speedwalk: bad argument #3 type (delay in seconds as number expected, got boolean!)")
      assert.has_error(function() speedwalk("3n", false, -1) end, "speedwalk: bad argument #3 value (delay in seconds must be at least 0 and less than 86400, got -1)")
      assert.are.same({}, sent)
      assert.are.same({}, seen)
      assert.is_nil((resumeSpeedwalk()))
    end)

    it("does not report a pause when a running walk is stopped", function()
      assert.is_true(speedwalk("4n", false, 10))
      assert.is_true(stopSpeedwalk())
      assert.are.same({"sysSpeedwalkStarted", "sysSpeedwalkStopped"}, seen)
    end)

    it("stops a paused walk, so there is nothing left to resume", function()
      speedwalk("5n", false, 10)
      assert.is_true(pauseSpeedwalk())
      assert.is_true(stopSpeedwalk())
      assert.is_nil(resumeSpeedwalk())
      assert.are.same({"sysSpeedwalkStarted", "sysSpeedwalkPaused", "sysSpeedwalkStopped"}, seen)
    end)

    it("stops a paused walk before starting another", function()
      speedwalk("5n", false, 10)
      assert.is_true(pauseSpeedwalk())
      speedwalk("3e")
      assert.is_nil(resumeSpeedwalk())
      assert.are.same({"n", "e", "e", "e"}, sent)
      assert.are.same({"sysSpeedwalkStarted", "sysSpeedwalkPaused", "sysSpeedwalkStopped", "sysSpeedwalkStarted", "sysSpeedwalkFinished"}, seen)
    end)

    it("stops a running delayed walk before a walk with no delay", function()
      speedwalk("5n", false, 10)
      speedwalk("e")
      assert.is_nil(resumeSpeedwalk())
      assert.are.same({"n", "e"}, sent)
      assert.are.same({"sysSpeedwalkStarted", "sysSpeedwalkStopped", "sysSpeedwalkStarted", "sysSpeedwalkFinished"}, seen)
    end)

    it("raises sysSpeedwalkResumed before the steps the resumed walk takes", function()
      speedwalk("2n", false, 10)
      assert.is_true(pauseSpeedwalk())
      assert.is_true(resumeSpeedwalk())
      assert.are.same({"n", "n"}, sent)
      assert.are.same({"sysSpeedwalkStarted", "sysSpeedwalkPaused", "sysSpeedwalkResumed", "sysSpeedwalkFinished"}, seen)
    end)

    it("lets a sysSpeedwalkStarted handler stop a walk before its first step", function()
      for _, delay in ipairs({false, 10}) do
        sent, seen = {}, {}
        local result
        onceOn("sysSpeedwalkStarted", function() result = {stopSpeedwalk()} end)
        assert.is_true(speedwalk("3n", false, delay))
        assert.are.same({true}, result)
        assert.are.same({}, sent)
        assert.are.same({"sysSpeedwalkStarted", "sysSpeedwalkStopped"}, seen)
      end
    end)

    it("lets a sysDataSendRequest handler stop a walk with no delay part way", function()
      local result
      onStep(1, function() result = {stopSpeedwalk()} end)
      speedwalk("3n")
      assert.are.same({true}, result)
      assert.are.same({"n"}, sent)
      assert.are.same({"sysSpeedwalkStarted", "sysSpeedwalkStopped"}, seen)
    end)

    it("hands over from a walk with no delay to one a sysSpeedwalkStarted handler starts", function()
      onceOn("sysSpeedwalkStarted", function() speedwalk("2e", false, 10) end)
      speedwalk("2n")
      assert.are.same({"e"}, sent)
      assert.are.same({"sysSpeedwalkStarted", "sysSpeedwalkStopped", "sysSpeedwalkStarted"}, seen)
      assert.is_true(pauseSpeedwalk())
    end)

    it("hands over from a walk with no delay to one a sysDataSendRequest handler starts", function()
      onStep(1, function() speedwalk("2e", false, 10) end)
      speedwalk("3n")
      assert.are.same({"n", "e"}, sent)
      assert.are.same({"sysSpeedwalkStarted", "sysSpeedwalkStopped", "sysSpeedwalkStarted"}, seen)
      assert.is_true(pauseSpeedwalk())
    end)

    it("starts no walk of its own once a sysSpeedwalkStopped handler has run a walk with no delay", function()
      speedwalk("4n", false, 10)
      onceOn("sysSpeedwalkStopped", function() speedwalk("3e") end)
      local ok, err = speedwalk("2s", false, 0.01)
      assert.is_nil(ok)
      assert.are.equal("speedwalk(): a sysSpeedwalkStopped handler started another speedwalk", err)
      assert.are.same({"n", "e", "e", "e"}, sent)
      assert.are.same({"sysSpeedwalkStarted", "sysSpeedwalkStopped", "sysSpeedwalkStarted", "sysSpeedwalkFinished"}, seen)
      assert.is_nil((stopSpeedwalk()))
    end)

    it("refuses a resume from a sysSpeedwalkStarted handler, as the walk is not paused", function()
      local result
      onceOn("sysSpeedwalkStarted", function() result = {resumeSpeedwalk()} end)
      speedwalk("3n", false, 10)
      assert.are.same({nil, "resumeSpeedwalk(): attempted to resume an already running speedwalk"}, result)
      assert.are.same({"n"}, sent)
      assert.is_true(stopSpeedwalk())
      assert.are.same({"sysSpeedwalkStarted", "sysSpeedwalkStopped"}, seen)
    end)

    it("pauses a delayed walk from a sysDataSendRequest handler during its first step", function()
      local result
      onStep(1, function() result = {pauseSpeedwalk()} end)
      speedwalk("3n", false, 10)
      assert.are.same({true}, result)
      assert.are.same({"n"}, sent)
      assert.is_nil((pauseSpeedwalk()))
      assert.is_true(resumeSpeedwalk())
      assert.are.same({"n", "n"}, sent)
      assert.are.same({"sysSpeedwalkStarted", "sysSpeedwalkPaused", "sysSpeedwalkResumed"}, seen)
      -- the resumed walk still has its last step to take
      assert.is_true(pauseSpeedwalk())
    end)

    it("takes one step when a sysSpeedwalkStarted handler pauses and resumes a delayed walk", function()
      onceOn("sysSpeedwalkStarted", function()
        pauseSpeedwalk()
        resumeSpeedwalk()
      end)
      assert.is_true(speedwalk("3n", false, 10))
      assert.are.same({"n"}, sent)
      assert.are.same({"sysSpeedwalkStarted", "sysSpeedwalkPaused", "sysSpeedwalkResumed"}, seen)
    end)

    it("takes one step when a sysSpeedwalkPaused handler resumes a walk its sysSpeedwalkStarted handler paused", function()
      onceOn("sysSpeedwalkStarted", function() pauseSpeedwalk() end)
      onceOn("sysSpeedwalkPaused", function() resumeSpeedwalk() end)
      assert.is_true(speedwalk("3n", false, 10))
      assert.are.same({"n"}, sent)
      assert.are.same({"sysSpeedwalkStarted", "sysSpeedwalkPaused", "sysSpeedwalkResumed"}, seen)
    end)

    it("refuses to pause a walk while its last step is being sent", function()
      local result
      onStep(2, function() result = {pauseSpeedwalk()} end)
      assert.is_true(speedwalk("2n"))
      assert.are.same({nil, "pauseSpeedwalk(): no active speedwalk found"}, result)
      assert.are.same({"n", "n"}, sent)
      assert.are.same({"sysSpeedwalkStarted", "sysSpeedwalkFinished"}, seen)
    end)

    it("takes a delay given as a string holding a number", function()
      assert.is_true(speedwalk("2n", false, "10"))
      assert.are.same({"n"}, sent)
      assert.is_true(pauseSpeedwalk())
    end)

    it("checks the delay as tempTimer does, once rounded to whole milliseconds", function()
      assert.has_error(function() speedwalk("3n", false, 86399.9996) end, "speedwalk: bad argument #3 value (delay in seconds must be at least 0 and less than 86400, got 86399.9996)")
      assert.are.same({}, sent)
      assert.are.same({}, seen)
      assert.is_true(speedwalk("2n", false, -0.0004))
      assert.are.same({"n"}, sent)
    end)

    it("ends a walk whose step send() refuses, so the next walk can be paused and resumed", function()
      assert.has_error(function() speedwalktimer({{}, "n"}, 10, false) end)
      assert.are.same({"sysSpeedwalkStopped"}, seen)
      assert.is_nil((pauseSpeedwalk()))
      sent = {}
      assert.is_true(speedwalk("3n", false, 10))
      assert.is_true(pauseSpeedwalk())
      assert.is_true(resumeSpeedwalk())
      assert.are.same({"n", "n"}, sent)
    end)

    it("stops the running walk before speedwalktimer starts another", function()
      speedwalk("5n", false, 10)
      speedwalktimer({"e", "e"}, 10, false)
      assert.are.same({"n", "e"}, sent)
      assert.are.same({"sysSpeedwalkStarted", "sysSpeedwalkStopped"}, seen)
      assert.is_true(pauseSpeedwalk())
    end)

    it("refuses a speedwalktimer delay it cannot wait, without starting a walk", function()
      assert.has_error(function() speedwalktimer({"n", "e"}, -1, false) end, "speedwalktimer: bad argument #2 value (delay in seconds must be at least 0 and less than 86400, got -1)")
      assert.are.same({}, sent)
      assert.is_nil((pauseSpeedwalk()))
    end)

    -- waitForEvent only pumps the event loop in test mode
    if not os.getenv("MUDLET_TEST_MODE") then
      pending("the specs that wait for a delayed speedwalk's timers - need MUDLET_TEST_MODE for waitForEvent")
    else
      -- give a second timer chain, had one survived, time to show itself
      local function settle()
        tempTimer(0.1, function() raiseEvent("speedwalkSpecSettled") end)
        assert(waitForEvent("speedwalkSpecSettled", 5000))
      end

      -- A wait that times out says nothing of how far the walk got, which is what tells a stalled timer from a lost event
      local function waitForWalk(eventName)
        local got, err = waitForEvent(eventName, 5000)
        assert(got, string.format("%s - steps sent: {%s}, events seen: {%s}", tostring(err), table.concat(sent, ", "), table.concat(seen, ", ")))
        return got
      end

      it("leaves nothing to pause or stop once a delayed walk has finished", function()
        assert.is_true(speedwalk("n;e;s", false, 0.01))
        assert.are.equal("sysSpeedwalkFinished", waitForWalk("sysSpeedwalkFinished"))
        assert.are.same({"n", "e", "s"}, sent)

        local ok, err = pauseSpeedwalk()
        assert.is_nil(ok)
        assert.are.equal("pauseSpeedwalk(): no active speedwalk found", err)
        ok, err = stopSpeedwalk()
        assert.is_nil(ok)
        assert.are.equal("stopSpeedwalk(): no active speedwalk found", err)
        assert.are.same({"sysSpeedwalkStarted", "sysSpeedwalkFinished"}, seen)
      end)

      it("stops a running delayed walk before starting another", function()
        speedwalk("3n", false, 0.01)
        speedwalk("3s", false, 0.01)
        assert.are.equal("sysSpeedwalkFinished", waitForWalk("sysSpeedwalkFinished"))
        settle()
        assert.are.same({"n", "s", "s", "s"}, sent)
        assert.are.same({"sysSpeedwalkStarted", "sysSpeedwalkStopped", "sysSpeedwalkStarted", "sysSpeedwalkFinished"}, seen)
      end)

      it("starts no walk of its own once a sysSpeedwalkStopped handler has started one", function()
        speedwalk("4n", false, 0.01)
        onceOn("sysSpeedwalkStopped", function() speedwalk("3e", false, 0.01) end)
        local ok, err = speedwalk("2s", false, 0.01)
        assert.are.equal("sysSpeedwalkFinished", waitForWalk("sysSpeedwalkFinished"))
        settle()
        assert.are.same({"n", "e", "e", "e"}, sent)
        assert.are.same({"sysSpeedwalkStarted", "sysSpeedwalkStopped", "sysSpeedwalkStarted", "sysSpeedwalkFinished"}, seen)
        assert.is_nil(ok)
        assert.are.equal("speedwalk(): a sysSpeedwalkStopped handler started another speedwalk", err)
      end)

      it("hands over to a walk a sysSpeedwalkStarted handler starts", function()
        onceOn("sysSpeedwalkStarted", function() speedwalk("3e", false, 0.01) end)
        speedwalk("2n", false, 0.01)
        assert.are.equal("sysSpeedwalkFinished", waitForWalk("sysSpeedwalkFinished"))
        settle()
        assert.are.same({"e", "e", "e"}, sent)
        assert.are.same({"sysSpeedwalkStarted", "sysSpeedwalkStopped", "sysSpeedwalkStarted", "sysSpeedwalkFinished"}, seen)
      end)

      it("hands over to a walk a sysDataSendRequest handler starts during the last step", function()
        onStep(2, function() speedwalk("3e", false, 10) end)
        speedwalk("2n", false, 0.01)
        assert.are.equal("sysSpeedwalkStarted", waitForWalk("sysSpeedwalkStarted"))
        settle()
        assert.is_true(pauseSpeedwalk())
        assert.is_true(stopSpeedwalk())
        assert.are.same({"n", "n", "e"}, sent)
        assert.are.same({"sysSpeedwalkStarted", "sysSpeedwalkStopped", "sysSpeedwalkStarted", "sysSpeedwalkPaused", "sysSpeedwalkStopped"}, seen)
      end)

      it("pauses a delayed walk from a sysDataSendRequest handler during a later step", function()
        local result
        onStep(2, function() result = {pauseSpeedwalk()} end)
        speedwalk("4n", false, 0.01)
        assert.are.equal("sysSpeedwalkPaused", waitForWalk("sysSpeedwalkPaused"))
        settle()
        assert.are.same({true}, result)
        assert.are.same({"n", "n"}, sent)
        assert.is_true(resumeSpeedwalk())
        assert.are.equal("sysSpeedwalkFinished", waitForWalk("sysSpeedwalkFinished"))
        settle()
        assert.are.same({"n", "n", "n", "n"}, sent)
        assert.are.same({"sysSpeedwalkStarted", "sysSpeedwalkPaused", "sysSpeedwalkResumed", "sysSpeedwalkFinished"}, seen)
      end)

      it("refuses to pause a delayed walk while its last step is being sent", function()
        local result
        onStep(2, function() result = {pauseSpeedwalk()} end)
        speedwalk("2n", false, 0.01)
        assert.are.equal("sysSpeedwalkFinished", waitForWalk("sysSpeedwalkFinished"))
        settle()
        assert.are.same({nil, "pauseSpeedwalk(): no active speedwalk found"}, result)
        assert.are.same({"n", "n"}, sent)
        assert.are.same({"sysSpeedwalkStarted", "sysSpeedwalkFinished"}, seen)
      end)

      it("keeps one timer chain when a sysDataSendRequest handler pauses and resumes during a step", function()
        onStep(2, function()
          pauseSpeedwalk()
          resumeSpeedwalk()
        end)
        speedwalk("4n", false, 0.01)
        assert.are.equal("sysSpeedwalkFinished", waitForWalk("sysSpeedwalkFinished"))
        settle()
        assert.are.same({"n", "n", "n", "n"}, sent)
        assert.are.same({"sysSpeedwalkStarted", "sysSpeedwalkPaused", "sysSpeedwalkResumed", "sysSpeedwalkFinished"}, seen)
      end)
    end
  end)

  describe("Tests the interface language Mudlet publishes", function()

    -- mudlet.translations.interfacelanguage is what translateTable() and
    -- loadTranslations() fall back to, and cTelnet sends it to the game server as
    -- the NEW-ENVIRON LANG variable. Nothing else asserts it is set at all, so a
    -- startup that stopped filling it would leave every caller with an empty
    -- string and no test would notice.
    it("names a language, and one the directions table was built under", function()
      assert.is_table(mudlet.translations)
      assert.is_string(mudlet.translations.interfacelanguage)
      assert.is_truthy(#mudlet.translations.interfacelanguage > 0)
      assert.is_table(mudlet.translations[mudlet.translations.interfacelanguage])
    end)

    it("is the language translateTable falls back to when none is given", function()
      local directions = mudlet.translations[mudlet.translations.interfacelanguage]
      local translated = translateTable({"north"})
      assert.are.equal(directions["north"], translated[1])
    end)
  end)

  describe("Tests the functionality of getMudletVersion", function()

    it("answers each documented style with the piece of the version it names", function()
      local version = getMudletVersion()
      assert.are.equal(version.major, getMudletVersion("major"))
      assert.are.equal(version.minor, getMudletVersion("minor"))
      assert.are.equal(version.revision, getMudletVersion("revision"))
      -- a development build appends its own suffix, so the version is what the
      -- string starts with rather than all of it
      local numbers = ("%d.%d.%d"):format(version.major, version.minor, version.revision)
      assert.are.equal(numbers, getMudletVersion("string"):sub(1, #numbers))
    end)

    -- the four-value form is what a script unpacks in one go, so the count and
    -- the order of the returns are as much a contract as the numbers
    it("returns the four parts in order when asked for a table", function()
      local version = getMudletVersion()
      -- a release build reports no suffix as a nil fourth value rather than by
      -- returning three, so the count is checked before the values are unpacked
      assert.are.equal(4, select("#", getMudletVersion("table")))
      local major, minor, revision, build = getMudletVersion("table")
      assert.are.equal(version.major, major)
      assert.are.equal(version.minor, minor)
      assert.are.equal(version.revision, revision)
      -- a release build has no suffix, and nil is how that is reported
      if build ~= nil then
        assert.are.equal(build, getMudletVersion("build"))
      end
    end)

    it("reads the style however it is cased and spaced", function()
      assert.are.equal(getMudletVersion("major"), getMudletVersion("  MAJOR  "))
    end)

    -- the two refusals are worded differently on purpose: one is "that is not a
    -- style", the other is "you passed too many arguments", and collapsing them
    -- would leave the second mistake looking like the first
    it("lists the styles it has when refusing one it does not", function()
      local ok, err = pcall(getMudletVersion, "patch")
      assert.is_false(ok)
      for _, style in ipairs({"major", "minor", "revision", "build", "string", "table"}) do
        assert.is_true(err:find(style, 1, true) ~= nil, style .. " was left out of: " .. tostring(err))
      end
      assert.is_true(err:find("takes one (optional) argument", 1, true) ~= nil, tostring(err))
      -- "only takes one" contains "takes one", so the wording of the other
      -- refusal has to be ruled out for this to mean anything
      assert.is_nil(err:find("only takes one", 1, true), "an unknown style was reported as too many arguments: " .. tostring(err))
    end)

    it("says so separately when given more than the one argument it takes", function()
      local ok, err = pcall(getMudletVersion, "major", "minor")
      assert.is_false(ok)
      assert.is_true(err:find("only takes one (optional) argument", 1, true) ~= nil, tostring(err))
    end)
  end)

  describe("Tests the functionality of mudletOlderThan", function()
    it("tests the comparisons", function()
      local versionTable = getMudletVersion()
      local currentVersion = { versionTable.major, versionTable.minor, versionTable.revision }
      local newerVersion = { versionTable.major + 1 , versionTable.minor + 1 , versionTable.revision + 1 }
      local olderVersion = { versionTable.major - 1 , versionTable.minor - 1 , versionTable.revision - 1 }
      assert.is_true(mudletOlderThan(unpack(newerVersion)))
      assert.is_false(mudletOlderThan(unpack(olderVersion)))
      assert.is_false(mudletOlderThan(unpack(currentVersion)))
    end)

    it("compares the minor and patch versions when the major one is the same", function()
      local major, minor, patch = getMudletVersion("table")

      assert.is_true(mudletOlderThan(major, minor + 1))
      assert.is_false(mudletOlderThan(major, minor - 1))
      assert.is_false(mudletOlderThan(major, minor))
      assert.is_true(mudletOlderThan(major, minor, patch + 1))
      assert.is_false(mudletOlderThan(major, minor, patch))
      assert.is_false(mudletOlderThan(major, minor, patch - 1))
      assert.is_false(mudletOlderThan(major, minor - 1, patch + 1), "a newer minor version outranks the patch")
    end)
  end)

  describe("Tests the functionality of _comp", function()

    it("compares two numbers the same as ==", function()
      assert.is_true(_comp(5,5))
      assert.is_false(_comp(5,6))
    end)

    it("compares two strings the same as ==", function()
      assert.is_true(_comp("Test", "Test"))
      assert.is_false(_comp("Test1", "Test2"))
    end)

    it("compares booleans the same as ==", function()
      assert.is_true(_comp(false, false))
      assert.is_false(_comp(true,false))
    end)

    it("compares tables holding false like tables holding any other value", function()
      assert.is_true(_comp({ key = false }, { key = false }))
      assert.is_false(_comp({ key = false }, { key = true }))
      assert.is_false(_comp({ key = false }, {}))
      assert.is_true(_comp({ outer = { inner = false } }, { outer = { inner = false } }))
    end)

    it("returns true if table B has the same value for every key which table A contains.", function()
      local tableA = { "One", "Two" }
      local tableB = { "One", "Two" }
      assert.is_true(_comp(tableA, tableB))
    end)

    it("returns false if table B has a different value for a key than table A has", function()
      local tableA = { "One", 2 }
      local tableB = { "One", "Two" }
      assert.is_false(_comp(tableA, tableB))
    end)

    it("returns false if table A has a kick which table B does not have", function()
      local tableA = { "One", "Two", "Three" }
      local tableB = { "One", "Two" }
      assert.is_false(_comp(tableA, tableB))
    end)

    it("returns false if table B has a key which table A does not have", function()
      local tableA = { "One", "Two" }
      local tableB = { "One", "Two", "Three" }
      assert.is_false(_comp(tableA, tableB))
    end)

    it("compares two tables recursively", function()
      local tableA = {
        "One",
        { "First", "Second" },
        "Three"
      }
      local tableB = {
        "One",
        { "First", "Second" },
        "Three"
      }
      local tableC = {
        "One",
        { "First", "2nd" },
        "Three"
      }
      assert.is_true(_comp(tableA, tableB))
      assert.is_false(_comp(tableB, tableC))
    end)

    it("should return the same regardless of the order of the arguments", function()
      local tableA = {
        "One",
        { "First", "Second" },
        "Three"
      }
      local tableB = {
        "One",
        { "First", "Second" },
        "Three"
      }
      local tableC = {
        "One",
        { "First", "2nd" },
        "Three"
      }
      assert.are.same(_comp(tableA, tableB), _comp(tableB, tableA))
      assert.are.same(_comp(tableB, tableC), _comp(tableC, tableB))
    end)
  end)

  describe("Tests the functionality of deleteMultiline", function()
    it("Should return nil + error if run in non-multiline context", function()
      local ok, err = deleteMultiline()
      assert.is_nil(ok)
      assert.equals("does not appear to be run during a multiline trigger match, please try again.", err)
    end)

    it("Should delete all lines between the first match and the script executing", function()
      local s = spy.on(_G, "deleteLine")
      feedTriggers("This line should not be deleted\n")
      feedTriggers("This is the first line\n")
      feedTriggers("This line has some substring match\n")
      feedTriggers("This is now the third and final line\n")
      _G.multimatches = {
        { "This is the first line" },
        { "some substring" },
        { "third line" }
      }
      local ok,err = deleteMultiline(5)
      assert.is_true(ok)
      assert.is_nil(err)
      assert.spy(s).was.called(3)
      moveCursorUp()
      local lastLine = getCurrentLine()
      assert.equal("This line should not be deleted", lastLine)
      _G.multimatches = {}
      s:revert()
    end)
  end)


  describe("Tests timeframe", function()
    teardown(function()
      -- timeframe schedules a real cleanup tempTimer; cancel any pending ones
      -- and clear the test variable.
      killtimeframe("TIMEFRAME_TEST_VARIABLE")
      _G.TIMEFRAME_TEST_VARIABLE = nil
    end)

    it("Should immediately set variable to true", function()
      timeframe("TIMEFRAME_TEST_VARIABLE", 0)

      assert.is_true(TIMEFRAME_TEST_VARIABLE)
    end)

    it("Should accept nil for nil_time param", function()
      timeframe("TIMEFRAME_TEST_VARIABLE", 0, nil)

      assert.is_true(TIMEFRAME_TEST_VARIABLE)
    end)

    it("Should immediately set variable to nil", function()
      timeframe("TIMEFRAME_TEST_VARIABLE", 0, 0)

      assert.is_nil(TIMEFRAME_TEST_VARIABLE)
    end)

    it("Should set a string value exactly, whatever characters it holds", function()
      for _, value in ipairs({ "don't", [[C:\new\table]], "line one\nline two", [[say "hi"]], "]]" }) do
        timeframe("TIMEFRAME_TEST_VARIABLE", { 0, value })

        assert.are.equal(value, TIMEFRAME_TEST_VARIABLE)
      end
    end)

    it("Should set a number value without losing precision", function()
      for _, value in ipairs({ 1 / 3, math.huge, -math.huge }) do
        timeframe("TIMEFRAME_TEST_VARIABLE", { 0, value })

        assert.are.equal(value, TIMEFRAME_TEST_VARIABLE)
      end
    end)

    it("Should set a field of a table named by a dotted path", function()
      -- the assignment timeframe compiles runs in _G, not in this spec's environment
      _G.TIMEFRAME_TEST_TABLE = {}
      finally(function() _G.TIMEFRAME_TEST_TABLE = nil end)

      timeframe("TIMEFRAME_TEST_TABLE.state", { 0, "it's on" })

      assert.are.equal("it's on", _G.TIMEFRAME_TEST_TABLE.state)
      killtimeframe("TIMEFRAME_TEST_TABLE.state")
    end)

    if not os.getenv("MUDLET_TEST_MODE") then
      pending("the specs that wait for timeframe's timers - need MUDLET_TEST_MODE for pumpEvents")
    else
      local function waitUntil(condition)
        for _ = 1, 60 do
          if condition() then
            return true
          end
          pumpEvents(50)
        end
        return condition()
      end

      it("Should clear the variable now, set it at true_time and clear it again at nil_time", function()
        _G.TIMEFRAME_TEST_VARIABLE = "before"

        assert.are.equal("TIMEFRAME_TEST_VARIABLE", timeframe("TIMEFRAME_TEST_VARIABLE", 0.05, 0.15))
        -- read from timers, which fire in order however long a pump takes
        local between, after, done = "unset", "unset", false
        tempTimer(0.1, function() between = _G.TIMEFRAME_TEST_VARIABLE end)
        tempTimer(0.25, function() after, done = _G.TIMEFRAME_TEST_VARIABLE, true end)

        assert.is_nil(_G.TIMEFRAME_TEST_VARIABLE)
        assert.is_true(waitUntil(function() return done end))
        assert.is_true(between)
        assert.is_nil(after)
      end)

      it("Should call a function with each value in time order", function()
        local values = {}
        local function record(value)
          values[#values + 1] = tostring(value)
        end

        assert.are.equal(record, timeframe(record, 0.05, 0.2, { 0.1, "middle" }))

        assert.is_true(waitUntil(function() return #values == 4 end), "got only " .. table.concat(values, ", "))
        assert.are.same({ "nil", "true", "middle", "nil" }, values)
      end)

      it("Should not set the variable once killtimeframe has cancelled it", function()
        _G.TIMEFRAME_TEST_VARIABLE = nil
        timeframe("TIMEFRAME_TEST_VARIABLE", 0.05)
        killtimeframe("TIMEFRAME_TEST_VARIABLE")

        local done = false
        tempTimer(0.2, function() done = true end)
        assert.is_true(waitUntil(function() return done end))
        assert.is_nil(_G.TIMEFRAME_TEST_VARIABLE)
      end)

      it("Should drop the earlier schedule when called again for the same variable", function()
        timeframe("TIMEFRAME_TEST_VARIABLE", 0.05, 0.25)
        timeframe("TIMEFRAME_TEST_VARIABLE", 0.3)

        local checked, seen = false, "unset"
        tempTimer(0.15, function() seen, checked = _G.TIMEFRAME_TEST_VARIABLE, true end)
        assert.is_true(waitUntil(function() return checked end))
        assert.is_nil(seen, "the first call's true_time still fired")
        assert.is_true(waitUntil(function() return _G.TIMEFRAME_TEST_VARIABLE == true end), "the second call never fired")
      end)
    end
  end)

  describe("Tests the stopwatch family", function()
    -- Stopwatches are non-persistent by default, so they are not written to the
    -- profile, but every stopwatch created here is deleted in teardown anyway.
    -- A stopped stopwatch does not advance, so adjustStopWatch on one gives an
    -- exact, deterministic elapsed time with no sleeping. Only the running case
    -- (stopStopWatch below) needs a tolerance for wall-clock drift.
    local createdIds = {}

    local function track(id)
      table.insert(createdIds, id)
      return id
    end

    local function assertClose(expected, actual, tolerance)
      tolerance = tolerance or 0.5
      assert.is_true(math.abs(expected - actual) <= tolerance,
        string.format("expected roughly %s but got %s", tostring(expected), tostring(actual)))
    end

    -- Returns once at least `milliseconds` of real time have gone by, by
    -- waiting on an event a real timer raises. Only the one spec which needs a
    -- running stopwatch's reported time to move on its own uses this;
    -- everything else here is deterministic without waiting.
    local pumpCounter = 0
    local function pump(milliseconds)
      pumpCounter = pumpCounter + 1
      local eventName = "stopwatchSpecPump" .. pumpCounter
      tempTimer(milliseconds / 1000, function() raiseEvent(eventName) end)
      waitForEvent(eventName, milliseconds + 1000)
    end

    teardown(function()
      for _, id in ipairs(createdIds) do
        pcall(deleteStopWatch, id)
      end
      createdIds = {}
    end)

    describe("createStopWatch", function()
      it("returns a numeric id and autostarts by default", function()
        local id = track(createStopWatch())
        assert.is_number(id)
        local watches = getStopWatches()
        assert.is_table(watches[id])
        assert.is_true(watches[id].isRunning)
      end)

      it("does not autostart when given a name (string form)", function()
        local id = track(createStopWatch("stopwatchSpecNamed"))
        assert.is_number(id)
        assert.is_false(getStopWatches()[id].isRunning)
        assert.equals("stopwatchSpecNamed", getStopWatches()[id].name)
      end)

      it("honours an explicit autostart boolean", function()
        local id = track(createStopWatch(false))
        assert.is_false(getStopWatches()[id].isRunning)
      end)

      it("errors on an unsupported first argument type", function()
        assert.has_error(function() createStopWatch({}) end)
      end)

      it("refuses to create a second stopwatch with an existing name", function()
        track(createStopWatch("stopwatchSpecDuplicate"))
        local ok, err = createStopWatch("stopwatchSpecDuplicate")
        assert.is_nil(ok)
        assert.is_string(err)
      end)

      it("hands out the lowest free id, reusing one freed by deleteStopWatch", function()
        local function createAndCheckLowestFree()
          local before = getStopWatches()
          local id = track(createStopWatch(false))
          assert.is_number(id)
          assert.is_nil(before[id], "id " .. id .. " was already in use")
          for lower = 1, id - 1 do
            assert.is_table(before[lower], "id " .. lower .. " was free but " .. id .. " was handed out")
          end
          return id
        end
        local ids = {}
        for i = 1, 3 do
          ids[i] = createAndCheckLowestFree()
        end
        assert.is_true(deleteStopWatch(ids[2]))
        assert.equals(ids[2], createAndCheckLowestFree())
        createAndCheckLowestFree()
      end)
    end)

    describe("getStopWatchTime and adjustStopWatch", function()
      it("adjustStopWatch shifts the elapsed time of a stopped stopwatch deterministically", function()
        local id = track(createStopWatch(false))
        -- adjusting an as-yet-unstarted stopwatch initialises it at that value
        assert.is_true(adjustStopWatch(id, 12.5))
        assert.equals(12.5, getStopWatchTime(id))
        assert.is_true(adjustStopWatch(id, -2.5))
        assert.equals(10.0, getStopWatchTime(id))
      end)

      it("adjustStopWatch keeps adjustments whose milliseconds exceed a 32-bit integer", function()
        -- 2147483.648 s is where the milliseconds stop fitting into an int,
        -- which is what the adjustment used to be converted through
        local id = track(createStopWatch(false))
        assert.is_true(adjustStopWatch(id, 2147484))
        assert.equals(2147484, getStopWatchTime(id))
        assert.is_true(resetStopWatch(id))
        assert.is_true(adjustStopWatch(id, -2147484))
        assert.equals(-2147484, getStopWatchTime(id))
      end)

      it("adjustStopWatch shifts a running stopwatch by a large amount as well", function()
        local id = track(createStopWatch(true))
        assert.is_true(adjustStopWatch(id, 1e11))
        assertClose(1e11, getStopWatchTime(id), 1)
      end)

      it("adjustStopWatch clamps a stopped stopwatch to the time it can hold", function()
        -- 1e12 s is the declared limit, and accumulating past it stops there
        -- rather than wrapping around onto a time of the opposite sign
        local id = track(createStopWatch(false))
        assert.is_true(adjustStopWatch(id, 1e12))
        assert.equals(1e12, getStopWatchTime(id))
        assert.is_true(adjustStopWatch(id, 1e12))
        assert.equals(1e12, getStopWatchTime(id))
        assert.is_true(resetStopWatch(id))
        assert.is_true(adjustStopWatch(id, -1e12))
        assert.is_true(adjustStopWatch(id, -1e12))
        assert.equals(-1e12, getStopWatchTime(id))
      end)

      it("adjustStopWatch clamps a running stopwatch to the time it can hold", function()
        -- a running stopwatch measures from an effective start time, so this
        -- takes the other branch: both the shift itself and the time passing
        -- afterwards have to stop at the limit
        local id = track(createStopWatch(true))
        assert.is_true(adjustStopWatch(id, 1e12))
        -- the time that goes by here would carry a stopwatch sitting on the
        -- limit past it, so this is the clamp on what a running stopwatch
        -- reports and not just the one on the adjustment
        pump(50)
        assert.equals(1e12, getStopWatchTime(id))
        assert.is_true(adjustStopWatch(id, 1e12))
        assert.equals(1e12, getStopWatchTime(id))
      end)

      it("adjustStopWatch refuses an adjustment beyond the whole range", function()
        local id = track(createStopWatch(false))
        assert.is_true(adjustStopWatch(id, 5))
        for _, value in ipairs({0/0, math.huge, -math.huge, 1e300, 1e12 + 1, -1e12 - 1}) do
          local ok, err = adjustStopWatch(id, value)
          assert.is_nil(ok)
          assert.is_truthy(err:find("must be a finite number from", 1, true),
            string.format("unexpected message for %s: %s", tostring(value), tostring(err)))
          -- and the stopwatch is left as it was
          assert.equals(5, getStopWatchTime(id))
        end
      end)

      it("getStopWatchTime resolves a stopwatch by its name", function()
        local id = track(createStopWatch("stopwatchSpecByName"))
        adjustStopWatch(id, 5)
        assert.equals(5, getStopWatchTime("stopwatchSpecByName"))
      end)

      it("returns nil and a message for an unknown numeric id", function()
        local ok, err = getStopWatchTime(999999)
        assert.is_nil(ok)
        assert.is_string(err)
      end)

      it("returns nil and a message for an unknown name", function()
        local ok, err = getStopWatchTime("stopwatchSpecNoSuchName")
        assert.is_nil(ok)
        assert.is_string(err)
      end)

      it("errors when the first argument is neither number nor string", function()
        assert.has_error(function() getStopWatchTime({}) end)
      end)
    end)

    describe("start, stop and reset", function()
      it("stopStopWatch returns the elapsed time and freezes it", function()
        local id = track(createStopWatch(false))
        startStopWatch(id)
        adjustStopWatch(id, 7)
        local elapsed = stopStopWatch(id)
        assertClose(7, elapsed)
        assert.is_false(getStopWatches()[id].isRunning)
      end)

      it("resetStopWatch zeroes a stopped, initialised stopwatch", function()
        local id = track(createStopWatch(false))
        adjustStopWatch(id, 30)
        assert.is_true(resetStopWatch(id))
        assert.equals(0, getStopWatchTime(id))
      end)

      it("startStopWatch on an unknown id returns nil and a message", function()
        local ok, err = startStopWatch(888888)
        assert.is_nil(ok)
        assert.is_string(err)
      end)
    end)

    describe("setStopWatchName", function()
      it("renames a stopwatch identified by id", function()
        local id = track(createStopWatch(false))
        assert.is_true(setStopWatchName(id, "stopwatchSpecRenamed"))
        assert.equals("stopwatchSpecRenamed", getStopWatches()[id].name)
        -- and it is now resolvable by the new name
        assert.is_number(getStopWatchTime("stopwatchSpecRenamed"))
      end)

      it("returns nil and a message when renaming an unknown id", function()
        local ok, err = setStopWatchName(777777, "stopwatchSpecNope")
        assert.is_nil(ok)
        assert.is_string(err)
      end)
    end)

    describe("setStopWatchPersistence", function()
      it("marks a stopwatch persistent and this is reflected in getStopWatches", function()
        local id = track(createStopWatch(false))
        assert.is_false(getStopWatches()[id].isPersistent)
        assert.is_true(setStopWatchPersistence(id, true))
        assert.is_true(getStopWatches()[id].isPersistent)
        -- reset persistence so the stopwatch is never written to the profile
        assert.is_true(setStopWatchPersistence(id, false))
      end)

      it("returns nil and a message for an unknown id", function()
        local ok, err = setStopWatchPersistence(666666, true)
        assert.is_nil(ok)
        assert.is_string(err)
      end)
    end)

    describe("getStopWatchBrokenDownTime", function()
      it("returns a table broken down into days/hours/minutes/seconds", function()
        local id = track(createStopWatch(false))
        -- 1 day, 2 hours, 3 minutes, 4 seconds
        adjustStopWatch(id, 4 + 3*60 + 2*3600 + 1*86400)
        local t = getStopWatchBrokenDownTime(id)
        assert.is_table(t)
        assert.equals(1, t.days)
        assert.equals(2, t.hours)
        assert.equals(3, t.minutes)
        assert.equals(4, t.seconds)
        assert.is_boolean(t.negative)
      end)

      it("returns nil and a message for an unknown id", function()
        local ok, err = getStopWatchBrokenDownTime(444444)
        assert.is_nil(ok)
        assert.is_string(err)
      end)

      it("flags negative elapsed time with the negative field", function()
        local id = track(createStopWatch(false))
        adjustStopWatch(id, -90) -- one minute thirty seconds in the past
        local t = getStopWatchBrokenDownTime(id)
        assert.is_true(t.negative)
        assert.equals(1, t.minutes)
        assert.equals(30, t.seconds)
      end)
    end)

    describe("deleteStopWatch", function()
      it("removes a stopwatch so it can no longer be read back", function()
        local id = createStopWatch(false)
        adjustStopWatch(id, 1)
        assert.is_table(getStopWatches()[id])
        assert.is_true(deleteStopWatch(id))
        assert.is_nil(getStopWatches()[id])
        local ok = getStopWatchTime(id)
        assert.is_nil(ok)
      end)

      it("returns nil and a message for an unknown id", function()
        local ok, err = deleteStopWatch(555555)
        assert.is_nil(ok)
        assert.is_string(err)
      end)
    end)

    -- Every one of these takes a name where the tests above pass an id, which
    -- is a separate lookup in Host: an id goes straight to the stopwatch, while
    -- a name has to be resolved to one first.
    describe("naming a stopwatch instead of giving its id", function()
      it("startStopWatch and stopStopWatch both take a name", function()
        local id = track(createStopWatch("stopwatchSpecByNameRun"))
        assert.is_true(startStopWatch("stopwatchSpecByNameRun"))
        assert.is_true(getStopWatches()[id].isRunning)
        adjustStopWatch(id, 6)

        assertClose(6, stopStopWatch("stopwatchSpecByNameRun"))
        assert.is_false(getStopWatches()[id].isRunning)
      end)

      it("setStopWatchName renames the stopwatch that currently has that name", function()
        local id = track(createStopWatch("stopwatchSpecOldName"))

        assert.is_true(setStopWatchName("stopwatchSpecOldName", "stopwatchSpecNewName"))

        assert.equals("stopwatchSpecNewName", getStopWatches()[id].name)
        local ok, err = getStopWatchTime("stopwatchSpecOldName")
        assert.is_nil(ok, "the stopwatch still answers to the name it was renamed away from")
        assert.is_string(err)
      end)

      it("getStopWatchBrokenDownTime takes a name", function()
        local id = track(createStopWatch("stopwatchSpecBrokenDownByName"))
        adjustStopWatch(id, 2 * 60 + 5)

        local elapsed = getStopWatchBrokenDownTime("stopwatchSpecBrokenDownByName")

        assert.equals(2, elapsed.minutes)
        assert.equals(5, elapsed.seconds)
      end)

      it("says which name it could not find", function()
        local ok, err = startStopWatch("stopwatchSpecNoSuchWatch")
        assert.is_nil(ok)
        assert.is_truthy(err:find("stopwatchSpecNoSuchWatch", 1, true), err)

        ok, err = stopStopWatch("stopwatchSpecNoSuchWatch")
        assert.is_nil(ok)
        assert.is_truthy(err:find("stopwatchSpecNoSuchWatch", 1, true), err)

        ok, err = setStopWatchName("stopwatchSpecNoSuchWatch", "stopwatchSpecIrrelevant")
        assert.is_nil(ok)
        assert.is_truthy(err:find("stopwatchSpecNoSuchWatch", 1, true), err)
      end)
    end)

    describe("starting a stopwatch that is already running", function()
      -- startStopWatch(id) resets the stopwatch back to zero first, which is
      -- what it has always done; passing false asks for the elapsed time so far
      -- to be kept, and then starting one that is already running is refused
      it("keeps the elapsed time when asked not to reset", function()
        local id = track(createStopWatch(false))
        adjustStopWatch(id, 20)

        assert.is_true(startStopWatch(id, false))

        assertClose(20, getStopWatchTime(id))
        stopStopWatch(id)
      end)

      it("throws the elapsed time away when not asked to keep it", function()
        local id = track(createStopWatch(false))
        adjustStopWatch(id, 20)

        assert.is_true(startStopWatch(id))

        assertClose(0, getStopWatchTime(id))
        stopStopWatch(id)
      end)

      it("refuses a second start that would keep the elapsed time", function()
        local id = track(createStopWatch(false))
        assert.is_true(startStopWatch(id, false))
        finally(function() stopStopWatch(id) end)

        local ok, err = startStopWatch(id, false)

        assert.is_nil(ok)
        assert.is_truthy(err:find("already running", 1, true), err)
      end)

      it("refuses to stop one that is already stopped", function()
        local id = track(createStopWatch("stopwatchSpecAlreadyStopped"))

        local ok, err = stopStopWatch("stopwatchSpecAlreadyStopped")

        assert.is_nil(ok)
        assert.is_truthy(err:find("already stopped", 1, true), err)
      end)
    end)

    describe("the exact refusals", function()
      local unusedId = 900000
      while getStopWatches()[unusedId] do
        unusedId = unusedId + 1
      end

      it("reset, start and rename name an id with no stopwatch", function()
        local expected = ("stopwatch with id %d not found"):format(unusedId)
        for fname, call in pairs({
          resetStopWatch = function() return resetStopWatch(unusedId) end,
          startStopWatch = function() return startStopWatch(unusedId) end,
          ["startStopWatch keeping the time"] = function() return startStopWatch(unusedId, false) end,
          setStopWatchName = function() return setStopWatchName(unusedId, "stopwatchSpecNeverGiven") end,
        }) do
          local ok, err = call()
          assert.is_nil(ok, fname)
          assert.equals(expected, err, fname)
        end
      end)

      it("say by id when a stopwatch was already reset or stopped", function()
        local id = track(createStopWatch(false))
        local ok, err = resetStopWatch(id)
        assert.is_nil(ok)
        assert.equals(("stopwatch with id %d was already reset"):format(id), err)
        ok, err = stopStopWatch(id)
        assert.is_nil(ok)
        assert.equals(("stopwatch with id %d was already stopped"):format(id), err)
      end)

      it("say by name when a stopwatch was already running or reset", function()
        local running = track(createStopWatch("stopwatchSpecExactRunning", true))
        finally(function() stopStopWatch(running) end)
        local ok, err = startStopWatch("stopwatchSpecExactRunning")
        assert.is_nil(ok)
        assert.equals(("stopwatch with name 'stopwatchSpecExactRunning' (id:%d) was already running"):format(running), err)

        local fresh = track(createStopWatch("stopwatchSpecExactReset"))
        ok, err = resetStopWatch("stopwatchSpecExactReset")
        assert.is_nil(ok)
        assert.equals(("stopwatch with name 'stopwatchSpecExactReset' (id:%d) was already reset"):format(fresh), err)
      end)

      it("setStopWatchName refuses a name another stopwatch has, by id or by name", function()
        local takenId = track(createStopWatch("stopwatchSpecTakenName"))
        local id = track(createStopWatch("stopwatchSpecWantsTakenName"))
        local expected = ("the name 'stopwatchSpecTakenName' is already in use for another stopwatch (id:%d)"):format(takenId)

        local ok, err = setStopWatchName(id, "stopwatchSpecTakenName")
        assert.is_nil(ok)
        assert.equals(expected, err)
        ok, err = setStopWatchName("stopwatchSpecWantsTakenName", "stopwatchSpecTakenName")
        assert.is_nil(ok)
        assert.equals(expected, err)
        assert.equals("stopwatchSpecWantsTakenName", getStopWatches()[id].name)
      end)

      it("setStopWatchName to the name a stopwatch already has is no change, and fine", function()
        local id = track(createStopWatch("stopwatchSpecKeepsName"))
        assert.is_true(setStopWatchName(id, "stopwatchSpecKeepsName"))
        assert.is_true(setStopWatchName("stopwatchSpecKeepsName", "stopwatchSpecKeepsName"))
        assert.equals("stopwatchSpecKeepsName", getStopWatches()[id].name)
      end)
    end)

    -- The empty name stands for the first (lowest id) unnamed stopwatch. The
    -- other specs here leave unnamed ones about until teardown, so these name
    -- every unnamed one for the length of the test and give them back after.
    describe("the empty name", function()
      local function nameTheUnnamed()
        local renamed = {}
        for id, watch in pairs(getStopWatches()) do
          if watch.name == "" then
            assert.is_true(setStopWatchName(id, "stopwatchSpecWasUnnamed" .. id))
            renamed[#renamed + 1] = id
          end
        end
        finally(function()
          for _, id in ipairs(renamed) do
            setStopWatchName(id, "")
          end
        end)
      end

      it("finds nothing when every stopwatch has a name", function()
        nameTheUnnamed()
        for fname, call in pairs({
          startStopWatch = function() return startStopWatch("") end,
          stopStopWatch = function() return stopStopWatch("") end,
          resetStopWatch = function() return resetStopWatch("") end,
          setStopWatchName = function() return setStopWatchName("", "stopwatchSpecFromNothing") end,
        }) do
          local ok, err = call()
          assert.is_nil(ok, fname)
          assert.equals("no unnamed stopwatches found", err, fname)
        end
      end)

      it("reaches the one unnamed stopwatch", function()
        nameTheUnnamed()
        local id = track(createStopWatch(false))
        local ok, err = resetStopWatch("")
        assert.is_nil(ok)
        assert.equals(("the first unnamed stopwatch (id:%d) was already reset"):format(id), err)
        adjustStopWatch(id, 7)
        assert.is_true(resetStopWatch(""))
        assert.equals(0, getStopWatchTime(id))
      end)
    end)

    describe("getStopWatches", function()
      it("reports name, running, persistent and elapsed time for each stopwatch", function()
        local id = track(createStopWatch("stopwatchSpecReport"))
        adjustStopWatch(id, 3)
        local entry = getStopWatches()[id]
        assert.equals("stopwatchSpecReport", entry.name)
        assert.is_boolean(entry.isRunning)
        assert.is_boolean(entry.isPersistent)
        assert.is_table(entry.elapsedTime)
        assert.equals(3, entry.elapsedTime.decimalSeconds)
      end)
    end)
  end)

  describe("Tests getConfig and setConfig round-trips", function()
    -- The supported option list is discovered from getConfig() at runtime rather
    -- than hard-coded, so this adapts to whichever build runs it. Every value
    -- changed here is restored (config is written to the profile on close). Keys
    -- with lossy or multi-valued representations (showSentText, the string enums
    -- and the numeric/table keys) are handled in dedicated tests below.
    local originalValues = {}
    -- show3dMapView is skipped because setting it on an open mapper, to either
    -- value, builds the 3D OpenGL map view. Initialising the software GL stack
    -- under headless CI leaks one-time allocations in a GL driver module that is
    -- unloaded before exit, so leak detection flags it and it cannot be
    -- name-suppressed. The 3D view is not what this config round-trip is meant
    -- to exercise.
    local skipInGenericLoop = { showSentText = true, show3dMapView = true }

    local function snapshot(key)
      if originalValues[key] == nil then
        originalValues[key] = getConfig(key)
      end
    end

    local function restore(key)
      if originalValues[key] ~= nil then
        setConfig(key, originalValues[key])
        originalValues[key] = nil
      end
    end

    teardown(function()
      -- safety net for anything a failing assertion left changed
      for key, value in pairs(originalValues) do
        pcall(setConfig, key, value)
      end
      originalValues = {}
    end)

    it("returns a table of the current configuration when called with no arguments", function()
      local cfg = getConfig()
      assert.is_table(cfg)
      assert.is_boolean(cfg.enableGMCP)
      assert.is_boolean(cfg.editorAutoComplete)
    end)


    it("answers true from the table form when every key was applied", function()
      snapshot("enableGMCP")
      snapshot("enableMSDP")
      local wantGMCP, wantMSDP = not getConfig("enableGMCP"), not getConfig("enableMSDP")
      assert.is_true(setConfig({enableGMCP = wantGMCP, enableMSDP = wantMSDP}))
      assert.equals(wantGMCP, getConfig("enableGMCP"))
      assert.equals(wantMSDP, getConfig("enableMSDP"))
      restore("enableGMCP")
      restore("enableMSDP")
    end)

    it("names each refused key from the table form and still applies the rest", function()
      snapshot("enableGMCP")
      snapshot("mapSymbolFontScaling")
      local wantGMCP = not getConfig("enableGMCP")
      local scaling = getConfig("mapSymbolFontScaling")
      local ok, err = setConfig({enableGMCP = wantGMCP, mapSymbolFontScaling = 99, mudletSpecNoSuchKey = true})
      assert.is_nil(ok)
      assert.equals("mapSymbolFontScaling 99 is out of range, it must be between 0.50 and 2.00; "
        .. "'mudletSpecNoSuchKey' isn't a valid configuration option", err)
      assert.equals(wantGMCP, getConfig("enableGMCP"), "a refused key stopped the others from being applied")
      assert.equals(scaling, getConfig("mapSymbolFontScaling"), "a refused key was applied anyway")
      restore("enableGMCP")
      restore("mapSymbolFontScaling")
    end)

    it("raises for a key of the wrong type from the table form, as the scalar form does", function()
      snapshot("enableGMCP")
      local wantGMCP = not getConfig("enableGMCP")
      local called, err = pcall(setConfig, {enableGMCP = wantGMCP, enableMSDP = "yes"})
      assert.is_false(called, "the table form swallowed a bad-argument error")
      assert.is_truthy(tostring(err):find("enableMSDP: .*bad argument #2 type"), tostring(err))
      assert.equals(wantGMCP, getConfig("enableGMCP"), "a raised error stopped the others from being applied")
      restore("enableGMCP")
    end)

    it("hands back an applied key's warning from the table form, even when another key failed", function()
      snapshot("mapSymbolFont")
      snapshot("mapSymbolFontScaling")
      -- U+10FFFD has no glyph in any font, see the symbol font warning spec below
      local roomId = createRoomID()
      finally(function()
        deleteRoom(roomId)
        restore("mapSymbolFont")
        restore("mapSymbolFontScaling")
      end)
      assert.is_true(addRoom(roomId))
      assert.is_true(setRoomChar(roomId, "\244\143\191\189"))
      local ok, warning = setConfig({mapSymbolFont = getConfig("mapSymbolFont")})
      assert.is_true(ok)
      assert.is_truthy(tostring(warning):find("^mapSymbolFont: "), tostring(warning))
      local failed, err = setConfig({mapSymbolFont = getConfig("mapSymbolFont"), mapSymbolFontScaling = 99})
      assert.is_nil(failed)
      assert.is_truthy(tostring(err):find("^mapSymbolFontScaling 99 is out of range.*; applied with warnings: mapSymbolFont: font "),
        tostring(err))
    end)

    it("answers true when handed back a getConfig() snapshot", function()
      -- the snapshot holds showSentText as a boolean, which would turn "always" into "script"
      local sentText = getConfig("showSentText", true)
      finally(function()
        setConfig("showSentText", sentText)
      end)
      local config = getConfig()
      -- with a mapper open, setting show3dMapView to either value builds the
      -- OpenGL view, after which a headless run never exits
      config.show3dMapView = nil
      local ok, err = setConfig(config)
      assert.is_true(ok, tostring(err))
    end)

    it("names a getConfig()-only key asked for at another value from the table form", function()
      local ok, err = setConfig({logDirectory = getConfig("logDirectory") .. "/mudletSpecElsewhere"})
      assert.is_nil(ok)
      assert.is_truthy(tostring(err):find("'logDirectory'", 1, true), tostring(err))
    end)

    -- only an app that embeds Mudlet and draws a phone layout sets it, from C++
    it("reads mobileLayout as false, refuses to set it and leaves it out of the table", function()
      assert.is_false(getConfig("mobileLayout"))
      local ok, err = setConfig("mobileLayout", true)
      assert.is_nil(ok)
      assert.equals("'mobileLayout' isn't a valid configuration option", err)
      assert.is_false(getConfig("mobileLayout"))
      assert.is_nil(getConfig().mobileLayout)
    end)

    it("names the key from the table form when only the value asked for contains it", function()
      local ok, err = setConfig({mapSymbolFont = "mapSymbolFont Mudletspec Sans"})
      assert.is_nil(ok)
      assert.is_truthy(tostring(err):find("^mapSymbolFont: font "), tostring(err))
    end)

    it("is not stopped by a script's getConfig() that raises", function()
      snapshot("enableGMCP")
      local wantGMCP = not getConfig("enableGMCP")
      local scriptGetConfig = getConfig
      finally(function()
        _G.getConfig = scriptGetConfig
        restore("enableGMCP")
      end)
      _G.getConfig = function()
        error("mudletspec getConfig override")
      end
      local called, ok, err = pcall(setConfig, {enableGMCP = wantGMCP, mapSymbolFontScaling = 99})
      _G.getConfig = scriptGetConfig
      assert.is_true(called, tostring(ok))
      assert.is_nil(ok)
      assert.is_truthy(tostring(err):find("mapSymbolFontScaling 99 is out of range", 1, true), tostring(err))
      assert.equals(wantGMCP, getConfig("enableGMCP"))
    end)

    it("names an unknown experiment from the table form", function()
      local ok, err = setConfig({["experiment.mudletspec.nosuchthing"] = false})
      assert.is_nil(ok)
      assert.is_truthy(tostring(err):find("experiment.mudletspec.nosuchthing", 1, true), tostring(err))
    end)

    -- the no-argument table is built from a list kept in Other.lua, which has
    -- to be told about every key the C++ side gains
    it("includes the IRC and the CHARSET/NEW-ENVIRON keys in the table", function()
      local cfg = getConfig()
      for _, key in ipairs({"enableCHARSET", "enableNEWENVIRON", "ircChannels", "ircHostName",
                            "ircHostPort", "ircHostSecure"}) do
        assert.is_not_nil(cfg[key], "getConfig() left out " .. key)
        assert.equals(getConfig(key), cfg[key], "getConfig() disagrees with getConfig('" .. key .. "')")
      end
      -- by name only: an unset nick reads as a random one, and the password is a credential
      assert.is_nil(cfg.ircNickName)
      assert.is_nil(cfg.ircPassword)
    end)

    it("restores the IRC server settings from a getConfig() snapshot", function()
      local keys = {"ircHostName", "ircHostPort", "ircChannels"}
      -- cleanup reads the originals by name: a snapshot missing the keys must not leave the test values behind
      for _, key in ipairs(keys) do
        snapshot(key)
      end
      finally(function()
        for _, key in ipairs(keys) do
          restore(key)
        end
      end)
      local saved = getConfig()
      assert.is_true(setConfig("ircHostName", "irc.example.org"))
      assert.is_true(setConfig("ircHostPort", saved.ircHostPort == 5499 and 5498 or 5499))
      assert.is_true(setConfig("ircChannels", "#mudletspec"))
      -- only these: the snapshot's boolean showSentText would turn "always" into "script"
      for _, key in ipairs(keys) do
        assert.is_true(setConfig(key, saved[key]))
      end
      assert.equals(saved.ircHostName, getConfig("ircHostName"))
      assert.equals(saved.ircHostPort, getConfig("ircHostPort"))
      assert.equals(saved.ircChannels, getConfig("ircChannels"))
    end)

    it("round-trips every boolean configuration option", function()
      local settable = 0
      for key, value in pairs(getConfig()) do
        if type(value) == "boolean" and not skipInGenericLoop[key] then
          snapshot(key)
          local ok, err = setConfig(key, not value)
          assert.is_true(ok, "setConfig refused boolean config key " .. key .. ": " .. tostring(err))
          assert.equals(not value, getConfig(key), "round-trip failed for boolean config key: " .. key)
          settable = settable + 1
          restore(key)
        end
      end
      assert.is_true(settable > 0, "expected at least one settable boolean config option")
    end)

    it("round-trips the showSentText enum without losing the mode", function()
      -- getConfig(key, true) returns the string form; the boolean form collapses
      -- 'always' and 'script' both onto true, so restore using the string form.
      -- Register the string original in originalValues so the teardown safety net
      -- can restore it if an assertion below fails partway through.
      local original = getConfig("showSentText", true)
      assert.is_string(original)
      originalValues.showSentText = original
      for _, mode in ipairs({"never", "always", "script"}) do
        assert.is_true(setConfig("showSentText", mode))
        assert.equals(mode, getConfig("showSentText", true))
      end
      -- the legacy boolean form reads false only for 'never'
      assert.is_true(setConfig("showSentText", "never"))
      assert.is_false(getConfig("showSentText"))
      assert.is_true(setConfig("showSentText", "always"))
      assert.is_true(getConfig("showSentText"))
      setConfig("showSentText", original)
      assert.equals(original, getConfig("showSentText", true))
      originalValues.showSentText = nil
    end)

    it("round-trips the 2D map room symbol font", function()
      local original = getConfig("mapSymbolFont")
      assert.is_string(original)
      snapshot("mapSymbolFont")

      -- pick an installed font that is not the one in use, so the assertion
      -- cannot pass by doing nothing. pairs() has no defined order, so sort.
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

      assert.is_true(setConfig("mapSymbolFont", otherFont))
      assert.equals(otherFont, getConfig("mapSymbolFont"))

      -- matched case-insensitively, read back as the font database spells it
      assert.is_true(setConfig("mapSymbolFont", otherFont:upper()))
      assert.equals(otherFont, getConfig("mapSymbolFont"))

      local ok, err = setConfig("mapSymbolFont", "No Such Font At All")
      assert.is_nil(ok)
      assert.is_string(err)
      assert.equals(otherFont, getConfig("mapSymbolFont"))

      restore("mapSymbolFont")
    end)

    it("round-trips the 2D map room symbol scaling factor", function()
      snapshot("mapSymbolFontScaling")
      assert.is_true(setConfig("mapSymbolFontScaling", 1.25))
      assert.equals(1.25, getConfig("mapSymbolFontScaling"))
      -- the ends of the range the preferences spin-box offers
      assert.is_true(setConfig("mapSymbolFontScaling", 0.50))
      assert.equals(0.50, getConfig("mapSymbolFontScaling"))
      assert.is_true(setConfig("mapSymbolFontScaling", 2.00))
      assert.equals(2.00, getConfig("mapSymbolFontScaling"))

      assert.is_true(setConfig("mapSymbolFontScaling", 1.10))
      -- NaN belongs in this list because it is the one value a plain range
      -- check does not stop: it compares false against both bounds. The
      -- infinities are here only to pin that they stay refused - the range
      -- check already handles those, and 0 is the value that would really do
      -- damage, blanking every room symbol.
      for _, value in ipairs({0.49, 2.01, -1, 0, 0/0, 1/0, -1/0}) do
        local ok, err = setConfig("mapSymbolFontScaling", value)
        assert.is_nil(ok, "setConfig accepted out-of-range value: " .. tostring(value))
        assert.is_string(err)
        assert.is_truthy(err:find("out of range", 1, true), err)
      end
      assert.equals(1.10, getConfig("mapSymbolFontScaling"))

      restore("mapSymbolFontScaling")
    end)

    -- The flag's whole effect on the font is the NoFontMerging style strategy
    -- bit, which is not visible from Lua at all - getConfig("mapSymbolFont")
    -- reports the family. So this only pins the round-trip; that setting a
    -- font afterwards does not silently drop the bit is pinned by
    -- test_pickingAFontKeepsTheOnlyUseSelectedStrategy in
    -- test/functional_tests/MapSymbolFontTest.cpp.
    it("round-trips the only-use-selected symbol font flag", function()
      snapshot("mapSymbolFontOnlyUseSelected")

      assert.is_true(setConfig("mapSymbolFontOnlyUseSelected", true))
      assert.is_true(getConfig("mapSymbolFontOnlyUseSelected"))

      assert.is_true(setConfig("mapSymbolFontOnlyUseSelected", false))
      assert.is_false(getConfig("mapSymbolFontOnlyUseSelected"))

      restore("mapSymbolFontOnlyUseSelected")
    end)

    -- The preferences have a whole dialog listing which room symbols the chosen
    -- font can draw; a script has only what setConfig hands back. The font is
    -- still taken, so the warning rides along with a true rather than
    -- replacing it.
    it("warns when the chosen symbol font cannot draw a symbol the map uses", function()
      snapshot("mapSymbolFont")

      -- U+10FFFD, the last codepoint of Private Use Plane 16. Nothing is
      -- assigned there, so no font on any machine this runs on has a glyph for
      -- it and the map is guaranteed to hold a symbol that cannot be drawn.
      local unrenderable = "\244\143\191\189"
      local roomId = createRoomID()
      assert.is_true(addRoom(roomId))
      assert.is_true(setRoomChar(roomId, unrenderable))

      local ok, warning = setConfig("mapSymbolFont", getConfig("mapSymbolFont"))
      assert.is_true(ok, "the font was refused outright rather than taken with a warning")
      assert.is_string(warning, "setConfig said nothing about a symbol that will show as the replacement character")
      assert.is_truthy(warning:find(unrenderable, 1, true), warning)

      -- and it stops saying so once nothing in the map needs that glyph
      assert.is_true(setRoomChar(roomId, "A"))
      local okAgain, warningAgain = setConfig("mapSymbolFont", getConfig("mapSymbolFont"))
      assert.is_true(okAgain)
      assert.is_falsy(warningAgain and warningAgain:find(unrenderable, 1, true), tostring(warningAgain))

      deleteRoom(roomId)
      restore("mapSymbolFont")
    end)

    it("round-trips the string enum options", function()
      local enums = {
        caretShortcut = {"none", "tab", "ctrltab", "f6"},
        blankLinesBehaviour = {"show", "hide", "replacewithspace"},
        controlCharacterHandling = {"asis", "oem", "picture"},
        ambiguousEAsianWidthCharacters = {"narrow", "wide", "auto"},
        mapperButton = {"scripted", "disabled", "default"},
      }
      local exercised = 0
      for key, values in pairs(enums) do
        if getConfig(key) ~= nil then
          snapshot(key)
          for _, value in ipairs(values) do
            assert.is_true(setConfig(key, value), "could not set " .. key .. " to " .. value)
            assert.equals(value, getConfig(key))
          end
          restore(key)
          exercised = exercised + 1
        end
      end
      assert.is_true(exercised > 0, "expected at least one string enum config option")
    end)

    -- With the mapper open these keys also reach the 2D map widget itself;
    -- BeforeMapWidget_spec.lua covers setting them with no mapper.
    describe("the map keys with the mapper open", function()
      before_each(function()
        assert.is_true(openMapWidget(), "these keys are meant to be set with the map widget open")
      end)

      it("round-trips mapExitSize", function()
        snapshot("mapExitSize")
        local target = getConfig("mapExitSize") == 4 and 6 or 4
        assert.is_true(setConfig("mapExitSize", target))
        assert.equals(target, getConfig("mapExitSize"))
        restore("mapExitSize")
      end)

      it("shows and hides a map info contributor by name", function()
        local name = "mudletSpecConfigMapInfo"
        assert.is_true(registerMapInfo(name, function() return "" end))
        finally(function() killMapInfo(name) end)
        assert.is_false(getMapInfo()[name], "a newly registered map info should start hidden")

        assert.is_true(setConfig("showMapInfo", name))
        assert.is_true(getMapInfo()[name])

        assert.is_true(setConfig("hideMapInfo", name))
        assert.is_false(getMapInfo()[name])
      end)

      describe("mapInfoColor", function()
        local original

        before_each(function()
          original = getConfig("mapInfoColor")
        end)

        after_each(function()
          setConfig("mapInfoColor", original)
        end)

        it("round-trips a colour with and without its alpha", function()
          assert.is_true(setConfig("mapInfoColor", {10, 20, 30, 40}))
          assert.same({10, 20, 30, 40}, getConfig("mapInfoColor"))

          assert.is_true(setConfig("mapInfoColor", {50, 60, 70}))
          assert.same({50, 60, 70, 255}, getConfig("mapInfoColor"), "a colour given without alpha should be opaque")
        end)

        it("refuses anything that is not a table", function()
          local ok, err = setConfig("mapInfoColor", "red")
          assert.is_nil(ok)
          assert.equals("mapInfoColor requires a table {r, g, b} or {r, g, b, a}", err)
        end)

        it("names the component that is missing", function()
          local cases = {
            {value = {}, message = "red component at index 1"},
            {value = {1}, message = "green component at index 2"},
            {value = {1, 2}, message = "blue component at index 3"},
          }
          for _, case in ipairs(cases) do
            local ok, err = setConfig("mapInfoColor", case.value)
            assert.is_nil(ok)
            assert.is_truthy(tostring(err):find(case.message, 1, true), tostring(err))
          end
          assert.same(original, getConfig("mapInfoColor"), "a refused colour was applied anyway")
        end)

        it("names the component that is out of range", function()
          local cases = {
            {value = {256, 0, 0}, message = "red value 256"},
            {value = {0, -1, 0}, message = "green value -1"},
            {value = {0, 0, 300}, message = "blue value 300"},
            {value = {0, 0, 0, 256}, message = "alpha value 256"},
          }
          for _, case in ipairs(cases) do
            local ok, err = setConfig("mapInfoColor", case.value)
            assert.is_nil(ok)
            assert.is_truthy(tostring(err):find(case.message, 1, true), tostring(err))
          end
          assert.same(original, getConfig("mapInfoColor"), "a refused colour was applied anyway")
        end)
      end)
    end)

    it("refuses a mapSymbolFont that is only whitespace", function()
      snapshot("mapSymbolFont")
      local before = getConfig("mapSymbolFont")
      local ok, err = setConfig("mapSymbolFont", "   ")
      assert.is_nil(ok)
      assert.equals("mapSymbolFont must not be empty", err)
      assert.equals(before, getConfig("mapSymbolFont"))
      restore("mapSymbolFont")
    end)

    it("errors on a wrongly typed value for a boolean option", function()
      -- setConfig defers to getVerifiedBool, which raises rather than silently
      -- coercing; the flag is never assigned so there is nothing to restore.
      assert.has_error(function() setConfig("enableGMCP", "not a boolean") end)
    end)

    it("rejects an invalid string for an enum option", function()
      snapshot("caretShortcut")
      local ok, err = setConfig("caretShortcut", "definitelyNotAValidShortcut")
      assert.is_nil(ok)
      assert.is_string(err)
      restore("caretShortcut")
    end)

    it("starts mapperButton on default each session and keeps the last good mode on a bad value", function()
      -- mapperButton is deliberately session-only (an uninstalled UI package
      -- must not leave the map button dead for good), so a fresh self-test
      -- profile has to read "default"
      snapshot("mapperButton")
      assert.equals("default", getConfig("mapperButton"))
      assert.is_true(setConfig("mapperButton", "scripted"))
      local ok, err = setConfig("mapperButton", "sideways")
      assert.is_nil(ok)
      assert.equals('mapperButton must be "default", "scripted" or "disabled", got "sideways"', err)
      assert.equals("scripted", getConfig("mapperButton"))
      restore("mapperButton")
    end)

    it("round-trips commandLineHistorySaveSize (numeric option)", function()
      snapshot("commandLineHistorySaveSize")
      assert.is_true(setConfig("commandLineHistorySaveSize", 42))
      assert.equals(42, getConfig("commandLineHistorySaveSize"))
      restore("commandLineHistorySaveSize")
    end)

    -- 1000000 is Host::scmMaxCommandLineHistorySaveSize: the save adds one to the
    -- size, so INT_MAX would overflow every time the profile closes; 0 is how
    -- saving the history is turned off
    it("refuses a commandLineHistorySaveSize below 0 or above 1000000", function()
      snapshot("commandLineHistorySaveSize")
      finally(function() restore("commandLineHistorySaveSize") end)
      assert.is_true(setConfig("commandLineHistorySaveSize", 42))
      for _, size in ipairs({-5, -1, 1000001, 2147483647}) do
        local ok, err = setConfig("commandLineHistorySaveSize", size)
        assert.is_nil(ok, "a size of " .. size .. " was taken")
        assert.equals("commandLineHistorySaveSize " .. size .. " is outside of the supported range of 0 to 1000000", err)
        assert.equals(42, getConfig("commandLineHistorySaveSize"))
      end
      assert.is_true(setConfig("commandLineHistorySaveSize", 0))
      assert.equals(0, getConfig("commandLineHistorySaveSize"))
      assert.is_true(setConfig("commandLineHistorySaveSize", 1000000))
      assert.equals(1000000, getConfig("commandLineHistorySaveSize"))
    end)

    -- A script saving the settings it changes and putting them back afterwards
    -- hands getConfig()'s answer straight back to setConfig(), so both have to
    -- speak the same unit - otherwise the rooms shrink every time it does.
    it("round-trips mapRoomSize in the unit setConfig takes", function()
      openMapWidget()
      snapshot("mapRoomSize")
      local target = getConfig("mapRoomSize") == 7 and 8 or 7
      assert.is_true(setConfig("mapRoomSize", target))
      assert.equals(target, getConfig("mapRoomSize"))

      assert.is_true(setConfig("mapRoomSize", getConfig("mapRoomSize")))
      assert.equals(target, getConfig("mapRoomSize"), "handing getConfig's answer back to setConfig changed the room size")
      restore("mapRoomSize")
    end)

    it("refuses a mapRoomSize below 1", function()
      assert.is_true(openMapWidget(), "could not open the map widget")
      snapshot("mapRoomSize")
      finally(function() restore("mapRoomSize") end)
      assert.is_true(setConfig("mapRoomSize", 7))
      for _, size in ipairs({0, -3}) do
        local ok, err = setConfig("mapRoomSize", size)
        assert.is_nil(ok)
        assert.equals("mapRoomSize must be at least 1, got " .. size, err)
        assert.equals(7, getConfig("mapRoomSize"))
      end
      assert.is_true(setConfig("mapRoomSize", 1))
      assert.equals(1, getConfig("mapRoomSize"))
    end)

    it("validates the undoServerWrapWidth range when the option exists", function()
      if getConfig("undoServerWrapWidth") == nil then
        -- option not present in this build; setting it is rejected as unknown
        assert.is_nil((setConfig("undoServerWrapWidth", 42)))
        return
      end
      snapshot("undoServerWrapWidth")
      assert.is_true(setConfig("undoServerWrapWidth", 42))
      assert.equals(42, getConfig("undoServerWrapWidth"))
      assert.is_nil((setConfig("undoServerWrapWidth", 10)))  -- below the minimum of 20
      assert.is_nil((setConfig("undoServerWrapWidth", 600))) -- above the maximum of 500
      restore("undoServerWrapWidth")
    end)

    -- The preferences store the exit size as 50 divided by the spin box value,
    -- 12.5 for a 4, and getConfig() answers that - so setConfig() has to take it
    -- back as it is for a script restoring the settings it changed.
    it("round-trips a mapExitSize that is not a whole number", function()
      assert.is_true(openMapWidget(), "could not open the map widget")
      snapshot("mapExitSize")
      finally(function() restore("mapExitSize") end)
      assert.is_true(setConfig("mapExitSize", 12.5))
      assert.equals(12.5, getConfig("mapExitSize"))

      assert.is_true(setConfig("mapExitSize", getConfig("mapExitSize")))
      assert.equals(12.5, getConfig("mapExitSize"), "handing getConfig's answer back to setConfig changed the exit size")
    end)

    -- The exit size divides the pen width, is saved with the profile to one
    -- decimal place and is turned back into a spin box integer by the
    -- preferences, so a value that is not a finite number of at least 1 must
    -- never reach it.
    it("rejects a mapExitSize that is not a finite number of at least 1", function()
      assert.is_true(openMapWidget(), "could not open the map widget")
      snapshot("mapExitSize")
      finally(function() restore("mapExitSize") end)
      assert.is_true(setConfig("mapExitSize", 10))
      assert.equals(10, getConfig("mapExitSize"))

      for _, bad in ipairs({ 0/0, math.huge, -math.huge, 0, -1, 0.5, 1e-300 }) do
        local ok, message = setConfig("mapExitSize", bad)
        assert.is_nil(ok, "setConfig accepted a mapExitSize of " .. tostring(bad))
        assert.is_truthy(tostring(message):find("at least 1", 1, true), tostring(message))
        assert.equals(10, getConfig("mapExitSize"), "a rejected mapExitSize of " .. tostring(bad) .. " still changed the exit size")
      end

      assert.is_true(setConfig("mapExitSize", 1))
      assert.equals(1, getConfig("mapExitSize"))
    end)

    it("returns nil and a message for an unknown key", function()
      local value, message = getConfig("totallyBogusConfigKey")
      assert.is_nil(value)
      assert.is_string(message)
    end)

    it("setConfig returns nil and a message for an unknown key", function()
      local ok, message = setConfig("totallyBogusConfigKey", true)
      assert.is_nil(ok)
      assert.is_string(message)
    end)

    it("getConfig and setConfig reject an empty key", function()
      assert.is_nil((getConfig("")))
      assert.is_nil((setConfig("", true)))
    end)

    it("setConfig applies a table of options in one call", function()
      snapshot("enableGMCP")
      snapshot("editorAutoComplete")
      local target = not getConfig("enableGMCP")
      local target2 = not getConfig("editorAutoComplete")
      setConfig({ enableGMCP = target, editorAutoComplete = target2 })
      assert.equals(target, getConfig("enableGMCP"))
      assert.equals(target2, getConfig("editorAutoComplete"))
      restore("enableGMCP")
      restore("editorAutoComplete")
    end)

    it("round-trips the certificate, game permission and Lua error options", function()
      for _, key in ipairs({ "sslIgnoreExpired", "sslIgnoreSelfSigned", "sslIgnoreAll", "acceptServerGUI", "acceptServerMedia", "echoLuaErrors" }) do
        snapshot(key)
        local target = not getConfig(key)
        assert.is_true(setConfig(key, target))
        assert.equals(target, getConfig(key))
        restore(key)
      end
    end)

    it("reads and changes the server encoding as getServerEncoding and setServerEncoding do", function()
      snapshot("serverEncoding")
      assert.equals(getServerEncoding(), getConfig("serverEncoding"))
      assert.is_true(setConfig("serverEncoding", "ISO 8859-1"))
      assert.equals("ISO 8859-1", getConfig("serverEncoding"))
      assert.equals("ISO 8859-1", getServerEncoding())
      assert.is_true(setConfig("serverEncoding", "ASCII"))
      assert.equals("ASCII", getConfig("serverEncoding"))
      local ok, message = setConfig("serverEncoding", "No Such Encoding")
      assert.is_nil(ok)
      assert.truthy(message:find("does not exist", 1, true))
      assert.equals("ASCII", getConfig("serverEncoding"))
      restore("serverEncoding")
    end)

    it("reads and changes the input line's command separator, history highlight, password masking and key bindings run", function()
      for _, key in ipairs({ "commandSeparator", "highlightHistory", "disablePasswordMasking", "runAllKeyMatches" }) do
        snapshot(key)
      end
      assert.equals(getCommandSeparator(), getConfig("commandSeparator"))
      assert.is_true(setConfig("commandSeparator", "|"))
      assert.equals("|", getConfig("commandSeparator"))
      assert.equals("|", getCommandSeparator())
      assert.is_true(setConfig("commandSeparator", ""))
      assert.equals("", getCommandSeparator())
      for _, key in ipairs({ "highlightHistory", "disablePasswordMasking", "runAllKeyMatches" }) do
        local was = getConfig(key)
        assert.equals("boolean", type(was))
        assert.is_true(setConfig(key, not was))
        assert.equals(not was, getConfig(key))
      end
      for _, key in ipairs({ "commandSeparator", "highlightHistory", "disablePasswordMasking", "runAllKeyMatches" }) do
        restore(key)
      end
    end)

    it("reads and changes the console colours as #rrggbb, and color_table follows", function()
      local keys = { "ansiRed", "ansiLightCyan", "foregroundColor", "backgroundColor", "commandForegroundColor", "commandBackgroundColor" }
      for _, key in ipairs(keys) do
        snapshot(key)
        assert.truthy(getConfig(key):match("^#%x%x%x%x%x%x$"))
      end
      assert.is_true(setConfig("ansiRed", "#12AB34"))
      assert.equals("#12ab34", getConfig("ansiRed"))
      assert.same({ 0x12, 0xab, 0x34 }, color_table.ansiRed)
      for _, key in ipairs(keys) do
        assert.is_true(setConfig(key, "#010203"))
        assert.equals("#010203", getConfig(key))
      end
      for _, bad in ipairs({ "red", "#12ab3", "#12ab345", "12ab34" }) do
        local ok, message = setConfig("ansiRed", bad)
        assert.is_nil(ok)
        assert.truthy(message:find("#rrggbb", 1, true))
      end
      assert.equals("#010203", getConfig("ansiRed"))
      for _, key in ipairs(keys) do
        restore(key)
      end
    end)

    it("keeps the console background's alpha when setConfig() changes its colour", function()
      local r, g, b, a = getBackgroundColor("main")
      finally(function()
        setBackgroundColor("main", r, g, b, a)
      end)
      setBackgroundColor("main", 10, 20, 30, 128)
      assert.is_true(setConfig("backgroundColor", getConfig("backgroundColor")))
      assert.same({ 10, 20, 30, 128 }, { getBackgroundColor("main") })
      assert.is_true(setConfig("backgroundColor", "#ff0000"))
      assert.same({ 255, 0, 0, 128 }, { getBackgroundColor("main") })
    end)

    it("keeps the game's current text colour when setConfig() is given the console colours it has", function()
      finally(function()
        feedTriggers("\27[0m\n")
      end)
      local keys = {
        "ansiBlack", "ansiRed", "ansiGreen", "ansiYellow", "ansiBlue", "ansiMagenta", "ansiCyan", "ansiWhite",
        "ansiLightBlack", "ansiLightRed", "ansiLightGreen", "ansiLightYellow", "ansiLightBlue", "ansiLightMagenta",
        "ansiLightCyan", "ansiLightWhite", "foregroundColor", "backgroundColor", "commandForegroundColor",
        "commandBackgroundColor",
      }
      local function coloursOfLine(text)
        for row = getLastLineNumber("main"), 0, -1 do
          if getLines("main", row, row + 1)[1] == text then
            moveCursor("main", 0, row)
            selectSection("main", 0, 1)
            local colours = { fg = { getFgColor("main") }, bg = { getBgColor("main") } }
            deselect("main")
            moveCursorEnd("main")
            return colours
          end
        end
      end
      feedTriggers("\27[31;42mbefore the restore\n")
      local before = coloursOfLine("before the restore")
      assert.same(color_table.ansiRed, before.fg)
      assert.same(color_table.ansiGreen, before.bg)
      assert.is_true(setConfig(getConfig(keys)))
      feedTriggers("after the restore\n")
      assert.same(before, coloursOfLine("after the restore"))
    end)

    it("keeps the main console's trimming batch when setConfig() is given the buffer size it has", function()
      local size, useMax = getConfig("consoleBufferSize"), getConfig("useMaxConsoleBufferSize")
      finally(function()
        setConfig("consoleBufferSize", size == 100 and 101 or 100)
        setConfig("consoleBufferSize", size)
        setConfig("useMaxConsoleBufferSize", useMax)
      end)
      assert.is_true(setConsoleBufferSize("main", 200, 10))
      for i = 1, 250 do
        echo("main", "line " .. i .. "\n")
      end
      assert.is_true(setConfig("consoleBufferSize", getConfig("consoleBufferSize")))
      assert.is_true(setConfig("useMaxConsoleBufferSize", getConfig("useMaxConsoleBufferSize")))
      for i = 1, 250 do
        echo("main", "line " .. i .. "\n")
      end
      assert.is_true(getLineCount("main") >= 190, "the console trimmed " .. 500 - getLineCount("main") .. " lines")
    end)

    it("reads and changes the game's colour redefinition, OSC 8 links and the new text alert", function()
      for _, key in ipairs({ "serverMayRedefineColors", "enableOSC8Hyperlinks", "alertOnNewData" }) do
        snapshot(key)
        local was = getConfig(key)
        assert.equals("boolean", type(was))
        assert.is_true(setConfig(key, not was))
        assert.equals(not was, getConfig(key))
        restore(key)
      end
    end)

    it("reads and changes the four borders around the main console, as setBorderTop() and the like do", function()
      local top, right, bottom, left = getBorderTop(), getBorderRight(), getBorderBottom(), getBorderLeft()
      finally(function()
        setBorderSizes(top, right, bottom, left)
      end)
      setBorderSizes(1, 2, 3, 4)
      assert.same({ 1, 2, 3, 4 }, { getConfig("borderTop"), getConfig("borderRight"), getConfig("borderBottom"), getConfig("borderLeft") })
      assert.equals(4, getConfig().borderLeft)
      assert.is_true(setConfig("borderTop", 10))
      assert.is_true(setConfig("borderRight", -20))
      assert.is_true(setConfig("borderBottom", 30.7))
      assert.is_true(setConfig("borderLeft", 1000000))
      assert.same({ 10, -20, 30, 1000000 }, { getBorderTop(), getBorderRight(), getBorderBottom(), getBorderLeft() })
      local ok, err = setConfig("borderLeft", 1000001)
      assert.is_nil(ok)
      assert.equals("borderLeft 1000001 is out of range, it must be between -1000000 and 1000000", err)
      assert.equals(1000000, getBorderLeft())
      assert.is_true(setConfig({ borderTop = 0, borderRight = 0, borderBottom = 0, borderLeft = 0 }))
      assert.same({ 0, 0, 0, 0 }, { getBorderTop(), getBorderRight(), getBorderBottom(), getBorderLeft() })
    end)

    it("reads and changes the map's colours as #rrggbb, keeping each one's alpha", function()
      local keys = { "mapBackgroundColor", "mapLinkColor", "mapRoomBorderColor", "mapGridColor", "mapAnsiRed", "mapAnsiLightWhite", "mapPlayerRoomOuterColor" }
      local r0, g0, b0, a0 = getMapBackgroundColor()
      finally(function()
        setMapBackgroundColor(r0, g0, b0, a0)
      end)
      for _, key in ipairs(keys) do
        snapshot(key)
        assert.truthy(getConfig(key):match("^#%x%x%x%x%x%x$"))
        assert.is_true(setConfig(key, "#12AB34"))
        assert.equals("#12ab34", getConfig(key))
      end
      local r, g, b = getMapBackgroundColor()
      assert.same({ 0x12, 0xab, 0x34 }, { r, g, b })
      setMapBackgroundColor(1, 2, 3, 100)
      assert.is_true(setConfig("mapBackgroundColor", "#12AB34"))
      assert.same({ 0x12, 0xab, 0x34, 100 }, { getMapBackgroundColor() })
      for _, bad in ipairs({ "red", "#12ab3", "#12ab345", "12ab34" }) do
        local ok, message = setConfig("mapLinkColor", bad)
        assert.is_nil(ok)
        assert.truthy(message:find("#rrggbb", 1, true))
      end
      for _, key in ipairs(keys) do
        restore(key)
      end
    end)

    it("reads and changes the alpha of the map's see-through colours, leaving the colours alone", function()
      local names = { "mapBackground", "mapGrid", "mapLowerLevel", "mapUpperLevel", "mapPlayerRoomOuter", "mapPlayerRoomInner" }
      for index, name in ipairs(names) do
        local alphaKey, colorKey = name .. "Alpha", name .. "Color"
        snapshot(alphaKey)
        snapshot(colorKey)
        assert.is_true(setConfig(colorKey, "#12ab34"))
        for _, alpha in ipairs({ 0, 255, 50 + index }) do
          assert.is_true(setConfig(alphaKey, alpha))
          assert.equals(alpha, getConfig(alphaKey))
        end
        assert.equals("#12ab34", getConfig(colorKey))
        assert.is_true(setConfig(colorKey, "#56cd78"))
        assert.equals(50 + index, getConfig(alphaKey))
        for _, bad in ipairs({ -1, 256 }) do
          local ok, message = setConfig(alphaKey, bad)
          assert.is_nil(ok)
          assert.truthy(message:find("0-255", 1, true))
        end
        assert.equals(50 + index, getConfig(alphaKey))
      end
      -- each key reached its own colour, and the older function reads the same alpha
      for index, name in ipairs(names) do
        assert.equals(50 + index, getConfig(name .. "Alpha"))
      end
      assert.equals(51, select(4, getMapBackgroundColor()))
      assert.is_number(getConfig().mapUpperLevelAlpha)
      for _, name in ipairs(names) do
        restore(name .. "Alpha")
        restore(name .. "Color")
      end
    end)

    it("reads and changes the map's border size, area exit arrows and player room marker", function()
      local keys = { "mapRoomBorderSize", "mapLargeAreaExitArrows", "mapPlayerRoomStyle", "mapPlayerRoomOuterDiameter", "mapPlayerRoomInnerDiameter" }
      for _, key in ipairs(keys) do
        snapshot(key)
      end
      assert.is_true(setConfig("mapRoomBorderSize", 12.5))
      assert.equals(12.5, getConfig("mapRoomBorderSize"))
      assert.is_nil(setConfig("mapRoomBorderSize", 0.5))
      local arrows = getConfig("mapLargeAreaExitArrows")
      assert.is_true(setConfig("mapLargeAreaExitArrows", not arrows))
      assert.equals(not arrows, getConfig("mapLargeAreaExitArrows"))
      for _, style in ipairs({ "redRing", "blueYellowRing", "customRing", "original" }) do
        assert.is_true(setConfig("mapPlayerRoomStyle", style))
        assert.equals(style, getConfig("mapPlayerRoomStyle"))
      end
      assert.is_nil(setConfig("mapPlayerRoomStyle", "square"))
      assert.is_true(setConfig("mapPlayerRoomOuterDiameter", 150))
      assert.equals(150, getConfig("mapPlayerRoomOuterDiameter"))
      assert.is_nil(setConfig("mapPlayerRoomOuterDiameter", 201))
      assert.is_true(setConfig("mapPlayerRoomInnerDiameter", 0))
      assert.equals(0, getConfig("mapPlayerRoomInnerDiameter"))
      assert.is_nil(setConfig("mapPlayerRoomInnerDiameter", 97))
      assert.equals(150, getConfig("mapPlayerRoomOuterDiameter"))
      for _, key in ipairs(keys) do
        restore(key)
      end
    end)

    it("getConfig returns a keyed table when given a list of keys", function()
      local result = getConfig({ "enableGMCP", "editorAutoComplete" })
      assert.is_table(result)
      assert.equals(getConfig("enableGMCP"), result.enableGMCP)
      assert.equals(getConfig("editorAutoComplete"), result.editorAutoComplete)
    end)

    -- The modern key and the negotiation-off key it replaced are two spellings
    -- of one flag, so a script written against either has to see what the other
    -- one did.
    it("keeps enableCHARSET the exact inverse of specialForceCharsetNegotiationOff", function()
      snapshot("enableCHARSET")
      assert.is_boolean(getConfig("enableCHARSET"))

      assert.is_true(setConfig("enableCHARSET", true))
      assert.is_true(getConfig("enableCHARSET"))
      assert.is_false(getConfig("specialForceCharsetNegotiationOff"))

      assert.is_true(setConfig("specialForceCharsetNegotiationOff", true))
      assert.is_false(getConfig("enableCHARSET"))

      restore("enableCHARSET")
    end)

    it("keeps enableNEWENVIRON the exact inverse of forceNewEnvironNegotiationOff", function()
      snapshot("enableNEWENVIRON")
      assert.is_boolean(getConfig("enableNEWENVIRON"))

      assert.is_true(setConfig("enableNEWENVIRON", true))
      assert.is_true(getConfig("enableNEWENVIRON"))
      assert.is_false(getConfig("forceNewEnvironNegotiationOff"))

      assert.is_true(setConfig("forceNewEnvironNegotiationOff", true))
      assert.is_false(getConfig("enableNEWENVIRON"))

      restore("enableNEWENVIRON")
    end)

    it("takes showSentText as a boolean, which is the legacy spelling of two of the modes", function()
      local original = getConfig("showSentText", true)
      originalValues.showSentText = original

      assert.is_true(setConfig("showSentText", false))
      assert.equals("never", getConfig("showSentText", true))

      assert.is_true(setConfig("showSentText", true))
      assert.equals("script", getConfig("showSentText", true))

      setConfig("showSentText", original)
      originalValues.showSentText = nil
    end)

    it("refuses a showSentText mode it does not have, and leaves the mode alone", function()
      -- if a refusal turns out to have applied the value after all, the
      -- assertion below fails with the mode already changed, so the teardown
      -- safety net has to know the string form of what it was
      local original = getConfig("showSentText", true)
      originalValues.showSentText = original

      -- the refusal is the only place a script can read which modes there are
      local ok, err = setConfig("showSentText", "sometimes")
      assert.is_nil(ok)
      assert.equals('showSentText must be "never", "always" or "script", got "sometimes"', err)
      assert.equals(original, getConfig("showSentText", true), "a rejected mode was applied anyway")

      -- a number is read as the string it would print as, so it is refused as
      -- a mode it does not have rather than as the wrong type
      local okNumber, errNumber = setConfig("showSentText", 42)
      assert.is_nil(okNumber)
      assert.equals('showSentText must be "never", "always" or "script", got "42"', errNumber)
      assert.equals(original, getConfig("showSentText", true))

      -- neither a boolean nor a string is not a mode at all
      local okType, errType = setConfig("showSentText", {})
      assert.is_nil(okType)
      assert.equals("showSentText must be a boolean or a string, got table", errType)
      assert.equals(original, getConfig("showSentText", true))
      originalValues.showSentText = nil
    end)

    -- Each of these keys refuses a value outside its own set. The refusal has to
    -- name the key and carry the set, because that list is the only place a
    -- script author can read what the key accepts - blankLinesBehaviour and
    -- controlCharacterHandling used to name other keys (#10391).
    local enumRefusals = {
      blankLinesBehaviour = 'blankLinesBehaviour must be "show", "hide" or "replacewithspace", got "sideways"',
      controlCharacterHandling = 'controlCharacterHandling must be "asis", "oem" or "picture", got "sideways"',
      ambiguousEAsianWidthCharacters = 'ambiguousEAsianWidthCharacters must be "narrow", "wide" or "auto", got "sideways"',
      caretShortcut = 'caretShortcut must be "none", "tab", "ctrltab" or "f6", got "sideways"',
    }
    for key, expected in pairs(enumRefusals) do
      it("names " .. key .. " and what it accepts when refusing a value, and changes nothing", function()
        snapshot(key)
        local before = getConfig(key)
        local ok, err = setConfig(key, "sideways")
        assert.is_nil(ok, key .. " accepted 'sideways'")
        assert.equals(expected, err)
        assert.equals(before, getConfig(key), key .. " was changed by a rejected value")
        restore(key)
      end)
    end

    -- A setting that changed raises sysSettingChanged with its getConfig key
    -- and the new value. Writing the value a setting already holds raises
    -- nothing, which is what keeps a handler that echoes the value back
    -- through setConfig from looping.
    describe("sysSettingChanged", function()
      -- Each entry keeps what the handler was handed plus what getConfig()
      -- returned from inside the handler: the second one is what says the
      -- setting was already updated when the event went out. The handler is
      -- killed by the caller's own finally(), because busted keeps only one of
      -- those per test and the restore has to share it.
      local function record()
        local events = {}
        local id = registerAnonymousEventHandler("sysSettingChanged", function(_, key, value)
          events[#events + 1] = {key = key, value = value, readBack = getConfig(key)}
        end)
        return events, function() killAnonymousEventHandler(id) end
      end

      local function assertOneEvent(events, key, value)
        assert.equals(1, #events, "expected one sysSettingChanged for " .. key .. ", got " .. #events)
        assert.equals(key, events[1].key)
        assert.equals(value, events[1].value, "the event carried " .. tostring(events[1].value) .. " for " .. key)
        assert.equals(value, events[1].readBack, "getConfig(\"" .. key .. "\") inside the handler did not read the new value")
      end

      local booleanKeys = {
        "muteMediaAPI",
        "muteMediaGame",
        "compactInputLine",
        "mapperPanelVisible",
        "enableClosedCaption",
        "advertiseScreenReader",
        "accessibleLabels",
        "announceIncomingText",
      }

      for _, key in ipairs(booleanKeys) do
        it("raises once when " .. key .. " changes, and not when it is set to what it holds", function()
          snapshot(key)
          local events, kill = record()
          finally(function()
            kill()
            restore(key)
          end)

          local target = not getConfig(key)

          assert.is_true(setConfig(key, target))
          assertOneEvent(events, key, target)

          assert.is_true(setConfig(key, target))
          assert.equals(1, #events, key .. " raised again for a value that did not change")
        end)
      end

      -- A handler is allowed to write the value back. The second write is a
      -- real change, so it raises in turn, and stops there because the third
      -- write would not change anything.
      it("lets a handler write the opposite value back without looping", function()
        snapshot("muteMediaAPI")
        setConfig("muteMediaAPI", false)

        local events = {}
        local vetoed = false
        local id = registerAnonymousEventHandler("sysSettingChanged", function(_, key, value)
          if key ~= "muteMediaAPI" then
            return
          end
          events[#events + 1] = value
          if value == true and not vetoed then
            vetoed = true
            setConfig("muteMediaAPI", false)
          end
        end)
        finally(function()
          killAnonymousEventHandler(id)
          restore("muteMediaAPI")
        end)

        assert.is_true(setConfig("muteMediaAPI", true))

        assert.is_false(getConfig("muteMediaAPI"), "the value the handler wrote back is not the one that stuck")
        assert.equals(2, #events, "expected the change and the handler's write-back, got " .. #events)
        assert.equals(true, events[1])
        assert.equals(false, events[2])
      end)
    end)

    describe("experiment keys", function()
      -- The two rendering experiments are a group, of which at most one may be
      -- on. An experiment is written to the profile, so whichever one the group
      -- arrived with is put back rather than the group being left switched off.
      local group = "experiment.rendering"
      local first = group .. ".originalish"
      local second = group .. ".more-transparent"

      local function allOff()
        setConfig(first, false)
        setConfig(second, false)
      end

      local function restoreGroup()
        local wasActive = getConfig(group .. ".active")
        return function()
          allOff()
          if wasActive then
            setConfig(group .. "." .. wasActive, true)
          end
        end
      end

      it("lists the experiments this build knows", function()
        local list = getConfig("experiment.list")
        assert.is_table(list)
        assert.is_true(#list > 0, "no experiments were listed")
        local names = {}
        for _, name in ipairs(list) do names[name] = true end
        assert.is_true(names[first], first .. " was not listed")
        assert.is_true(names[second], second .. " was not listed")
      end)

      it("reports an unknown experiment as off rather than refusing to read it", function()
        assert.is_false(getConfig("experiment.no.such.thing"))
      end)

      it("refuses to enable an experiment that is not on the list", function()
        local ok, err = setConfig("experiment.no.such.thing", true)
        assert.is_nil(ok)
        assert.is_true(err:find("experiment.no.such.thing", 1, true) ~= nil, tostring(err))
        assert.is_false(getConfig("experiment.no.such.thing"))
      end)

      it("lets at most one experiment in a group be active at a time", function()
        finally(restoreGroup())
        allOff()
        assert.is_nil(getConfig(group .. ".active"), "the group started with something active")

        assert.is_true(setConfig(first, true))
        assert.is_true(getConfig(first))
        assert.equals("originalish", getConfig(group .. ".active"))

        -- turning the sibling on has to turn this one off, or two mutually
        -- exclusive renderers are both live
        assert.is_true(setConfig(second, true))
        assert.is_false(getConfig(first), "the group let two experiments run at once")
        assert.equals("more-transparent", getConfig(group .. ".active"))

        assert.is_true(setConfig(second, false))
        assert.is_nil(getConfig(group .. ".active"))
      end)

      it("lists the experiments sorted, so a group's members sit together", function()
        local list = getConfig("experiment.list")
        local sorted = table.deepcopy(list)
        table.sort(sorted)
        assert.are.same(sorted, list)
      end)

      -- "experiment.3d-player-icon" is in no group, and "experiment.3dmap"
      -- is not a prefix of it, so it and the modern mapper can both be on
      it("lets experiments outside a shared group be on together", function()
        local mapper = "experiment.3dmap.modernmapper"
        local icon = "experiment.3d-player-icon"
        local mapperWas, iconWas = getConfig(mapper), getConfig(icon)
        finally(function()
          setConfig(mapper, mapperWas)
          setConfig(icon, iconWas)
        end)

        assert.is_true(setConfig(mapper, true))
        assert.is_true(setConfig(icon, true))
        assert.is_true(getConfig(mapper), "switching on " .. icon .. " switched off " .. mapper)
        assert.is_true(getConfig(icon))
      end)
    end)

    describe("IRC keys", function()
      -- These are stored in the profile rather than on the Host, and are the
      -- only config keys that read back through dlgIRC.
      local function ircFiles()
        local profile = getMudletHomeDir()
        -- the last is the application-wide default nick, which the nick writer also rewrites
        return {profile .. "/irc_host", profile .. "/irc_port", profile .. "/irc_secure",
          profile .. "/irc_channels", profile .. "/irc_nick", profile .. "/../../irc_nick"}
      end

      local function readIrcFile(path)
        local file = io.open(path, "rb")
        if not file then
          return nil
        end
        local data = file:read("*a")
        file:close()
        return data
      end

      local function writeIrcFile(path, data)
        if data == nil then
          os.remove(path)
          return
        end
        local file = assert(io.open(path, "wb"))
        file:write(data)
        file:close()
      end

      -- Put back byte for byte: a restore through setConfig() can be refused, and
      -- would leave a generated nick behind where none was stored
      local function snapshotIrc()
        local saved = {}
        for index, path in ipairs(ircFiles()) do
          saved[index] = readIrcFile(path)
        end
        return function()
          for index, path in ipairs(ircFiles()) do
            writeIrcFile(path, saved[index])
          end
        end
      end

      -- an ASCII QString as QDataStream writes it: a big-endian byte count, then UTF-16BE
      local function storedString(text)
        local utf16 = text:gsub(".", function(character) return "\0" .. character end)
        local size = #utf16
        return string.char(math.floor(size / 16777216) % 256, math.floor(size / 65536) % 256, math.floor(size / 256) % 256, size % 256) .. utf16
      end

      it("answers every IRC key with the documented type", function()
        assert.is_string(getConfig("ircHostName"))
        assert.is_number(getConfig("ircHostPort"))
        assert.is_boolean(getConfig("ircHostSecure"))
        assert.is_string(getConfig("ircChannels"))
        assert.is_string(getConfig("ircNickName"))
      end)

      it("round-trips the IRC connection settings", function()
        finally(snapshotIrc())

        assert.is_true(setConfig("ircHostName", "irc.mudlet-spec.invalid"))
        assert.equals("irc.mudlet-spec.invalid", getConfig("ircHostName"))

        assert.is_true(setConfig("ircHostPort", 6697))
        assert.equals(6697, getConfig("ircHostPort"))

        assert.is_true(setConfig("ircHostSecure", true))
        assert.is_true(getConfig("ircHostSecure"))
        assert.is_true(setConfig("ircHostSecure", false))
        assert.is_false(getConfig("ircHostSecure"))

        assert.is_true(setConfig("ircNickName", "MudletSpecNick"))
        assert.equals("MudletSpecNick", getConfig("ircNickName"))
      end)

      -- Channels go in as one space separated string and come back joined the
      -- same way, so a script can hand back what it read
      it("round-trips a space separated channel list", function()
        finally(snapshotIrc())

        assert.is_true(setConfig("ircChannels", "#mudlet #mudlet-spec"))
        assert.equals("#mudlet #mudlet-spec", getConfig("ircChannels"))
      end)

      it("refuses a port outside 1 to 65535 and keeps the stored one", function()
        finally(snapshotIrc())

        for _, port in ipairs({1, 65535, 6699}) do
          assert.is_true(setConfig("ircHostPort", port))
          assert.equals(port, getConfig("ircHostPort"))
        end
        for _, port in ipairs({-1, 0, 65536, 70000}) do
          local ok, err = setConfig("ircHostPort", port)
          assert.is_nil(ok, "port " .. port .. " was taken")
          assert.equals("invalid port number " .. port .. " given, it must be in range 1 to 65535", err)
          assert.equals(6699, getConfig("ircHostPort"))
        end
      end)

      it("refuses an empty host or nick name and keeps the stored one", function()
        finally(snapshotIrc())

        assert.is_true(setConfig("ircHostName", "irc.mudlet-spec.invalid"))
        local ok, err = setConfig("ircHostName", "")
        assert.is_nil(ok)
        assert.equals("hostname must not be empty", err)
        assert.equals("irc.mudlet-spec.invalid", getConfig("ircHostName"))

        assert.is_true(setConfig("ircNickName", "MudletSpecNick"))
        local appNick = readIrcFile(ircFiles()[6])
        ok, err = setConfig("ircNickName", "")
        assert.is_nil(ok)
        assert.equals("nick must not be empty", err)
        assert.equals("MudletSpecNick", getConfig("ircNickName"))
        assert.equals(appNick, readIrcFile(ircFiles()[6]), "the refused nick reached the application-wide default")
      end)

      it("refuses a host name holding a space or a line break and keeps the stored one", function()
        finally(snapshotIrc())

        assert.is_true(setConfig("ircHostName", "irc.mudlet-spec.invalid"))
        for _, host in ipairs({"   ", " irc.libera.chat", "irc.libera.chat\t", "irc.mudlet\nspec"}) do
          local ok, err = setConfig("ircHostName", host)
          assert.is_nil(ok, "'" .. host .. "' was taken")
          assert.is_truthy(err:find("must not hold a space or a line break", 1, true), err)
          assert.equals("irc.mudlet-spec.invalid", getConfig("ircHostName"))
        end
        local ok, err = setIrcServer("irc.mudlet\nspec")
        assert.is_nil(ok)
        assert.equals("unable to save hostname, reason: hostname \"irc.mudlet\\nspec\" must not hold a space or a line break", err)
        assert.equals("irc.mudlet-spec.invalid", getConfig("ircHostName"))
      end)

      it("refuses a channel list with a name that is not a channel", function()
        finally(snapshotIrc())

        assert.is_true(setConfig("ircChannels", "#mudlet-spec"))
        local refusals = {
          {"nohash", "nohash"},
          {"#mudlet nohash", "nohash"},
          {"#mudlet,#spec", "#mudlet,#spec"},
          {"#mudlet #a\tb", "#a\tb"},
        }
        for _, refusal in ipairs(refusals) do
          local ok, err = setConfig("ircChannels", refusal[1])
          assert.is_nil(ok, "'" .. refusal[1] .. "' was taken")
          assert.equals("channel name \"" .. refusal[2] .. "\" must start with #, &, + or ! and hold no space or comma", err)
          assert.equals("#mudlet-spec", getConfig("ircChannels"))
        end
        local ok, err = setConfig("ircChannels", "")
        assert.is_nil(ok)
        assert.equals("no (valid) channel names provided", err)
        assert.equals("#mudlet-spec", getConfig("ircChannels"))
      end)

      -- Profiles saved before the writers refused these still hold them
      it("reads past a stored channel name no writer takes any more", function()
        finally(snapshotIrc())

        writeIrcFile(ircFiles()[4], storedString("nohash #mudlet-spec"))
        assert.equals("#mudlet-spec", getConfig("ircChannels"))
        writeIrcFile(ircFiles()[4], storedString("nohash"))
        assert.equals("#mudlet", getConfig("ircChannels"))
        assert.is_true(setConfig("ircChannels", getConfig("ircChannels")))
      end)

      -- RFC 2811 "safe" channels, as IRCnet has
      it("keeps a stored channel with the ! prefix and takes a new one", function()
        finally(snapshotIrc())

        writeIrcFile(ircFiles()[4], storedString("#mudlet !ABCDEmychan"))
        assert.equals("#mudlet !ABCDEmychan", getConfig("ircChannels"))
        assert.is_true(setConfig("ircChannels", getConfig("ircChannels")))
        assert.is_true(setConfig("ircChannels", "!ABCDEspec"))
        assert.equals("!ABCDEspec", getConfig("ircChannels"))
      end)

      it("reads the default host in place of a stored one no writer takes any more", function()
        finally(snapshotIrc())

        for _, host in ipairs({" irc.libera.chat", "irc.libera.chat\t", "irc.mudlet spec", "irc.mudlet\nspec"}) do
          writeIrcFile(ircFiles()[1], storedString(host))
          assert.equals("irc.libera.chat", getConfig("ircHostName"), "stored '" .. host .. "' was handed out")
          assert.equals("irc.libera.chat", (getIrcServer()))
          assert.is_true(setConfig("ircHostName", getConfig("ircHostName")))
        end
      end)

      it("reads the default port in place of a stored one outside 1 to 65535", function()
        finally(snapshotIrc())

        writeIrcFile(ircFiles()[2], storedString("70000"))
        assert.equals(6667, getConfig("ircHostPort"))
      end)
    end)
  end)

  describe("Tests the functionality of phpTable", function()
    -- Collects the entire iteration rather than a keyed table: a duplicated key
    -- and a key left behind with a nil value are both only visible in the
    -- sequence the pairs iterator yields.
    local function entries(t)
      local collected = {}
      for key, value in t:pairs() do
        collected[#collected + 1] = tostring(key) .. "=" .. tostring(value)
      end
      return collected
    end

    -- specs that assert iteration order seed one key at a time: the constructor
    -- walks its arguments with pairs(), whose order is unspecified and is not
    -- insertion order
    it("should return a table which contains the keys and values of the tables passed in", function()
      local t = phpTable({ one = "1", two = "2" })
      assert.equals("1", t.one)
      assert.equals("2", t.two)
    end)

    it("should merge multiple tables given as arguments, with later tables winning", function()
      local t = phpTable({ a = 1, b = 1 }, { b = 2 })
      assert.equals(1, t.a)
      assert.equals(2, t.b)
    end)

    it("should iterate over its elements in insertion order using its pairs method", function()
      local t = phpTable({ first = 1 })
      t.second = 2
      local collected = {}
      for key, value in t:pairs() do
        collected[#collected + 1] = tostring(key) .. "=" .. tostring(value)
      end
      assert.same({ "first=1", "second=2" }, collected)
    end)

    it("should yield a key holding false only once after it is overwritten", function()
      local t = phpTable({ flag = false })
      assert.is_false(t.flag)
      t.flag = true
      assert.same({ "flag=true" }, entries(t))
    end)

    it("should delete a key holding false when it is assigned nil", function()
      local t = phpTable({ flag = false })
      t.flag = nil
      assert.is_nil(t.flag)
      assert.same({}, entries(t))
    end)

    it("should not register a key that never existed when it is assigned nil", function()
      local t = phpTable({ kept = 1 })
      t.ghost = nil
      assert.is_nil(t.ghost)
      assert.same({ "kept=1" }, entries(t))
    end)

    it("should keep the original position of a key when its value is overwritten", function()
      local t = phpTable({ a = 1 })
      t.b = 2
      t.a = 3
      local collected = {}
      for key, value in t:pairs() do
        collected[#collected + 1] = tostring(key) .. "=" .. tostring(value)
      end
      assert.same({ "a=3", "b=2" }, collected)
    end)

    it("should remove a key from iteration when its value is set to nil", function()
      local t = phpTable({ a = 1 })
      t.b = 2
      t.b = nil
      assert.is_nil(t.b)
      local keys = {}
      for key in t:pairs() do
        keys[#keys + 1] = key
      end
      assert.same({ "a" }, keys)
    end)

    it("should iterate over no elements when called with no arguments", function()
      local t = phpTable()
      local count = 0
      for _ in t:pairs() do
        count = count + 1
      end
      assert.equals(0, count)
    end)

    it("should error if given a non-nil argument that is not a table", function()
      local errfn = function() phpTable("not a table") end
      assert.error_matches(errfn, "table expected")
    end)
  end)

  describe("Tests table.save and table.load round-trips", function()
    local path

    before_each(function()
      -- a name no file holds yet, so the cleanup below can only delete what the spec wrote
      repeat
        path = string.format("%s/table-save-spec-%d.lua", getMudletHomeDir(), math.random(1e9))
      until not io.exists(path)
    end)

    after_each(function()
      os.remove(path)
    end)

    it("should bring back nested tables, a table reached twice and a table used as a key", function()
      local shared = { value = "shared" }
      local original = {
        name = "room",
        [3] = 7,
        exits = { north = 2, south = 4 },
        first = shared,
        second = shared,
        [{ "key" }] = { deeper = { deepest = true } },
      }

      table.save(path, original)
      local loaded = {}
      table.load(path, loaded)

      assert.equals("room", loaded.name)
      assert.equals(7, loaded[3])
      assert.same({ north = 2, south = 4 }, loaded.exits)
      assert.same({ value = "shared" }, loaded.first)
      assert.equals(loaded.first, loaded.second)
      local tableKeys = {}
      for key, value in pairs(loaded) do
        if type(key) == "table" then
          tableKeys[#tableKeys + 1] = { key = key, value = value }
        end
      end
      assert.equals(1, #tableKeys)
      assert.same({ "key" }, tableKeys[1].key)
      assert.same({ deeper = { deepest = true } }, tableKeys[1].value)
    end)

    it("should bring back every one of many nested tables", function()
      local rooms = {}
      for i = 1, 500 do
        rooms[i] = { id = i, exits = { north = i + 1, south = i - 1 } }
      end

      table.save(path, rooms)
      local loaded = {}
      table.load(path, loaded)

      assert.same(rooms, loaded)
    end)

    it("should bring back boolean keys and leave out keys and values it cannot write", function()
      local original = { flags = { [true] = "on", [false] = "off" }, [print] = "a function key", fn = print, keep = 1 }

      assert.is_true(table.save(path, original))
      local loaded = {}
      table.load(path, loaded)

      assert.same({ flags = { [true] = "on", [false] = "off" }, keep = 1 }, loaded)
    end)

    it("should leave the file as it was when saving fails part way through", function()
      table.save(path, { keep = "the previous save" })
      local realPickle = table.pickle
      finally(function() table.pickle = realPickle end)
      table.pickle = function() error("pickling failed") end

      assert.has_error(function() table.save(path, { keep = "never written" }) end)
      table.pickle = realPickle

      local loaded = {}
      table.load(path, loaded)
      assert.same({ keep = "the previous save" }, loaded)
    end)

    it("should leave the file as it was when joining what it serialised fails", function()
      table.save(path, { keep = "the previous save" })
      local realPickle = table.pickle
      finally(function() table.pickle = realPickle end)
      -- a chunk table.concat cannot join
      table.pickle = function(_, file) file:write({}) end

      assert.has_error(function() table.save(path, { keep = "never written" }) end)
      table.pickle = realPickle

      local loaded = {}
      table.load(path, loaded)
      assert.same({ keep = "the previous save" }, loaded)
    end)

    it("should bring back infinities and NaN", function()
      table.save(path, { inf = 1 / 0, neginf = -1 / 0, nan = 0 / 0, keep = 1 })
      local loaded = {}
      table.load(path, loaded)

      assert.equals(math.huge, loaded.inf)
      assert.equals(-math.huge, loaded.neginf)
      assert.is_true(loaded.nan ~= loaded.nan)
      assert.equals(1, loaded.keep)
    end)

    it("should keep the sign of zero and of the infinities, whichever is written first", function()
      -- built at run time: a -0 literal would share this function's constant slot for 0
      local negativeZero, zero = tonumber("-0"), tonumber("0")
      local loaded = {}

      table.save(path, { negativeZero, math.huge, -math.huge, zero })
      table.load(path, loaded)
      assert.is_true(1 / loaded[1] < 0)
      assert.equals(math.huge, loaded[2])
      assert.equals(-math.huge, loaded[3])
      assert.is_true(1 / loaded[4] > 0)

      loaded = {}
      table.save(path, { zero, negativeZero, [math.huge] = "inf key", [-math.huge] = "negative inf key" })
      table.load(path, loaded)
      assert.is_true(1 / loaded[1] > 0)
      assert.is_true(1 / loaded[2] < 0)
      assert.equals("inf key", loaded[math.huge])
      assert.equals("negative inf key", loaded[-math.huge])
    end)

    it("should keep members named after a Lua library, at any depth", function()
      local original = { math = 1, os = 2, io = 3, string = 4, table = 5, debug = 6, coroutine = 7,
        package = 8, _G = 9, _VERSION = 10, xpcall = 11, keep = 12, inner = { string = 3, math = 4 } }

      table.save(path, original)
      local loaded = {}
      table.load(path, loaded)

      assert.same(original, loaded)
    end)

    it("should save the globals table without the Lua libraries", function()
      _G.tableSaveSpecMarker = "saved from _G"
      finally(function() _G.tableSaveSpecMarker = nil end)

      assert.is_true(table.save(path, _G))
      local loaded = {}
      table.load(path, loaded)

      assert.equals("saved from _G", loaded.tableSaveSpecMarker)
      for _, name in ipairs({ "string", "table", "math", "os", "io", "debug", "coroutine", "package", "_G",
        "_VERSION", "xpcall" }) do
        assert.is_nil(loaded[name], name)
      end
    end)

    it("should leave out what a script put in place of a Lua library at the root of _G", function()
      -- only names table.save itself does not look up while it runs: string, table, io, math and _G are
      local names = { "os", "debug", "coroutine", "package", "xpcall" }
      local real = {}
      for _, name in ipairs(names) do
        real[name] = rawget(_G, name)
      end
      local function restore()
        for _, name in ipairs(names) do
          rawset(_G, name, real[name])
        end
      end
      finally(restore)

      for _, name in ipairs(names) do
        rawset(_G, name, { replacedBy = "a script" })
      end
      local ok = table.save(path, _G)
      restore()
      assert.is_true(ok)
      local loaded = {}
      table.load(path, loaded)

      for _, name in ipairs(names) do
        assert.is_nil(loaded[name], name)
      end
    end)

    it("should leave out a Lua library or _G reached from a data table", function()
      assert.is_true(table.save(path, { helpers = { text = string, env = _G }, keep = 1 }))
      local loaded = {}
      table.load(path, loaded)

      assert.same({ helpers = {}, keep = 1 }, loaded)
    end)

    it("should refuse to save without a table, and write nothing", function()
      assert.has_error(function() table.save(path) end, "table.save requires a table to save")
      assert.is_false(io.exists(path))
    end)

    it("should report a write or a close that fails", function()
      if not io.exists("/dev/full") then
        pending("needs /dev/full")
        return
      end
      -- more than the stdio buffer holds fails in the write, a few bytes only when closing
      for _, payload in ipairs({ string.rep("x", 10000), "x" }) do
        local ok, msg = table.save("/dev/full", { keep = payload })
        assert.is_nil(ok)
        assert.is_string(msg)
      end
    end)

    it("should leave out coroutine and userdata keys and values", function()
      local co = coroutine.create(function() end)
      local original = { co = co, out = io.stdout, [co] = "a coroutine key", [io.stdout] = "a userdata key", keep = 1 }

      assert.is_true(table.save(path, original))
      local loaded = {}
      table.load(path, loaded)

      assert.same({ keep = 1 }, loaded)
    end)

    it("should keep fractional numeric keys apart from the integer ones and keep every digit", function()
      local original = { [1] = "one", [1.5] = "float", [2.5] = "only", [-3.25] = "negative", precise = 0.1 + 0.2 }

      table.save(path, original)
      local loaded = {}
      table.load(path, loaded)

      assert.same(original, loaded)
      assert.equals(0.1 + 0.2, loaded.precise)
    end)

    it("should bring back every byte of a string key or value", function()
      local original = {
        leadingNewline = "\nleading newline",
        leadingCrlf = "\r\nleading crlf",
        loneReturn = "x\ry",
        nul = "a\0b",
        brackets = "]] and ]=] and [[",
        quote = 'say "hi"',
        backslash = "C:\\path\\",
        ["\nkey"] = 1,
        ["]]"] = 2,
        ['a "quoted" key'] = 3,
      }

      table.save(path, original)
      local loaded = {}
      table.load(path, loaded)

      assert.same(original, loaded)
    end)
  end)

  describe("Tests saveVars", function()
    it("should report whether it could write the store", function()
      local store = getMudletHomeDir() .. "/SavedVariables.lua"
      -- a name no file holds yet: a backup a killed run left behind may be the only copy of the store
      local backup
      repeat
        backup = string.format("%s.saveVars-spec-%d", store, math.random(1e9))
      until not io.exists(backup)
      local hadStore = io.exists(store)
      if hadStore then
        assert(os.rename(store, backup))
      end
      local savedTable = _G._saveTable
      finally(function()
        lfs.rmdir(store)
        os.remove(store)
        if hadStore then
          os.rename(backup, store)
        end
        _G._saveTable = savedTable
        _G.saveVarsSpecValue = nil
      end)
      _G._saveTable = nil
      _G.saveVarsSpecValue = "kept"
      remember("saveVarsSpecValue")

      -- a directory in its place: unlike a read-only file, that cannot be opened by root either
      lfs.mkdir(store)
      local ok, msg = saveVars()
      assert.is_nil(ok)
      assert.is_string(msg)
      assert.is_falsy(msg:find("flagged", 1, true))

      lfs.rmdir(store)
      assert.is_true(saveVars())
    end)
  end)

  describe("Tests remember, saveVars and loadVars", function()
    local storePath = getMudletHomeDir() .. "/SavedVariables.lua"
    local previousStore, previousSaveTable

    before_each(function()
      local file = io.open(storePath, "rb")
      previousStore = file and file:read("*a")
      if file then
        file:close()
      end
      previousSaveTable = _G._saveTable
      _G._saveTable = nil
    end)

    after_each(function()
      _G._saveTable = previousSaveTable
      _G.saveVarsSpecValue = nil
      _G.saveVarsSpecOther = nil
      if previousStore then
        local file = assert(io.open(storePath, "wb"))
        file:write(previousStore)
        file:close()
      else
        os.remove(storePath)
      end
    end)

    it("should leave the file as it was, and say so, when nothing was remembered", function()
      _G._saveTable = nil
      _G.saveVarsSpecValue = "kept"
      remember("saveVarsSpecValue")
      assert.is_true(saveVars())

      _G._saveTable = nil
      _G.saveVarsSpecValue = nil
      local saved, msg = saveVars()
      assert.is_nil(saved)
      assert.is_truthy(msg:find("no variable has been flagged with remember()", 1, true))

      loadVars()
      assert.equals("kept", _G.saveVarsSpecValue)
    end)

    it("should leave the file as it was when the remembered variable was still nil", function()
      _G.saveVarsSpecValue = "kept"
      remember("saveVarsSpecValue")
      assert.is_true(saveVars())

      _G._saveTable = nil
      _G.saveVarsSpecValue = nil
      remember("saveVarsSpecValue")
      local saved, msg = saveVars()
      assert.is_nil(saved)
      assert.is_string(msg)

      loadVars()
      assert.equals("kept", _G.saveVarsSpecValue)
    end)

    it("should keep saving what loadVars restored without a new remember()", function()
      _G.saveVarsSpecValue = 1
      _G.saveVarsSpecOther = 2
      remember("saveVarsSpecValue")
      remember("saveVarsSpecOther")
      assert.is_true(saveVars())

      _G._saveTable = nil
      _G.saveVarsSpecValue = nil
      _G.saveVarsSpecOther = nil
      loadVars()
      _G.saveVarsSpecValue = 5
      assert.is_true(saveVars())

      _G.saveVarsSpecValue = nil
      _G.saveVarsSpecOther = nil
      loadVars()
      assert.equals(5, _G.saveVarsSpecValue)
      assert.equals(2, _G.saveVarsSpecOther)
    end)

    it("should stop saving a restored variable once it is set to nil, even the last one", function()
      _G.saveVarsSpecValue = "kept"
      remember("saveVarsSpecValue")
      assert.is_true(saveVars())

      _G._saveTable = nil
      _G.saveVarsSpecValue = nil
      loadVars()
      _G.saveVarsSpecValue = nil
      assert.is_true(saveVars())

      _G._saveTable = nil
      loadVars()
      assert.is_nil(_G.saveVarsSpecValue)
    end)

    it("should save the remembered variable as it is at save time and load it back", function()
      _G.saveVarsSpecValue = { a = 1 }
      remember("saveVarsSpecValue")
      _G.saveVarsSpecValue = { a = 1, b = 2 }

      assert.is_true(saveVars())
      _G.saveVarsSpecValue = nil
      loadVars()

      assert.same({ a = 1, b = 2 }, _G.saveVarsSpecValue)
    end)

    it("should hand back what table.save reports when the write fails", function()
      _G.saveVarsSpecValue = "kept"
      remember("saveVarsSpecValue")
      local realSave = table.save
      finally(function() table.save = realSave end)
      table.save = function() return nil, "SavedVariables.lua: No space left on device" end

      local saved, msg = saveVars()
      table.save = realSave

      assert.is_nil(saved)
      assert.equals("SavedVariables.lua: No space left on device", msg)
    end)
  end)

  describe("Tests the functionality of translateTable", function()
    local language = "xx_TRANSLATETABLE"

    before_each(function()
      mudlet.translations[language] = { north = "nord", south = "sud" }
    end)

    after_each(function()
      mudlet.translations[language] = nil
    end)

    it("should translate each entry into the language asked for, in order", function()
      assert.are.same({ "sud", "nord" }, translateTable({ "south", "north" }, language))
    end)

    it("should keep an entry the language has no translation for", function()
      assert.are.same({ "nord", "up" }, translateTable({ "north", "up" }, language))
    end)

    it("should return nil and a message for a language with no translations", function()
      local result, msg = translateTable({ "north" }, "xx_NOSUCHLANGUAGE")
      assert.is_nil(result)
      assert.are.equal("xx_NOSUCHLANGUAGE doesn't have any translations for it", msg)
    end)

    it("should refuse data that is not a table", function()
      assert.has_error(function() translateTable("north", language) end,
        "translateTable: bad argument #1 type (input as table expected, got string!)")
    end)
  end)

  describe("Tests the functionality of getColorWildcard", function()
    -- 31 is the SGR code for red, which isAnsiFgColor() numbers 4
    local red = 4

    local function wildcardsFor(text)
      local results
      local id = tempTrigger("getColorWildcardMarker", function() results = { getColorWildcard(red) } end)
      local ok, msg = feedTelnet("\27[0mgetColorWildcardMarker " .. text .. "\27[0m\r\n")
      -- killed here rather than in finally(): busted keeps only a test's last finally,
      -- and one test calls this twice
      killTrigger(id)
      assert.is_true(ok, "start the suite with --offline, see the tests README - feedTelnet said: " .. tostring(msg))
      assert.is_truthy(results, "the trigger did not fire")
      return results[1]
    end

    it("should return each run of the colour in the order they appear", function()
      assert.are.same({ "RED", "X" }, wildcardsFor("plain \27[31mRED\27[0m mid \27[31mX\27[0m end"))
    end)

    it("should return a run that reaches the end of the line", function()
      assert.are.same({ "tail" }, wildcardsFor("abc \27[31mtail"))
      assert.are.same({ "T" }, wildcardsFor("abc \27[31mT"))
    end)

    it("should split runs that another colour separates", function()
      assert.are.same({ "A", "C" }, wildcardsFor("xx \27[31mA\27[0m\27[32mB\27[31mC\27[0m"))
    end)

    it("should return false when no text has the colour", function()
      assert.is_false(wildcardsFor("nothing red here"))
    end)

    it("should return whole characters from a line with non-ASCII text", function()
      assert.are.same({ "ÖÄ" }, wildcardsFor("ä \27[31mÖÄ\27[0m z"))
    end)

    it("should keep its place after a character outside the Basic Multilingual Plane", function()
      assert.are.same({ "😀x", "€" }, wildcardsFor("😀 \27[31m😀x\27[0m 😀\27[31m€\27[0m"))
    end)
  end)

    --[[
    TODO:
      lockExit()
      hasExitLock()
      registerAnonymousEventHandler()
      killAnonymousEventHandler()
      dispatchEventToFunctions()
      killtimeframe()
  ]]
end)

describe("Tests the timer API", function()
  -- These drive the real timer engine: every effect assertion is made after the
  -- timer has actually fired, observed through the waitForEvent test helper which
  -- pumps the Qt event loop rather than sleeping.

  -- Temporary timers are killed and permanent ones disabled after every spec, so
  -- no timer created here can still fire during a later spec, even if one of the
  -- assertions above the clean-up code fails.
  --
  -- Permanent timers cannot be deleted, only disabled, and the profile is written
  -- out when Mudlet closes: running the suite twice against the same profile
  -- starts the second run with the first run's (disabled) permanent timers still
  -- in place. Specs below therefore count relative to what already exists rather
  -- than assuming the timer they just made is the only one of its name.
  local temporaryTimerIds = {}
  local permanentTimerNames = {}
  local settleCounter = 0

  local function trackTemp(id)
    if type(id) == "number" and id > 0 then
      table.insert(temporaryTimerIds, id)
    end
    return id
  end

  local function trackPerm(name)
    table.insert(permanentTimerNames, name)
    return name
  end

  -- Waits for one of this block's own events, reporting the timeout message
  -- instead of a bare nil when the event never arrives.
  local function waitFor(eventName)
    local name, message = waitForEvent(eventName, 5000)
    assert.equals(eventName, name, "waiting for " .. eventName .. ": " .. tostring(message))
    return name
  end

  -- installPackage() answers true but holds the install over while a profile save runs
  local function waitForPackage(name)
    for _ = 1, 100 do
      if table.contains(getPackages(), name) then
        return true
      end
      pumpEvents(50)
    end
    return false
  end

  -- Returns once `seconds` of real time have passed, by waiting for an event
  -- raised from a real timer. Lua runs to completion between event loop turns, so
  -- the timer cannot have fired before the wait below is in place. Each call gets
  -- its own event name so that a settling timer which outlived a failing spec can
  -- never satisfy a later one.
  local function settle(seconds)
    settleCounter = settleCounter + 1
    local eventName = "w2aTimerSpecSettled" .. settleCounter
    trackTemp(tempTimer(seconds, function() raiseEvent(eventName) end))
    waitFor(eventName)
  end

  before_each(function()
    _G.W2aTimerSpec = {fired = 0, order = {}}
  end)

  after_each(function()
    for _, id in ipairs(temporaryTimerIds) do
      pcall(killTimer, id)
    end
    temporaryTimerIds = {}
    for _, name in ipairs(permanentTimerNames) do
      pcall(disableTimer, name)
    end
    permanentTimerNames = {}
    _G.W2aTimerSpec = nil
    _G.W2aPermTimerFires = nil
  end)

  describe("Tests the functionality of tempTimer", function()
    it("errors when called without a delay", function()
      assert.has_error(function() tempTimer() end)
    end)

    it("errors when the delay is not a number", function()
      assert.has_error(function() tempTimer({}, [[]]) end)
    end)

    it("errors when the body is neither a string nor a function", function()
      assert.has_error(function() tempTimer(0.1, {}) end)
    end)

    it("returns -1 and a message when the code does not compile", function()
      -- the delay is distinctive, and the compiled chunk is named after the
      -- timer's numeric id, so nothing but a leak can put it in the message
      local id, message = tempTimer(0.125, "this is ( not lua")
      assert.equals(-1, id)
      assert.is_string(message, "the failure should come with a message")
      assert.is_truthy(message:find("compile", 1, true),
        "the failure should say the code could not be compiled, got: " .. tostring(message))
      -- and the reason has to be what Lua said about the code
      assert.is_truthy(message:find("near", 1, true),
        "the reason should be the Lua error, got: " .. tostring(message))
      assert.is_falsy(message:find("0.125", 1, true),
        "the delay must not be reported as the Lua error, got: " .. tostring(message))
      -- plain text for Lua, not the editor's rich text
      assert.is_truthy(message:find([[[string "Timer:]], 1, true), "the chunk name should be quoted as Lua quotes it, got: " .. message)
      assert.is_falsy(message:find("&quot;", 1, true), "the reason was HTML escaped: " .. message)
      assert.is_falsy(message:find("<b>", 1, true), "the reason was wrapped in rich text markup: " .. message)
    end)

    it("permTimer gives the reason a body does not compile as plain text", function()
      -- "..." parses on its own, so only the compile of the timer's wrapping function rejects it
      local ok, err = pcall(permTimer, "W2aPermTimerNoCompile", "", 30, [[print(...)]])
      assert.is_false(ok, "a body that does not compile must not create a timer")
      err = tostring(err)
      assert.is_truthy(err:find([[[string "Timer: W2aPermTimerNoCompile"]], 1, true), "the chunk name should be quoted as Lua quotes it, got: " .. err)
      assert.is_truthy(err:find("outside a vararg function", 1, true), "the reason should be the Lua error, got: " .. err)
      assert.is_falsy(err:find("&quot;", 1, true), "the reason was HTML escaped: " .. err)
      assert.is_falsy(err:find("<b>", 1, true), "the reason was wrapped in rich text markup: " .. err)
    end)

    it("errors for a negative delay", function()
      -- an unguarded negative delay wraps around the 24 hour clock into a timer
      -- that fires almost a day later, so it has to be rejected outright
      assert.has_error(function() tempTimer(-1, [[]]) end)
      assert.has_error(function() tempTimer(-1, function() end) end)
    end)

    it("errors for a delay of a day or more, which wraps around to zero", function()
      assert.has_error(function() tempTimer(86400, [[]]) end)
    end)

    it("errors for a delay that only rounds up onto the day", function()
      -- the delay becomes the interval through qRound(time * 1000), so a delay
      -- of under 86400 seconds can still reach 86400000ms and wrap around to no
      -- interval at all: it is the rounded milliseconds that have to be bounded
      local ok, err = pcall(tempTimer, 86399.9999, [[]])
      assert.is_false(ok,
        "a delay rounding up to a whole day wraps to a zero interval and must be rejected")
      assert.is_truthy(tostring(err):find("bad argument #1", 1, true),
        "the delay should be reported as the offending argument, got: " .. tostring(err))
      local id = trackTemp(tempTimer(86399.4, [[]]))
      assert.is_true(id > 0, "a delay under the day once rounded should still be accepted")
      assert.is_true(killTimer(id))
    end)

    it("fires a code-string body in the global environment", function()
      trackTemp(tempTimer(0.05, [[
        _G.W2aTimerSpec.fired = _G.W2aTimerSpec.fired + 1
        raiseEvent("w2aTempTimerFired")
      ]]))
      waitFor("w2aTempTimerFired")
      assert.equals(1, _G.W2aTimerSpec.fired)
    end)

    it("counts down a code-string timer from the moment it is made", function()
      local id = trackTemp(tempTimer(5, [[_G.W2aTimerSpec.fired = _G.W2aTimerSpec.fired + 1]]))
      assert.equals(1, isActive(id, "timer"))
      local left = remainingTime(id)
      assert.is_true(left > 4.5 and left <= 5, "a new 5s timer should have about 5s left, got: " .. tostring(left))
      assert.is_true(killTimer(id))
    end)

    it("fires a function body", function()
      trackTemp(tempTimer(0.05, function()
        _G.W2aTimerSpec.fired = _G.W2aTimerSpec.fired + 1
        raiseEvent("w2aTempTimerFunctionFired")
      end))
      waitFor("w2aTempTimerFunctionFired")
      assert.equals(1, _G.W2aTimerSpec.fired)
    end)

    it("fires a zero delay timer", function()
      trackTemp(tempTimer(0, function() raiseEvent("w2aZeroDelayTimerFired") end))
      waitFor("w2aZeroDelayTimerFired")
    end)

    it("does not repeat by default", function()
      -- a repeating 50ms timer would have fired several times over the 150ms below
      trackTemp(tempTimer(0.05, function()
        _G.W2aTimerSpec.fired = _G.W2aTimerSpec.fired + 1
      end))
      settle(0.15)
      assert.equals(1, _G.W2aTimerSpec.fired)
    end)

    it("errors when the repeating argument is not a boolean", function()
      assert.has_error(function() tempTimer(0.1, [[]], "w2aNotABoolean") end)
    end)

    -- Nothing in Lua can turn on echoing Lua errors to the main console, so this
    -- loads a profile that has it on and reads that profile's console back
    it("runs nothing and reports nothing for a timer with no code", function()
      if not os.getenv("MUDLET_TEST_MODE") then
        pending("waiting for the other profile needs pumpEvents(), which is refused outside MUDLET_TEST_MODE")
        return
      end
      local name = "mudlet-spec-empty-code-timer"
      local directory = getMudletHomeDir():match("^(.*)[/\\]") .. "/" .. name
      local marker = directory .. "/mudlet-spec-fixture"
      local function removeTree(path)
        if lfs.attributes(path, "mode") ~= "directory" then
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
      -- the marker goes last, so a fixture that could not be fully deleted is
      -- still known to be this spec's and the next run can finish the job
      local function removeFixture()
        for entry in lfs.dir(directory) do
          if entry ~= "." and entry ~= ".." and entry ~= "mudlet-spec-fixture" then
            removeTree(directory .. "/" .. entry)
          end
        end
        local remaining = 0
        for _ in lfs.dir(directory) do
          remaining = remaining + 1
        end
        if remaining == 3 then
          os.remove(marker)
          lfs.rmdir(directory)
        end
      end
      local function loaded()
        local entry = getProfiles()[name]
        return entry ~= nil and entry.loaded
      end
      if lfs.attributes(marker) then
        removeFixture()
      end
      assert.is_nil(lfs.attributes(marker), "could not delete this spec's leftover profile at " .. directory)
      assert.is_nil(lfs.attributes(directory), "a profile named " .. name .. " already exists and is not this spec's to delete")
      -- closing a profile saves the shared window layout beside the profiles
      -- directory, which the next Mudlet start reads, so put it back afterwards
      local configurationDirectory = directory:match("^(.*)[/\\]profiles[/\\]")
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
      local consoleText
      local handler = registerAnonymousEventHandler("mudletSpecEmptyTimerConsole", function(_, text)
        consoleText = text
      end)
      finally(function()
        killAnonymousEventHandler(handler)
        if loaded() then
          closeProfile(name)
        end
        for _ = 1, 100 do
          if not loaded() then
            break
          end
          pumpEvents(50)
        end
        if lfs.attributes(marker) then
          removeFixture()
        end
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
      assert(lfs.mkdir(directory), "could not create " .. directory)
      assert(io.open(marker, "w"), "could not create " .. marker):close()
      assert(lfs.mkdir(directory .. "/current"), "could not create " .. directory .. "/current")
      -- the raising timer shows that this profile does put Lua errors on its console
      local script = [[
tempTimer(0.05, "", true)
tempTimer(0.05, "")
tempTimer(0.1, function() error("mudletSpecEmptyTimer" .. "Control") end)
tempTimer(0.5, function() raiseGlobalEvent("mudletSpecEmptyTimerConsole", table.concat(getLines("main", 0, getLastLineNumber("main") + 1), "\n")) end)]]
      local file = assert(io.open(directory .. "/current/2026-01-01#00-00-00.xml", "w"))
      file:write([[<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE MudletPackage>
<MudletPackage version="1.001">
  <HostPackage><Host mEchoLuaErrors="yes"></Host></HostPackage>
  <ScriptPackage>
    <Script isActive="yes" isFolder="no">
      <name>mudlet-spec-empty-code-timer</name>
      <packageName></packageName>
      <script>]] .. script .. [[</script>
      <eventHandlerList />
    </Script>
  </ScriptPackage>
</MudletPackage>
]])
      file:close()

      assert.is_true(loadProfile(name, true))
      for _ = 1, 100 do
        if consoleText then
          break
        end
        pumpEvents(50)
      end

      assert.is_string(consoleText, "the other profile never reported its console")
      assert.is_truthy(consoleText:find("mudletSpecEmptyTimerControl", 1, true), "the other profile did not show its Lua errors, so this spec cannot see one: " .. consoleText)
      -- word wrap breaks a long error line across console lines
      local unwrapped = consoleText:gsub("\n", "")
      assert.is_falsy(unwrapped:find("func reference not found", 1, true), "a timer with no code tried to call a Lua function: " .. consoleText)
    end)

    it("repeats until killed when the repeating argument is true", function()
      local id = trackTemp(tempTimer(0.02, [[
        _G.W2aTimerSpec.fired = _G.W2aTimerSpec.fired + 1
        raiseEvent("w2aRepeatingTimerFired")
      ]], true))
      assert.is_true(id > 0)
      -- three separate waits, so each firing has to happen for itself
      waitFor("w2aRepeatingTimerFired")
      waitFor("w2aRepeatingTimerFired")
      waitFor("w2aRepeatingTimerFired")
      assert.is_true(killTimer(id))
      assert.is_true(_G.W2aTimerSpec.fired >= 3,
        "a repeating timer should fire more than once, fired " .. tostring(_G.W2aTimerSpec.fired) .. " times")
    end)

    it("runs a timer scheduled from inside another timer", function()
      trackTemp(tempTimer(0, function()
        table.insert(_G.W2aTimerSpec.order, "outer")
        trackTemp(tempTimer(0, function()
          table.insert(_G.W2aTimerSpec.order, "inner")
          raiseEvent("w2aNestedTimerFired")
        end))
      end))
      waitFor("w2aNestedTimerFired")
      assert.are.same({"outer", "inner"}, _G.W2aTimerSpec.order)
    end)
  end)

  describe("Tests the functionality of killTimer", function()
    -- killTimer looks its argument up by name; temporary timers are simply named
    -- after the id it returns, which is why passing that id works.
    it("errors when called without an argument", function()
      assert.has_error(function() killTimer() end)
    end)

    it("returns false when nothing of that name exists", function()
      assert.is_false(killTimer("w2aNoSuchTimerName"))
    end)

    it("returns false for a permanent timer, which cannot be killed", function()
      local before = exists("W2aPermTimerUnkillable", "timer")
      assert.is_true(permTimer(trackPerm("W2aPermTimerUnkillable"), "", 30, [[]]) > 0)
      assert.equals(before + 1, exists("W2aPermTimerUnkillable", "timer"))
      assert.is_false(killTimer("W2aPermTimerUnkillable"))
      assert.equals(before + 1, exists("W2aPermTimerUnkillable", "timer"),
        "a permanent timer survives killTimer")
    end)

    it("finds a temporary timer behind a same-named permanent one", function()
      -- a permanent timer can share a temporary's name (its id), and must be
      -- passed over rather than reported as a failure
      local seed = trackTemp(tempTimer(10, [[]]))
      killTimer(seed)
      -- permTimer itself takes seed + 1, so the next temporary takes seed + 2
      local sharedName = tostring(seed + 2)
      assert.is_true(permTimer(trackPerm(sharedName), "", 30, [[]]) > 0)

      local tempId = trackTemp(tempTimer(10, [[]]))
      assert.are.equal(seed + 2, tempId, "ids should still be handed out in sequence")
      assert.is_true(killTimer(tempId), "killTimer must pass over the permanent timer")
    end)

    -- A package can carry temporary timers, which install inside its folder;
    -- only top level temporaries were ever killTimer()'s to free
    describe("with temporary timers inside a package", function()
      local function timerXml(name, folder, inner)
        return string.format([[<%s isActive="yes" isFolder="%s" isTempTimer="yes" isOffsetTimer="no">
<name>%s</name><script></script><command></command><packageName></packageName><time>00:00:30.000</time>%s</%s>
]], folder and "TimerGroup" or "Timer", folder and "yes" or "no", name, inner or "", folder and "TimerGroup" or "Timer")
      end

      local function installTimers(packageName, body)
        local path = getMudletHomeDir() .. "/" .. packageName .. ".xml"
        local file = assert(io.open(path, "w"))
        file:write([[<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE MudletPackage>
<MudletPackage version="1.001">
	<TimerPackage>
]] .. body .. [[
	</TimerPackage>
</MudletPackage>
]])
        file:close()
        assert.is_true(installPackage(path))
        assert.is_true(waitForPackage(packageName), "the " .. packageName .. " package was not installed")
        return path
      end

      local function removeTimers(packageName, path)
        uninstallPackage(packageName)
        os.remove(path)
      end

      local function settle()
        -- the deferred deletes are flushed once a timer has fired
        trackTemp(tempTimer(0, function() raiseEvent("otherSpecKillSettled") end))
        assert.equals("otherSpecKillSettled", waitForEvent("otherSpecKillSettled", 5000))
      end

      it("leaves them to their package, under their name or the id they were made with", function()
        local grandchildren = ""
        for i = 1, 4 do
          grandchildren = grandchildren .. timerXml("OtherSpecKillGrandchild" .. i)
        end
        local path = installTimers("OtherSpecKillPackage",
          timerXml("OtherSpecKillFolder", true, timerXml("OtherSpecKillTempChild"))
          .. timerXml("OtherSpecKillTempGroup", true, grandchildren))
        finally(function() removeTimers("OtherSpecKillPackage", path) end)

        local id = findItems("OtherSpecKillTempChild", "timer")[1]
        assert.is_not_nil(id)
        assert.is_false(killTimer(tostring(id)))
        assert.is_false(killTimer("OtherSpecKillTempChild"))
        -- a temporary group inside the package frees its own timers, so
        -- killing them as well would free each one twice
        for i = 1, 4 do
          assert.is_false(killTimer("OtherSpecKillGrandchild" .. i))
        end
        assert.is_false(killTimer("OtherSpecKillTempGroup"))

        settle()
        assert.are.equal(1, exists("OtherSpecKillTempChild", "timer"))
        for i = 1, 4 do
          assert.are.equal(1, exists("OtherSpecKillGrandchild" .. i, "timer"))
        end
      end)
    end)

    it("returns false the second time, as the timer is already dead", function()
      local id = trackTemp(tempTimer(10, [[]]))
      assert.is_true(killTimer(id))
      assert.is_false(killTimer(id),
        "killing an already killed timer achieves nothing and has to say so")
      -- the object itself is only freed by the timer unit's deferred cleanup,
      -- so check the state a user can see straight away instead
      assert.equals(0, isActive(id, "timer"), "a killed timer is no longer active")
      local left, message = remainingTime(id)
      assert.is_nil(left, "a killed timer is no longer counting down")
      -- "inactive" rather than "not a valid timerID" pins that the timer is
      -- still present and merely stopped, which is what the second kill saw
      assert.is_truthy(tostring(message):find("inactive", 1, true),
        "the killed timer should still be present but stopped, got: " .. tostring(message))
    end)

    it("returns false for a one-shot timer that has already fired", function()
      -- a fired one-shot temporary timer is queued for the same deferred cleanup
      -- a killed one is, so it is just as dead - which is what the manual has
      -- always said killTimer reports
      local id = trackTemp(tempTimer(0, function() raiseEvent("w2aOneShotFinished") end))
      waitFor("w2aOneShotFinished")
      assert.is_false(killTimer(id),
        "a one-shot timer that has already fired cannot be killed again")
    end)

    it("stops a pending timer from ever firing and deactivates it", function()
      local id = trackTemp(tempTimer(0.05, function()
        _G.W2aTimerSpec.fired = _G.W2aTimerSpec.fired + 1
      end))
      assert.equals(1, isActive(id, "timer"))
      assert.is_true(killTimer(id))
      -- the killed timer object itself is only freed by the timer unit's deferred
      -- cleanup, so check the state a user can see straight away instead
      assert.equals(0, isActive(id, "timer"), "a killed timer is no longer active")
      assert.is_nil((remainingTime(id)), "a killed timer is no longer counting down")
      settle(0.15)
      assert.equals(0, _G.W2aTimerSpec.fired, "a killed timer must never fire")
    end)

    it("stops a repeating timer", function()
      local id = trackTemp(tempTimer(0.02, function()
        _G.W2aTimerSpec.fired = _G.W2aTimerSpec.fired + 1
        if _G.W2aTimerSpec.fired == 2 then raiseEvent("w2aRepeatingTimerToKill") end
      end, true))
      waitFor("w2aRepeatingTimerToKill")
      assert.is_true(killTimer(id))
      local firedWhenKilled = _G.W2aTimerSpec.fired
      settle(0.15)
      assert.equals(firedWhenKilled, _G.W2aTimerSpec.fired,
        "a killed repeating timer must not fire again")
    end)

    it("kills a repeating timer from inside its own callback", function()
      -- killing a timer while its own body is running is the deferred-delete
      -- path: the timer unit may only free the object once the callback has
      -- returned, but the kill still has to stop it firing again
      local id
      id = trackTemp(tempTimer(0.02, function()
        _G.W2aTimerSpec.fired = _G.W2aTimerSpec.fired + 1
        _G.W2aTimerSpec.killed = killTimer(id)
        _G.W2aTimerSpec.killedAgain = killTimer(id)
        raiseEvent("w2aSelfKillingTimerFired")
      end, true))
      waitFor("w2aSelfKillingTimerFired")
      assert.is_true(_G.W2aTimerSpec.killed,
        "killTimer should report success from inside the timer's own callback")
      assert.is_false(_G.W2aTimerSpec.killedAgain,
        "killing the same timer twice from inside its own callback must fail the second time")
      local firedWhenKilled = _G.W2aTimerSpec.fired
      settle(0.15)
      assert.equals(firedWhenKilled, _G.W2aTimerSpec.fired,
        "a self-killed timer must not fire again")
    end)
  end)

  describe("Tests the functionality of remainingTime", function()
    it("errors when given something that is neither a number nor a string", function()
      assert.has_error(function() remainingTime({}) end)
    end)

    it("returns nil and a message for a number that is not a timer id", function()
      local left, message = remainingTime(999999)
      assert.is_nil(left)
      assert.is_string(message)
      assert.is_truthy(message:find("999999", 1, true))
    end)

    it("returns nil and a message for a name that is not a timer", function()
      local left, message = remainingTime("w2aNoSuchTimerName")
      assert.is_nil(left)
      assert.is_string(message)
      assert.is_truthy(message:find("w2aNoSuchTimerName", 1, true))
    end)

    it("returns nil and a message for an inactive timer", function()
      -- permanent timers are created inactive, so their QTimer is not running
      assert.is_true(permTimer(trackPerm("W2aPermTimerIdle"), "", 30, [[]]) > 0)
      local left, message = remainingTime("W2aPermTimerIdle")
      assert.is_nil(left)
      assert.is_string(message)
      assert.is_truthy(message:find("inactive", 1, true))
    end)

    it("reports the time left on a pending temporary timer in seconds", function()
      local id = trackTemp(tempTimer(10, [[]]))
      local left = remainingTime(id)
      assert.is_number(left)
      assert.is_true(left > 9 and left <= 10,
        "a 10 second timer should have just under 10 seconds left, got " .. tostring(left))
    end)

    it("resolves a running temporary timer by its name, which is its id", function()
      local id = trackTemp(tempTimer(10, [[]]))
      local left = remainingTime(tostring(id))
      assert.is_number(left)
      assert.is_true(left > 9 and left <= 10,
        "a 10 second timer should have just under 10 seconds left, got " .. tostring(left))
    end)

    it("resolves a running permanent timer by name", function()
      assert.is_true(permTimer(trackPerm("W2aPermTimerCountdown"), "", 30, [[]]) > 0)
      assert.is_true(enableTimer("W2aPermTimerCountdown"))
      local left = remainingTime("W2aPermTimerCountdown")
      assert.is_number(left)
      assert.is_true(left > 29 and left <= 30,
        "a 30 second timer should have just under 30 seconds left, got " .. tostring(left))
    end)
  end)

  describe("Tests the functionality of permTimer with enableTimer and disableTimer", function()
    it("errors when the parent group does not exist", function()
      assert.has_error(function()
        permTimer("W2aPermTimerOrphan", "w2aNoSuchTimerGroup", 1, [[]])
      end)
    end)

    it("errors when the code does not compile", function()
      local ok, err = pcall(permTimer, trackPerm("W2aPermTimerBadCode"), "", 1, "this is ( not lua")
      assert.is_false(ok, "code that does not parse must not create a timer")
      assert.is_truthy(tostring(err):find("near", 1, true),
        "the reason should be the Lua error, not the timer's name, got: " .. tostring(err))
    end)

    it("errors when the interval is missing", function()
      assert.has_error(function() permTimer("W2aPermTimerNoInterval", "") end)
    end)

    it("errors for a negative interval, creating nothing", function()
      -- counted rather than compared with zero: permanent timers survive into a
      -- second run of the suite against the same profile
      local before = exists("W2aPermTimerNegative", "timer")
      local ok, err = pcall(permTimer, trackPerm("W2aPermTimerNegative"), "", -1, [[]])
      assert.is_false(ok,
        "a negative interval must be rejected rather than wrapped around the 24 hour clock")
      assert.equals(before, exists("W2aPermTimerNegative", "timer"),
        "a rejected interval must not leave a timer behind")
      assert.is_truthy(tostring(err):find("bad argument #3", 1, true),
        "the interval should be reported as the offending argument, got: " .. tostring(err))
    end)

    it("errors for an interval that only rounds up onto the day, creating nothing", function()
      -- as with tempTimer, it is the rounded milliseconds that wrap: 86399.9999
      -- seconds is under the day but reaches it once rounded
      local before = exists("W2aPermTimerRounding", "timer")
      local ok, err = pcall(permTimer, trackPerm("W2aPermTimerRounding"), "", 86399.9999, [[]])
      assert.is_false(ok,
        "an interval rounding up to a whole day wraps to a zero interval and must be rejected")
      assert.equals(before, exists("W2aPermTimerRounding", "timer"),
        "a rejected interval must not leave a timer behind")
      assert.is_truthy(tostring(err):find("bad argument #3", 1, true),
        "the interval should be reported as the offending argument, got: " .. tostring(err))
    end)

    it("enableTimer and disableTimer error when called without a name", function()
      assert.has_error(function() enableTimer() end)
      assert.has_error(function() disableTimer() end)
    end)

    it("reports whether a timer of that name was found", function()
      assert.is_true(permTimer(trackPerm("W2aPermTimerToggle"), "", 30, [[]]) > 0)
      assert.is_true(enableTimer("W2aPermTimerToggle"))
      assert.is_true(disableTimer("W2aPermTimerToggle"))
      assert.is_false(enableTimer("w2aNoSuchTimerName"))
      assert.is_false(disableTimer("w2aNoSuchTimerName"))
    end)

    it("does not fire while it is disabled", function()
      -- permanent timers start out inactive and must be enabled before they run
      assert.is_true(permTimer(trackPerm("W2aPermTimerDisabled"), "", 0.05,
        [[_G.W2aPermTimerFires = (_G.W2aPermTimerFires or 0) + 1]]) > 0)
      assert.equals(0, isActive("W2aPermTimerDisabled", "timer"))
      settle(0.15)
      assert.is_nil(_G.W2aPermTimerFires, "a disabled permanent timer must not fire")
    end)

    it("fires once enabled", function()
      assert.is_true(permTimer(trackPerm("W2aPermTimerEnabled"), "", 0.05, [[
        _G.W2aPermTimerFires = (_G.W2aPermTimerFires or 0) + 1
        raiseEvent("w2aPermTimerFired")
      ]]) > 0)
      assert.is_true(enableTimer("W2aPermTimerEnabled"))
      waitFor("w2aPermTimerFired")
      disableTimer("W2aPermTimerEnabled")
      assert.is_true((_G.W2aPermTimerFires or 0) >= 1)
    end)

    it("stops firing again once disabled", function()
      assert.is_true(permTimer(trackPerm("W2aPermTimerStopped"), "", 0.05, [[
        _G.W2aPermTimerFires = (_G.W2aPermTimerFires or 0) + 1
        raiseEvent("w2aPermTimerStoppedFired")
      ]]) > 0)
      assert.is_true(enableTimer("W2aPermTimerStopped"))
      waitFor("w2aPermTimerStoppedFired")
      assert.is_true(disableTimer("W2aPermTimerStopped"))
      local firedWhenDisabled = _G.W2aPermTimerFires
      settle(0.15)
      assert.equals(firedWhenDisabled, _G.W2aPermTimerFires,
        "a disabled permanent timer must not fire again")
    end)

    it("does not run with a time of zero", function()
      -- it would fire on every pass of the event loop and keep a CPU core busy
      assert.is_true(permTimer(trackPerm("W2aPermTimerZero"), "", 0,
        [[_G.W2aPermTimerFires = (_G.W2aPermTimerFires or 0) + 1]]) > 0)
      assert.is_true(enableTimer("W2aPermTimerZero"))
      assert.equals(0, isActive("W2aPermTimerZero", "timer"))
      settle(0.15)
      assert.is_nil(_G.W2aPermTimerFires, "a permanent timer with no time must not fire")
    end)

    it("still fires an offset timer with a time of zero, once per firing of its parent", function()
      -- an earlier run's parent of the same name would adopt this child and fire along with this one
      local parent = trackPerm("W2aOffsetParent" .. getEpoch())
      local child = trackPerm("W2aOffsetChild" .. getEpoch())
      -- long enough that the parent cannot fire a second time before it is disabled below
      assert.is_true(permTimer(parent, "", 0.5, [[raiseEvent("w2aOffsetParentFired")]]) > 0)
      assert.is_true(permTimer(child, parent, 0, [[
        _G.W2aPermTimerFires = (_G.W2aPermTimerFires or 0) + 1
        raiseEvent("w2aOffsetChildFired")
      ]]) > 0)
      assert.is_true(enableTimer(child))
      assert.is_true(enableTimer(parent))
      waitFor("w2aOffsetChildFired")
      disableTimer(parent)
      settle(0.15)
      assert.equals(1, _G.W2aPermTimerFires)
    end)

    it("does not run with a time of zero when a package brings it in switched on", function()
      if not os.getenv("MUDLET_TEST_MODE") then
        pending("uninstalling the fixture needs pumpEvents(), which does nothing outside MUDLET_TEST_MODE")
        return
      end
      local path = getMudletHomeDir() .. "/w2a-zero-timer.xml"
      finally(function()
        -- uninstallPackage() can still refuse a profile save that outlasts
        -- its wait
        local removed = false
        for _ = 1, 100 do
          if uninstallPackage("w2a-zero-timer") == true then
            removed = true
            break
          end
          pumpEvents(50)
        end
        os.remove(path)
        -- let the save the uninstall queues run now rather than during the next spec
        pumpEvents(200)
        assert.is_true(removed, "could not uninstall the zero timer package")
      end)
      local file = assert(io.open(path, "w"))
      file:write([[<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE MudletPackage>
<MudletPackage version="1.001">
	<TimerPackage>
		<Timer isActive="yes" isFolder="no" isTempTimer="no" isOffsetTimer="no">
			<name>W2aZeroFromPackage</name>
			<script>_G.W2aPermTimerFires = (_G.W2aPermTimerFires or 0) + 1</script>
			<command></command>
			<packageName></packageName>
			<time>00:00:00.000</time>
		</Timer>
		<Timer isActive="yes" isFolder="no" isTempTimer="no" isOffsetTimer="no">
			<name>W2aLiveFromPackage</name>
			<script>-- never gets to run</script>
			<command></command>
			<packageName></packageName>
			<time>00:00:30.000</time>
		</Timer>
	</TimerPackage>
</MudletPackage>
]])
      file:close()
      assert.is_true(installPackage(path))
      assert.is_true(waitForPackage("w2a-zero-timer"), "the zero timer package was not installed")

      -- the sibling shows that a package's timers do get switched on as they arrive
      assert.equals(1, isActive("W2aLiveFromPackage", "timer"))
      assert.equals(0, isActive("W2aZeroFromPackage", "timer"))
      settle(0.15)
      assert.is_nil(_G.W2aPermTimerFires, "a permanent timer with no time must not fire")
    end)
  end)

  describe("Tests exists and isActive for timers", function()
    it("both return nil and a message for an unknown item type", function()
      -- exists lowercases the type before quoting it back, so use a type that is
      -- lowercase to begin with and both messages can be checked the same way
      local existing, existsMessage = exists("W2aWhatever", "w2anotanitemtype")
      assert.is_nil(existing)
      assert.is_string(existsMessage)
      assert.is_truthy(existsMessage:find("w2anotanitemtype", 1, true))
      local active, isActiveMessage = isActive("W2aWhatever", "w2anotanitemtype")
      assert.is_nil(active)
      assert.is_string(isActiveMessage)
      assert.is_truthy(isActiveMessage:find("w2anotanitemtype", 1, true))
    end)

    it("both return nil and a message for a negative id", function()
      local existing, existsMessage = exists(-1, "timer")
      assert.is_nil(existing)
      assert.is_string(existsMessage)
      assert.is_truthy(existsMessage:find("-1", 1, true))
      local active, isActiveMessage = isActive(-1, "timer")
      assert.is_nil(active)
      assert.is_string(isActiveMessage)
      assert.is_truthy(isActiveMessage:find("-1", 1, true))
    end)

    it("exists counts a temporary timer by id and by name", function()
      local id = trackTemp(tempTimer(10, [[]]))
      -- a temporary timer is named after its own id
      assert.equals(1, exists(id, "timer"))
      assert.equals(1, exists(tostring(id), "timer"))
      assert.equals(0, exists(id + 100000, "timer"))
      assert.equals(0, exists("w2aNoSuchTimerName", "timer"))
    end)

    it("exists counts every permanent timer sharing a name", function()
      local before = exists("W2aPermTimerTwins", "timer")
      assert.is_true(permTimer(trackPerm("W2aPermTimerTwins"), "", 30, [[]]) > 0)
      assert.equals(before + 1, exists("W2aPermTimerTwins", "timer"))
      assert.is_true(permTimer(trackPerm("W2aPermTimerTwins"), "", 30, [[]]) > 0)
      assert.equals(before + 2, exists("W2aPermTimerTwins", "timer"))
    end)

    it("isActive follows the enabled state of a permanent timer", function()
      assert.is_true(permTimer(trackPerm("W2aPermTimerActivity"), "", 30, [[]]) > 0)
      -- enabling and disabling by name acts on every timer of that name
      local named = exists("W2aPermTimerActivity", "timer")
      assert.equals(0, isActive("W2aPermTimerActivity", "timer"),
        "a newly created permanent timer is inactive")
      assert.is_true(enableTimer("W2aPermTimerActivity"))
      assert.equals(named, isActive("W2aPermTimerActivity", "timer"))
      assert.is_true(disableTimer("W2aPermTimerActivity"))
      assert.equals(0, isActive("W2aPermTimerActivity", "timer"))
    end)

    it("isActive only reports a timer inside a disabled group as active when ancestors are not checked", function()
      -- a permTimer with no interval and no code is a group/folder
      assert.is_true(permTimer(trackPerm("W2aTimerGroup"), "", 0, "") > 0)
      assert.is_true(permTimer(trackPerm("W2aTimerInGroup"), "W2aTimerGroup", 30,
        [[_G.W2aPermTimerFires = (_G.W2aPermTimerFires or 0) + 1]]) > 0)
      local named = exists("W2aTimerInGroup", "timer")
      assert.is_true(enableTimer("W2aTimerInGroup"))
      assert.equals(named, isActive("W2aTimerInGroup", "timer"))
      assert.equals(0, isActive("W2aTimerInGroup", "timer", true),
        "the enclosing group is still disabled")
      -- and the flag is not the whole story: a timer whose group is disabled is
      -- not counting down, whatever isActive says without checkAncestors
      assert.is_nil((remainingTime("W2aTimerInGroup")),
        "a timer in a disabled group should not be running")
      assert.is_true(enableTimer("W2aTimerGroup"))
      assert.equals(named, isActive("W2aTimerInGroup", "timer", true))
      assert.is_number(remainingTime("W2aTimerInGroup"),
        "enabling the group should start the timers inside it")
    end)
  end)
end)

describe("Tests the script API", function()
  -- Permanent scripts cannot be removed from Lua, only blanked and disabled, and
  -- the profile is written out when Mudlet closes: running the suite twice against
  -- the same profile starts the second run with the first run's (empty, inactive)
  -- scripts still present. Specs below therefore work out the position of the
  -- script they just created instead of assuming it is the first of its name, and
  -- count relative to what was already there. Script bodies create their own table
  -- rather than assuming one exists, so a body that is recompiled later - when a
  -- saved profile is loaded again, say - can never raise.
  local createdScriptNames = {}

  -- Creates a permanent script, returning its id and its position among the
  -- scripts of that name, which is what getScript and setScript index by. New
  -- scripts get the highest id, so they come last.
  local function makeScript(name, parent, code)
    table.insert(createdScriptNames, name)
    local position = exists(name, "script") + 1
    return permScript(name, parent, code), position
  end

  before_each(function()
    _G.W2aScriptSpec = {}
  end)

  teardown(function()
    for _, name in ipairs(createdScriptNames) do
      pcall(disableScript, name)
      -- blank every script of that name, duplicates included, so that nothing
      -- created here can run again if the profile is saved and reloaded
      for position = 1, exists(name, "script") do
        pcall(setScript, name, "", position)
      end
    end
    createdScriptNames = {}
    _G.W2aScriptSpec = nil
  end)

  describe("Tests the functionality of permScript", function()
    it("errors when the name is missing", function()
      assert.has_error(function() permScript() end)
    end)

    it("errors when the parent group does not exist", function()
      assert.has_error(function()
        permScript("W2aScriptOrphan", "w2aNoSuchScriptGroup", [[]])
      end)
    end)

    it("errors when the code does not parse", function()
      assert.has_error(function()
        makeScript("W2aScriptBadCode", "", "this is ( not lua")
      end)
    end)

    it("creates nothing when the body parses but raises when it is run", function()
      -- a script's body runs as it is compiled, so a body that raises fails
      -- creation just like one that does not parse
      local before = exists("W2aScriptRaises", "script")
      -- the failure quotes the code it was given, so the message is built at run
      -- time: finding it whole proves the Lua error was reported, not the code
      -- that was handed in and not the script's name
      local ok, err = pcall(makeScript, "W2aScriptRaises", "", [[error("w2a script" .. " boom")]])
      assert.is_false(ok, "a body that raises must not create a script")
      assert.equals(before, exists("W2aScriptRaises", "script"))
      assert.is_truthy(tostring(err):find("w2a script boom", 1, true),
        "permScript should report the Lua error, got: " .. tostring(err))
    end)

    it("reports a body that raises as plain text, and not as a syntax error", function()
      local ok, err = pcall(makeScript, "W2aScriptRaisesPlain", "", [[error("w2a \"quoted\" <b>boom</b>")]])
      assert.is_false(ok, "a body that raises must not create a script")
      err = tostring(err)
      assert.is_truthy(err:find([[w2a "quoted" <b>boom</b>]], 1, true), "the reason should be the Lua error as Lua raised it, got: " .. err)
      assert.is_falsy(err:find("&quot;", 1, true), "the reason was HTML escaped: " .. err)
      assert.is_falsy(err:find("reason: <b>", 1, true), "the reason was wrapped in rich text markup: " .. err)
      assert.is_falsy(err:find("syntax error", 1, true), "a body that parsed was reported as a syntax error: " .. err)
    end)

    it("gives back a raised message that is itself escaped markup as it was raised", function()
      local ok, err = pcall(makeScript, "W2aScriptRaisesEntities", "", [[error("w2a &lt;b&gt; &amp;quot; & done")]])
      assert.is_false(ok, "a body that raises must not create a script")
      err = tostring(err)
      -- anchored on the line number, as the message also quotes the code itself
      assert.is_truthy(err:find([[:1: w2a &lt;b&gt; &amp;quot; & done]], 1, true), "the raised text should come back unchanged, got: " .. err)
    end)

    it("reports the type when the body raises something other than a string", function()
      -- the error object is not a string, so there is no message to quote - the
      -- reason still has to say what came back rather than name the script
      local before = exists("W2aScriptObjectError", "script")
      local ok, err = pcall(makeScript, "W2aScriptObjectError", "", [[error({w2a = true})]])
      assert.is_false(ok, "a body that raises must not create a script")
      assert.equals(before, exists("W2aScriptObjectError", "script"))
      assert.is_truthy(tostring(err):find("error object is a table", 1, true),
        "the reason should describe the error object, got: " .. tostring(err))
    end)

    it("creates a script whose body runs immediately", function()
      local before = exists("W2aScriptCreated", "script")
      local id = makeScript("W2aScriptCreated", "", [[
        _G.W2aScriptSpec = _G.W2aScriptSpec or {}
        _G.W2aScriptSpec.created = true
      ]])
      assert.is_number(id)
      assert.is_true(id > 0)
      assert.is_true(_G.W2aScriptSpec.created, "a script's body runs when it is compiled")
      assert.equals(before + 1, exists("W2aScriptCreated", "script"))
    end)

    it("creates a script inside a group", function()
      -- a permScript with no code is a group/folder
      assert.is_true(makeScript("W2aScriptGroup", "", "") > 0)
      assert.is_true(makeScript("W2aScriptInGroup", "W2aScriptGroup", [[
        _G.W2aScriptSpec = _G.W2aScriptSpec or {}
        _G.W2aScriptSpec.inGroup = true
      ]]) > 0)
      assert.is_true(_G.W2aScriptSpec.inGroup)
      local named = exists("W2aScriptInGroup", "script")
      assert.is_true(enableScript("W2aScriptInGroup"))
      assert.equals(named, isActive("W2aScriptInGroup", "script"))
      assert.equals(0, isActive("W2aScriptInGroup", "script", true),
        "the enclosing group is still disabled")
      assert.is_true(enableScript("W2aScriptGroup"))
      assert.equals(named, isActive("W2aScriptInGroup", "script", true))
    end)
  end)

  describe("Tests the functionality of getScript", function()
    it("errors when called without a name", function()
      assert.has_error(function() getScript() end)
    end)

    it("returns -1 and a message for a script that does not exist", function()
      local code, message = getScript("w2aNoSuchScriptName")
      assert.equals(-1, code)
      assert.is_string(message)
      assert.is_truthy(message:find("w2aNoSuchScriptName", 1, true))
    end)

    it("returns -1 and a message for a position that does not exist", function()
      local _, position = makeScript("W2aScriptOnePosition", "", [[local w2aOnly = 1]])
      local beyondTheLast = position + 1
      local code, message = getScript("W2aScriptOnePosition", beyondTheLast)
      assert.equals(-1, code)
      assert.is_string(message)
      assert.is_truthy(message:find("position " .. beyondTheLast, 1, true))
    end)

    it("returns -1 and a message for position zero, as positions start at one", function()
      makeScript("W2aScriptPositionZero", "", [[local w2aOnly = 1]])
      local code, message = getScript("W2aScriptPositionZero", 0)
      assert.equals(-1, code)
      assert.is_string(message)
      assert.is_truthy(message:find("position 0", 1, true))
    end)

    it("returns the code and the id of the script", function()
      local body = [[local w2aReadBack = "getScript round trip"]]
      local id, position = makeScript("W2aScriptReadBack", "", body)
      local code, readId = getScript("W2aScriptReadBack", position)
      assert.equals(body, code)
      assert.equals(id, readId)
    end)

    it("reads the script at the requested position when several share a name", function()
      local firstId, firstPosition = makeScript("W2aScriptDuplicate", "", [[local w2aFirst = 1]])
      local secondId, secondPosition = makeScript("W2aScriptDuplicate", "", [[local w2aSecond = 2]])
      assert.equals(firstPosition + 1, secondPosition)
      local firstCode, firstReadId = getScript("W2aScriptDuplicate", firstPosition)
      local secondCode, secondReadId = getScript("W2aScriptDuplicate", secondPosition)
      assert.equals([[local w2aFirst = 1]], firstCode)
      assert.equals(firstId, firstReadId)
      assert.equals([[local w2aSecond = 2]], secondCode)
      assert.equals(secondId, secondReadId)
    end)
  end)

  describe("Tests the functionality of setScript", function()
    it("errors for a script name that does not exist", function()
      assert.has_error(function() setScript("w2aNoSuchScriptName", [[]]) end)
    end)

    it("errors for an empty name", function()
      assert.has_error(function() setScript("", [[]]) end)
    end)

    it("errors for position zero, as positions start at one", function()
      makeScript("W2aScriptSetPositionZero", "", [[local w2aOnly = 1]])
      assert.has_error(function()
        setScript("W2aScriptSetPositionZero", [[local w2aChanged = 1]], 0)
      end)
    end)

    it("errors when the code is not a string", function()
      local _, position = makeScript("W2aScriptBadNewCode", "", [[local w2aOriginal = 1]])
      assert.has_error(function() setScript("W2aScriptBadNewCode", {}, position) end)
    end)

    it("replaces the code, returns the id and runs the new body", function()
      local id, position = makeScript("W2aScriptReplaced", "", [[local w2aOriginal = 1]])
      local newBody = [[
        _G.W2aScriptSpec = _G.W2aScriptSpec or {}
        _G.W2aScriptSpec.replaced = true
      ]]
      assert.equals(id, setScript("W2aScriptReplaced", newBody, position))
      assert.equals(newBody, (getScript("W2aScriptReplaced", position)))
      assert.is_true(_G.W2aScriptSpec.replaced, "the replacement body should have run")
    end)

    it("rejects code that does not parse before touching the script", function()
      -- this one never reaches the script: setScript syntax checks its code
      -- argument first
      local body = [[local w2aKept = 1]]
      local _, position = makeScript("W2aScriptKeptCode", "", body)
      assert.has_error(function() setScript("W2aScriptKeptCode", "this is ( not lua", position) end)
      assert.equals(body, (getScript("W2aScriptKeptCode", position)))
    end)

    it("puts the previous code back when the new body raises as it is run", function()
      -- code that parses gets past the argument check and is then run as it is
      -- compiled into the script, so this is the path that has to roll back
      local body = [[local w2aRolledBack = 1]]
      local _, position = makeScript("W2aScriptRollback", "", body)
      -- as in the permScript spec above, the raised message is assembled at run
      -- time so that only the real Lua error can contain it
      local ok, err = pcall(setScript, "W2aScriptRollback", [[error("w2a setScript" .. " boom")]], position)
      assert.is_false(ok, "a body that raises must not be kept")
      assert.equals(body, (getScript("W2aScriptRollback", position)))
      assert.is_truthy(tostring(err):find("w2a setScript boom", 1, true),
        "setScript should report the Lua error, got: " .. tostring(err))
    end)

    it("reports a body that raises as plain text, and not as a syntax error", function()
      local body = [[local w2aPlain = 1]]
      local _, position = makeScript("W2aScriptSetPlain", "", body)
      local ok, err = pcall(setScript, "W2aScriptSetPlain", [[error("w2a \"set\" boom")]], position)
      assert.is_false(ok)
      err = tostring(err)
      assert.is_truthy(err:find([[w2a "set" boom]], 1, true), "the reason should be the Lua error as Lua raised it, got: " .. err)
      assert.is_falsy(err:find("&quot;", 1, true), "the reason was HTML escaped: " .. err)
      assert.is_falsy(err:find("<b>", 1, true), "the reason was wrapped in rich text markup: " .. err)
      assert.is_falsy(err:find("syntax error", 1, true), "a body that parsed was reported as a syntax error: " .. err)
    end)

    it("sets the script at the requested position when several share a name", function()
      local _, firstPosition = makeScript("W2aScriptSetPosition", "", [[local w2aFirst = 1]])
      local secondId, secondPosition = makeScript("W2aScriptSetPosition", "", [[local w2aSecond = 2]])
      assert.equals(secondId, setScript("W2aScriptSetPosition", [[local w2aSecondChanged = 2]], secondPosition))
      assert.equals([[local w2aFirst = 1]], (getScript("W2aScriptSetPosition", firstPosition)))
      assert.equals([[local w2aSecondChanged = 2]], (getScript("W2aScriptSetPosition", secondPosition)))
    end)
  end)

  describe("Tests the functionality of appendScript", function()
    it("errors when the name is not a string", function()
      assert.has_error(function() appendScript(42, [[]]) end,
        "appendScript: bad argument #1 type (script name as string expected, got number!)")
    end)

    it("errors when the code is not a string", function()
      assert.has_error(function() appendScript("W2aScriptAppended", 42) end,
        "appendScript: bad argument #2 type (lua code as string expected, got number!)")
    end)

    it("errors when the position is not a number", function()
      assert.has_error(function() appendScript("W2aScriptAppended", [[]], {}) end,
        "appendScript: bad argument #3 type (script position as number expected, got table!)")
    end)

    it("errors instead of creating anything when the script does not exist", function()
      assert.has_error(function() appendScript("w2aNoSuchScriptName", [[local w2aNew = 1]]) end,
        [[appendScript: cannot append to script (script "w2aNoSuchScriptName" at position 1 not found)]])
      assert.equals(0, exists("w2aNoSuchScriptName", "script"))
    end)

    it("names the position it was given when no script is there", function()
      local _, position = makeScript("W2aScriptAppendPosition", "", [[local w2aOriginal = 1]])
      local beyondTheLast = position + 1
      assert.has_error(function() appendScript("W2aScriptAppendPosition", [[local w2aNew = 1]], beyondTheLast) end,
        [[appendScript: cannot append to script (script "W2aScriptAppendPosition" at position ]] .. beyondTheLast .. [[ not found)]])
      assert.equals([[local w2aOriginal = 1]], (getScript("W2aScriptAppendPosition", position)))
    end)

    it("adds the new code on a line of its own after the existing code", function()
      local body = [[local w2aOriginal = 1]]
      local _, position = makeScript("W2aScriptAppended", "", body)
      appendScript("W2aScriptAppended", [[local w2aAppended = 2]], position)
      assert.equals(body .. "\n" .. [[local w2aAppended = 2]],
        (getScript("W2aScriptAppended", position)))
    end)

    it("appends to the first script of that name when no position is given", function()
      makeScript("W2aScriptAppendDefault", "", [[local w2aOriginal = 1]])
      -- whatever is at position 1 is what the default has to append to
      local firstBefore = (getScript("W2aScriptAppendDefault", 1))
      assert.is_string(firstBefore)
      appendScript("W2aScriptAppendDefault", [[local w2aDefaultAppended = 2]])
      assert.equals(firstBefore .. "\n" .. [[local w2aDefaultAppended = 2]],
        (getScript("W2aScriptAppendDefault", 1)))
    end)

    it("appends to the script at the requested position when several share a name", function()
      local _, firstPosition = makeScript("W2aScriptAppendDuplicate", "", [[local w2aFirst = 1]])
      local secondId, secondPosition = makeScript("W2aScriptAppendDuplicate", "", [[local w2aSecond = 2]])
      assert.equals(secondId,
        appendScript("W2aScriptAppendDuplicate", [[local w2aSecondAppended = 3]], secondPosition))
      assert.equals([[local w2aFirst = 1]], (getScript("W2aScriptAppendDuplicate", firstPosition)))
      assert.equals([[local w2aSecond = 2]] .. "\n" .. [[local w2aSecondAppended = 3]],
        (getScript("W2aScriptAppendDuplicate", secondPosition)))
    end)

    it("still separates with a newline when the script it appends to is empty", function()
      local _, position = makeScript("W2aScriptAppendEmpty", "", [[local w2aOriginal = 1]])
      setScript("W2aScriptAppendEmpty", "", position)
      -- the separator goes in unconditionally, so an empty body gains a leading
      -- newline - harmless Lua, and how appendScript has always behaved
      appendScript("W2aScriptAppendEmpty", [[local w2aAppended = 2]], position)
      assert.equals("\n" .. [[local w2aAppended = 2]],
        (getScript("W2aScriptAppendEmpty", position)))
    end)

    it("runs the appended code", function()
      local _, position = makeScript("W2aScriptAppendRuns", "", [[local w2aOriginal = 1]])
      appendScript("W2aScriptAppendRuns", [[
        _G.W2aScriptSpec = _G.W2aScriptSpec or {}
        _G.W2aScriptSpec.appended = true
      ]], position)
      assert.is_true(_G.W2aScriptSpec.appended)
    end)
  end)

  describe("Tests the functionality of enableScript and disableScript", function()
    it("error when called without a name", function()
      assert.has_error(function() enableScript() end)
      assert.has_error(function() disableScript() end)
    end)

    it("return nil and a message when no script of that name exists", function()
      local enabled, enableMessage = enableScript("w2aNoSuchScriptName")
      assert.is_nil(enabled)
      assert.is_string(enableMessage)
      assert.is_truthy(enableMessage:find("w2aNoSuchScriptName", 1, true))
      local disabled, disableMessage = disableScript("w2aNoSuchScriptName")
      assert.is_nil(disabled)
      assert.is_string(disableMessage)
      assert.is_truthy(disableMessage:find("w2aNoSuchScriptName", 1, true))
    end)

    it("toggle the active state a script reports through isActive", function()
      assert.is_true(makeScript("W2aScriptToggled", "", [[local w2aOnly = 1]]) > 0)
      -- enabling and disabling by name acts on every script of that name
      local named = exists("W2aScriptToggled", "script")
      assert.equals(0, isActive("W2aScriptToggled", "script"),
        "a newly created script is inactive")
      assert.is_true(enableScript("W2aScriptToggled"))
      assert.equals(named, isActive("W2aScriptToggled", "script"))
      assert.is_true(disableScript("W2aScriptToggled"))
      assert.equals(0, isActive("W2aScriptToggled", "script"))
    end)

    it("toggle every script sharing a name, not just the first", function()
      assert.is_true(makeScript("W2aScriptToggledTwice", "", [[local w2aFirst = 1]]) > 0)
      assert.is_true(makeScript("W2aScriptToggledTwice", "", [[local w2aSecond = 2]]) > 0)
      local named = exists("W2aScriptToggledTwice", "script")
      assert.is_true(named >= 2)
      assert.is_true(enableScript("W2aScriptToggledTwice"))
      assert.equals(named, isActive("W2aScriptToggledTwice", "script"))
      assert.is_true(disableScript("W2aScriptToggledTwice"))
      assert.equals(0, isActive("W2aScriptToggledTwice", "script"))
    end)

    it("do not disturb a differently named script", function()
      assert.is_true(makeScript("W2aScriptUntouched", "", [[local w2aOne = 1]]) > 0)
      assert.is_true(makeScript("W2aScriptSwitched", "", [[local w2aTwo = 2]]) > 0)
      local untouched = exists("W2aScriptUntouched", "script")
      assert.is_true(enableScript("W2aScriptUntouched"))
      assert.is_true(enableScript("W2aScriptSwitched"))
      assert.is_true(disableScript("W2aScriptSwitched"))
      assert.equals(untouched, isActive("W2aScriptUntouched", "script"))
      assert.equals(0, isActive("W2aScriptSwitched", "script"))
    end)
  end)

  describe("Tests the functionality of speedwalktimer", function()
    after_each(function()
      pcall(stopSpeedwalk)
    end)

    it("Should send the head of the walklist and shorten it", function()
      local list = {"n", "e"}
      local send = spy.on(_G, "send")
      finally(function() send:revert() end)
      speedwalktimer(list, 100, false)
      assert.spy(send).was.called(1)
      assert.spy(send).was.called_with("n", false)
      assert.are.same({"e"}, list)
    end)

    it("Should arm a timer for the rest of the walklist", function()
      local list = {"n", "e"}
      local send = spy.on(_G, "send")
      finally(function() send:revert() end)
      local timer = spy.on(_G, "tempTimer")
      finally(function() timer:revert() end)
      speedwalktimer(list, 100, false)
      assert.spy(timer).was.called(1)
      assert.is_true(pauseSpeedwalk())
    end)

    it("Should raise sysSpeedwalkFinished on the last step", function()
      local finished = false
      local handler = registerAnonymousEventHandler("sysSpeedwalkFinished", function() finished = true end)
      finally(function() killAnonymousEventHandler(handler) end)
      local send = spy.on(_G, "send")
      finally(function() send:revert() end)
      local list = {"n"}
      speedwalktimer(list, 100, false)
      assert.spy(send).was.called_with("n", false)
      assert.are.same({}, list)
      assert.is_true(finished)
      -- nothing was queued, so there is nothing left to pause or stop
      assert.is_nil((pauseSpeedwalk()))
      assert.is_nil((stopSpeedwalk()))
    end)

    it("Should leave nothing to pause or stop once the step a timer was armed for has been sent", function()
      local list = {"n", "e"}
      local send = spy.on(_G, "send")
      finally(function() send:revert() end)
      speedwalktimer(list, 100, false)
      -- sends the last step itself, killing the armed timer rather than letting it fire
      speedwalktimer(list, 100, false)
      assert.spy(send).was.called(2)
      assert.are.same({}, list)
      assert.is_nil((pauseSpeedwalk()))
      assert.is_nil((stopSpeedwalk()))
    end)

    it("Should leave the current walk alone when given an empty walklist", function()
      speedwalk("3n", false, 100)
      speedwalktimer({}, 1, true)
      assert.is_true(pauseSpeedwalk())
      assert.is_true(stopSpeedwalk())
    end)
  end)

  describe("Tests the functionality of deleteFull", function()
    after_each(function()
      -- deleteFull leaves a one line trigger behind; flush it so it cannot
      -- gag a line belonging to a later spec
      feedTriggers("deleteFullFlush\n")
    end)

    it("Should delete the line it runs on", function()
      local id = tempTrigger("deleteFullMarker", function() deleteFull() end)
      feedTriggers("deleteFullMarker line\n")
      killTrigger(id)
      moveCursorEnd()
      moveCursorUp()
      assert.are_not.equal("deleteFullMarker line", getCurrentLine())
    end)

    it("Should arm one line trigger covering just the next line", function()
      local original = _G.tempLineTrigger
      local calls = {}
      _G.tempLineTrigger = function(...)
        calls[#calls + 1] = {...}
        return original(...)
      end
      finally(function() _G.tempLineTrigger = original end)
      local id = tempTrigger("deleteFullArmMarker", function() deleteFull() end)
      feedTriggers("deleteFullArmMarker line\n")
      killTrigger(id)
      assert.are.equal(1, #calls)
      assert.are.equal(1, calls[1][1])
      assert.are.equal(1, calls[1][2])
      -- a function, so no gagged line compiles a script
      assert.are.equal("function", type(calls[1][3]))
    end)

    it("Should return nothing", function()
      local count
      local id = tempTrigger("deleteFullReturnMarker", function() count = select("#", deleteFull()) end)
      feedTriggers("deleteFullReturnMarker line\n")
      killTrigger(id)
      assert.are.equal(0, count)
    end)

    local function bufferText()
      return table.concat(getLines("main", 0, getLastLineNumber("main") + 1), "\n")
    end

    it("Should gag a prompt that arrives on the next line", function()
      local id = tempTrigger("deleteFullGagMarker", function() deleteFull() end)
      local ok, msg = feedTelnet("deleteFullGagMarker line\r\n")
      feedTelnet("deleteFullGaggedPrompt> <T_IAC><T_GA>")
      feedTelnet("\r\n")
      killTrigger(id)
      assert.is_true(ok, "start the suite with --offline, see the tests README - feedTelnet said: " .. tostring(msg))
      local text = bufferText()
      assert.is_falsy(text:find("deleteFullGagMarker", 1, true))
      assert.is_falsy(text:find("deleteFullGaggedPrompt", 1, true))
    end)

    it("Should leave a next line that is not a prompt, and gag nothing after it", function()
      local id = tempTrigger("deleteFullKeepMarker", function() deleteFull() end)
      local ok, msg = feedTelnet("deleteFullKeepMarker line\r\n")
      feedTelnet("deleteFullKeptLine\r\n")
      feedTelnet("deleteFullKeptPrompt> <T_IAC><T_GA>")
      feedTelnet("\r\n")
      killTrigger(id)
      assert.is_true(ok, "start the suite with --offline, see the tests README - feedTelnet said: " .. tostring(msg))
      local text = bufferText()
      assert.is_falsy(text:find("deleteFullKeepMarker", 1, true))
      assert.is_truthy(text:find("deleteFullKeptLine", 1, true))
      assert.is_truthy(text:find("deleteFullKeptPrompt", 1, true))
    end)

    it("Should ask the isPrompt() in effect when the next line arrives", function()
      local id = tempTrigger("deleteFullLateMarker", function() deleteFull() end)
      feedTriggers("deleteFullLateMarker line\n")
      killTrigger(id)
      local original = _G.isPrompt
      local asked = 0
      _G.isPrompt = function() asked = asked + 1; return true end
      finally(function() _G.isPrompt = original end)
      feedTriggers("deleteFullLateLine\n")
      _G.isPrompt = original
      assert.is_true(asked >= 1)
      assert.is_falsy(bufferText():find("deleteFullLateLine", 1, true))
    end)
  end)

  describe("Tests the functionality of condenseMapLoad", function()
    before_each(function()
      clearWindow()
      moveCursorEnd()
    end)

    it("Should delete the map loading block and return the time it took", function()
      echo("[ INFO ]  - Reading map. Please wait...\n")
      echo("[ INFO ]  - Map read in 1.5s.\n")
      echo("[ INFO ]  - Map deserialised in 0.25s.\n")
      local loadTime = condenseMapLoad()
      assert.are.equal(1.75, loadTime)
      local text = table.concat(getLines("main", 0, getLastLineNumber("main") + 1), "\n")
      assert.is_falsy(text:find("Reading map", 1, true))
      assert.is_falsy(text:find("deserialised", 1, true))
    end)

    it("Should refuse to condense when the user must see an alert", function()
      echo("[ INFO ]  - Reading map. Please wait...\n")
      echo("[ ALERT ] - something the user has to read\n")
      local loadTime, err = condenseMapLoad()
      assert.is_nil(loadTime)
      assert.are.equal("an alert, warning, or error that the user must see is present", err)
      local text = table.concat(getLines("main", 0, getLastLineNumber("main") + 1), "\n")
      assert.is_truthy(text:find("something the user has to read", 1, true))
    end)

    it("Should report when there is no map load output to condense", function()
      echo("nothing to do with maps at all\n")
      local loadTime, err = condenseMapLoad()
      assert.is_nil(loadTime)
      assert.are.equal("couldn't find the starting line for map load output", err)
    end)
  end)

  describe("Tests the functionality of loadTranslations", function()
    it("Should return the strings of the package it is asked for", function()
      local translations = loadTranslations("AdjustableContainer")
      assert.is_table(translations)
      assert.is_table(translations.attach)
      assert.is_string(translations.attach.message)
      assert.is_truthy(translations.top and translations.bottom and translations.left and translations.right)
    end)

    it("Should strip the package prefix off every key", function()
      local translations = loadTranslations("AdjustableContainer")
      for key in pairs(translations) do
        assert.is_falsy(key:find("AdjustableContainer.", 1, true))
      end
    end)

    it("Should report a package the translation file has no strings for", function()
      local translations, err = loadTranslations("NoSuchPackageInTheTranslationFile")
      assert.is_nil(translations)
      assert.are.equal("couldn't find translations for 'NoSuchPackageInTheTranslationFile'", err)
    end)

    it("Should report a translation file it cannot find", function()
      local translations, err = loadTranslations("AdjustableContainer", "noSuchTranslationFile")
      assert.is_nil(translations)
      assert.is_truthy(err:find("unable to find 'noSuchTranslationFile.json'", 1, true))
    end)

    it("Should read the strings of the language it is asked for", function()
      local english = loadTranslations("AdjustableContainer", nil, "xx_XX")
      local russian = loadTranslations("AdjustableContainer", nil, "ru_RU")

      assert.are.equal("Lock", english.lock.message)
      assert.is_string(russian.lock.message)
      assert.are_not.equal(english.lock.message, russian.lock.message)
    end)

    it("Should fill in the strings a language file lacks from the default file", function()
      local folder = getMudletHomeDir() .. "/loadTranslations-spec/"
      lfs.mkdir(folder)
      lfs.mkdir(folder .. "translated")
      local function write(path, text)
        local file = assert(io.open(path, "w"))
        file:write(text)
        file:close()
      end
      write(folder .. "strings.json", [[{"Pkg.yes": {"message": "Yes"}, "Pkg.no": {"message": "No"}, "Other.yes": {"message": "Other"}}]])
      write(folder .. "translated/strings_de_DE.json", [[{"Pkg.yes": {"message": "Ja"}}]])
      finally(function()
        os.remove(folder .. "translated/strings_de_DE.json")
        os.remove(folder .. "strings.json")
        lfs.rmdir(folder .. "translated")
        lfs.rmdir(folder)
      end)

      assert.are.same({ yes = { message = "Ja" }, no = { message = "No" } }, loadTranslations("Pkg", "strings", "de_DE", folder))
    end)

    it("Should close the files it reads", function()
      if not lfs.attributes("/proc/self/fd") then
        pending("counting open files needs /proc")
        return
      end
      local function openTranslationFiles()
        local count = 0
        for fd in lfs.dir("/proc/self/fd") do
          local target = lfs.symlinkattributes("/proc/self/fd/" .. fd, "target")
          if target and target:find("mudlet%-lua[_%w]*%.json$") then
            count = count + 1
          end
        end
        return count
      end
      -- otherwise a collection could close the handles for it
      collectgarbage("collect")
      collectgarbage("stop")
      finally(function() collectgarbage("restart") end)

      for _ = 1, 10 do
        loadTranslations("AdjustableContainer", nil, "ru_RU")
      end

      assert.are.equal(0, openTranslationFiles())
    end)

    it("Should reject arguments of the wrong type", function()
      assert.has_error(function() loadTranslations(5) end)
      assert.has_error(function() loadTranslations("AdjustableContainer", 5) end)
      assert.has_error(function() loadTranslations("AdjustableContainer", "mudlet-lua", 5) end)
    end)
  end)

  describe("Tests the functionality of onConnect", function()
    -- defined in LuaGlobal.lua as an empty default users may override
    it("Should exist and do nothing", function()
      assert.are.equal("function", type(onConnect))
      assert.are.same({}, {onConnect()})
    end)
  end)
end)

describe("Tests how raiseEvent finds the Lua event dispatcher", function()
  -- Mudlet looks the dispatcher up by name for every event, so it has to see
  -- whatever that name means at the time, not what it meant the first time

  it("calls a dispatcher redefined after earlier events", function()
    local original = _G.dispatchEventToFunctions
    local seen = {}
    raiseEvent("otherSpecDispatchRedefined", "before")
    local ok, message = pcall(function()
      _G.dispatchEventToFunctions = function(event, ...)
        seen[#seen + 1] = event
        return original(event, ...)
      end
      raiseEvent("otherSpecDispatchRedefined", "after")
    end)
    _G.dispatchEventToFunctions = original

    assert.is_true(ok, tostring(message))
    assert.are.same({"otherSpecDispatchRedefined"}, seen)
  end)

  it("looks in the globals table setfenv(0) gave the thread", function()
    local original = getfenv(0)
    local seen = {}
    raiseEvent("otherSpecDispatchSwapped", "before")
    local swapped = setmetatable({
      dispatchEventToFunctions = function(event, ...)
        seen[#seen + 1] = event
        return original.dispatchEventToFunctions(event, ...)
      end,
    }, {__index = original})
    local ok, message = pcall(function()
      setfenv(0, swapped)
      raiseEvent("otherSpecDispatchSwapped", "after")
    end)
    setfenv(0, original)

    assert.is_true(ok, tostring(message))
    assert.are.same({"otherSpecDispatchSwapped"}, seen)
  end)

  it("finds a dispatcher that only a globals metatable supplies", function()
    local original = getfenv(0)
    local seen = {}
    raiseEvent("otherSpecDispatchSupplied", "before")
    local swapped = setmetatable({}, {__index = function(_, key)
      if key == "dispatchEventToFunctions" then
        return function(event, ...)
          seen[#seen + 1] = event
          return original.dispatchEventToFunctions(event, ...)
        end
      end
      return original[key]
    end})
    local ok, message = pcall(function()
      setfenv(0, swapped)
      raiseEvent("otherSpecDispatchSupplied", "after")
      raiseEvent("otherSpecDispatchSupplied", "again")
    end)
    setfenv(0, original)

    assert.is_true(ok, tostring(message))
    assert.are.same({"otherSpecDispatchSupplied", "otherSpecDispatchSupplied"}, seen)
  end)
end)

describe("Tests that raiseEvent hands strings over unchanged", function()
  local function roundTrip(value)
    local received
    local id = registerAnonymousEventHandler("otherSpecStringRoundTrip", function(_, text)
      received = text
    end)
    raiseEvent("otherSpecStringRoundTrip", value)
    killAnonymousEventHandler(id)
    return received
  end

  it("keeps text, including what is not ASCII", function()
    for _, value in ipairs({"", "plain", "caf\195\169", "\226\130\172 and \240\159\152\128"}) do
      assert.are.equal(value, roundTrip(value))
    end
  end)

  -- a sysTelnetEvent handler passing a binary payload on to its own handlers
  it("keeps NULs and bytes that are not UTF-8", function()
    for _, value in ipairs({"A\0\200B", "\0", "\255\250\140", "AB\0CD\195\169\255EF"}) do
      local received = roundTrip(value)
      assert.are.equal(#value, #received)
      assert.are.equal(value, received)
    end
  end)
end)

describe("Tests that raiseEvent hands numbers over unchanged", function()
  local function roundTrip(value)
    local received
    local id = registerAnonymousEventHandler("otherSpecNumberRoundTrip", function(_, number)
      received = number
    end)
    raiseEvent("otherSpecNumberRoundTrip", value)
    killAnonymousEventHandler(id)
    return received
  end

  it("keeps whole numbers, fractions and the largest exact integers", function()
    for _, value in ipairs({0, 1, -1, 42, -123456789, 2^53 - 1, -(2^53 - 1), 2^53, 2^53 + 2, 2^63, 1e300, 0.1, -2.5, 1/3, 5e-324}) do
      local received = roundTrip(value)
      assert.are.equal("number", type(received))
      assert.are.equal(string.format("%.17g", value), string.format("%.17g", received))
    end
  end)

  it("keeps infinities and NaN", function()
    assert.are.equal(math.huge, roundTrip(math.huge))
    assert.are.equal(-math.huge, roundTrip(-math.huge))
    local nan = roundTrip(0/0)
    assert.is_true(nan ~= nan)
  end)
end)

describe("Tests anonymous event handlers that raise something other than a string", function()
  it("still runs the handlers after one that raises a table, and reports it", function()
    local reportSpy = spy.on(_G, "showHandlerError")
    local laterRan = false
    -- handlers for "*" are run after those for the event itself
    local failing = registerAnonymousEventHandler("otherSpecHandlerRaisesTable", function()
      error({})
    end)
    local later = registerAnonymousEventHandler("*", function(event)
      if event == "otherSpecHandlerRaisesTable" then
        laterRan = true
      end
    end)
    finally(function()
      killAnonymousEventHandler(failing)
      killAnonymousEventHandler(later)
      showHandlerError:revert()
    end)

    raiseEvent("otherSpecHandlerRaisesTable")

    assert.is_true(laterRan)
    assert.spy(reportSpy).was.called_with("otherSpecHandlerRaisesTable", "error object is a table value")
  end)
end)

describe("Tests one-shot event handlers", function()
  local originalShowHandlerError
  local reported

  before_each(function()
    reported = {}
    originalShowHandlerError = _G.showHandlerError
    _G.showHandlerError = function(event, message)
      reported[#reported + 1] = {event, message}
    end
  end)

  after_each(function()
    _G.showHandlerError = originalShowHandlerError
  end)

  it("removes a one-shot handler after it runs", function()
    local calls = 0
    local id = registerAnonymousEventHandler("otherSpecOneShotPlain", function() calls = calls + 1 end, true)
    raiseEvent("otherSpecOneShotPlain")
    raiseEvent("otherSpecOneShotPlain")
    killAnonymousEventHandler(id)

    assert.are.equal(1, calls)
  end)

  it("removes a one-shot handler that raises an error", function()
    local calls = 0
    local id = registerAnonymousEventHandler("otherSpecOneShotError", function()
      calls = calls + 1
      error("otherSpecOneShotError failed")
    end, true)
    raiseEvent("otherSpecOneShotError")
    raiseEvent("otherSpecOneShotError")
    local stillThere = killAnonymousEventHandler(id)

    assert.are.equal(1, calls)
    assert.is_nil(stillThere)
  end)

  it("still reports the error of a one-shot handler unchanged", function()
    registerAnonymousEventHandler("otherSpecOneShotReport", function()
      error("otherSpecOneShotReport failed")
    end, true)
    raiseEvent("otherSpecOneShotReport")

    assert.are.equal(1, #reported)
    assert.are.equal("otherSpecOneShotReport", reported[1][1])
    assert.truthy(tostring(reported[1][2]):find("otherSpecOneShotReport failed", 1, true))
    assert.truthy(tostring(reported[1][2]):find("Other_spec.lua", 1, true))
  end)

  it("still reports an error value that is not a string as it was raised", function()
    local raised = {}
    registerAnonymousEventHandler("otherSpecOneShotTable", function() error(raised) end, true)
    raiseEvent("otherSpecOneShotTable")

    assert.are.equal(1, #reported)
    assert.are.equal(raised, reported[1][2])
  end)

  it("keeps a one-shot handler that returns true, and removes it once it errors", function()
    local calls = 0
    local id = registerAnonymousEventHandler("otherSpecOneShotKeep", function()
      calls = calls + 1
      if calls == 1 then
        return true
      end
      error("otherSpecOneShotKeep failed")
    end, true)
    raiseEvent("otherSpecOneShotKeep")
    raiseEvent("otherSpecOneShotKeep")
    raiseEvent("otherSpecOneShotKeep")
    local stillThere = killAnonymousEventHandler(id)

    assert.are.equal(2, calls)
    assert.is_nil(stillThere)
  end)

  it("runs a one-shot handler once when it raises its own event", function()
    local calls = 0
    local id = registerAnonymousEventHandler("otherSpecOneShotReentrant", function()
      calls = calls + 1
      if calls < 5 then
        raiseEvent("otherSpecOneShotReentrant")
      end
    end, true)
    raiseEvent("otherSpecOneShotReentrant")
    local stillThere = killAnonymousEventHandler(id)

    assert.are.equal(1, calls)
    assert.is_nil(stillThere)
    assert.are.equal(0, #reported)
  end)

  it("hands a one-shot handler that returns true the event it raised, once it has returned", function()
    local seen = {}
    local id = registerAnonymousEventHandler("otherSpecOneShotReentrantKeep", function(_, label)
      seen[#seen + 1] = label
      if label == "outer" then
        raiseEvent("otherSpecOneShotReentrantKeep", "nested")
        raiseEvent("otherSpecOneShotReentrantKeep", "nested again")
        seen[#seen + 1] = "outer done"
      end
      return true
    end, true)
    raiseEvent("otherSpecOneShotReentrantKeep", "outer")
    raiseEvent("otherSpecOneShotReentrantKeep", "later")
    local stillThere = killAnonymousEventHandler(id)

    assert.are.same({"outer", "outer done", "nested", "nested again", "later"}, seen)
    assert.is_true(stillThere)
  end)

  it("lets a one-shot handler waiting for an event it raises itself finish on it", function()
    local finished = 0
    local id = registerAnonymousEventHandler("*", function(event)
      if event == "otherSpecOneShotStepDone" then
        finished = finished + 1
        return
      end
      if event == "otherSpecOneShotStep" then
        raiseEvent("otherSpecOneShotStepDone")
      end
      return true
    end, true)
    raiseEvent("otherSpecOneShotStep")
    raiseEvent("otherSpecOneShotStep")
    local stillThere = killAnonymousEventHandler(id)

    assert.are.equal(1, finished)
    assert.is_nil(stillThere)
  end)

  it("removes a one-shot handler that keeps raising the event it handles, with one error", function()
    local calls = 0
    local id = registerAnonymousEventHandler("otherSpecOneShotSelfFeeding", function()
      calls = calls + 1
      -- a bound of its own, so a missing limit fails this spec instead of hanging the run
      if calls < 1000 then
        raiseEvent("otherSpecOneShotSelfFeeding")
      end
      return true
    end, true)
    raiseEvent("otherSpecOneShotSelfFeeding")
    local stillThere = killAnonymousEventHandler(id)

    assert.is_nil(stillThere)
    assert.is_true(calls > 1 and calls < 1000)
    assert.are.equal(1, #reported)
    assert.are.equal("otherSpecOneShotSelfFeeding", reported[1][1])
    assert.truthy(tostring(reported[1][2]):find("kept raising events it handles", 1, true))
  end)

  it("removes a one-shot handler that raises the event it handles more than once each time, with one error", function()
    local calls = 0
    local id = registerAnonymousEventHandler("otherSpecOneShotBranching", function()
      calls = calls + 1
      -- a bound of its own, so a missing limit fails this spec instead of hanging the run
      if calls < 100000 then
        raiseEvent("otherSpecOneShotBranching")
        raiseEvent("otherSpecOneShotBranching")
      end
      return true
    end, true)
    raiseEvent("otherSpecOneShotBranching")
    local stillThere = killAnonymousEventHandler(id)

    assert.is_nil(stillThere)
    assert.is_true(calls < 100000)
    assert.are.equal(1, #reported)
    assert.are.equal("otherSpecOneShotBranching", reported[1][1])
    assert.truthy(tostring(reported[1][2]):find("kept raising events it handles", 1, true))
  end)

  it("keeps a one-shot handler that returns true and raises many events it handles in one go", function()
    local calls = 0
    local id = registerAnonymousEventHandler("otherSpecOneShotBulk", function(_, label)
      calls = calls + 1
      if label == "start" then
        for _ = 1, 10001 do
          raiseEvent("otherSpecOneShotBulk", "item")
        end
      end
      return true
    end, true)
    raiseEvent("otherSpecOneShotBulk", "start")
    local stillThere = killAnonymousEventHandler(id)

    assert.are.equal(10002, calls)
    assert.is_true(stillThere)
    assert.are.equal(0, #reported)
  end)

  it("keeps a one-shot handler that returns true and raises many events it handles from one it raised", function()
    local items = 0
    local id = registerAnonymousEventHandler("*", function(event)
      if event == "otherSpecOneShotBurstStart" then
        raiseEvent("otherSpecOneShotBurstLoad")
      elseif event == "otherSpecOneShotBurstLoad" then
        for _ = 1, 250 do
          raiseEvent("otherSpecOneShotBurstItem")
        end
      elseif event == "otherSpecOneShotBurstItem" then
        items = items + 1
      end
      return true
    end, true)
    raiseEvent("otherSpecOneShotBurstStart")
    local stillThere = killAnonymousEventHandler(id)

    assert.are.equal(250, items)
    assert.is_true(stillThere)
    assert.are.equal(0, #reported)
  end)

  it("reports an error from an event a one-shot handler raised under that event", function()
    local id = registerAnonymousEventHandler("*", function(event)
      if event == "otherSpecOneShotRaisedFails" then
        error("otherSpecOneShotRaisedFails failed")
      end
      if event == "otherSpecOneShotRaisesFailing" then
        raiseEvent("otherSpecOneShotRaisedFails")
      end
      return true
    end, true)
    raiseEvent("otherSpecOneShotRaisesFailing")
    local stillThere = killAnonymousEventHandler(id)

    assert.is_nil(stillThere)
    assert.are.equal(1, #reported)
    assert.are.equal("otherSpecOneShotRaisedFails", reported[1][1])
    assert.truthy(tostring(reported[1][2]):find("otherSpecOneShotRaisedFails failed", 1, true))
  end)

  it("removes a one-shot handler when an event it raised fails with a non-string error", function()
    -- like the C function, which raises on anything but a string or number
    _G.showHandlerError = function(event, message)
      assert(type(message) == "string" or type(message) == "number", "showHandlerError: bad argument #2 type (error message as string expected)")
      reported[#reported + 1] = {event, message}
    end
    local calls = 0
    local id = registerAnonymousEventHandler("*", function(event)
      if event == "otherSpecOneShotTableErrorOuter" then
        raiseEvent("otherSpecOneShotTableErrorInner")
        return true
      end
      if event == "otherSpecOneShotTableErrorInner" then
        calls = calls + 1
        error({})
      end
      return true
    end, true)
    raiseEvent("otherSpecOneShotTableErrorOuter")
    raiseEvent("otherSpecOneShotTableErrorInner")

    assert.is_nil(killAnonymousEventHandler(id))
    assert.are.equal(1, calls)
    assert.are.equal(1, #reported)
    assert.are.equal("otherSpecOneShotTableErrorInner", reported[1][1])
  end)

  it("drops the events a one-shot handler raised once it is killed", function()
    local calls = 0
    local id
    id = registerAnonymousEventHandler("otherSpecOneShotKilledWhileRunning", function()
      calls = calls + 1
      raiseEvent("otherSpecOneShotKilledWhileRunning")
      killAnonymousEventHandler(id)
      return true
    end, true)
    raiseEvent("otherSpecOneShotKilledWhileRunning")
    raiseEvent("otherSpecOneShotKilledWhileRunning")

    assert.are.equal(1, calls)
  end)

  it("still hands an event a one-shot handler raises to the other handlers", function()
    local first, second = 0, 0
    registerAnonymousEventHandler("otherSpecOneShotPair", function()
      first = first + 1
      raiseEvent("otherSpecOneShotPair")
    end, true)
    local id = registerAnonymousEventHandler("otherSpecOneShotPair", function()
      second = second + 1
    end)
    finally(function() killAnonymousEventHandler(id) end)
    raiseEvent("otherSpecOneShotPair")

    assert.are.equal(1, first)
    assert.are.equal(2, second)
  end)

  it("hands the event name and arguments to a one-shot handler", function()
    local received
    registerAnonymousEventHandler("otherSpecOneShotArgs", function(...) received = {...} end, true)
    raiseEvent("otherSpecOneShotArgs", "first", 2)

    assert.are.same({"otherSpecOneShotArgs", "first", 2}, received)
  end)

  describe("registered by name alongside a handler that stays", function()
    after_each(function()
      _G.otherSpecOneShotByName = nil
    end)

    it("still hands back the ID of the handler that stays when that is registered again", function()
      local calls = 0
      _G.otherSpecOneShotByName = function() calls = calls + 1 end
      local first = registerAnonymousEventHandler("otherSpecOneShotByName", "otherSpecOneShotByName")
      local second = registerAnonymousEventHandler("otherSpecOneShotByName", "otherSpecOneShotByName")
      raiseEvent("otherSpecOneShotByName")
      killAnonymousEventHandler(first)

      assert.are.equal(first, second)
      assert.are.equal(1, calls)
    end)

    it("runs once more than the handler that stays, and killing it leaves that one", function()
      local calls = 0
      _G.otherSpecOneShotByName = function() calls = calls + 1 end
      local staying = registerAnonymousEventHandler("otherSpecOneShotByName", "otherSpecOneShotByName")
      local once = registerAnonymousEventHandler("otherSpecOneShotByName", "otherSpecOneShotByName", true)
      raiseEvent("otherSpecOneShotByName")
      raiseEvent("otherSpecOneShotByName")
      local onceStillThere = killAnonymousEventHandler(once)
      local stayingStillThere = killAnonymousEventHandler(staying)

      assert.are_not.equal(staying, once)
      assert.are.equal(3, calls)
      assert.is_nil(onceStillThere)
      assert.is_true(stayingStillThere)
    end)

    it("lets killing a pending one-shot leave the handler that stays", function()
      local calls = 0
      _G.otherSpecOneShotByName = function() calls = calls + 1 end
      local staying = registerAnonymousEventHandler("otherSpecOneShotByName", "otherSpecOneShotByName")
      local once = registerAnonymousEventHandler("otherSpecOneShotByName", "otherSpecOneShotByName", true)
      killAnonymousEventHandler(once)
      raiseEvent("otherSpecOneShotByName")
      killAnonymousEventHandler(staying)

      assert.are.equal(1, calls)
    end)
  end)
end)

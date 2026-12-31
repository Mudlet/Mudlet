-- A game offers an interface of its own with Client.GUI, and the starter UI only
-- stands aside once that has installed. These specs cover the time in between, when
-- it must not show itself or take the map, and what follows if nothing installs.
--
-- A new self-test profile comes with the starter UI. One without it has it installed
-- for these specs and taken away again after them.

describe("Tests the starter UI while a game's own interface downloads", function()
  local packageName = "mudlet-base-ui"
  local gamePackage = "StarterUiSpecGameUI"
  local installedHere = false
  local real, timers, timerCount, mappersMade, gamePackageInstalled, phoneLayout
  local borders, wrap, msdpEnabled, ownUI, savedSettings
  local settingsFile = getMudletHomeDir() .. "/base_ui_settings.lua"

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

  local function packageIsInstalled()
    return table.contains(real.getPackages(), packageName)
  end

  -- see UI_spec's "Toolbar buttons"
  local function waitForProfileSaveToPass()
    local _, err = installPackage("")
    return not tostring(err):find("still in progress", 1, true)
  end

  -- A starter UI with nothing built, received or remembered, as on a first run
  local function startAfresh()
    if BaseUI then
      BaseUI.uninstall()
    end
    timers = {}
    _G.gmcp, _G.msdp = {}, nil
    assert(loadstring(getScript("Mudlet base UI")))()
    BaseUI.mapHasData = function() return true end
    -- the profile's one map widget cannot be unmade, so nothing here makes it
    BaseUI.createMapper = function()
      if not BaseUI.mapInWindow then
        mappersMade = mappersMade + 1
        BaseUI.mapInWindow = true
      end
    end
    mappersMade, BaseUI.mapInWindow = 0, nil
  end

  -- Runs the timers set for this many seconds, as if the time had passed
  local function pass(seconds)
    local due = {}
    for id, timer in pairs(timers) do
      if timer.delay == seconds then
        due[id] = timer.code
      end
    end
    for id, code in pairs(due) do
      timers[id] = nil
      code()
    end
  end

  local function offer(details)
    gmcp.Client = { GUI = details or { version = "1", url = "https://example.com/ui/" .. gamePackage .. ".mpackage" } }
    raiseEvent("gmcp.Client.GUI", "gmcp.Client.GUI")
  end

  local function gmcpVitals(hp)
    gmcp.Char = { Vitals = { hp = hp, maxhp = "100" } }
    raiseEvent("gmcp.Char.Vitals", "gmcp.Char.Vitals")
  end

  local function gmcpChat(text)
    gmcp.Comm = { Channel = { Text = { channel = "tell", text = text } } }
    raiseEvent("gmcp.Comm.Channel.Text", "gmcp.Comm.Channel.Text")
  end

  local function timesInChat(pane, text)
    local lines = table.concat(getLines("BaseUI_chat_" .. pane, 0, getLineCount("BaseUI_chat_" .. pane)) or {}, "\n")
    return select(2, lines:gsub(text, ""))
  end

  setup(function()
    real = {
      tempTimer = tempTimer, killTimer = killTimer, getPackages = getPackages, getConfig = getConfig,
      getConnectionInfo = getConnectionInfo, send = send, gmcp = gmcp, msdp = msdp,
    }
    borders, wrap = getBorderSizes(), getWindowWrap("main")
    -- the starter UI switches this on when it is first run
    msdpEnabled = getConfig("enableMSDP")
    if packageIsInstalled() then
      ownUI, savedSettings = BaseUI, table.deepcopy(BaseUI.settings)
    else
      assert.is_true(waitUntil(waitForProfileSaveToPass, 5000), "a profile save never finished")
      local installed, reason = installPackage(":/packages/mudlet-base-ui/mudlet-base-ui.mpackage")
      assert.is_true(installed, "could not install the starter UI: " .. tostring(reason))
      installedHere = true
      assert.is_true(waitUntil(packageIsInstalled, 5000), packageName .. " did not turn up in getPackages()")
    end
  end)

  teardown(function()
    if savedSettings then
      -- the profile's own starter UI again, without what these specs replaced
      BaseUI.uninstall()
      -- in the table it had, as busted puts that one back once this file ends
      for key in pairs(ownUI) do
        ownUI[key] = nil
      end
      _G.BaseUI = ownUI
      table.save(settingsFile, savedSettings)
      assert(loadstring(getScript("Mudlet base UI")))()
      assert.are.equal(ownUI, _G.BaseUI)
    end
    -- before the uninstall, as after_each has left no dock for it to change these with
    setConfig("enableMSDP", msdpEnabled)
    setBorderSizes(borders.top, borders.right, borders.bottom, borders.left)
    setWindowWrap("main", wrap)
    if installedHere and packageIsInstalled() then
      assert.is_true(waitUntil(function() return uninstallPackage(packageName) == true end, 5000),
        packageName .. " could not be uninstalled")
      assert.is_true(waitUntil(function() return not packageIsInstalled() end, 5000),
        packageName .. " was still installed after being uninstalled")
    end
    -- the save the uninstall queues must finish before Mudlet shuts down
    pumpEvents(300)
    assert.is_true(waitUntil(waitForProfileSaveToPass, 5000), "the profile save the uninstall queued never finished")
  end)

  before_each(function()
    timers, timerCount, gamePackageInstalled, phoneLayout = {}, 0, false, false
    -- the waits are 60 and 10 seconds, and a map event looks for the map a pass later
    _G.tempTimer = function(delay, code, ...)
      if type(code) ~= "function" or not (delay == 0 or delay == 10 or delay == 60) then
        return real.tempTimer(delay, code, ...)
      end
      timerCount = timerCount + 1
      local id = "spec" .. timerCount
      timers[id] = { delay = delay, code = code }
      return id
    end
    _G.killTimer = function(id)
      if timers[id] then
        timers[id] = nil
        return true
      end
      return real.killTimer(id)
    end
    _G.getPackages = function()
      local packages = real.getPackages()
      if gamePackageInstalled then
        packages[#packages + 1] = gamePackage
      end
      return packages
    end
    _G.getConfig = function(key, ...)
      if key == "mobileLayout" then
        return phoneLayout
      end
      return real.getConfig(key, ...)
    end
    startAfresh()
  end)

  after_each(function()
    -- the uninstall in teardown takes down the UI this leaves
    local cleared, reason = pcall(startAfresh)
    for _, name in ipairs({ "tempTimer", "killTimer", "getPackages", "getConfig", "getConnectionInfo", "send", "gmcp", "msdp" }) do
      _G[name] = real[name]
    end
    assert.is_true(cleared, tostring(reason))
  end)

  local arrivals = {
    { "GMCP vitals", function() gmcpVitals("90") end },
    { "MSDP vitals", function()
      _G.msdp = { HEALTH = "90", HEALTH_MAX = "100" }
      raiseEvent("msdp.HEALTH", "msdp.HEALTH")
    end },
    { "vitals from a prompt", function() BaseUI.applyVitals("prompt", { hp = { current = 90, max = 100 } }) end },
    { "GMCP chat", function() gmcpChat("heldchat") end },
    { "chat in the game's text", function() feedTriggers("Ana tells you, 'hello'\n") end },
  }

  for _, arrival in ipairs(arrivals) do
    it("builds nothing on " .. arrival[1] .. " until the wait is over", function()
      offer()
      arrival[2]()
      assert.is_nil(BaseUI.container)
      assert.is_falsy(BaseUI.settings.announced)
      assert.are.equal(0, mappersMade)
      pass(60)
      assert.is_not_nil(BaseUI.container)
    end)
  end

  it("shows the vitals and GMCP chat that came in during the wait", function()
    offer()
    gmcpVitals("90")
    gmcpVitals("40")
    gmcpChat("heldchat")
    pass(60)
    assert.are.equal(40, BaseUI.gauges.hp.value)
    assert.are.equal(1, timesInChat("all", "heldchat"))
    assert.are.equal(1, timesInChat("tells", "heldchat"))
  end)

  it("builds nothing after a wait in which nothing to show came in", function()
    offer()
    _G.msdp = { HEALTH = "90" }
    raiseEvent("msdp.HEALTH", "msdp.HEALTH")
    pass(60)
    assert.is_nil(BaseUI.container)
  end)

  it("is never built when the game's interface installs", function()
    offer()
    gmcpVitals("90")
    gmcpChat("heldchat")
    raiseEvent("sysServerGuiInstalled", gamePackage)
    pass(60)
    gmcpVitals("80")
    assert.is_nil(BaseUI.container)
    assert.is_true(BaseUI.dormant())
    assert.is_nil(BaseUI.dockWanted)
    assert.is_nil(BaseUI.heldChat)
  end)

  it("keeps a dock that is already up, but takes the map only after the wait", function()
    BaseUI.mapHasData = function() return false end
    -- a compact window has no map section
    BaseUI.compactWindow = function() return false end
    gmcpVitals("90")
    -- one event before the offer, whose look for the map comes after it, and one during the wait
    pass(0)
    BaseUI.mapHasData = function() return true end
    raiseEvent("mapOpenEvent")
    assert.is_not_nil(next(timers))
    offer()
    pass(0)
    assert.are.equal(0, mappersMade)
    assert.is_true(BaseUI.onScreen())
    raiseEvent("mapOpenEvent")
    pass(0)
    gmcpVitals("40")
    assert.are.equal(40, BaseUI.gauges.hp.value)
    assert.are.equal(0, mappersMade)
    pass(60)
    assert.are.equal(1, mappersMade)
  end)

  it("is built at once by 'baseui show', with the chat that came in, once", function()
    offer()
    gmcpChat("heldchat")
    BaseUI.show()
    assert.is_not_nil(BaseUI.container)
    assert.are.equal(1, timesInChat("all", "heldchat"))
    BaseUI.show()
    pass(60)
    assert.are.equal(1, timesInChat("all", "heldchat"))
  end)

  it("stays away after 'baseui hide' during the wait", function()
    offer()
    gmcpVitals("90")
    BaseUI.hide()
    pass(60)
    assert.is_nil(BaseUI.container)
  end)

  it("forgets what came in when the game disconnects", function()
    offer()
    gmcpVitals("90")
    gmcpChat("heldchat")
    raiseEvent("sysDisconnectionEvent")
    -- the download goes on
    assert.is_not_nil(BaseUI.guiInstallPending)
    pass(60)
    assert.is_nil(BaseUI.container)
  end)

  it("does not ask the game for its score during the wait", function()
    local sent = {}
    _G.getConnectionInfo = function() return "localhost", 4000, true end
    _G.send = function(command) sent[#sent + 1] = command end
    offer()
    BaseUI.maybeRequestScore()
    assert.are.same({}, sent)
    pass(60)
    BaseUI.maybeRequestScore()
    assert.are.same({ "score" }, sent)
  end)

  describe("in a phone layout", function()
    it("is built when an interface that does not fit a phone has installed", function()
      phoneLayout = true
      offer()
      gmcpVitals("90")
      assert.is_nil(BaseUI.container)
      raiseEvent("sysServerGuiInstalled", gamePackage)
      assert.is_not_nil(BaseUI.container)
    end)

    it("goes on waiting when the game declines it while its interface downloads", function()
      phoneLayout = true
      offer()
      gmcpVitals("90")
      raiseEvent("sysServerGuiInstalled")
      assert.is_nil(BaseUI.container)
      pass(60)
      assert.is_not_nil(BaseUI.container)
    end)
  end)

  -- the client names a package as its download starts, and again as it installs or
  -- fails; a boolean with a failure says whether more offered packages are to follow
  describe("once the download has started", function()
    local function started(name)
      raiseEvent("sysServerGuiDownloadStarted", name or gamePackage)
    end

    local function failed(moreWaiting, name)
      raiseEvent("sysServerGuiInstallFailed", name or gamePackage, moreWaiting)
    end

    local function limits()
      local count = 0
      for _, timer in pairs(timers) do
        if timer.delay == 60 then
          count = count + 1
        end
      end
      return count
    end

    -- a dock that shows the placeholder, with a map to look for from here on
    local function dockLookingForAMap()
      BaseUI.compactWindow = function() return false end
      BaseUI.mapHasData = function() return false end
      gmcpVitals("90")
      assert.is_not_nil(BaseUI.mapPollTimer)
      BaseUI.mapHasData = function() return true end
    end

    local function lookForTheMap()
      raiseEvent("mapOpenEvent")
      pass(0)
      BaseUI.checkMapData()
    end

    -- a GMCP offer's download starts before the event of the offer, an ATCP one's after it
    local orders = {
      { "after the offer's event", function() offer() started() end },
      { "before the offer's event", function() started() offer() end },
    }

    for _, order in ipairs(orders) do
      it("waits for as long as the download takes when it started " .. order[1], function()
        dockLookingForAMap()
        order[2]()
        assert.are.equal(0, limits())
        pass(60)
        lookForTheMap()
        assert.is_not_nil(BaseUI.guiInstallPending)
        assert.is_nil(BaseUI.mapPollTimer)
        assert.are.equal(0, mappersMade)
      end)
    end

    it("puts no limit on it when the game makes another offer meanwhile", function()
      offer()
      started()
      offer({ version = "1", url = "https://example.com/ui/another.mpackage" })
      assert.are.equal(0, limits())
      gmcpVitals("90")
      pass(60)
      assert.is_nil(BaseUI.container)
    end)

    it("shows what came in and looks for the map again when it fails", function()
      dockLookingForAMap()
      offer()
      started()
      gmcpChat("heldchat")
      failed(false)
      assert.is_nil(BaseUI.guiInstallPending)
      assert.are.equal(1, mappersMade)
      assert.are.equal(1, timesInChat("all", "heldchat"))
    end)

    it("polls for a map again when it fails before there is one", function()
      dockLookingForAMap()
      BaseUI.mapHasData = function() return false end
      offer()
      started()
      assert.is_nil(BaseUI.mapPollTimer)
      failed(false)
      assert.is_not_nil(BaseUI.mapPollTimer)
      assert.are.equal(0, mappersMade)
    end)

    it("waits up to a minute for the next package when it fails with more to follow", function()
      dockLookingForAMap()
      offer()
      started()
      failed(true)
      assert.are.equal(1, limits())
      lookForTheMap()
      assert.are.equal(0, mappersMade)
      pass(60)
      assert.is_nil(BaseUI.guiInstallPending)
      assert.are.equal(1, mappersMade)
    end)

    it("waits without a limit again once the next package downloads", function()
      dockLookingForAMap()
      offer()
      started()
      failed(true)
      started("NextGameUI")
      assert.are.equal(0, limits())
      pass(60)
      lookForTheMap()
      assert.are.equal(0, mappersMade)
      failed(false, "NextGameUI")
      assert.are.equal(1, mappersMade)
    end)

    -- installing a package can run the event loop, which can start the next download
    it("waits for each of two that overlap", function()
      dockLookingForAMap()
      started()
      started("NextGameUI")
      failed(false, "NextGameUI")
      lookForTheMap()
      assert.is_not_nil(BaseUI.guiInstallPending)
      assert.are.equal(0, mappersMade)
      failed(false)
      assert.is_nil(BaseUI.guiInstallPending)
      assert.are.equal(1, mappersMade)
    end)

    it("stands aside when it installs, and stays so when a later one fails", function()
      offer()
      started()
      gmcpVitals("90")
      raiseEvent("sysServerGuiInstalled", gamePackage)
      assert.is_nil(BaseUI.guiInstallPending)
      started("NextGameUI")
      failed(false, "NextGameUI")
      assert.is_nil(BaseUI.guiInstallPending)
      assert.is_true(BaseUI.dormant())
      assert.is_nil(BaseUI.container)
      assert.are.equal(0, mappersMade)
    end)

    it("does not wait again when it fails after 'baseui show'", function()
      offer()
      started()
      BaseUI.show()
      assert.is_nil(BaseUI.guiInstallPending)
      failed(true)
      assert.is_nil(BaseUI.guiInstallPending)
      assert.are.equal(0, limits())
    end)

    it("waits in a phone layout for another one still downloading", function()
      phoneLayout = true
      started()
      started("NextGameUI")
      gmcpVitals("90")
      raiseEvent("sysServerGuiInstalled", gamePackage)
      assert.is_nil(BaseUI.container)
      raiseEvent("sysServerGuiInstalled", "NextGameUI")
      assert.is_not_nil(BaseUI.container)
    end)
  end)

  -- an upgrade uninstalls the old copy before the new one is downloaded
  describe("standing aside for an interface that is being upgraded", function()
    local function startUpgrade()
      -- a compact window never shows the dock
      BaseUI.compactWindow = function() return false end
      gmcpVitals("90")
      BaseUI.standAside("sysServerGuiInstalled", gamePackage)
      raiseEvent("sysUninstallPackage", gamePackage)
      offer()
    end

    it("stays aside until the wait is over, then returns if nothing installed", function()
      startUpgrade()
      pass(10)
      pass(10)
      assert.are.equal(gamePackage, BaseUI.settings.standingAside)
      assert.is_true(BaseUI.container.hidden)
      pass(60)
      pass(10)
      assert.is_nil(BaseUI.settings.standingAside)
      assert.is_true(BaseUI.onScreen())
    end)

    it("stays aside for as long as the download takes, then returns if it fails", function()
      startUpgrade()
      raiseEvent("sysServerGuiDownloadStarted", gamePackage)
      pass(60)
      pass(10)
      assert.are.equal(gamePackage, BaseUI.settings.standingAside)
      assert.is_true(BaseUI.container.hidden)
      raiseEvent("sysServerGuiInstallFailed", gamePackage, false)
      pass(10)
      assert.is_nil(BaseUI.settings.standingAside)
      assert.is_true(BaseUI.onScreen())
    end)

    it("stays hidden if the player hid it meanwhile", function()
      startUpgrade()
      BaseUI.hide()
      pass(60)
      pass(10)
      assert.is_nil(BaseUI.settings.standingAside)
      assert.is_true(BaseUI.container.hidden)
    end)

    it("stays aside when the game also declines it", function()
      startUpgrade()
      raiseEvent("sysServerGuiInstalled")
      assert.is_nil(BaseUI.guiInstallPending)
      assert.is_nil(BaseUI.settleTimerId)
      pass(10)
      assert.is_true(BaseUI.dormant())
      assert.is_true(BaseUI.container.hidden)
    end)
  end)

  describe("does not wait for an offer that installs nothing", function()
    it("because it has no url or no version", function()
      offer({ version = "1" })
      assert.is_nil(BaseUI.guiInstallPending)
      offer({ url = "https://example.com/" .. gamePackage .. ".mpackage" })
      assert.is_nil(BaseUI.guiInstallPending)
    end)

    it("because its package is still installed", function()
      gamePackageInstalled = true
      offer({ version = 2, url = "https://example.com/ui/StarterUi.Spec.GameUI.MPACKAGE" })
      assert.is_nil(BaseUI.guiInstallPending)
      gmcpVitals("90")
      assert.is_not_nil(BaseUI.container)
    end)

    it("nor ends a wait already running for one", function()
      offer()
      local wait = BaseUI.guiInstallPending
      offer({ version = "1" })
      assert.is_not_nil(wait)
      assert.are.equal(wait, BaseUI.guiInstallPending)
    end)
  end)
end)

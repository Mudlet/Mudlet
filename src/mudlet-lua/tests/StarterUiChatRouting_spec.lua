-- The starter UI sorts chat into a Tells tab for one-to-one talk and a Channels
-- tab for everything said to a group, whether the chat comes over GMCP
-- (Comm.Channel.Text) or as plain lines its triggers recognise. A group channel
-- whose name or wording holds "tell" - an army, a party, a group - is still a
-- channel.
--
-- The self-test profile has no starter UI, so it is installed here for these
-- specs and taken away again after them. Every name below is made up.

describe("Tests how the starter UI sorts chat between Tells and Channels", function()
  local packageName = "mudlet-base-ui"
  local installedHere = false
  local savedComm
  local marker = 0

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
    return table.contains(getPackages(), packageName)
  end

  -- see UI_spec's "Toolbar buttons"
  local function waitForProfileSaveToPass()
    local _, err = installPackage("")
    return not tostring(err):find("still in progress", 1, true)
  end

  local function paneHolds(key, text)
    local pane = "BaseUI_chat_" .. key
    for _, line in ipairs(getLines(pane, 0, getLineCount(pane)) or {}) do
      if line:find(text, 1, true) then
        return true
      end
    end
    return false
  end

  -- a fresh word per message, so the GMCP handler's echo de-duplication and
  -- earlier messages in the same pane cannot answer for this one
  local function uniqueWord()
    marker = marker + 1
    return "zqx" .. marker .. "w" .. math.random(100000, 999999)
  end

  local function tabFor(word)
    local inTells, inChannels = paneHolds("tells", word), paneHolds("channels", word)
    if inTells and not inChannels then
      return "tells"
    elseif inChannels and not inTells then
      return "channels"
    end
    return ("tells=%s channels=%s"):format(tostring(inTells), tostring(inChannels))
  end

  local function sendGmcpChat(channel, talker, text)
    gmcp.Comm = gmcp.Comm or {}
    gmcp.Comm.Channel = gmcp.Comm.Channel or {}
    gmcp.Comm.Channel.Text = { channel = channel, talker = talker, text = text }
    BaseUI.addChatMessage()
  end

  setup(function()
    if not packageIsInstalled() then
      assert.is_true(waitForProfileSaveToPass(), "a profile save never finished")
      local installed, reason = installPackage(":/packages/mudlet-base-ui/mudlet-base-ui.mpackage")
      assert.is_true(installed, "could not install the starter UI: " .. tostring(reason))
      assert.is_true(waitUntil(packageIsInstalled, 5000), packageName .. " did not turn up in getPackages()")
      installedHere = true
    end
    gmcp = gmcp or {}
    savedComm = gmcp.Comm
  end)

  teardown(function()
    gmcp.Comm = savedComm
    if installedHere and packageIsInstalled() then
      assert.is_true(waitUntil(function() return uninstallPackage(packageName) == true end, 5000),
        packageName .. " could not be uninstalled")
      assert.is_true(waitUntil(function() return not packageIsInstalled() end, 5000),
        packageName .. " was still installed after being uninstalled")
    end
    -- the save the uninstall queues must finish before Mudlet shuts down
    pumpEvents(300)
    assert.is_true(waitForProfileSaveToPass(), "the profile save the uninstall queued never finished")
  end)

  before_each(function()
    gmcp.Comm = nil
  end)

  describe("plain chat lines", function()
    before_each(function()
      BaseUI.gmcpChat = false
      BaseUI.armChatTriggers()
    end)

    it("puts a tell to the player in Tells", function()
      local word = uniqueWord()
      feedTriggers("Ilvora tells you, '" .. word .. "'\n")
      assert.equals("tells", tabFor(word))
    end)

    it("puts a line someone tells the group in Channels", function()
      local word = uniqueWord()
      feedTriggers("Ilvora tells the group, '" .. word .. "'\n")
      assert.equals("channels", tabFor(word))
    end)

    it("puts the player's own line to the group in Channels", function()
      local word = uniqueWord()
      feedTriggers("You tell the group, '" .. word .. "'\n")
      assert.equals("channels", tabFor(word))
    end)

    it("puts a [gtell] tagged line in Channels", function()
      local word = uniqueWord()
      feedTriggers("[gtell] Ilvora: " .. word .. "\n")
      assert.equals("channels", tabFor(word))
    end)
  end)

  describe("GMCP Comm.Channel.Text", function()
    it("puts an IRE tell, channel \"tell Name\", in Tells", function()
      local word = uniqueWord()
      sendGmcpChat("tell Ilvora", "Ilvora", "\27[1;33mIlvora tells you, \"" .. word .. "\"\27[0;37m")
      assert.equals("tells", tabFor(word))
    end)

    it("puts a bare \"tell\" channel in Tells", function()
      local word = uniqueWord()
      sendGmcpChat("tell", "Ilvora", "Ilvora tells you: " .. word)
      assert.equals("tells", tabFor(word))
    end)

    it("puts a \"whisper\" channel in Tells", function()
      local word = uniqueWord()
      sendGmcpChat("whisper", "Ilvora", "Ilvora whispers to you, \"" .. word .. "\"")
      assert.equals("tells", tabFor(word))
    end)

    it("puts an army channel whose name holds \"tell\" in Channels", function()
      local word = uniqueWord()
      sendGmcpChat("armytell", "Ilvora", "(Army): Ilvora says, \"" .. word .. ".\"")
      assert.equals("channels", tabFor(word))
    end)

    it("puts a group tell channel in Channels", function()
      local word = uniqueWord()
      sendGmcpChat("gtell", "Ilvora", "Ilvora tells the group: " .. word)
      assert.equals("channels", tabFor(word))
    end)

    it("puts a channel the game lists in Comm.Channel.List in Channels, even one named like a tell", function()
      gmcp.Comm = { Channel = { List = {
        { name = "ct", caption = "Some city", command = "ct" },
        { name = "tell army", caption = "Some army", command = "at" },
      } } }
      local word = uniqueWord()
      sendGmcpChat("tell army", "Ilvora", "(Army): Ilvora says, \"" .. word .. ".\"")
      assert.equals("channels", tabFor(word))
    end)

    it("still puts a tell in Tells while the game lists its channels", function()
      gmcp.Comm = { Channel = { List = {
        { name = "ct", caption = "Some city", command = "ct" },
      } } }
      local word = uniqueWord()
      sendGmcpChat("tell Ilvora", "Ilvora", "Ilvora tells you, \"" .. word .. "\"")
      assert.equals("tells", tabFor(word))
    end)

    it("puts a newbie channel in Channels", function()
      local word = uniqueWord()
      sendGmcpChat("newbie", "Ilvora", "(Newbie): Ilvora says, \"" .. word .. "\"")
      assert.equals("channels", tabFor(word))
    end)
  end)
end)

-- Specs for the networking, MMCP and Discord APIs. The media contracts that
-- used to be here now live in Media_spec.lua.
--
-- Most of these functions depend on live infrastructure for their real effect
-- (a connected game server, connected MMCP peers, a running Discord client),
-- and for those what is verified here is the part that is fully deterministic
-- offline: argument validation, and the nil+message / hard-error shapes each
-- function returns when its precondition (a connection, a peer, an enabled
-- protocol, an available API) is not met.
--
-- The download, HTTP, MMCP and MSDP families are the exception: their
-- infrastructure can be stood up locally, so their real effects are checked
-- against the fixture server in CI/http-fixture-server.py (ephemeral port in
-- MUDLET_TEST_HTTP_PORT), the scripted chat peer in CI/mmcp-peer.py (handover
-- directory in MUDLET_TEST_MMCP_DIR) and the silent game server in
-- CI/telnet-fixture-server.py (handover directory in MUDLET_TEST_TELNET_DIR).
-- All skip cleanly when absent so the suite still passes without them. Nothing
-- here mocks a real API function.

local function contains(haystack, needle)
  return type(haystack) == "string" and haystack:find(needle, 1, true) ~= nil
end

-- Asserts that calling fn raises a Lua error whose message contains needle.
-- Matching a message substring (rather than merely "did it error?") ensures the
-- function is actually registered and reached its own argument validation: an
-- unregistered/nil function would raise a different "attempt to call" error.
local function assertArgError(fn, needle)
  local ok, err = pcall(fn)
  assert.is_false(ok)
  assert.is_true(contains(err, needle), tostring(err))
end

-- connectToServer's save flag writes the profile's url and port files. Returns a
-- function for finally() that puts both back as they were, or removes them.
-- Each file is restored on its own, so one that cannot be written back neither
-- stops the other nor goes unreported.
local ENOENT = 2

local function preserveProfileAddress()
  local directory = getMudletHomeDir()
  local saved = {}
  for _, name in ipairs({"url", "port"}) do
    local path = directory .. "/" .. name
    local handle, err, code = io.open(path, "rb")
    if handle then
      local contents, readErr = handle:read("*a")
      handle:close()
      assert(contents, "could not read " .. path .. ": " .. tostring(readErr))
      saved[name] = contents
    else
      -- Only a missing file may be deleted afterwards; any other failure would
      -- otherwise turn an unreadable address into a lost one.
      assert(code == ENOENT, "could not read " .. path .. ": " .. tostring(err))
      saved[name] = false
    end
  end
  return function()
    local failures = {}
    for name, contents in pairs(saved) do
      local path = directory .. "/" .. name
      local ok, err = pcall(function()
        if contents then
          local handle = assert(io.open(path, "wb"))
          assert(handle:write(contents))
          assert(handle:close())
        else
          local removed, removeErr, code = os.remove(path)
          assert(removed or code == ENOENT, removeErr)
        end
      end)
      if not ok then
        failures[#failures + 1] = tostring(err)
      end
    end
    assert(#failures == 0, "could not restore the profile's address: " .. table.concat(failures, "; "))
  end
end

local function storedProfileAddress()
  local entry = getProfiles()[getProfileName()]
  return entry.host, entry.port
end

describe("Networking send functions honour their disconnected/offline contracts", function()
  -- Force a non-connected telnet state so the connection guards fire
  -- deterministically regardless of what the self-test profile's socket is
  -- doing. disconnect() only closes the socket; it issues no traffic.
  before_each(function()
    disconnect()
  end)

  describe("sendMSDP", function()
    it("raises a Lua error when called with no arguments", function()
      assert.has_error(function() sendMSDP() end)
    end)

    it("raises a Lua error when a value argument is not a string", function()
      assert.has_error(function() sendMSDP("HEALTH", {}) end)
    end)

    it("returns nil and a message while disconnected", function()
      local ok, err = sendMSDP("HEALTH")
      assert.is_nil(ok)
      assert.is_true(contains(err, "not connected to game server"))
    end)
  end)

  describe("sendATCP", function()
    it("names the offending value's real type when the message is not a string", function()
      -- Regression #9543: the type-name placeholder must be expanded, not printed
      -- as a literal "%1". lua_pushfstring only understands C-style "%s".
      local ok, err = pcall(function() sendATCP({}) end)
      assert.is_false(ok)
      assert.is_true(contains(err, "sendATCP: bad argument #1 type (message as string expected, got table!)"), tostring(err))
      assert.is_false(contains(err, "%1"), tostring(err))
    end)

    it("names the real type when the optional second argument is not a string", function()
      local ok, err = pcall(function() sendATCP("Char.Login", {}) end)
      assert.is_false(ok)
      assert.is_true(contains(err, "sendATCP: bad argument #2 type (what as string is optional, got table!)"), tostring(err))
      assert.is_false(contains(err, "%1"), tostring(err))
    end)

    it("returns nil and a message while disconnected", function()
      local ok, err = sendATCP("Char.Login")
      assert.is_nil(ok)
      assert.is_true(contains(err, "not connected to game server"))
    end)

    it("treats an explicit nil second argument like an omitted one", function()
      local ok, err = sendATCP("Char.Login", nil)
      assert.is_nil(ok)
      assert.is_true(contains(err, "not connected to game server"), tostring(err))
    end)
  end)

  describe("sendTelnetChannel102", function()
    it("raises a Lua error when the payload is not a string", function()
      assert.has_error(function() sendTelnetChannel102({}) end)
    end)

    it("returns nil when the payload is not exactly two bytes", function()
      local ok, err = sendTelnetChannel102("x")
      assert.is_nil(ok)
      assert.is_true(contains(err, "invalid message of length 1"))
    end)

    it("returns nil when subchannel 102 has not been enabled by the server", function()
      local ok, err = sendTelnetChannel102("ab")
      assert.is_nil(ok)
      assert.is_true(contains(err, "102 subchannel support has not been enabled"))
    end)
  end)

  describe("sendSocket", function()
    it("raises a Lua error when the data is not a string", function()
      assert.has_error(function() sendSocket({}) end)
    end)

    it("returns nil and a message when the socket cannot accept the data", function()
      local ok, err = sendSocket("noop")
      assert.is_nil(ok)
      assert.is_true(contains(err, "unable to send"))
    end)

    it("treats an explicit nil second argument like an omitted one", function()
      local ok, err = sendSocket("noop", nil)
      assert.is_nil(ok)
      assert.is_true(contains(err, "unable to send"), tostring(err))
    end)

    it("still raises a Lua error when the second argument is not a boolean", function()
      assertArgError(function() sendSocket("noop", "yes") end, "sendSocket: bad argument #2 type")
    end)
  end)
end)

describe("connectToServer validates its arguments without connecting", function()
  it("raises a Lua error when the url is missing", function()
    assert.has_error(function() connectToServer() end)
  end)

  it("rejects an out-of-range port and returns nil plus a message", function()
    local ok, err = connectToServer("example.invalid", 70000)
    assert.is_nil(ok)
    assert.is_true(contains(err, "invalid port number"))
  end)

  it("rejects a port below 1", function()
    local ok, err = connectToServer("example.invalid", 0)
    assert.is_nil(ok)
    assert.is_true(contains(err, "invalid port number"))
  end)

  -- Checked before anything is written to the profile or a connection is tried.
  it("raises a Lua error when the save flag is not a boolean, and saves nothing", function()
    finally(preserveProfileAddress())
    local hostBefore, portBefore = storedProfileAddress()
    assertArgError(function() connectToServer("example.invalid", 23, "yes") end,
                   "connectToServer: bad argument #3 type")
    local hostAfter, portAfter = storedProfileAddress()
    assert.equals(hostBefore, hostAfter)
    assert.equals(portBefore, portAfter)
  end)
end)

describe("a connection attempt after disconnect() found nothing to disconnect", function()
  local function connected()
    local _, _, isConnected = getConnectionInfo()
    return isConnected
  end

  local function waitUntil(predicate, timeoutMs)
    for _ = 1, math.ceil(timeoutMs / 20) do
      if predicate() then
        return true
      end
      pumpEvents(20)
    end
    return predicate()
  end

  local function linesSince(mark)
    return table.concat(getLines("main", mark, getLastLineNumber("main") + 1), "\n")
  end

  it("still reports the attempt failing", function()
    disconnect()
    assert.is_true(waitUntil(function() return not connected() end, 2000))
    -- Finds no connection to end, so the flags it sets are never cleared by a disconnection
    disconnect()

    local failed = false
    local handler = registerAnonymousEventHandler("sysDisconnectionEvent", function() failed = true end)
    finally(function()
      killAnonymousEventHandler(handler)
      -- Calls off any automatic retry the failure scheduled
      disconnect()
    end)

    local mark = getLastLineNumber("main")
    -- Nothing listens on port 1, so the connection is refused straight away
    connectToServer("127.0.0.1", 1)
    assert.is_true(waitUntil(function() return failed or connected() end, 10000), "the connection attempt never ended")
    if connected() then
      pending("something accepted a connection on 127.0.0.1:1, so the refusal could not be tested")
      return
    end
    assert.is_true(waitUntil(function() return contains(linesSince(mark), "Unable to connect") end, 2000),
                   "the refused connection was not reported, saw: " .. linesSince(mark))
  end)
end)

describe("getConnectionInfo returns a host/port/connected triple", function()
  it("returns a string, a number and a boolean", function()
    local host, port, connected = getConnectionInfo()
    assert.is_string(host)
    assert.is_number(port)
    assert.is_boolean(connected)
  end)
end)

describe("HTTP and download functions validate arguments before issuing a request", function()
  -- Every case below returns (hard error, or nil+message) strictly before the
  -- network call: either the url is invalid (so the request is refused locally)
  -- or a valid-looking url is never contacted because a header/argument error is
  -- raised first.
  describe("downloadFile", function()
    it("raises a Lua error when the local filename is missing", function()
      assertArgError(function() downloadFile() end, "downloadFile: bad argument")
    end)

    it("raises a Lua error when the url is missing", function()
      assertArgError(function() downloadFile("/tmp/mudlet-contract-test") end, "downloadFile: bad argument")
    end)

    it("returns nil for an invalid url without downloading", function()
      local ok, err = downloadFile("/tmp/mudlet-contract-test", "")
      assert.is_nil(ok)
      assert.is_true(contains(err, "url is invalid"))
    end)
  end)

  describe("getHTTP", function()
    it("raises a Lua error when the url is missing", function()
      assertArgError(function() getHTTP() end, "getHTTP: bad argument")
    end)

    it("returns nil for an invalid url without issuing a request", function()
      local ok, err = getHTTP("")
      assert.is_nil(ok)
      assert.is_true(contains(err, "url is invalid"))
    end)

    it("raises a Lua error when headers is not a table", function()
      assertArgError(function() getHTTP("http://localhost/", 5) end,
        "getHTTP: bad argument #2 type (headers as a table expected, got number!)")
    end)

    it("raises a Lua error when a header value is not a string", function()
      assertArgError(function() getHTTP("http://localhost/", {["X-Test"] = 5}) end,
        'getHTTP: bad argument #2 type (custom header "X-Test" must have a string value, got number)')
    end)

    it("blames the value, naming its header, when only the value is wrong", function()
      assertArgError(function() getHTTP("http://localhost/", {["X-Test"] = {}}) end,
        'getHTTP: bad argument #2 type (custom header "X-Test" must have a string value, got table)')
    end)

    it("blames the name when a header name is not a string", function()
      assertArgError(function() getHTTP("http://localhost/", {"value"}) end,
        "getHTTP: bad argument #2 type (custom header names must be strings, got number)")
    end)

    it("blames the name, not the value, when both are wrong", function()
      assertArgError(function() getHTTP("http://localhost/", {[1] = {}}) end,
        "getHTTP: bad argument #2 type (custom header names must be strings, got number)")
      assertArgError(function() getHTTP("http://localhost/", {[true] = {}}) end,
        "getHTTP: bad argument #2 type (custom header names must be strings, got boolean)")
    end)
  end)

  describe("deleteHTTP", function()
    it("raises a Lua error when the url is missing", function()
      assertArgError(function() deleteHTTP() end, "deleteHTTP: bad argument")
    end)

    it("returns nil for an invalid url without issuing a request", function()
      local ok, err = deleteHTTP("")
      assert.is_nil(ok)
      assert.is_true(contains(err, "url is invalid"))
    end)

    it("raises a Lua error when headers is not a table", function()
      assertArgError(function() deleteHTTP("http://localhost/", 5) end,
        "deleteHTTP: bad argument #2 type (headers as a table expected, got number!)")
    end)

    it("raises a Lua error when a header value is not a string", function()
      assertArgError(function() deleteHTTP("http://localhost/", {["X-Test"] = 5}) end, "deleteHTTP: bad argument")
    end)
  end)

  describe("postHTTP", function()
    it("raises a Lua error when the data argument is missing", function()
      assertArgError(function() postHTTP() end, "postHTTP: bad argument")
    end)

    it("raises a Lua error when the url is missing", function()
      assertArgError(function() postHTTP("payload") end, "postHTTP: bad argument")
    end)

    it("returns nil for an invalid url without issuing a request", function()
      local ok, err = postHTTP("payload", "")
      assert.is_nil(ok)
      assert.is_true(contains(err, "url is invalid"))
    end)

    it("raises a Lua error when headers is not a table", function()
      assertArgError(function() postHTTP("payload", "http://localhost/", 5) end,
        "postHTTP: bad argument #3 type (headers as a table expected, got number!)")
    end)
  end)

  describe("putHTTP", function()
    it("raises a Lua error when the data argument is missing", function()
      assertArgError(function() putHTTP() end, "putHTTP: bad argument")
    end)

    it("raises a Lua error when the url is missing", function()
      assertArgError(function() putHTTP("payload") end, "putHTTP: bad argument")
    end)

    it("returns nil for an invalid url without issuing a request", function()
      local ok, err = putHTTP("payload", "")
      assert.is_nil(ok)
      assert.is_true(contains(err, "url is invalid"))
    end)

    it("raises a Lua error when headers is not a table", function()
      assertArgError(function() putHTTP("payload", "http://localhost/", 5) end,
        "putHTTP: bad argument #3 type (headers as a table expected, got number!)")
    end)
  end)

  describe("the optional file argument", function()
    it("returns nil and a message when the file cannot be read", function()
      local ok, err = postHTTP("payload", "http://localhost/", {}, getMudletHomeDir() .. "/busted-no-such-upload.txt")
      assert.is_nil(ok)
      assert.is_true(contains(err, "couldn't open"), tostring(err))
      assert.is_true(contains(err, "busted-no-such-upload.txt"), tostring(err))
    end)
  end)

  describe("a url that is not http or https", function()
    -- file:, qrc: and data: urls would hand local or bundled content back as
    -- though it had been downloaded
    -- a scratch file rather than a system one: Qt's file backend would write a
    -- putHTTP payload into it if the scheme check ever stopped refusing it
    -- file:/// and no leading slash: on Windows the home dir starts with a drive letter,
    -- which file:// alone would parse as a host
    local refused = {"file:///" .. getMudletHomeDir():gsub("^/", "") .. "/busted-refused-scheme-target.txt", "qrc:/icons/mudlet.png", "data:text/plain,hello", "ftp://localhost/file.txt"}
    -- downloadFile() only copies to a path the script chose, so a local file is still allowed there
    local refusedByDownloadFile = {"qrc:/icons/mudlet.png", "data:text/plain,hello", "ftp://localhost/file.txt"}

    local function assertRefused(url, ok, err)
      assert.is_nil(ok, url)
      local scheme = url:match("^(%a+):")
      assert.is_true(contains(err, "unsupported scheme '" .. scheme .. "'"), url .. " gave: " .. tostring(err))
    end

    it("is refused by downloadFile, unless it is a local file", function()
      local target = getMudletHomeDir() .. "/busted-refused-scheme.txt"
      finally(function() os.remove(target) end)
      for _, url in ipairs(refusedByDownloadFile) do
        local ok, err = downloadFile(target, url)
        assertRefused(url, ok, err)
      end
    end)

    it("is refused by downloadFile for a file url naming another host", function()
      local target = getMudletHomeDir() .. "/busted-refused-host.txt"
      finally(function() os.remove(target) end)
      local ok, err = downloadFile(target, "file://example.invalid/share/x")
      assert.is_nil(ok)
      assert.is_true(contains(err, "file url names host 'example.invalid'"), tostring(err))
    end)

    it("is refused by downloadFile for a file url whose path names a share", function()
      local target = getMudletHomeDir() .. "/busted-refused-share.txt"
      finally(function() os.remove(target) end)
      for _, url in ipairs({"file:////example.invalid/share/x", "file:///%5C%5Cexample.invalid%5Cshare%5Cx", "file://localhost//example.invalid/share/x"}) do
        local ok, err = downloadFile(target, url)
        assert.is_nil(ok, url)
        assert.is_true(contains(err, "file url names a network path"), url .. " gave: " .. tostring(err))
      end
    end)

    for _, case in ipairs({{"a plain path", nil}, {"a file://localhost url", "localhost"}, {"a file://LOCALHOST url", "LOCALHOST"}}) do
      local description, authority = case[1], case[2]
      local function asUrl(path)
        return authority and ("file://" .. authority .. "/" .. path:gsub("^/", "")) or path
      end
      it("still lets downloadFile copy a local file given as " .. description, function()
        local source = getMudletHomeDir() .. "/busted-local-download-source.txt"
        local target = getMudletHomeDir() .. "/busted-local-download-copy.txt"
        if not os.getenv("MUDLET_TEST_MODE") then
          -- the copy needs pumpEvents(), which is refused outside MUDLET_TEST_MODE; a missing
          -- source still shows the url is accepted, and leaves no copy behind
          assert.is_true(downloadFile(target, asUrl(source .. "-missing")))
          pending("waiting for the copy needs pumpEvents(), which is refused outside MUDLET_TEST_MODE")
          return
        end
        -- a handler rather than waitForEvent(): another download still in flight
        -- raises sysDownloadDone too, and one finishing alongside it would be missed
        local copied, failure = false, nil
        local doneHandler = registerAnonymousEventHandler("sysDownloadDone", function(_, localFile)
          if localFile == target then
            copied = true
          end
        end)
        local errorHandler = registerAnonymousEventHandler("sysDownloadError", function(_, reason, localFile)
          if localFile == target then
            failure = reason
          end
        end)
        finally(function()
          killAnonymousEventHandler(doneHandler)
          killAnonymousEventHandler(errorHandler)
          os.remove(source)
          os.remove(target)
        end)
        os.remove(target)
        local file = io.open(source, "w")
        file:write("mudlet-spec-local-copy")
        file:close()

        assert.is_true(downloadFile(target, asUrl(source)))
        for _ = 1, 100 do
          if copied or failure then
            break
          end
          pumpEvents(20)
        end
        assert.is_nil(failure, "the copy failed: " .. tostring(failure))
        assert.is_true(copied, "no sysDownloadDone for the copy")
        local copy = io.open(target, "r")
        assert.is_not_nil(copy, "the local file was not copied")
        local body = copy:read("*a")
        copy:close()
        assert.equals("mudlet-spec-local-copy", body)
      end)
    end

    it("is refused by getHTTP", function()
      for _, url in ipairs(refused) do
        assertRefused(url, getHTTP(url))
      end
    end)

    it("is refused by postHTTP, putHTTP, deleteHTTP and customHTTP", function()
      for _, url in ipairs(refused) do
        assertRefused(url, postHTTP("payload", url))
        assertRefused(url, putHTTP("payload", url))
        assertRefused(url, deleteHTTP(url))
        assertRefused(url, customHTTP("REPORT", "payload", url))
      end
    end)

    it("is refused for a local path, which would otherwise be read as a file: url", function()
      local ok, err = getHTTP(getMudletHomeDir())
      assert.is_nil(ok)
      assert.is_true(contains(err, "unsupported scheme 'file'"), tostring(err))
    end)
  end)

  describe("customHTTP", function()
    it("raises a Lua error when the method is missing", function()
      assertArgError(function() customHTTP() end, "customHTTP: bad argument")
    end)

    it("raises a Lua error when the data argument is missing", function()
      assertArgError(function() customHTTP("REPORT") end, "customHTTP: bad argument")
    end)

    it("raises a Lua error when the url is missing", function()
      assertArgError(function() customHTTP("REPORT", "payload") end, "customHTTP: bad argument")
    end)

    it("reports the real type of a non-table headers argument", function()
      -- Regression #9544: performHttpRequest must read the type of the offending
      -- slot (pos + 3), not a hardcoded slot 3, so the headers error names the
      -- number that was actually passed rather than the url's type.
      local ok, err = pcall(function() customHTTP("REPORT", "payload", "http://localhost/", 5) end)
      assert.is_false(ok)
      assert.is_true(contains(err, "customHTTP: bad argument #4 type (headers as a table expected, got number!)"), tostring(err))
    end)

    it("reports the real type of a non-string file argument", function()
      -- Regression #9544: the file error must read pos + 4, not a hardcoded slot 4,
      -- so it names the boolean that was passed and not the headers table's type.
      -- A boolean is used rather than a number because lua_isstring also accepts
      -- numbers, so only a genuinely non-string value reaches the type error.
      local ok, err = pcall(function() customHTTP("REPORT", "payload", "http://localhost/", {}, true) end)
      assert.is_false(ok)
      assert.is_true(contains(err, "customHTTP: bad argument #5 type (file to send as string location expected, got boolean!)"), tostring(err))
    end)
  end)
end)

describe("Downloads and HTTP verbs against the local fixture server", function()
  -- CI starts CI/http-fixture-server.py before the suite and passes its
  -- ephemeral port in MUDLET_TEST_HTTP_PORT. The server serves
  -- CI/http-fixtures/ and answers any verb below /echo by reporting the
  -- method, headers and body it received, which is how these specs prove what
  -- Mudlet actually put on the wire. Every response carries the
  -- X-Mudlet-Fixture header so the response table each event delivers can be
  -- checked too.
  --
  -- The requests are asynchronous: nothing is sent until the event loop runs,
  -- which only happens inside waitForEvent() and pumpEvents(), so arming the
  -- wait after issuing the request cannot miss the reply.
  local httpPort = os.getenv("MUDLET_TEST_HTTP_PORT")
  -- the contents of CI/http-fixtures/fixture.txt
  local fixtureBody = "Mudlet self-test HTTP fixture.\n"

  local function fixtureUrl(path)
    return "http://127.0.0.1:" .. httpPort .. path
  end

  -- Returns true when the caller must stop because there is no server to talk
  -- to. A developer's local run without the fixture server still passes; CI
  -- sets MUDLET_TEST_REQUIRE_HTTP_FIXTURE so that a workflow which stops
  -- handing the port over fails instead of quietly skipping the whole family.
  local requireFixture = os.getenv("MUDLET_TEST_REQUIRE_HTTP_FIXTURE")

  local function noFixtureServer()
    if httpPort then
      return false
    end
    if requireFixture then
      assert.is_true(false, "MUDLET_TEST_REQUIRE_HTTP_FIXTURE is set but MUDLET_TEST_HTTP_PORT is not - the fixture server did not reach the specs")
    end
    pending("MUDLET_TEST_HTTP_PORT is not set (fixture HTTP server not running)")
    return true
  end

  local function readFile(path)
    local handle = io.open(path, "rb")
    if not handle then
      return nil
    end
    local body = handle:read("*a")
    handle:close()
    return body
  end

  local function writeFile(path, body)
    local handle = io.open(path, "wb")
    handle:write(body)
    handle:close()
  end

  -- Qt normalises the header names it hands back (they arrive lower-cased from
  -- Qt 6.7 on, as sent before that), so look the header up without relying on
  -- its case.
  local function headerValue(response, name)
    for key, value in pairs(response.headers) do
      if key:lower() == name:lower() then
        return value
      end
    end
    return nil
  end

  -- Proves the response reached Lua as a table carrying the header and the
  -- cookie that the fixture server sets on every response, rather than as some
  -- other truthy value.
  local function assertFixtureResponse(response)
    assert.is_table(response)
    assert.is_table(response.headers)
    assert.is_table(response.cookies)
    assert.equals("1", headerValue(response, "X-Mudlet-Fixture"))
    assert.equals("1", response.cookies["mudlet-fixture"])
  end

  describe("downloadFile", function()
    it("writes the fixture to disk and reports it in sysDownloadDone", function()
      if noFixtureServer() then
        return
      end
      local target = getMudletHomeDir() .. "/busted-download-done.txt"
      os.remove(target)
      finally(function() os.remove(target) end)
      local queued, actualUrl = downloadFile(target, fixtureUrl("/fixture.txt"))
      assert.is_true(queued)
      assert.equals(fixtureUrl("/fixture.txt"), actualUrl)

      local event, localFile, bytesWritten, response = waitForEvent("sysDownloadDone", 2000)
      assert.equals("sysDownloadDone", event)
      assert.equals(target, localFile)
      assert.equals(#fixtureBody, bytesWritten)
      assert.equals(fixtureBody, readFile(target))
      assertFixtureResponse(response)
      assert.equals(200, response.status)
    end)

    it("reports the download's progress while it runs", function()
      if noFixtureServer() then
        return
      end
      local target = getMudletHomeDir() .. "/busted-download-progress.txt"
      os.remove(target)
      -- Collected through a handler rather than a wait of its own: how many
      -- progress events Qt emits for a 31 byte body is not fixed, but the last
      -- one must account for the whole body.
      local progress = {}
      local handler = registerAnonymousEventHandler("sysDownloadFileProgress", function(_, url, downloaded, total)
        progress[#progress + 1] = {url = url, downloaded = downloaded, total = total}
      end)
      finally(function()
        killAnonymousEventHandler(handler)
        os.remove(target)
      end)

      assert.is_true(downloadFile(target, fixtureUrl("/fixture.txt")))
      assert.equals("sysDownloadDone", (waitForEvent("sysDownloadDone", 2000)))

      assert.is_true(#progress > 0)
      local last = progress[#progress]
      assert.equals(fixtureUrl("/fixture.txt"), last.url)
      assert.equals(#fixtureBody, last.downloaded)
      assert.equals(#fixtureBody, last.total)
    end)

    it("raises sysDownloadError and writes no file when the url 404s", function()
      if noFixtureServer() then
        return
      end
      local target = getMudletHomeDir() .. "/busted-download-missing.txt"
      os.remove(target)
      finally(function() os.remove(target) end)
      assert.is_true(downloadFile(target, fixtureUrl("/no-such-fixture.txt")))

      local event, message, localFile, url, response, body = waitForEvent("sysDownloadError", 2000)
      assert.equals("sysDownloadError", event)
      assert.is_string(message)
      assert.equals(target, localFile)
      assert.equals(fixtureUrl("/no-such-fixture.txt"), url)
      assertFixtureResponse(response)
      assert.equals(404, response.status)
      assert.is_true(contains(body, "File not found"), body)
      assert.is_nil(readFile(target))
    end)

    it("raises sysDownloadError naming the local file when it cannot be written", function()
      if noFixtureServer() then
        return
      end
      -- the directory does not exist, so QSaveFile cannot open the target: this
      -- path reports a local reason as its fourth argument where the network
      -- error path reports the url
      local target = getMudletHomeDir() .. "/busted-no-such-directory/download.txt"
      assert.is_true(downloadFile(target, fixtureUrl("/fixture.txt")))

      local event, message, localFile, reason = waitForEvent("sysDownloadError", 2000)
      assert.equals("sysDownloadError", event)
      assert.equals("Couldn't save to the destination file", message)
      assert.equals(target, localFile)
      assert.equals("Couldn't open the destination file for writing (permission errors?)", reason)
    end)
  end)

  describe("getHTTP", function()
    it("delivers the fixture's body in sysGetHttpDone", function()
      if noFixtureServer() then
        return
      end
      local queued = getHTTP(fixtureUrl("/fixture.txt"))
      assert.is_true(queued)

      local event, url, body, response = waitForEvent("sysGetHttpDone", 2000)
      assert.equals("sysGetHttpDone", event)
      assert.equals(fixtureUrl("/fixture.txt"), url)
      assert.equals(fixtureBody, body)
      assertFixtureResponse(response)
      assert.equals(200, response.status)
      assert.equals("OK", response.reason)
    end)

    it("delivers a body holding NUL and non-UTF-8 bytes unchanged", function()
      if noFixtureServer() then
        return
      end
      assert.is_true(getHTTP(fixtureUrl("/binary.bin")))

      local event, _, body = waitForEvent("sysGetHttpDone", 2000)
      assert.equals("sysGetHttpDone", event)
      -- the contents of CI/http-fixtures/binary.bin
      assert.equals("a\0b\255c", body)
    end)

    it("delivers an error body holding NUL and non-UTF-8 bytes unchanged", function()
      if noFixtureServer() then
        return
      end
      assert.is_true(getHTTP(fixtureUrl("/binary-error")))

      local event, _, _, response, body = waitForEvent("sysGetHttpError", 2000)
      assert.equals("sysGetHttpError", event)
      assert.equals(500, response.status)
      assert.equals("a\0b\255c", body)
    end)

    it("drops a leading UTF-8 BOM so the body parses as JSON", function()
      if noFixtureServer() then
        return
      end
      assert.is_true(getHTTP(fixtureUrl("/bom.json")))

      local event, _, body = waitForEvent("sysGetHttpDone", 2000)
      assert.equals("sysGetHttpDone", event)
      assert.equals('{"a":1}\n', body)
      assert.equals(1, yajl.to_value(body).a)
    end)

    it("sends the custom headers it was given", function()
      if noFixtureServer() then
        return
      end
      assert.is_true(getHTTP(fixtureUrl("/echo"), {["X-Mudlet-Test"] = "get-header"}))

      local event, _, body = waitForEvent("sysGetHttpDone", 2000)
      assert.equals("sysGetHttpDone", event)
      assert.is_true(contains(body, "method=GET"))
      assert.is_true(contains(body, "header:x-mudlet-test=get-header"), body)
      -- setNetworkRequestDefaults() puts Mudlet's own user agent on the request
      assert.is_true(contains(body, "header:user-agent=Mozilla/5.0 (Mudlet/"), body)
    end)

    it("raises sysGetHttpError for a url that 404s", function()
      if noFixtureServer() then
        return
      end
      assert.is_true(getHTTP(fixtureUrl("/no-such-fixture.txt")))

      local event, message, url, response, body = waitForEvent("sysGetHttpError", 2000)
      assert.equals("sysGetHttpError", event)
      assert.is_string(message)
      assert.equals(fixtureUrl("/no-such-fixture.txt"), url)
      assertFixtureResponse(response)
      assert.equals(404, response.status)
      -- Python's file server sends its message as the reason phrase
      assert.equals("File not found", response.reason)
      assert.is_true(contains(body, "File not found"), body)
    end)

    it("leaves the status out of sysGetHttpError when no HTTP response arrived", function()
      if noFixtureServer() then
        return
      end
      -- nothing listens on port 1, so the connection is refused before any reply
      assert.is_true(getHTTP("http://127.0.0.1:1/"))

      local event, _, url, response = waitForEvent("sysGetHttpError", 5000)
      assert.equals("sysGetHttpError", event)
      assert.equals("http://127.0.0.1:1/", url)
      assert.is_table(response)
      assert.is_nil(response.status)
      assert.is_nil(response.reason)
    end)
  end)

  describe("postHTTP", function()
    it("sends its data and headers, and reports the reply in sysPostHttpDone", function()
      if noFixtureServer() then
        return
      end
      local queued = postHTTP("posted=payload", fixtureUrl("/echo"), {["X-Mudlet-Test"] = "post-header"})
      assert.is_true(queued)

      local event, url, body, response = waitForEvent("sysPostHttpDone", 2000)
      assert.equals("sysPostHttpDone", event)
      assert.equals(fixtureUrl("/echo"), url)
      assert.is_true(contains(body, "method=POST"), body)
      assert.is_true(contains(body, "header:x-mudlet-test=post-header"), body)
      assert.is_true(contains(body, "body=posted=payload"), body)
      assertFixtureResponse(response)
    end)

    it("sends a file's contents in place of the data argument", function()
      if noFixtureServer() then
        return
      end
      local upload = getMudletHomeDir() .. "/busted-http-upload.txt"
      writeFile(upload, "contents from the uploaded file")
      finally(function() os.remove(upload) end)

      assert.is_true(postHTTP("data that must be ignored", fixtureUrl("/echo"), {}, upload))

      local event, _, body = waitForEvent("sysPostHttpDone", 2000)
      assert.equals("sysPostHttpDone", event)
      assert.is_true(contains(body, "body=contents from the uploaded file"), body)
      assert.is_false(contains(body, "data that must be ignored"))
    end)

    it("accepts a nil data argument when a file is supplied", function()
      if noFixtureServer() then
        return
      end
      local upload = getMudletHomeDir() .. "/busted-http-upload-only.txt"
      writeFile(upload, "file body with no data argument")
      finally(function() os.remove(upload) end)

      assert.is_true(postHTTP(nil, fixtureUrl("/echo"), {}, upload))

      local event, _, body = waitForEvent("sysPostHttpDone", 2000)
      assert.equals("sysPostHttpDone", event)
      assert.is_true(contains(body, "body=file body with no data argument"), body)
    end)

    it("sends data holding NUL and non-UTF-8 bytes unchanged", function()
      if noFixtureServer() then
        return
      end
      -- a binary part of a multipart form, say
      assert.is_true(postHTTP("a\0b\255c", fixtureUrl("/echo")))

      local event, _, body = waitForEvent("sysPostHttpDone", 2000)
      assert.equals("sysPostHttpDone", event)
      assert.is_true(contains(body, "bodyhex=610062ff63\n"), body)
    end)

    it("raises sysPostHttpError when the endpoint refuses the verb", function()
      if noFixtureServer() then
        return
      end
      -- Only /echo accepts a POST; the static fixture path answers 404.
      assert.is_true(postHTTP("payload", fixtureUrl("/fixture.txt")))

      local event, message, url, response, body = waitForEvent("sysPostHttpError", 2000)
      assert.equals("sysPostHttpError", event)
      assert.is_string(message)
      assert.equals(fixtureUrl("/fixture.txt"), url)
      assertFixtureResponse(response)
      assert.equals(404, response.status)
      assert.equals("Not Found", response.reason)
      assert.is_true(contains(body, "only /echo answers this method"), body)
    end)
  end)

  describe("putHTTP", function()
    it("sends its data with the PUT verb and reports sysPutHttpDone", function()
      if noFixtureServer() then
        return
      end
      local queued = putHTTP("put=payload", fixtureUrl("/echo"), {["X-Mudlet-Test"] = "put-header"})
      assert.is_true(queued)

      local event, url, body, response = waitForEvent("sysPutHttpDone", 2000)
      assert.equals("sysPutHttpDone", event)
      assert.equals(fixtureUrl("/echo"), url)
      assert.is_true(contains(body, "method=PUT"), body)
      assert.is_true(contains(body, "header:x-mudlet-test=put-header"), body)
      assert.is_true(contains(body, "body=put=payload"), body)
      assertFixtureResponse(response)
    end)

    it("raises sysPutHttpError when the endpoint refuses the verb", function()
      if noFixtureServer() then
        return
      end
      assert.is_true(putHTTP("payload", fixtureUrl("/fixture.txt")))

      local event, message, url, response, body = waitForEvent("sysPutHttpError", 2000)
      assert.equals("sysPutHttpError", event)
      assert.is_string(message)
      assert.equals(fixtureUrl("/fixture.txt"), url)
      assertFixtureResponse(response)
      assert.is_true(contains(body, "only /echo answers this method"), body)
    end)
  end)

  describe("deleteHTTP", function()
    it("sends the DELETE verb and reports sysDeleteHttpDone", function()
      if noFixtureServer() then
        return
      end
      local queued = deleteHTTP(fixtureUrl("/echo"), {["X-Mudlet-Test"] = "delete-header"})
      assert.is_true(queued)

      local event, url, body, response = waitForEvent("sysDeleteHttpDone", 2000)
      assert.equals("sysDeleteHttpDone", event)
      assert.equals(fixtureUrl("/echo"), url)
      assert.is_true(contains(body, "method=DELETE"), body)
      assert.is_true(contains(body, "header:x-mudlet-test=delete-header"), body)
      assertFixtureResponse(response)
    end)

    it("raises sysDeleteHttpError when the endpoint refuses the verb", function()
      if noFixtureServer() then
        return
      end
      assert.is_true(deleteHTTP(fixtureUrl("/fixture.txt")))

      local event, message, url, response, body = waitForEvent("sysDeleteHttpError", 2000)
      assert.equals("sysDeleteHttpError", event)
      assert.is_string(message)
      assert.equals(fixtureUrl("/fixture.txt"), url)
      assertFixtureResponse(response)
      assert.is_true(contains(body, "only /echo answers this method"), body)
    end)
  end)

  describe("customHTTP", function()
    it("sends the verb it was given and echoes it back in sysCustomHttpDone", function()
      if noFixtureServer() then
        return
      end
      local queued = customHTTP("REPORT", "custom=payload", fixtureUrl("/echo"), {["X-Mudlet-Test"] = "custom-header"})
      assert.is_true(queued)

      local event, url, body, method, response = waitForEvent("sysCustomHttpDone", 2000)
      assert.equals("sysCustomHttpDone", event)
      assert.equals(fixtureUrl("/echo"), url)
      assert.equals("REPORT", method)
      assert.is_true(contains(body, "method=REPORT"), body)
      assert.is_true(contains(body, "header:x-mudlet-test=custom-header"), body)
      assert.is_true(contains(body, "body=custom=payload"), body)
      assertFixtureResponse(response)
    end)

    it("raises sysCustomHttpError naming the verb when the endpoint refuses it", function()
      if noFixtureServer() then
        return
      end
      assert.is_true(customHTTP("REPORT", "payload", fixtureUrl("/fixture.txt")))

      local event, message, url, method, response, body = waitForEvent("sysCustomHttpError", 2000)
      assert.equals("sysCustomHttpError", event)
      assert.is_string(message)
      assert.equals(fixtureUrl("/fixture.txt"), url)
      assert.equals("REPORT", method)
      assertFixtureResponse(response)
      assert.is_true(contains(body, "only /echo answers this method"), body)
    end)

    it("reports a HEAD request in sysCustomHttpDone", function()
      if noFixtureServer() then
        return
      end
      local queued, _, id = customHTTP("HEAD", "", fixtureUrl("/fixture.txt"))
      assert.is_true(queued)

      local event, url, body, method, response, eventId = waitForEvent("sysCustomHttpDone", 2000)
      assert.equals("sysCustomHttpDone", event)
      assert.equals(fixtureUrl("/fixture.txt"), url)
      assert.equals("", body)
      assert.equals("HEAD", method)
      assertFixtureResponse(response)
      assert.equals(tostring(#fixtureBody), headerValue(response, "Content-Length"))
      assert.equals(id, eventId)
    end)

    it("reports a failed HEAD request in sysCustomHttpError", function()
      if noFixtureServer() then
        return
      end
      local queued, _, id = customHTTP("HEAD", "", fixtureUrl("/no-such-fixture.txt"))
      assert.is_true(queued)

      local event, message, url, method, response, body, eventId = waitForEvent("sysCustomHttpError", 2000)
      assert.equals("sysCustomHttpError", event)
      assert.is_string(message)
      assert.equals(fixtureUrl("/no-such-fixture.txt"), url)
      assert.equals("HEAD", method)
      assertFixtureResponse(response)
      assert.equals("", body)
      assert.equals(id, eventId)
    end)
  end)

  describe("request ids", function()
    local downloadTarget = getMudletHomeDir() .. "/busted-http-request-id.txt"
    local unwritableTarget = getMudletHomeDir() .. "/busted-no-such-directory/request-id.txt"

    local function lastArgument(...)
      return (select(-1, ...))
    end

    local cases = {
      {"sysGetHttpDone", function() return getHTTP(fixtureUrl("/fixture.txt")) end},
      {"sysGetHttpError", function() return getHTTP(fixtureUrl("/no-such-fixture.txt")) end},
      {"sysPostHttpDone", function() return postHTTP("payload", fixtureUrl("/echo")) end},
      {"sysPostHttpError", function() return postHTTP("payload", fixtureUrl("/fixture.txt")) end},
      {"sysPutHttpDone", function() return putHTTP("payload", fixtureUrl("/echo")) end},
      {"sysPutHttpError", function() return putHTTP("payload", fixtureUrl("/fixture.txt")) end},
      {"sysDeleteHttpDone", function() return deleteHTTP(fixtureUrl("/echo")) end},
      {"sysDeleteHttpError", function() return deleteHTTP(fixtureUrl("/fixture.txt")) end},
      {"sysCustomHttpDone", function() return customHTTP("REPORT", "payload", fixtureUrl("/echo")) end},
      {"sysCustomHttpError", function() return customHTTP("REPORT", "payload", fixtureUrl("/fixture.txt")) end},
      {"sysDownloadDone", function() return downloadFile(downloadTarget, fixtureUrl("/fixture.txt")) end},
      {"sysDownloadError", function() return downloadFile(downloadTarget, fixtureUrl("/no-such-fixture.txt")) end},
      {"sysDownloadError", function() return downloadFile(unwritableTarget, fixtureUrl("/fixture.txt")) end, "when the file cannot be written"},
    }

    for _, case in ipairs(cases) do
      local eventName, request, detail = case[1], case[2], case[3]
      it("returns an id that " .. eventName .. " carries as its last argument " .. (detail or ""), function()
        if noFixtureServer() then
          return
        end
        finally(function() os.remove(downloadTarget) end)
        local queued, actualUrl, id = request()
        assert.is_true(queued)
        assert.is_string(actualUrl)
        assert.is_number(id)

        local eventArguments = {waitForEvent(eventName, 2000)}
        assert.equals(eventName, eventArguments[1])
        assert.equals(id, lastArgument(unpack(eventArguments)))
      end)
    end

    it("tells apart two requests for the same url", function()
      if noFixtureServer() then
        return
      end
      local seen = {}
      local handler = registerAnonymousEventHandler("sysGetHttpDone", function(_, _, _, _, id)
        seen[id] = true
      end)
      finally(function() killAnonymousEventHandler(handler) end)

      local _, _, firstId = getHTTP(fixtureUrl("/fixture.txt"))
      local _, _, secondId = getHTTP(fixtureUrl("/fixture.txt"))
      assert.is_number(firstId)
      assert.is_number(secondId)
      assert.are_not.equal(firstId, secondId)

      for _ = 1, 2 do
        if not (seen[firstId] and seen[secondId]) then
          waitForEvent("sysGetHttpDone", 2000)
        end
      end
      assert.is_true(seen[firstId])
      assert.is_true(seen[secondId])
    end)

    it("carries the id through sysDownloadFileProgress as its last argument", function()
      if noFixtureServer() then
        return
      end
      local seen = {}
      local handler = registerAnonymousEventHandler("sysDownloadFileProgress", function(_, _, _, _, id)
        if id then
          seen[id] = true
        end
      end)
      finally(function()
        killAnonymousEventHandler(handler)
        os.remove(downloadTarget)
      end)

      local _, _, id = downloadFile(downloadTarget, fixtureUrl("/fixture.txt"))
      assert.equals("sysDownloadDone", (waitForEvent("sysDownloadDone", 2000)))
      assert.is_true(seen[id])
    end)

    it("hands out positive whole numbers that only go up, across every function", function()
      if noFixtureServer() then
        return
      end
      finally(function() os.remove(downloadTarget) end)
      local previous = 0
      for _, case in ipairs(cases) do
        local _, _, id = case[2]()
        assert.is_number(id)
        assert.equals(math.floor(id), id)
        assert.is_true(id > previous, case[1])
        previous = id
        assert.equals(case[1], (waitForEvent(case[1], 2000)))
      end
    end)

    it("returns no id from any function when the request is refused", function()
      local noSuchFile = getMudletHomeDir() .. "/busted-no-such-upload.txt"
      local refused = {
        getHTTP = function() return getHTTP("") end,
        postHTTP = function() return postHTTP("payload", "") end,
        putHTTP = function() return putHTTP("payload", "") end,
        deleteHTTP = function() return deleteHTTP("") end,
        customHTTP = function() return customHTTP("REPORT", "payload", "") end,
        downloadFile = function() return downloadFile(downloadTarget, "") end,
        ["getHTTP with a refused scheme"] = function() return getHTTP("ftp://localhost/file.txt") end,
        ["downloadFile with a refused scheme"] = function() return downloadFile(downloadTarget, "ftp://localhost/file.txt") end,
        ["postHTTP with a missing upload"] = function() return postHTTP("payload", "http://localhost/", {}, noSuchFile) end,
      }
      for name, request in pairs(refused) do
        local results = {n = 0}
        local function capture(...)
          results.n = select("#", ...)
          results[1], results[2] = ...
        end
        capture(request())
        assert.equals(2, results.n, name)
        assert.is_nil(results[1], name)
        assert.is_string(results[2], name)
      end
    end)

    describe("when no server answers", function()
      local unanswered = {
        {"sysGetHttpError", function(url) return getHTTP(url) end},
        {"sysPostHttpError", function(url) return postHTTP("payload", url) end},
        {"sysPutHttpError", function(url) return putHTTP("payload", url) end},
        {"sysDeleteHttpError", function(url) return deleteHTTP(url) end},
        {"sysCustomHttpError", function(url) return customHTTP("REPORT", "payload", url) end},
        {"sysDownloadError", function(url) return downloadFile(downloadTarget, url) end},
      }

      for _, case in ipairs(unanswered) do
        local eventName, request = case[1], case[2]
        it("still reaches " .. eventName, function()
          if noFixtureServer() then
            return
          end
          finally(function() os.remove(downloadTarget) end)
          local _, _, id = request(fixtureUrl("/hangup"))
          local eventArguments = {waitForEvent(eventName, 2000)}
          assert.equals(eventName, eventArguments[1])
          assert.equals(id, lastArgument(unpack(eventArguments)))
        end)
      end
    end)

    describe("with a local file url", function()
      local source = getMudletHomeDir() .. "/busted-http-request-id-source.txt"

      local function asFileUrl(path)
        return "file://" .. (path:sub(1, 1) == "/" and "" or "/") .. path
      end

      it("reaches sysDownloadDone", function()
        writeFile(source, "local contents")
        finally(function()
          os.remove(source)
          os.remove(downloadTarget)
        end)
        local _, _, id = downloadFile(downloadTarget, asFileUrl(source))
        local eventArguments = {waitForEvent("sysDownloadDone", 2000)}
        assert.equals("sysDownloadDone", eventArguments[1])
        assert.equals(id, lastArgument(unpack(eventArguments)))
      end)

      it("reaches sysDownloadError when the file is missing", function()
        local _, _, id = downloadFile(downloadTarget, asFileUrl(source .. "-missing"))
        local eventArguments = {waitForEvent("sysDownloadError", 2000)}
        assert.equals("sysDownloadError", eventArguments[1])
        assert.equals(id, lastArgument(unpack(eventArguments)))
      end)
    end)

    describe("across a redirect", function()
      it("matches a response whose url no longer matches the one requested", function()
        if noFixtureServer() then
          return
        end
        local requested = fixtureUrl("/redirect/302/echo")
        local _, returnedUrl, id = getHTTP(requested)
        assert.equals(requested, returnedUrl)

        local eventArguments = {waitForEvent("sysGetHttpDone", 2000)}
        assert.equals("sysGetHttpDone", eventArguments[1])
        assert.equals(fixtureUrl("/echo"), eventArguments[2])
        assert.equals(id, lastArgument(unpack(eventArguments)))
      end)

      it("survives a chain of redirects", function()
        if noFixtureServer() then
          return
        end
        local _, _, id = getHTTP(fixtureUrl("/redirect/302/redirect/301/redirect/307/echo"))
        local eventArguments = {waitForEvent("sysGetHttpDone", 2000)}
        assert.equals(fixtureUrl("/echo"), eventArguments[2])
        assert.equals(id, lastArgument(unpack(eventArguments)))
      end)

      it("reaches the event of the verb that finished, not the one that was asked for", function()
        if noFixtureServer() then
          return
        end
        local verbCases = {
          {"sysGetHttpDone", "GET", function() return postHTTP("payload", fixtureUrl("/redirect/302/echo")) end},
          {"sysGetHttpDone", "GET", function() return postHTTP("payload", fixtureUrl("/redirect/303/echo")) end},
          {"sysPostHttpDone", "POST", function() return postHTTP("payload", fixtureUrl("/redirect/307/echo")) end},
          {"sysPutHttpDone", "PUT", function() return putHTTP("payload", fixtureUrl("/redirect/307/echo")) end},
          {"sysDeleteHttpDone", "DELETE", function() return deleteHTTP(fixtureUrl("/redirect/307/echo")) end},
          {"sysCustomHttpDone", "REPORT", function() return customHTTP("REPORT", "payload", fixtureUrl("/redirect/307/echo")) end},
        }
        for _, case in ipairs(verbCases) do
          local eventName, method, request = case[1], case[2], case[3]
          local _, _, id = request()
          local eventArguments = {waitForEvent(eventName, 2000)}
          assert.equals(eventName, eventArguments[1])
          assert.is_true(contains(eventArguments[3], "method=" .. method), eventArguments[3])
          assert.equals(id, lastArgument(unpack(eventArguments)))
        end
      end)

      it("reaches the error event when the redirect leads nowhere", function()
        if noFixtureServer() then
          return
        end
        local nowhere = {
          {"sysGetHttpError", function(url) return getHTTP(url) end},
          {"sysPostHttpError", function(url) return postHTTP("payload", url) end},
          {"sysPutHttpError", function(url) return putHTTP("payload", url) end},
          {"sysDeleteHttpError", function(url) return deleteHTTP(url) end},
          {"sysCustomHttpError", function(url) return customHTTP("REPORT", "payload", url) end},
        }
        for _, case in ipairs(nowhere) do
          local eventName, request = case[1], case[2]
          local _, _, id = request(fixtureUrl("/redirect/307/no-such-fixture.txt"))
          local eventArguments = {waitForEvent(eventName, 2000)}
          assert.equals(eventName, eventArguments[1])
          assert.equals(fixtureUrl("/no-such-fixture.txt"), eventArguments[3])
          assert.equals(id, lastArgument(unpack(eventArguments)))
        end
      end)

      it("reaches the error event when the redirects never end", function()
        if noFixtureServer() then
          return
        end
        local _, _, id = getHTTP(fixtureUrl("/redirect/loop"))
        local eventArguments = {waitForEvent("sysGetHttpError", 5000)}
        assert.equals("sysGetHttpError", eventArguments[1])
        assert.equals(id, lastArgument(unpack(eventArguments)))
      end)

      it("keeps the id on a download and its progress", function()
        if noFixtureServer() then
          return
        end
        local seen = {}
        local handler = registerAnonymousEventHandler("sysDownloadFileProgress", function(_, _, _, _, progressId)
          if progressId then
            seen[progressId] = true
          end
        end)
        finally(function()
          killAnonymousEventHandler(handler)
          os.remove(downloadTarget)
        end)

        local _, _, id = downloadFile(downloadTarget, fixtureUrl("/redirect/302/fixture.txt"))
        local eventArguments = {waitForEvent("sysDownloadDone", 2000)}
        assert.equals("sysDownloadDone", eventArguments[1])
        assert.equals(id, lastArgument(unpack(eventArguments)))
        assert.equals(fixtureBody, readFile(downloadTarget))
        assert.is_true(seen[id])
      end)
    end)
  end)
end)

describe("openUrl validates its argument without launching anything", function()
  it("raises a Lua error when the url is missing", function()
    assertArgError(function() openUrl() end, "openUrl: bad argument")
  end)

  it("raises a Lua error when the url is not a string", function()
    assertArgError(function() openUrl({}) end, "openUrl: bad argument")
  end)
end)

describe("MMCP chat commands report the absence of a session", function()
  -- With no connected chat peers, every registered command reports its
  -- no-session state. initMMCPServer() runs lazily inside these calls; it
  -- constructs the server object but never calls listen(), so no socket is
  -- opened (only mmcpStartServer would, and it is not registered into the Lua
  -- mmcp table).
  local NO_CLIENTS = "no connected clients"
  local NO_SUCH = "no client by that name or id"

  it("chatAll returns nil with no peers", function()
    local ok, err = mmcp.chatAll("hi")
    assert.is_nil(ok)
    assert.is_true(contains(err, NO_CLIENTS))
  end)

  it("emoteAll returns nil with no peers", function()
    local ok, err = mmcp.emoteAll("waves")
    assert.is_nil(ok)
    assert.is_true(contains(err, NO_CLIENTS))
  end)

  it("chatGroup returns nil with no peers", function()
    local ok, err = mmcp.chatGroup("friends", "hi")
    assert.is_nil(ok)
    assert.is_true(contains(err, NO_CLIENTS))
  end)

  it("getClientFlags returns nil with no peers", function()
    local ok, err = mmcp.getClientFlags("someone")
    assert.is_nil(ok)
    assert.is_true(contains(err, NO_CLIENTS))
  end)

  it("sendSideChannel returns nil with no peers", function()
    local ok, err = mmcp.sendSideChannel("Chan", "msg")
    assert.is_nil(ok)
    assert.is_true(contains(err, NO_CLIENTS))
  end)

  it("chatTo returns nil for an unknown target", function()
    local ok, err = mmcp.chatTo("nobody", "hi")
    assert.is_nil(ok)
    assert.is_true(contains(err, NO_SUCH))
  end)

  it("ping returns nil for an unknown target", function()
    local ok, err = mmcp.ping("nobody")
    assert.is_nil(ok)
    assert.is_true(contains(err, NO_SUCH))
  end)

  it("setPrivate returns nil for an unknown target", function()
    local ok, err = mmcp.setPrivate("nobody")
    assert.is_nil(ok)
    assert.is_true(contains(err, NO_SUCH))
  end)

  it("serve returns nil for an unknown target", function()
    local ok, err = mmcp.serve("nobody")
    assert.is_nil(ok)
    assert.is_true(contains(err, NO_SUCH))
  end)

  it("snoop returns nil for an unknown target", function()
    local ok, err = mmcp.snoop("nobody")
    assert.is_nil(ok)
    assert.is_true(contains(err, NO_SUCH))
  end)

  it("allowSnoop returns nil for an unknown target", function()
    local ok, err = mmcp.allowSnoop("nobody")
    assert.is_nil(ok)
    assert.is_true(contains(err, NO_SUCH))
  end)

  it("setGroup returns nil for an unknown target", function()
    local ok, err = mmcp.setGroup("nobody", "team")
    assert.is_nil(ok)
    assert.is_true(contains(err, NO_SUCH))
  end)

  it("disconnect returns nil for an unknown target", function()
    local ok, err = mmcp.disconnect("nobody")
    assert.is_nil(ok)
    assert.is_true(contains(err, NO_SUCH))
  end)

  it("ignore returns nil for an unknown target", function()
    local ok, err = mmcp.ignore("nobody")
    assert.is_nil(ok)
    assert.is_true(contains(err, NO_SUCH))
  end)

  it("getClientList returns nil when there are no peers", function()
    assert.is_nil(mmcp.getClientList())
  end)

  it("chatTo requires a target argument", function()
    assert.has_error(function() mmcp.chatTo() end)
  end)

  it("chatAll requires a message argument", function()
    assert.has_error(function() mmcp.chatAll() end)
  end)

  describe("mmcp.call", function()
    it("raises a Lua error when the host is missing", function()
      assert.has_error(function() mmcp.call() end)
    end)

    it("rejects an out-of-range port without connecting", function()
      local ok, err = mmcp.call("127.0.0.1", 70000)
      assert.is_nil(ok)
      assert.is_true(contains(err, "invalid port number"))
    end)
  end)

  describe("mmcp.chatName", function()
    it("returns the current chat name as a string", function()
      assert.is_string(mmcp.chatName())
    end)

    it("is never empty, so nothing goes out on the wire unnamed", function()
      -- A profile that has never had a name typed into its preferences used to
      -- carry an empty one, and it went out in the handshake and in front of
      -- every chat message: " chats to everybody, 'hi'".
      assert.is_true(#mmcp.chatName() > 0, mmcp.chatName())
    end)

    it("falls back to the default rather than taking an empty name", function()
      local previous = mmcp.chatName()
      assert.is_true(mmcp.chatName(""))
      assert.is_true(#mmcp.chatName() > 0, mmcp.chatName())
      mmcp.chatName(previous)
    end)

    it("rejects names containing a tilde or comma", function()
      local ok, err = mmcp.chatName("bad~name")
      assert.is_nil(ok)
      assert.is_true(contains(err, "tilde"))
    end)
  end)
end)

describe("The mmcp functions validate their arguments before doing anything", function()
  -- Each case names the argument position that is wrong, so a function that
  -- stopped checking one argument (and fell through to a no-session reply
  -- instead) would fail here rather than pass on the other argument's error.
  local cases = {
    {"chatTo", "#1", function() mmcp.chatTo({}, "hi") end},
    {"chatTo", "#2", function() mmcp.chatTo("someone", {}) end},
    {"chatAll", "#1", function() mmcp.chatAll({}) end},
    {"emoteAll", "#1", function() mmcp.emoteAll() end},
    {"chatGroup", "#1", function() mmcp.chatGroup({}, "hi") end},
    {"chatGroup", "#2", function() mmcp.chatGroup("friends", {}) end},
    {"setGroup", "#1", function() mmcp.setGroup({}, "friends") end},
    {"setGroup", "#2", function() mmcp.setGroup("someone", {}) end},
    {"sendSideChannel", "#1", function() mmcp.sendSideChannel({}, "msg") end},
    {"sendSideChannel", "#2", function() mmcp.sendSideChannel("Chan", {}) end},
    {"ignore", "#1", function() mmcp.ignore({}) end},
    {"ping", "#1", function() mmcp.ping({}) end},
    {"setPrivate", "#1", function() mmcp.setPrivate({}) end},
    {"serve", "#1", function() mmcp.serve({}) end},
    {"snoop", "#1", function() mmcp.snoop({}) end},
    {"allowSnoop", "#1", function() mmcp.allowSnoop({}) end},
    {"disconnect", "#1", function() mmcp.disconnect({}) end},
    {"getClientFlags", "#1", function() mmcp.getClientFlags({}) end},
    {"chatName", "#1", function() mmcp.chatName({}) end},
    {"call", "#1", function() mmcp.call({}) end},
    {"call", "#2", function() mmcp.call("127.0.0.1", "not a port") end},
  }

  for _, case in ipairs(cases) do
    local name, position, fn = case[1], case[2], case[3]
    it("mmcp." .. name .. " rejects a bad argument " .. position, function()
      assertArgError(fn, "mmcp." .. name .. ": bad argument " .. position)
    end)
  end

  it("mmcp.call rejects a port of zero", function()
    local ok, err = mmcp.call("127.0.0.1", 0)
    assert.is_nil(ok)
    assert.is_true(contains(err, "invalid port number 0"), tostring(err))
  end)

  it("mmcp.displayClientList prints an empty table when there are no peers", function()
    -- unlike the other commands it has nothing to refuse: the table and its
    -- legend are printed whether or not anybody is in it
    assert.is_nil(mmcp.getClientList())
    local printed = {}
    local handlerId = registerAnonymousEventHandler("sysMMCPChatMessage", function(_, from, message)
      printed[#printed + 1] = {from, message}
    end)
    local ok = mmcp.displayClientList()
    killAnonymousEventHandler(handlerId)
    assert.is_true(ok)
    assert.equals(1, #printed)
    assert.equals("System", printed[1][1])
    assert.is_true(contains(printed[1][2], "ChatClient"), printed[1][2])
    assert.is_true(contains(printed[1][2], "Being Snooped"), printed[1][2])
  end)
end)

-- The MMCP specs above check the no-peer contracts. These drive the real
-- protocol against the scripted peer in CI/mmcp-peer.py: it accepts the call
-- mmcp.call() places, records the bytes Mudlet sends and sends chat traffic
-- back when a spec asks it to. Nothing is mocked - each assertion is either a
-- byte the peer received, an event Mudlet raised in response to real socket
-- traffic, or a value read back through the mmcp API.
--
-- The peer's port is ephemeral (MMCP's default 4050 would collide between CI
-- jobs and parallel worktrees) and is handed over through the directory named
-- by MUDLET_TEST_MMCP_DIR. Without a peer these specs skip, unless
-- MUDLET_TEST_REQUIRE_MMCP_PEER is set, which is how CI turns a fixture that
-- failed to start into a failure rather than a green skip. Linux and macOS
-- start one; the Windows job does not, so the block pends there.
--
-- The specs share one connection and run in the order they are declared, after
-- the no-peer contracts above them. Anything that shuffles the suite would
-- need them made independent first.
describe("MMCP effects against a scripted chat peer", function()
  -- Both of these are what CI/mmcp-peer.py calls itself
  local PEER_NAME = "BustedPeer"
  local PEER_VERSION = "Mudlet 0.0.0-busted-peer"
  local CHAT_NAME = "MudletBustedTester"
  -- The MMCP port this profile would listen on. There is no Lua getter for it,
  -- so this tracks csDefaultMMCPHostPort and holds only while the test profile
  -- leaves the preference alone.
  local OUR_MMCP_PORT = 4050
  local mmcpDir = os.getenv("MUDLET_TEST_MMCP_DIR")
  local peerRequired = os.getenv("MUDLET_TEST_REQUIRE_MMCP_PEER")
  local commandCounter = 0
  local originalChatName
  local originalBorders
  local dockWasShowing
  local originalRouteChatLine

  -- The chat lines these specs display ("<peer> chats to ...", "You chat to ...")
  -- match the base UI's chat capture triggers, all of which go through
  -- BaseUI.routeChatLine. That docks its chat window on the right border on first
  -- use and keeps it there, leaving the main console narrower for every later spec.
  setup(function()
    originalBorders = getBorderSizes()
    if BaseUI then
      dockWasShowing = BaseUI.onScreen()
      originalRouteChatLine = BaseUI.routeChatLine
      BaseUI.routeChatLine = function() end
    end
  end)

  -- Its own teardown, so a failing one below cannot leave chat routing switched
  -- off. A dock some other path brought up here is put away the way BaseUI.hide()
  -- does, which gives the border back.
  teardown(function()
    if not BaseUI then
      return
    end
    if originalRouteChatLine then
      BaseUI.routeChatLine = originalRouteChatLine
    end
    if not dockWasShowing and BaseUI.onScreen() then
      BaseUI.putAway()
    end
  end)

  local function readFile(path)
    local handle = io.open(path, "r")
    if not handle then
      return nil
    end
    local contents = handle:read("*a")
    handle:close()
    return contents
  end

  -- The peer writes its port only once it is accepting, so a readable port file
  -- means the fixture is up.
  local function peerPort()
    if not mmcpDir then
      return nil
    end
    local raw = readFile(mmcpDir .. "/port")
    return raw and tonumber(raw:match("%d+"))
  end

  -- Returns true when the caller should stop because the fixture cannot be
  -- talked to and skipping is allowed.
  local function peerUnavailable()
    local reason
    if not peerPort() then
      reason = "MMCP peer fixture not running (run CI/mmcp-peer.py with MUDLET_TEST_MMCP_DIR set)"
    elseif type(yajl) ~= "table" then
      -- yajl is loaded as an optional module, and both channels to the peer are
      -- JSON, so say so rather than dying on a nil index further down.
      reason = "the yajl Lua module is unavailable, so the peer's JSON channels cannot be used"
    else
      return false
    end
    if peerRequired then
      assert.is_true(false, "MUDLET_TEST_REQUIRE_MMCP_PEER is set but " .. reason .. " (MUDLET_TEST_MMCP_DIR=" .. tostring(mmcpDir) .. ")")
    end
    pending(reason)
    return true
  end

  local function pump(ms)
    pumpEvents(ms)
  end

  local function waitUntil(predicate, timeoutMs)
    local step = 20
    for _ = 1, math.ceil((timeoutMs or 2000) / step) do
      if predicate() then
        return true
      end
      pump(step)
    end
    return predicate()
  end

  -- The peer renames capture.json into place rather than writing over it, so a
  -- reader gets the whole of one version or the whole of another - except on
  -- Windows, where the destination briefly cannot be opened at all while the
  -- rename is in flight. One unreadable attempt is therefore not yet an answer.
  local function capture()
    for attempt = 1, 5 do
      local raw = readFile(mmcpDir .. "/capture.json")
      if raw and raw ~= "" then
        local ok, decoded = pcall(yajl.to_value, raw)
        if ok then
          return decoded
        end
      end
      if attempt < 5 then
        pump(20)
      end
    end
    return nil
  end

  -- How far the peer's history has got, so a spec can disregard what earlier
  -- specs left behind and look only at what its own action produced. An
  -- unreadable capture would silently widen that to the whole history, so it
  -- fails here instead.
  local function captureSeq()
    local decoded = capture()
    assert.is_table(decoded)
    assert.is_number(decoded.seq)
    return decoded.seq
  end

  local function waitForPeerEvent(afterSeq, matches, timeoutMs)
    local found
    waitUntil(function()
      local decoded = capture()
      found = nil
      for _, event in ipairs(decoded and decoded.events or {}) do
        if event.seq > afterSeq and matches(event) then
          found = event
          break
        end
      end
      return found ~= nil
    end, timeoutMs)
    return found
  end

  -- Waits for a protocol command of this name to reach the peer and returns it,
  -- or nil if none arrived in time.
  local function waitForCommand(name, afterSeq, timeoutMs)
    return waitForPeerEvent(afterSeq, function(event)
      return event.type == "command" and event.name == name
    end, timeoutMs)
  end

  -- Instructs the peer. Written as "<n>.json.tmp" and renamed into place so the
  -- peer never picks up a half-written command.
  local function tellPeer(command)
    commandCounter = commandCounter + 1
    local path = mmcpDir .. "/commands/" .. commandCounter .. ".json"
    local handle = assert(io.open(path .. ".tmp", "w"))
    handle:write(yajl.to_string(command))
    handle:close()
    assert(os.rename(path .. ".tmp", path))
  end

  local function peerSends(code, text)
    tellPeer({action = "send", code = code, text = text})
  end

  -- The command channel is JSON, so bytes that are not valid UTF-8 - the 0xff
  -- terminator above all - have to travel as hex.
  local function toHex(bytes)
    return (bytes:gsub(".", function(char)
      return string.format("%02x", char:byte())
    end))
  end

  local function peerSendsRaw(bytes)
    tellPeer({action = "send_hex", hex = toHex(bytes)})
  end

  -- Arms the peer to answer the next call with these bytes in place of a
  -- handshake reply, and to hold the connection open rather than hanging up.
  local function peerRepliesWith(bytes)
    tellPeer({action = "reply", hex = toHex(bytes)})
  end

  local function peerClient()
    local clients = mmcp.getClientList()
    if type(clients) ~= "table" then
      return nil
    end
    for _, client in ipairs(clients) do
      if client.name == PEER_NAME then
        return client
      end
    end
    return nil
  end

  -- Set once the peer has failed to answer a call. Every spec calls ensurePeer,
  -- so without this a peer that died mid-run would cost each of them the full
  -- handshake wait and blow the workflow's one-minute cap before busted could
  -- report anything.
  local peerNotAnswering

  -- Places a call to the fixture peer unless one is already up, and returns the
  -- peer's entry in mmcp.getClientList().
  local function ensurePeer()
    local client = peerClient()
    if client then
      return client
    end
    if peerNotAnswering then
      assert.is_true(false, peerNotAnswering)
    end
    -- A peer under some other name is one an earlier spec renamed and did not
    -- rename back; drop it so this call is not refused as a duplicate.
    local stale = mmcp.getClientList()
    if type(stale) == "table" then
      for _, entry in ipairs(stale) do
        mmcp.disconnect(entry.name)
      end
      waitUntil(function() return mmcp.getClientList() == nil end, 2000)
    end
    originalChatName = originalChatName or mmcp.chatName()
    -- A fixed name, so the bytes the peer records are predictable.
    mmcp.chatName(CHAT_NAME)
    assert.is_true(mmcp.call("127.0.0.1", peerPort()))
    -- A peer joins the client list only once it has accepted the call, and that
    -- is what raises sysMMCPPeerUpdateEvent.
    if waitForEvent("sysMMCPPeerUpdateEvent", 3000) ~= "sysMMCPPeerUpdateEvent" then
      peerNotAnswering = "the MMCP peer fixture never answered a call on port " .. tostring(peerPort())
      assert.is_true(false, peerNotAnswering)
    end
    client = peerClient()
    assert.is_table(client)
    return client
  end

  -- Runs action with a handler armed for eventName and returns the argument
  -- lists it saw. Events Mudlet raises inside an mmcp.* call are raised before
  -- that call returns, so they have to be watched for, not waited on. action
  -- is handed the list as it fills, so it can wait on it too.
  local function collectEvents(eventName, action)
    local seen = {}
    local handlerId = registerAnonymousEventHandler(eventName, function(_, ...)
      seen[#seen + 1] = {...}
    end)
    local ok, err = pcall(action, seen)
    killAnonymousEventHandler(handlerId)
    if not ok then
      error(err, 0)
    end
    return seen
  end

  -- Waits for `count` events, then a little longer so that one too many still shows
  local function settleOn(seen, count)
    waitUntil(function() return #seen >= count end, 2000)
    pump(100)
  end

  -- Every spec below leaves the peer's flags as it found them, so this does
  -- nothing on a passing run. It matters when one does fail: an assertion that
  -- stops a spec halfway through a toggle would otherwise leave the peer
  -- ignored or private and take the specs after it down as well.
  after_each(function()
    if not peerClient() then
      return
    end
    local flags = mmcp.getClientFlags(PEER_NAME)
    if type(flags) ~= "string" then
      return
    end
    if flags:sub(3, 3) ~= " " then mmcp.setPrivate(PEER_NAME) end
    if flags:sub(4, 4) ~= " " then mmcp.ignore(PEER_NAME) end
    if flags:sub(5, 5) ~= " " then mmcp.serve(PEER_NAME) end
    if flags:sub(7, 7) ~= " " then mmcp.allowSnoop(PEER_NAME) end
  end)

  describe("mmcp.call", function()
    it("completes the MudMaster handshake with the peer", function()
      if peerUnavailable() then return end
      ensurePeer()
      local decoded = capture()
      assert.is_table(decoded.caller)
      -- "CHAT:<name>\n<address><port left aligned in 5 columns>", asserted
      -- whole: the port's padding is part of the format a MudMaster peer reads
      -- back, and only the exact string keeps it honest.
      --
      -- The address and port are the caller's own - where the peer would call
      -- back to - and not the ones just dialled, which the peer knows already.
      -- So this is the profile's own MMCP port, left at its default here, and
      -- deliberately not peerPort().
      local port = tostring(OUR_MMCP_PORT)
      local padded = port .. string.rep(" ", math.max(0, 5 - #port))
      assert.equals("CHAT:" .. CHAT_NAME .. "\n127.0.0.1" .. padded, decoded.caller.raw)
    end)

    it("announces itself as Mudlet once the call is accepted", function()
      if peerUnavailable() then return end
      ensurePeer()
      local sent = waitForPeerEvent(0, function(event)
        return event.type == "command" and event.name == "Version"
      end, 2000)
      assert.is_table(sent)
      -- Peers switch behaviour on this string - a Mudlet peer only forwards side
      -- channel data to versions saying "Mudlet", and picks the snoop colour
      -- format from "MudMaster" - so the prefix is load-bearing, not cosmetic.
      assert.equals("Mudlet ", sent.text:sub(1, 7))
    end)

    it("lists the accepted peer with its address, port and version", function()
      if peerUnavailable() then return end
      local client = ensurePeer()
      assert.equals(1, client.id)
      assert.equals(PEER_NAME, client.name)
      assert.equals("127.0.0.1", client.host)
      assert.equals(peerPort(), client.port)
      -- The peer's version arrives just after its acceptance, which is what
      -- releases ensurePeer, so give it its own wait rather than assuming the
      -- two landed in the same read.
      assert.is_true(waitUntil(function()
        local entry = peerClient()
        return entry ~= nil and entry.version == PEER_VERSION
      end, 2000), tostring(peerClient() and peerClient().version))
    end)

    it("refuses to place a second call to a peer it is already talking to", function()
      if peerUnavailable() then return end
      ensurePeer()
      local before = capture().connections
      local ok, err = mmcp.call("127.0.0.1", peerPort())
      assert.is_nil(ok)
      assert.is_true(contains(err, "already connected to that client"))
      pump(200)
      assert.equals(before, capture().connections)
    end)

    it("leaves no client behind when nothing answers the port", function()
      if peerUnavailable() then return end
      ensurePeer()
      -- Port 1 on loopback refuses rather than listens. The call is placed
      -- (that much is asynchronous), but the client it creates has to be
      -- disposed of on the error rather than lingering in the session.
      assert.is_true(mmcp.call("127.0.0.1", 1))
      pump(500)
      assert.equals(1, #mmcp.getClientList())
      assert.is_table(peerClient())
    end)

    it("leaves no client behind when the peer refuses the call", function()
      if peerUnavailable() then return end
      if peerClient() then
        mmcp.disconnect(PEER_NAME)
        waitUntil(function() return peerClient() == nil end, 2000)
      end
      tellPeer({action = "accept", accept = false})
      waitUntil(function()
        local decoded = capture()
        return decoded ~= nil and decoded.accepting == false
      end, 1000)

      local mark = captureSeq()
      -- The peer answers "NO:<name>" and hangs up, so the call never reaches
      -- the connected state and nothing is added to the client list.
      local updates = collectEvents("sysMMCPPeerUpdateEvent", function()
        assert.is_true(mmcp.call("127.0.0.1", peerPort()))
        assert.is_table(waitForPeerEvent(mark, function(event)
          return event.type == "handshake"
        end, 2000))
        pump(300)
      end)
      assert.is_nil(mmcp.getClientList())
      -- and a client that never joined the peer list does not change it by
      -- going away either: the refusal used to raise an update naming nobody,
      -- which scripts watching the peer list had to filter out themselves.
      assert.equals(0, #updates)

      tellPeer({action = "accept", accept = true})
      waitUntil(function()
        local decoded = capture()
        return decoded ~= nil and decoded.accepting == true
      end, 1000)
    end)

    it("closes a connection answered with something that is not a handshake reply", function()
      if peerUnavailable() then return end
      if peerClient() then
        mmcp.disconnect(PEER_NAME)
        waitUntil(function() return peerClient() == nil end, 2000)
      end
      -- A greeting instead of "YES:"/"NO:", which is what dialling a plain
      -- telnet server gets you. Mudlet reports the call refused, and closing
      -- the socket is part of that: it used to report the refusal and then
      -- leave the connection, and the client object behind it, alive for the
      -- rest of the session.
      peerRepliesWith("Hello, world\r\n")
      local mark = captureSeq()
      assert.is_true(mmcp.call("127.0.0.1", peerPort()))
      assert.is_table(waitForPeerEvent(mark, function(event)
        return event.type == "handshake"
      end, 2000))
      assert.is_table(waitForPeerEvent(mark, function(event)
        return event.type == "disconnect" and event.reason == "closed by Mudlet"
      end, 2000))
      assert.is_nil(mmcp.getClientList())
    end)

    it("waits for a handshake reply that arrives in two pieces", function()
      if peerUnavailable() then return end
      if peerClient() then
        mmcp.disconnect(PEER_NAME)
        waitUntil(function() return peerClient() == nil end, 2000)
      end
      -- TCP may split the reply anywhere, and "YES:" without its newline yet is
      -- a partial read rather than a malformed one. Treating it as a refusal
      -- would drop a call the peer had accepted.
      peerRepliesWith("YES:")
      local mark = captureSeq()
      assert.is_true(mmcp.call("127.0.0.1", peerPort()))
      assert.is_table(waitForPeerEvent(mark, function(event)
        return event.type == "handshake"
      end, 2000))
      pump(300)
      -- Nothing was concluded from the first piece: the connection is still up.
      assert.is_true(capture().connected)
      peerSendsRaw(PEER_NAME .. "\n")
      assert.is_true(waitUntil(function() return peerClient() ~= nil end, 2000))
      -- The peer answered by hand rather than going through its own accept
      -- path, so it is not tracking this connection as a normal one. Drop it
      -- and let the next spec place a fresh call.
      mmcp.disconnect(PEER_NAME)
      waitUntil(function() return peerClient() == nil end, 2000)
    end)
  end)

  describe("outgoing chat", function()
    it("chatAll sends the message to the peer and echoes it locally", function()
      if peerUnavailable() then return end
      ensurePeer()
      local mark = captureSeq()
      local echoes = collectEvents("sysMMCPChatMessage", function()
        assert.is_true(mmcp.chatAll("hello everyone"))
      end)
      local sent = waitForCommand("TextEveryone", mark)
      assert.is_table(sent)
      assert.equals(CHAT_NAME .. " chats to everybody, 'hello everyone'\n", sent.text)
      -- One echo, attributed to "System" because it was addressed to no-one in
      -- particular.
      assert.equals(1, #echoes)
      assert.equals("System", echoes[1][1])
      assert.is_true(contains(echoes[1][2], "You chat to everybody, 'hello everyone'"), tostring(echoes[1][2]))
    end)

    it("chatTo sends a personal message to the named peer", function()
      if peerUnavailable() then return end
      ensurePeer()
      local mark = captureSeq()
      local echoes = collectEvents("sysMMCPChatMessage", function()
        assert.is_true(mmcp.chatTo(PEER_NAME, "just for you"))
      end)
      local sent = waitForCommand("TextPersonal", mark)
      assert.is_table(sent)
      assert.equals(CHAT_NAME .. " chats to you, 'just for you'\n", sent.text)
      -- Unlike chatAll's echo this one is attributed to the peer it was
      -- addressed to, not to "System", even though we are the ones speaking.
      assert.equals(1, #echoes)
      assert.equals(PEER_NAME, echoes[1][1])
      assert.is_true(contains(echoes[1][2], "You chat to " .. PEER_NAME .. ", 'just for you'"), tostring(echoes[1][2]))
    end)

    it("chatTo keeps a y-diaeresis in the message from ending the frame early", function()
      if peerUnavailable() then return end
      ensurePeer()
      local mark = captureSeq()
      -- U+00FF goes out as the 0xff terminator in Latin-1, whatever encoding
      -- it came from, so a script relaying game text let the game inject
      -- commands - here a second personal chat from nobody
      assert.is_true(mmcp.chatTo(PEER_NAME, "a\195\191\5INJECTED"))
      assert.is_true(mmcp.chatTo(PEER_NAME, "done"))
      assert.is_table(waitForPeerEvent(mark, function(event)
        return event.type == "command" and contains(event.text, "'done'")
      end, 2000))
      local sent = {}
      for _, event in ipairs(capture().events) do
        if event.seq > mark and event.type == "command" then
          sent[#sent + 1] = event.name .. ":" .. event.text
        end
      end
      assert.same({
        "TextPersonal:" .. CHAT_NAME .. " chats to you, 'a?\5INJECTED'\n",
        "TextPersonal:" .. CHAT_NAME .. " chats to you, 'done'\n",
      }, sent)
    end)

    it("emoteAll sends an unquoted emote to everyone", function()
      if peerUnavailable() then return end
      ensurePeer()
      local mark = captureSeq()
      local echoes = collectEvents("sysMMCPChatMessage", function()
        assert.is_true(mmcp.emoteAll("waves at the room"))
      end)
      local sent = waitForCommand("TextEveryone", mark)
      assert.is_table(sent)
      assert.equals(CHAT_NAME .. " waves at the room\n", sent.text)
      assert.equals(1, #echoes)
      assert.equals("System", echoes[1][1])
      -- The profile default leaves emotes unprefixed, so the echo is the bare
      -- emote and not the "You emote to everyone: '...'" wording.
      assert.is_true(contains(echoes[1][2], CHAT_NAME .. " waves at the room"), tostring(echoes[1][2]))
      assert.is_false(contains(echoes[1][2], "You emote to everyone"), tostring(echoes[1][2]))
    end)
  end)

  describe("mmcp.setGroup and mmcp.chatGroup", function()
    it("reports an empty group and sends nothing until a peer is assigned", function()
      if peerUnavailable() then return end
      ensurePeer()
      local mark = captureSeq()
      local ok, err = mmcp.chatGroup("testers", "nobody there")
      assert.is_nil(ok)
      assert.is_true(contains(err, "nobody in group 'testers' now"))
      assert.is_nil(waitForCommand("TextGroup", mark, 500))
    end)

    it("reaches the peer once it has been assigned to the group", function()
      if peerUnavailable() then return end
      ensurePeer()
      assert.is_true(mmcp.setGroup(PEER_NAME, "testers"))
      local mark = captureSeq()
      assert.is_true(mmcp.chatGroup("testers", "group hello"))
      local sent = waitForCommand("TextGroup", mark)
      assert.is_table(sent)
      -- MudMaster's group field is a fixed 15 characters wide
      assert.equals("testers        ", sent.text:sub(1, 15))
      -- and the sender's name follows it immediately. A separator here - Mudlet
      -- used to write a newline - is not part of the format, so a receiver
      -- splitting the field off leaves it at the head of the message and
      -- renders the group tag and the message on separate lines.
      assert.equals(CHAT_NAME, sent.text:sub(16, 15 + #CHAT_NAME))
      assert.is_true(contains(sent.text, " chats to the group, 'group hello'"), sent.text)
    end)

    it("reads back a group chat of its own making", function()
      if peerUnavailable() then return end
      ensurePeer()
      assert.is_true(mmcp.setGroup(PEER_NAME, "testers"))
      local mark = captureSeq()
      assert.is_true(mmcp.chatGroup("testers", "round trip"))
      local sent = waitForCommand("TextGroup", mark)
      assert.is_table(sent)
      -- Hand Mudlet's own bytes straight back: sender and parser have to agree
      -- about where the 15 character group field ends, or a Mudlet peer would
      -- render another Mudlet's group chat wrongly.
      local received = collectEvents("sysMMCPChatMessage", function(seen)
        peerSendsRaw(string.char(6) .. sent.text .. string.char(255))
        settleOn(seen, 1)
      end)
      assert.equals(1, #received)
      assert.equals(PEER_NAME, received[1][1])
      assert.is_true(contains(received[1][2], "(testers)"), tostring(received[1][2]))
      assert.is_true(contains(received[1][2], "'round trip'"), tostring(received[1][2]))
    end)

    it("stops reaching the peer once it is removed from the group", function()
      if peerUnavailable() then return end
      ensurePeer()
      assert.is_true(mmcp.setGroup(PEER_NAME, "none"))
      local mark = captureSeq()
      local ok, err = mmcp.chatGroup("testers", "still there?")
      assert.is_nil(ok)
      assert.is_true(contains(err, "nobody in group 'testers' now"))
      assert.is_nil(waitForCommand("TextGroup", mark, 500))
    end)

    it("cuts a group name too long for the fixed width field", function()
      if peerUnavailable() then return end
      ensurePeer()
      local longGroup = "a-very-long-group-name"
      assert.is_true(mmcp.setGroup(PEER_NAME, longGroup))
      local mark = captureSeq()
      assert.is_true(mmcp.chatGroup(longGroup, "long group hello"))
      local sent = waitForCommand("TextGroup", mark)
      assert.is_table(sent)
      -- Padding a name to 15 without also cutting it there would push the
      -- message past the boundary the receiver splits on, so the name is what
      -- gives way rather than the field.
      assert.equals(longGroup:sub(1, 15), sent.text:sub(1, 15))
      assert.equals(CHAT_NAME, sent.text:sub(16, 15 + #CHAT_NAME))
      assert.is_true(mmcp.setGroup(PEER_NAME, "none"))
    end)
  end)

  describe("per-peer flags", function()
    -- getClientFlags returns a fixed 8 character field: two spaces, then
    -- Private, Ignored, Served, Firewalled, the snoop state and a trailing
    -- space.
    it("are all clear while nothing has been toggled", function()
      if peerUnavailable() then return end
      ensurePeer()
      assert.equals("        ", mmcp.getClientFlags(PEER_NAME))
    end)

    it("setPrivate toggles the P flag", function()
      if peerUnavailable() then return end
      ensurePeer()
      assert.is_true(mmcp.setPrivate(PEER_NAME))
      assert.equals("  P     ", mmcp.getClientFlags(PEER_NAME))
      assert.is_true(mmcp.setPrivate(PEER_NAME))
      assert.equals("        ", mmcp.getClientFlags(PEER_NAME))
    end)

    it("ignore toggles the I flag", function()
      if peerUnavailable() then return end
      ensurePeer()
      assert.is_true(mmcp.ignore(PEER_NAME))
      assert.equals("   I    ", mmcp.getClientFlags(PEER_NAME))
      assert.is_true(mmcp.ignore(PEER_NAME))
      assert.equals("        ", mmcp.getClientFlags(PEER_NAME))
    end)

    it("serve toggles the S flag and tells the peer both times", function()
      if peerUnavailable() then return end
      ensurePeer()
      local mark = captureSeq()
      assert.is_true(mmcp.serve(PEER_NAME))
      assert.equals("    S   ", mmcp.getClientFlags(PEER_NAME))
      local told = waitForCommand("Message", mark)
      assert.is_table(told)
      assert.equals("<CHAT> You are now being served by " .. CHAT_NAME .. ".", told.text)

      mark = captureSeq()
      assert.is_true(mmcp.serve(PEER_NAME))
      assert.equals("        ", mmcp.getClientFlags(PEER_NAME))
      told = waitForCommand("Message", mark)
      assert.is_table(told)
      assert.equals("<CHAT> You are no longer being served by " .. CHAT_NAME .. ".", told.text)
    end)

    it("allowSnoop toggles the n flag and tells the peer both times", function()
      if peerUnavailable() then return end
      ensurePeer()
      local mark = captureSeq()
      assert.is_true(mmcp.allowSnoop(PEER_NAME))
      assert.equals("      n ", mmcp.getClientFlags(PEER_NAME))
      local told = waitForCommand("Message", mark)
      assert.is_table(told)
      assert.equals("<CHAT> You are now allowed to snoop " .. CHAT_NAME .. ".", told.text)

      mark = captureSeq()
      assert.is_true(mmcp.allowSnoop(PEER_NAME))
      assert.equals("        ", mmcp.getClientFlags(PEER_NAME))
      told = waitForCommand("Message", mark)
      assert.is_table(told)
      assert.equals("<CHAT> You are no longer allowed to snoop " .. CHAT_NAME .. ".", told.text)
    end)
  end)

  describe("incoming chat", function()
    it("raises sysMMCPChatMessage for a chat to everyone", function()
      if peerUnavailable() then return end
      ensurePeer()
      peerSends(4, PEER_NAME .. " chats to everybody, 'peer speaking'\n")
      local name, from, message = waitForEvent("sysMMCPChatMessage", 2000)
      assert.equals("sysMMCPChatMessage", name)
      assert.equals(PEER_NAME, from)
      assert.is_true(contains(message, PEER_NAME .. " chats to everybody, 'peer speaking'"), tostring(message))
    end)

    it("raises sysMMCPChatMessage for a personal chat", function()
      if peerUnavailable() then return end
      ensurePeer()
      peerSends(5, PEER_NAME .. " chats to you, 'just between us'\n")
      local _, from, message = waitForEvent("sysMMCPChatMessage", 2000)
      assert.equals(PEER_NAME, from)
      assert.is_true(contains(message, "chats to you, 'just between us'"), tostring(message))
    end)

    it("names the group an incoming group chat arrived on", function()
      if peerUnavailable() then return end
      ensurePeer()
      -- MudMaster's format: a 15 character group field, then the message.
      peerSends(6, "testers        " .. PEER_NAME .. " chats to the group, 'group inbound'")
      local _, from, message = waitForEvent("sysMMCPChatMessage", 2000)
      assert.equals(PEER_NAME, from)
      assert.is_true(contains(message, "(testers)"), tostring(message))
      assert.is_true(contains(message, "'group inbound'"), tostring(message))
    end)

    it("displays a plain protocol message from the peer", function()
      if peerUnavailable() then return end
      ensurePeer()
      peerSends(7, "<CHAT> the peer has something to say")
      local _, from, message = waitForEvent("sysMMCPChatMessage", 2000)
      assert.equals(PEER_NAME, from)
      assert.is_true(contains(message, "the peer has something to say"), tostring(message))
    end)

    it("waits for the rest of a command that arrives in two pieces", function()
      if peerUnavailable() then return end
      ensurePeer()
      -- Commands are only complete at their 0xff terminator, and TCP is free to
      -- deliver one in as many reads as it likes. Mudlet has to hold the first
      -- half rather than displaying a truncated line or dropping it.
      peerSendsRaw(string.char(4) .. PEER_NAME .. " chats to everybody, 'split ")
      pump(150)
      peerSendsRaw("message'\n" .. string.char(255))
      local _, from, message = waitForEvent("sysMMCPChatMessage", 2000)
      assert.equals(PEER_NAME, from)
      assert.is_true(contains(message, "'split message'"), tostring(message))
    end)

    it("handles two commands that arrive in a single write", function()
      if peerUnavailable() then return end
      ensurePeer()
      -- The parser walks the buffer command by command, so a write carrying
      -- two of them has to produce two messages rather than one or none.
      local received = collectEvents("sysMMCPChatMessage", function(seen)
        peerSendsRaw(string.char(7) .. "<CHAT> first of two" .. string.char(255)
                     .. string.char(7) .. "<CHAT> second of two" .. string.char(255))
        settleOn(seen, 2)
      end)
      assert.equals(2, #received)
      assert.is_true(contains(received[1][2], "first of two"), tostring(received[1][2]))
      assert.is_true(contains(received[2][2], "second of two"), tostring(received[2][2]))
    end)

    it("handles a command and the start of the next one in a single write", function()
      if peerUnavailable() then return end
      ensurePeer()
      -- The complete command must not wait for the next one to finish, and the
      -- start of the next one must be kept for when the rest of it arrives.
      local received = collectEvents("sysMMCPChatMessage", function(seen)
        peerSendsRaw(string.char(7) .. "<CHAT> whole one" .. string.char(255)
                     .. string.char(7) .. "<CHAT> started ")
        settleOn(seen, 1)
      end)
      assert.equals(1, #received)
      assert.is_true(contains(received[1][2], "whole one"), tostring(received[1][2]))
      received = collectEvents("sysMMCPChatMessage", function(seen)
        peerSendsRaw("and finished" .. string.char(255))
        settleOn(seen, 1)
      end)
      assert.equals(1, #received)
      assert.is_true(contains(received[1][2], "started and finished"), tostring(received[1][2]))
    end)

    it("skips a command it does not know without losing the next one", function()
      if peerUnavailable() then return end
      ensurePeer()
      -- An unknown command byte must be skipped up to its terminator; consuming
      -- the wrong number of bytes would swallow whatever followed it.
      local received = collectEvents("sysMMCPChatMessage", function(seen)
        peerSendsRaw(string.char(99) .. "nonsense" .. string.char(255)
                     .. string.char(7) .. "<CHAT> after the unknown" .. string.char(255))
        settleOn(seen, 1)
      end)
      assert.equals(1, #received)
      assert.is_true(contains(received[1][2], "after the unknown"), tostring(received[1][2]))
    end)

    it("drops chat from an ignored peer and resumes when un-ignored", function()
      if peerUnavailable() then return end
      ensurePeer()
      assert.is_true(mmcp.ignore(PEER_NAME))
      -- No message within a fixed wait proves nothing: a slow peer's line can
      -- land after the un-ignore below. Mudlet handles a peer's commands in the
      -- order they arrive, so its answer to a ping sent after the line means
      -- the line has been dealt with.
      local mark = captureSeq()
      local dropped = collectEvents("sysMMCPChatMessage", function()
        peerSends(4, PEER_NAME .. " chats to everybody, 'ignored line'\n")
        peerSends(26, "after the ignored line")
        assert.is_table(waitForPeerEvent(mark, function(event)
          return event.type == "command" and event.name == "PingResponse"
                 and event.text == "after the ignored line"
        end, 5000))
      end)
      assert.equals(0, #dropped, tostring(dropped[1] and dropped[1][2]))

      assert.is_true(mmcp.ignore(PEER_NAME))
      peerSends(4, PEER_NAME .. " chats to everybody, 'heard line'\n")
      local _, _, message = waitForEvent("sysMMCPChatMessage", 2000)
      assert.is_true(contains(message, "'heard line'"), tostring(message))
    end)
  end)

  describe("connection lists a peer sends", function()
    -- A connection list makes Mudlet dial the addresses in it, so this is the
    -- one incoming command that has a peer reaching outside the session. The
    -- fixture's second port answers nothing and hangs up, which is enough to
    -- record that Mudlet dialled it.
    local function dialPort()
      return capture().dial_port
    end

    local function dialled(afterSeq, timeoutMs)
      return waitForPeerEvent(afterSeq, function(event)
        return event.type == "dialled"
      end, timeoutMs)
    end

    it("dials an address the peer hands over", function()
      if peerUnavailable() then return end
      ensurePeer()
      local mark = captureSeq()
      peerSends(3, "127.0.0.1," .. dialPort())
      assert.is_table(dialled(mark, 2000))
      -- Nothing answered, so no peer joined the session over it.
      pump(300)
      assert.is_table(peerClient())
      assert.equals(1, #mmcp.getClientList())
    end)

    it("dials nothing when the list has a host without a port", function()
      if peerUnavailable() then return end
      ensurePeer()
      local mark = captureSeq()
      -- An odd number of fields is rejected as badly formatted rather than
      -- being half-parsed into a connection attempt.
      peerSends(3, "127.0.0.1," .. dialPort() .. ",127.0.0.1")
      assert.is_nil(dialled(mark, 600))
    end)
  end)

  describe("peek and connection requests a peer sends", function()
    -- Sharing connections is off by default and only the preferences dialog can
    -- turn it on, so what a peer gets back is always a refusal; what changes is
    -- which one, and an ignored peer is told nothing at all.
    -- the console wraps a long message, so the text is matched with its runs of
    -- whitespace flattened rather than as the lines it landed on
    local function displayedSince(mark)
      return (table.concat(getLines("main", mark, getLastLineNumber("main") + 1), "\n"):gsub("%s+", " "))
    end

    local function waitForText(mark, needle)
      waitUntil(function() return contains(displayedSince(mark), needle) end, 2000)
      return displayedSince(mark)
    end

    it("shows the peers a peek list names", function()
      if peerUnavailable() then return end
      ensurePeer()
      peerSends(29, "10.0.0.1~4050~AlphaPeer~10.0.0.2~4051~BetaPeer~")
      local _, from, message = waitForEvent("sysMMCPChatMessage", 2000)
      assert.equals(PEER_NAME, from)
      for _, expected in ipairs({"AlphaPeer", "10.0.0.1", "4050", "BetaPeer", "10.0.0.2", "4051"}) do
        assert.is_true(contains(message, expected), expected .. " missing from " .. tostring(message))
      end
    end)

    it("says so rather than showing a peek list it cannot read", function()
      if peerUnavailable() then return end
      ensurePeer()
      local mark = getLastLineNumber("main")
      -- the entries are name, address and port, so a list that does not divide
      -- into threes cannot be lined up with them
      peerSends(29, "10.0.0.1~4050~")
      local shown = waitForText(mark, "Badly formatted peek list")
      assert.is_true(contains(shown, "Badly formatted peek list from " .. PEER_NAME), shown)
    end)

    it("turns down a request for its connections and says why", function()
      if peerUnavailable() then return end
      ensurePeer()
      local mark = getLastLineNumber("main")
      peerSends(2, "")
      local shown = waitForText(mark, "requested your public connections")
      assert.is_true(contains(shown, "you're ignoring connection requests"), shown)
    end)

    it("reports an ignored peer's connection request as an attempt", function()
      if peerUnavailable() then return end
      ensurePeer()
      assert.is_true(mmcp.ignore(PEER_NAME))
      local mark = getLastLineNumber("main")
      peerSends(2, "")
      local shown = waitForText(mark, "trying to request your connections")
      assert.is_true(contains(shown, PEER_NAME .. " is trying to request your connections!"), shown)
      assert.is_true(mmcp.ignore(PEER_NAME))
    end)

    it("turns down a peek at its connections and says why", function()
      if peerUnavailable() then return end
      ensurePeer()
      local mark = getLastLineNumber("main")
      peerSends(28, "")
      local shown = waitForText(mark, "peek your connections")
      assert.is_true(contains(shown, "you're ignoring peek requests"), shown)
    end)

    it("reports an ignored peer's peek as an attempt", function()
      if peerUnavailable() then return end
      ensurePeer()
      assert.is_true(mmcp.ignore(PEER_NAME))
      local mark = getLastLineNumber("main")
      peerSends(28, "")
      local shown = waitForText(mark, "trying to peek your connections")
      assert.is_true(contains(shown, PEER_NAME .. " is trying to peek your connections!"), shown)
      assert.is_true(mmcp.ignore(PEER_NAME))
    end)

    -- The peek notice's first line then ends right after its "[ CHAT ]  - " prefix
    it("survives a peer whose name starts with a newline", function()
      if peerUnavailable() then return end
      ensurePeer()
      local mark = getLastLineNumber("main")
      peerSends(1, "\nNewlinePeer")
      peerSends(28, "")
      local shown = waitForText(mark, "trying to peek your connections")
      assert.is_true(contains(shown, "NewlinePeer is trying to peek your connections"), shown)
      peerSends(1, PEER_NAME)
      assert.is_true(waitUntil(function() return peerClient() ~= nil end, 2000))
    end)
  end)

  describe("mmcp.sendSideChannel", function()
    it("sends channel and message to the peer as one comma separated payload", function()
      if peerUnavailable() then return end
      ensurePeer()
      local mark = captureSeq()
      assert.is_true(mmcp.sendSideChannel("TestChannel", "payload here"))
      local sent = waitForCommand("SideChannel", mark)
      assert.is_table(sent)
      assert.equals("TestChannel,payload here", sent.text)
    end)

    it("raises sysMMCPSideChannelMessage for incoming side channel data", function()
      if peerUnavailable() then return end
      ensurePeer()
      peerSends(40, "TestChannel,inbound payload")
      local name, from, channel, message = waitForEvent("sysMMCPSideChannelMessage", 2000)
      assert.equals("sysMMCPSideChannelMessage", name)
      assert.equals(PEER_NAME, from)
      assert.equals("TestChannel", channel)
      assert.equals("inbound payload", message)
    end)
  end)

  describe("mmcp.snoop", function()
    it("asks the peer for a snoop feed, and asks again to stop", function()
      if peerUnavailable() then return end
      ensurePeer()
      local mark = captureSeq()
      assert.is_true(mmcp.snoop(PEER_NAME))
      local sent = waitForCommand("Snoop", mark)
      assert.is_table(sent)
      assert.equals("", sent.text)

      -- Stopping is the same command again, because it is a toggle at the far
      -- end. Mudlet's own record of whether it is snooping has to flip with
      -- each one: were it to track the state without sending, the peer would
      -- carry on feeding a snoop Mudlet believes it has stopped.
      mark = captureSeq()
      assert.is_true(mmcp.snoop(PEER_NAME))
      local stopped = waitForCommand("Snoop", mark)
      assert.is_table(stopped)
      assert.equals("", stopped.text)
    end)

    it("refuses a snoop from a peer that has not been allowed one", function()
      if peerUnavailable() then return end
      ensurePeer()
      local mark = captureSeq()
      -- An incoming Snoop with the n flag clear: the peer is told no, and never
      -- starts receiving what the game sends us.
      peerSends(30, "")
      local told = waitForCommand("Message", mark)
      assert.is_table(told)
      assert.equals("<CHAT> You do not have permission to snoop " .. CHAT_NAME .. ".", told.text)
      assert.equals("        ", mmcp.getClientFlags(PEER_NAME))
    end)

    it("starts and stops snooping for a peer that has been allowed one", function()
      if peerUnavailable() then return end
      ensurePeer()
      local mark = captureSeq()
      assert.is_true(mmcp.allowSnoop(PEER_NAME))
      -- Granting permission sends a Message of its own; let it land before
      -- marking, so what is waited for below cannot be that one.
      assert.is_table(waitForCommand("Message", mark))

      mark = captureSeq()
      peerSends(30, "")
      local told = waitForCommand("Message", mark)
      assert.is_table(told)
      assert.equals("<CHAT> You have begun snooping " .. CHAT_NAME .. ".", told.text)
      -- N, not n: the peer is snooping us now rather than merely permitted to.
      assert.equals("      N ", mmcp.getClientFlags(PEER_NAME))

      mark = captureSeq()
      peerSends(30, "")
      told = waitForCommand("Message", mark)
      assert.is_table(told)
      assert.equals("<CHAT> You have stopped snooping " .. CHAT_NAME .. ".", told.text)
      assert.equals("      n ", mmcp.getClientFlags(PEER_NAME))
      assert.is_true(mmcp.allowSnoop(PEER_NAME))
    end)

    it("keeps a 0xff byte in the game text from ending a snooper's frame early", function()
      if peerUnavailable() then return end
      ensurePeer()
      assert.is_true(mmcp.allowSnoop(PEER_NAME))
      finally(function()
        if mmcp.getClientFlags(PEER_NAME) == "      N " then
          peerSends(30, "")
          waitUntil(function() return mmcp.getClientFlags(PEER_NAME) == "      n " end, 2000)
        end
        mmcp.allowSnoop(PEER_NAME)
      end)
      local mark = captureSeq()
      peerSends(30, "")
      -- the "begun snooping" notice has to land before the mark below
      assert.is_table(waitForPeerEvent(mark, function(event)
        return event.type == "command" and contains(event.text, "begun snooping")
      end, 2000))
      assert.equals("      N ", mmcp.getClientFlags(PEER_NAME))

      mark = captureSeq()
      -- IAC IAC is how a server sends a literal 0xff (a Latin-1 y-diaeresis).
      -- Sent on as it is, it closed the frame, and the byte after it reached
      -- the snooper as a command of its own: 0x05 is a private chat.
      feedTelnet("abc\255\255\5Mallory chats to you, 'hi'\r\ndone\r\n")
      assert.is_table(waitForPeerEvent(mark, function(event)
        return event.type == "command" and event.name == "SnoopData" and event.text == "done"
      end, 2000))
      local injected = waitForPeerEvent(mark, function(event)
        return event.type == "command" and event.name ~= "SnoopData"
      end, 0)
      assert.is_nil(injected, injected and ("peer saw a " .. injected.name .. " command: " .. injected.text))
      local line = waitForPeerEvent(mark, function(event)
        return event.type == "command" and event.name == "SnoopData" and contains(event.text, "abc")
      end, 0)
      assert.is_table(line)
      assert.equals("abc?\5Mallory chats to you, 'hi'", line.text, "payload bytes: " .. line.hex)
    end)

    it("sends a blank game line to a snooper as a frame of its own", function()
      if peerUnavailable() then return end
      ensurePeer()
      assert.is_true(mmcp.allowSnoop(PEER_NAME))
      -- Registered before the snoop has started, and stops it only if it did,
      -- so that a failure to start still has the permission withdrawn
      finally(function()
        if mmcp.getClientFlags(PEER_NAME) == "      N " then
          peerSends(30, "")
          waitUntil(function() return mmcp.getClientFlags(PEER_NAME) == "      n " end, 2000)
        end
        mmcp.allowSnoop(PEER_NAME)
      end)
      peerSends(30, "")
      assert.is_true(waitUntil(function()
        return mmcp.getClientFlags(PEER_NAME) == "      N "
      end, 2000))

      local mark = captureSeq()
      feedTelnet("before the gap\r\n\r\nafter the gap\r\n")
      local after = waitForPeerEvent(mark, function(event)
        return event.type == "command" and event.name == "SnoopData" and contains(event.text, "after the gap")
      end, 2000)
      assert.is_table(after)
      -- An empty line used to go out without its terminator, so the next
      -- line's frame arrived with a stray SnoopData byte at its front.
      assert.equals("after the gap", after.text, "payload bytes: " .. after.hex)
    end)

    it("sends a snooper a prompt without the marker Mudlet ends it with", function()
      if peerUnavailable() then return end
      ensurePeer()
      assert.is_true(mmcp.allowSnoop(PEER_NAME))
      finally(function()
        if mmcp.getClientFlags(PEER_NAME) == "      N " then
          peerSends(30, "")
          waitUntil(function() return mmcp.getClientFlags(PEER_NAME) == "      n " end, 2000)
        end
        mmcp.allowSnoop(PEER_NAME)
      end)
      peerSends(30, "")
      assert.is_true(waitUntil(function()
        return mmcp.getClientFlags(PEER_NAME) == "      N "
      end, 2000))

      -- IAC GA, then IAC EOR
      for _, ending in ipairs({"\255\249", "\255\239"}) do
        local mark = captureSeq()
        feedTelnet("a normal line\r\n<100hp 50mp> " .. ending)
        local prompt = waitForPeerEvent(mark, function(event)
          return event.type == "command" and event.name == "SnoopData" and contains(event.text, "100hp")
        end, 2000)
        assert.is_table(prompt)
        assert.equals("<100hp 50mp> ", prompt.text, "payload bytes: " .. prompt.hex)
      end

      -- and a GA straight after a line ending sends no blank line of its own
      local mark = captureSeq()
      feedTelnet("a line before a bare GA\r\n\255\249")
      feedTelnet("the next line\r\n")
      assert.is_table(waitForPeerEvent(mark, function(event)
        return event.type == "command" and event.name == "SnoopData" and contains(event.text, "the next line")
      end, 2000))
      local blank = waitForPeerEvent(mark, function(event)
        return event.type == "command" and event.name == "SnoopData" and (event.text == "" or event.text == "?")
      end, 0)
      assert.is_nil(blank, "a bare GA reached the snooper as a line of its own")

      -- a literal 0xff (IAC IAC) that ends a read is game text, not the marker
      mark = captureSeq()
      feedTelnet("a read that ends in \255\255")
      local literal = waitForPeerEvent(mark, function(event)
        return event.type == "command" and event.name == "SnoopData" and contains(event.text, "a read that ends in")
      end, 2000)
      assert.is_table(literal, "a literal 0xff ending a read lost the snooper the frame")
      assert.equals("a read that ends in ?", literal.text, "payload bytes: " .. literal.hex)
    end)

    it("raises sysMMCPIncomingSnoopMessage for snooped output", function()
      if peerUnavailable() then return end
      ensurePeer()
      peerSends(31, "You see a snooped line of game output")
      local name, from, message = waitForEvent("sysMMCPIncomingSnoopMessage", 2000)
      assert.equals("sysMMCPIncomingSnoopMessage", name)
      assert.equals(PEER_NAME, from)
      assert.is_true(contains(message, "a snooped line of game output"), tostring(message))
    end)

    it("keeps the colour of a snooped line", function()
      if peerUnavailable() then return end
      ensurePeer()
      -- Snoop data is where the other end's colour arrives, and Mudlet tracks
      -- it across lines, so the escape sequences have to survive into the event
      -- rather than being stripped or reordered away from their text.
      peerSendsRaw(string.char(31) .. "\27[1;32ma green snooped line\27[0m" .. string.char(255))
      local _, _, message = waitForEvent("sysMMCPIncomingSnoopMessage", 2000)
      assert.is_true(contains(message, "\27[1;32ma green snooped line"), tostring(message))
    end)

    it("keeps all of a snooped frame longer than 64 KiB", function()
      if peerUnavailable() then return end
      ensurePeer()
      -- A frame's length was once carried in 16 bits, so one 10 bytes past
      -- 65536 was shown as just its last 10.
      local length = 65536 + 10
      peerSendsRaw(string.char(31) .. string.rep("x", length) .. string.char(255))
      local _, _, message = waitForEvent("sysMMCPIncomingSnoopMessage", 5000)
      assert.is_string(message)
      local _, count = message:gsub("x", "")
      assert.equals(length, count)
    end)

    it("keeps the line breaks of a multi-line snooped frame", function()
      if peerUnavailable() then return end
      ensurePeer()
      peerSendsRaw(string.char(31) .. "first snooped line\nsecond snooped line" .. string.char(255))
      local _, _, message = waitForEvent("sysMMCPIncomingSnoopMessage", 2000)
      assert.is_string(message)
      local lines = message:split("\n")
      assert.equals(2, #lines, message)
      assert.is_true(contains(lines[1], "first snooped line"), lines[1])
      assert.is_true(contains(lines[2], "second snooped line"), lines[2])

      pump(50)
      local last = getLineCount()
      local shown = getLines(math.max(0, last - 5), last + 1)
      local firstAt, secondAt
      for index, text in ipairs(shown) do
        if contains(text, "first snooped line") then firstAt = index end
        if contains(text, "second snooped line") then secondAt = index end
      end
      assert.is_number(firstAt, table.concat(shown, "|"))
      assert.equals(firstAt + 1, secondAt, table.concat(shown, "|"))
      assert.equals(">>", shown[secondAt]:sub(1, 2), shown[secondAt])
    end)
  end)

  describe("mmcp.ping", function()
    it("sends a timestamped ping the peer can answer", function()
      if peerUnavailable() then return end
      ensurePeer()
      local mark = captureSeq()
      assert.is_true(mmcp.ping(PEER_NAME))
      local sent = waitForCommand("PingRequest", mark)
      assert.is_table(sent)
      -- the payload is milliseconds since the epoch, which is what comes back
      assert.is_number(tonumber(sent.text))
    end)

    it("answers an incoming ping with the same payload", function()
      if peerUnavailable() then return end
      ensurePeer()
      local mark = captureSeq()
      peerSends(26, "1234567890123")
      local answered = waitForCommand("PingResponse", mark)
      assert.is_table(answered)
      assert.equals("1234567890123", answered.text)
    end)
  end)

  describe("mmcp.chatName", function()
    it("announces a new name to connected peers and reads it back", function()
      if peerUnavailable() then return end
      ensurePeer()
      local mark = captureSeq()
      assert.is_true(mmcp.chatName("RenamedTester"))
      local sent = waitForCommand("NameChange", mark)
      assert.is_table(sent)
      assert.equals("RenamedTester", sent.text)
      assert.equals("RenamedTester", mmcp.chatName())

      mark = captureSeq()
      assert.is_true(mmcp.chatName(CHAT_NAME))
      local restored = waitForCommand("NameChange", mark)
      assert.is_table(restored)
      assert.equals(CHAT_NAME, restored.text)
    end)

    it("keeps a y-diaeresis in a new name from ending the frame early", function()
      if peerUnavailable() then return end
      ensurePeer()
      finally(function() mmcp.chatName(CHAT_NAME) end)
      local mark = captureSeq()
      assert.is_true(mmcp.chatName("n\195\191\5INJ"))
      assert.is_true(mmcp.chatName(CHAT_NAME))
      assert.is_table(waitForPeerEvent(mark, function(event)
        return event.type == "command" and event.text == CHAT_NAME
      end, 2000))
      local sent = {}
      for _, event in ipairs(capture().events) do
        if event.seq > mark and event.type == "command" then
          sent[#sent + 1] = event.name .. ":" .. event.text
        end
      end
      assert.same({"NameChange:n?\5INJ", "NameChange:" .. CHAT_NAME}, sent)
    end)

    it("does not announce a name that has not changed", function()
      if peerUnavailable() then return end
      ensurePeer()
      assert.is_true(mmcp.chatName(CHAT_NAME))
      local mark = captureSeq()
      assert.is_true(mmcp.chatName(CHAT_NAME))
      assert.is_nil(waitForCommand("NameChange", mark, 500))
    end)

    it("does not announce a rejected name", function()
      if peerUnavailable() then return end
      ensurePeer()
      local mark = captureSeq()
      local ok, err = mmcp.chatName("bad,name")
      assert.is_nil(ok)
      assert.is_true(contains(err, "comma"))
      assert.is_nil(waitForCommand("NameChange", mark, 500))
      assert.equals(CHAT_NAME, mmcp.chatName())
    end)

    it("follows the peer when it renames itself", function()
      if peerUnavailable() then return end
      ensurePeer()
      peerSends(1, "RenamedPeer")
      assert.is_true(waitUntil(function()
        local clients = mmcp.getClientList()
        return type(clients) == "table" and clients[1] ~= nil and clients[1].name == "RenamedPeer"
      end, 2000))
      -- and the new name is what addresses it from then on
      local mark = captureSeq()
      assert.is_true(mmcp.chatTo("RenamedPeer", "hello again"))
      -- waited for, or it can land after the next test's mark and be taken for that test's message
      assert.is_table(waitForCommand("TextPersonal", mark))

      peerSends(1, PEER_NAME)
      assert.is_true(waitUntil(function() return peerClient() ~= nil end, 2000))
    end)
  end)

  describe("mmcp.displayClientList", function()
    it("prints the connected peer with its address and port", function()
      if peerUnavailable() then return end
      ensurePeer()
      local printed = collectEvents("sysMMCPChatMessage", function()
        assert.is_true(mmcp.displayClientList())
      end)
      -- The whole table goes out as one message, attributed to nobody in
      -- particular.
      assert.equals(1, #printed)
      assert.equals("System", printed[1][1])
      local text = printed[1][2]
      assert.is_true(contains(text, PEER_NAME), text)
      assert.is_true(contains(text, "127.0.0.1"), text)
      assert.is_true(contains(text, tostring(peerPort())), text)
    end)
  end)

  describe("addressing a peer", function()
    it("finds a peer by its id as well as by its name", function()
      if peerUnavailable() then return end
      local client = ensurePeer()
      local mark = captureSeq()
      assert.is_true(mmcp.chatTo(client.id, "by number"))
      local sent = waitForCommand("TextPersonal", mark)
      assert.is_table(sent)
      assert.is_true(contains(sent.text, "'by number'"), sent.text)
      assert.equals(mmcp.getClientFlags(PEER_NAME), mmcp.getClientFlags(client.id))
    end)

    it("matches a peer's name whatever its case", function()
      if peerUnavailable() then return end
      ensurePeer()
      local mark = captureSeq()
      assert.is_true(mmcp.chatTo(PEER_NAME:lower(), "any case"))
      assert.is_table(waitForCommand("TextPersonal", mark))
    end)

    it("finds nobody under an id that no peer has", function()
      if peerUnavailable() then return end
      local client = ensurePeer()
      local mark = captureSeq()
      local ok, err = mmcp.chatTo(client.id + 1, "to nobody")
      assert.is_nil(ok)
      assert.is_true(contains(err, "no client by that name or id"), tostring(err))
      assert.is_nil(waitForCommand("TextPersonal", mark, 300))
    end)

    it("getClientFlags names the peer it could not find", function()
      if peerUnavailable() then return end
      ensurePeer()
      local ok, err = mmcp.getClientFlags("NotConnectedPeer")
      assert.is_nil(ok)
      assert.equals("invalid client name or id: NotConnectedPeer", err)
    end)
  end)

  describe("what a peer says reaches the console", function()
    local function displayedSince(mark)
      return (table.concat(getLines("main", mark, getLastLineNumber("main") + 1), "\n"):gsub("%s+", " "))
    end

    local function waitForText(mark, needle, timeoutMs)
      waitUntil(function() return contains(displayedSince(mark), needle) end, timeoutMs or 2000)
      return displayedSince(mark)
    end

    it("reports how long a ping took once the answer is back", function()
      if peerUnavailable() then return end
      ensurePeer()
      local mark = getLastLineNumber("main")
      assert.is_true(mmcp.ping(PEER_NAME))
      local shown = waitForText(mark, "Ping returned from")
      assert.is_not_nil(shown:match("Ping returned from " .. PEER_NAME .. ": %d+ ms"), shown)
    end)

    it("says so when a ping answer is not a timestamp", function()
      if peerUnavailable() then return end
      ensurePeer()
      local mark = getLastLineNumber("main")
      peerSends(27, "not a timestamp")
      local shown = waitForText(mark, "Bad Ping response")
      assert.is_true(contains(shown, "Bad Ping response from " .. PEER_NAME .. ": not a timestamp"), shown)
    end)

    it("skips a connection list entry with a bad port and dials the rest", function()
      if peerUnavailable() then return end
      ensurePeer()
      local mark = getLastLineNumber("main")
      local seq = captureSeq()
      peerSends(3, "127.0.0.1,notaport,127.0.0.1," .. capture().dial_port)
      local shown = waitForText(mark, "Error parsing host value")
      assert.is_true(contains(shown, "Error parsing host value from connection: notaport"), shown)
      -- one bad entry does not throw the list away
      assert.is_table(waitForPeerEvent(seq, function(event)
        return event.type == "dialled"
      end, 2000))
      pump(300)
      assert.equals(1, #mmcp.getClientList())
    end)

    it("reports a host name that does not resolve and keeps no client for it", function()
      if peerUnavailable() then return end
      ensurePeer()
      local mark = getLastLineNumber("main")
      -- Not a valid host name at all, so Qt fails the lookup before asking a
      -- resolver, which could take its full timeout to give up on a real
      -- name. The reserved .invalid (RFC 2606) is a second line of defence.
      assert.is_true(mmcp.call("bad_host!.invalid", 4050))
      local shown = waitForText(mark, "The peer was not found")
      assert.is_true(contains(shown, "The peer was not found"), shown)
      assert.equals(1, #mmcp.getClientList())
      assert.is_table(peerClient())
    end)
  end)

  describe("snoop data", function()
    -- What arrives from the peer, and what is sent to a peer snooping us. The
    -- colour a peer's snoop feed was last in carries across frames, since a
    -- MudMaster-style sender does not repeat it at the start of each line.
    -- Waits for the frame's event rather than a fixed time: one that arrived
    -- late would be missed here and counted against the next frame instead.
    -- The settle after it is what would catch a second event.
    local function snoopFrame(text)
      local seen = collectEvents("sysMMCPIncomingSnoopMessage", function(events)
        peerSendsRaw(string.char(31) .. text .. string.char(255))
        waitUntil(function() return #events > 0 end, 5000)
        pump(100)
      end)
      assert.equals(1, #seen, "expected exactly one snoop event for " .. string.format("%q", text))
      return seen[1][2]
    end

    -- Lets the peer snoop us for the length of action, then stops it again.
    -- The permission is withdrawn even when the snoop never started, since a
    -- grant left behind would turn the next spec's snoop toggle on, not off.
    local function whileSnoopedBy(action)
      assert.is_true(mmcp.allowSnoop(PEER_NAME))
      local ok, err = pcall(function()
        peerSends(30, "")
        assert.is_true(waitUntil(function()
          return mmcp.getClientFlags(PEER_NAME) == "      N "
        end, 2000), tostring(mmcp.getClientFlags(PEER_NAME)))
        action()
      end)
      if mmcp.getClientFlags(PEER_NAME) == "      N " then
        peerSends(30, "")
        waitUntil(function() return mmcp.getClientFlags(PEER_NAME) == "      n " end, 2000)
      end
      assert.is_true(mmcp.allowSnoop(PEER_NAME))
      if not ok then
        error(err, 0)
      end
    end

    local function peerVersion(version)
      peerSends(19, version)
      assert.is_true(waitUntil(function()
        local client = peerClient()
        return client ~= nil and client.version == version
      end, 2000))
    end

    it("carries the last colour across frames until it is changed", function()
      if peerUnavailable() then return end
      ensurePeer()
      snoopFrame("\27[0m")
      assert.is_true(contains(snoopFrame("\27[1;34mblue and bold\n"), "blue and bold"))
      -- a frame of its own, with no colour of its own, still reads as blue
      assert.equals("\27[1;34mcarried over", snoopFrame("carried over"))
      -- 22 turns bold off and leaves the colour alone; the carriage return
      -- MudMaster ends its lines with is dropped
      snoopFrame("\27[22mno longer bold")
      assert.equals("\27[34mstill blue", snoopFrame("still blue\r"))
      -- and a reset forgets the colour altogether
      snoopFrame("\27[0mreset")
      local after = snoopFrame("plain again")
      assert.is_true(contains(after, "plain again"), after)
      assert.is_false(contains(after, "34"), after)
    end)

    it("does not show a trailing newline as a line of its own", function()
      if peerUnavailable() then return end
      ensurePeer()
      snoopFrame("\27[0m")
      local text = snoopFrame("a finished line\n")
      assert.is_true(contains(text, "a finished line"), text)
      assert.not_equals("\n", text:sub(-1))
    end)

    it("strips the colour code a MudMaster peer puts in front of its snoop data", function()
      if peerUnavailable() then return end
      ensurePeer()
      finally(function() peerVersion(PEER_VERSION) end)
      peerVersion("MudMaster 2k6")
      local text = snoopFrame("1500a mudmaster line")
      assert.is_true(contains(text, "a mudmaster line"), text)
      assert.is_false(contains(text, "1500"), text)
    end)

    it("keeps the colour on every line it shows from a peer whose colour is not tracked", function()
      if peerUnavailable() then return end
      ensurePeer()
      finally(function() peerVersion(PEER_VERSION) end)
      peerVersion("zMUD 7.21")
      snoopFrame("\27[31mfirst red snooped line\nsecond red snooped line")
      local function colourOf(text)
        local last = getLineCount()
        for lineNumber = last, math.max(0, last - 5), -1 do
          moveCursor(0, lineNumber)
          if selectString(text, 1) > -1 then
            local colour = {getFgColor()}
            deselect()
            moveCursorEnd()
            return colour
          end
        end
        moveCursorEnd()
      end
      local first = colourOf("first red snooped line")
      assert.is_table(first)
      assert.are.same(first, colourOf("second red snooped line"))
    end)

    it("sends what the game shows to a peer that is snooping us", function()
      if peerUnavailable() then return end
      ensurePeer()
      local mark
      whileSnoopedBy(function()
        mark = captureSeq()
        feedTelnet("a line for the snooper\r\n")
        local sent = waitForCommand("SnoopData", mark)
        assert.is_table(sent)
        -- a Mudlet peer gets the line as it is, with no colour code in front
        assert.equals("a line for the snooper", sent.text)
      end)
      -- and nothing once it has stopped
      mark = captureSeq()
      feedTelnet("a line nobody snoops\r\n")
      assert.is_nil(waitForCommand("SnoopData", mark, 500))
    end)

    it("puts a colour code in front of what it sends a MudMaster snooper", function()
      if peerUnavailable() then return end
      ensurePeer()
      finally(function() peerVersion(PEER_VERSION) end)
      peerVersion("MudMaster 2k6")
      whileSnoopedBy(function()
        local mark = captureSeq()
        feedTelnet("a line for mudmaster\r\n")
        local sent = waitForCommand("SnoopData", mark)
        assert.is_table(sent)
        -- two digits of foreground, two of background: white on black
        assert.equals("1500", sent.text:sub(1, 4))
        assert.is_true(contains(sent.text, "a line for mudmaster"), sent.text)
      end)
    end)
  end)

  describe("mmcp.accept and mmcp.deny", function()
    -- No peer needed: this is about what the mmcp table contains.
    it("are not reachable from Lua, so incoming calls cannot be covered", function()
      -- Mudlet's pending-call notice tells the user to run mmcp.accept(id) or
      -- mmcp.deny(id), but neither is in the mmcp table: their registration in
      -- TLuaInterpreter.cpp is commented out, along with setDoNotDisturb,
      -- startServer, stopServer, request and peek. Without startServer Mudlet
      -- cannot listen either, so no incoming call can be staged here at all;
      -- test/functional_tests/MMCPIncomingCallTest.cpp covers them from C++.
      -- Left pending rather than asserted so the gap is not locked in place -
      -- but registering them has to be noticed, hence the failure below.
      if mmcp.accept ~= nil or mmcp.deny ~= nil then
        assert.is_true(false, "mmcp.accept/mmcp.deny are registered now - replace this spec with real accept and deny coverage")
      end
      pending("mmcp.accept/mmcp.deny are not registered in the Lua mmcp table")
    end)
  end)

  describe("disconnection", function()
    it("drops a peer that sends more than 1 MiB without ending a command", function()
      if peerUnavailable() then return end
      ensurePeer()
      local mark = captureSeq()
      local line = getLastLineNumber("main")
      -- a snoop frame that never gets its 0xff terminator
      tellPeer({action = "send_hex", hex = "1f" .. string.rep("78", 1024 * 1024 + 1)})
      assert.is_table(waitForPeerEvent(mark, function(event)
        return event.type == "disconnect"
      end, 5000))
      assert.is_nil(peerClient())
      local shown = table.concat(getLines("main", line, getLastLineNumber("main") + 1), " ")
      assert.is_true(contains(shown, PEER_NAME .. " sent more than 1048576 bytes without ending a command"), shown)
    end)

    it("keeps a peer whose command is only just within that limit", function()
      if peerUnavailable() then return end
      ensurePeer()
      local mark = captureSeq()
      -- 1 MiB exactly: the code byte and the payload, with the 0xff after them.
      -- A side channel frame, as snoop data is drawn on the console as one line,
      -- which takes many minutes to lay out under a sanitizer
      local payloadLength = 1024 * 1024 - 1 - #"Big,"
      tellPeer({action = "send_hex", hex = "28" .. "4269672c" .. string.rep("78", payloadLength)})
      pump(500)
      local name, from, channel, message = nil, nil, nil, nil
      local handlerId = registerAnonymousEventHandler("sysMMCPSideChannelMessage", function(_, ...)
        name = "sysMMCPSideChannelMessage"
        from, channel, message = ...
      end)
      finally(function() killAnonymousEventHandler(handlerId) end)
      peerSendsRaw(string.char(255))
      assert.is_true(waitUntil(function() return name ~= nil end, 5000))
      assert.equals(PEER_NAME, from)
      assert.equals("Big", channel)
      assert.is_string(message)
      assert.equals(payloadLength, #message)
      assert.is_table(peerClient())
      assert.is_nil(waitForPeerEvent(mark, function(event)
        return event.type == "disconnect"
      end, 0))
    end)

    it("notices when the peer closes the connection", function()
      if peerUnavailable() then return end
      ensurePeer()
      tellPeer({action = "close"})
      assert.equals("sysMMCPPeerUpdateEvent", waitForEvent("sysMMCPPeerUpdateEvent", 2000))
      assert.is_nil(peerClient())
    end)

    it("mmcp.disconnect closes the connection from this end", function()
      if peerUnavailable() then return end
      ensurePeer()
      local mark = captureSeq()
      collectEvents("sysMMCPPeerUpdateEvent", function(seen)
        assert.is_true(mmcp.disconnect(PEER_NAME))
        assert.is_true(waitUntil(function() return #seen > 0 end, 2000))
      end)
      assert.is_nil(mmcp.getClientList())
      assert.is_table(waitForPeerEvent(mark, function(event)
        return event.type == "disconnect"
      end, 2000))
      assert.is_false(capture().connected)
    end)

  end)

  it("leaves the main console's borders as it found them", function()
    if peerUnavailable() then return end
    if dockWasShowing then
      pending("the base UI dock was already showing, so its border is not this block's to check")
      return
    end
    assert.are.same(originalBorders, getBorderSizes())
  end)

  -- Restores whatever chat name the profile was carrying before these specs
  -- ran, so nothing that follows sees a name this file chose.
  teardown(function()
    if originalChatName then
      mmcp.chatName(originalChatName)
    end
  end)
end)

describe("Discord Lua API availability contract", function()
  -- Every rich-presence function is gated on the Discord API being available
  -- (the discord-rpc library loaded and Discord enabled for this profile). In
  -- CI the library is not on the load path, so each gated function is denied
  -- with the same stable reason. On a machine where Discord is live these
  -- pend instead of mutating real presence data.
  local gatedFunctions = {
    "usingMudletsDiscordID", "getDiscordDetail", "getDiscordLargeIcon",
    "getDiscordLargeIconText", "getDiscordParty", "getDiscordSmallIcon",
    "getDiscordSmallIconText", "getDiscordState", "getDiscordTimeStamps",
    "resetDiscordData", "setDiscordApplicationID", "setDiscordDetail",
    "setDiscordElapsedStartTime", "setDiscordGame", "setDiscordLargeIcon",
    "setDiscordLargeIconText", "setDiscordParty", "setDiscordRemainingEndTime",
    "setDiscordSmallIcon", "setDiscordSmallIconText", "setDiscordState",
  }

  -- Probe with a read-access getter. When it returns nil+message the API is
  -- denied and that message is the shared denial reason; otherwise the API is
  -- usable in this environment and the contract tests pend.
  local function discordDenial()
    local ok, msg = getDiscordState()
    if ok == nil and type(msg) == "string" then
      return msg
    end
    return nil
  end

  it("the denial reason refers to Discord", function()
    local denial = discordDenial()
    if not denial then
      pending("Discord API is enabled in this environment")
      return
    end
    assert.is_true(contains(denial, "Discord"))
  end)

  for _, fnName in ipairs(gatedFunctions) do
    it(fnName .. " returns the shared denial while the API is unavailable", function()
      local denial = discordDenial()
      if not denial then
        pending("Discord API is enabled in this environment")
        return
      end
      -- Called with no arguments: the availability gate is checked before any
      -- argument, so nothing is read or mutated on the denied path.
      local ok, msg = _G[fnName]()
      assert.is_nil(ok)
      assert.equals(denial, msg)
    end)
  end

  describe("setDiscordGameUrl (intentionally ungated)", function()
    -- setDiscordGameUrl changes the profile's invite button, not rich
    -- presence, so it has no availability gate. Only its argument type is a
    -- deterministic offline contract; the success path is left to effect tests
    -- as it mutates profile state.
    it("raises a Lua error when the url argument is not a string", function()
      assertArgError(function() setDiscordGameUrl({}) end, "setDiscordGameUrl: bad argument")
    end)
  end)
end)

describe("The IRC configuration functions round-trip through the profile", function()
  -- While a profile has no IRC dialog - none of these specs opens one - the
  -- getters read the profile's own configuration off disk, which is what the
  -- setters write to. So the round trip is testable with no IRC server and no
  -- connection anywhere in sight.
  --
  -- The profile's own IRC configuration is put back afterwards, because the
  -- self-test profile is reused between runs. One thing the restore cannot
  -- reach, which matters to a developer running the suite against a config root
  -- that is not a throwaway one: the last-used nick, which setIrcNick() also
  -- writes to a file shared by every profile (mudlet's data directory, not the
  -- profile's). Putting the profile's nick back writes that file again rather
  -- than restoring it. The password is left alone by every call below that does
  -- not pass one, and the specs that do pass one put the profile's own back
  -- through setConfig().
  local function restoreIrcConfiguration()
    local nick = getIrcNick()
    local hostName, port, secure = getIrcServer()
    local channels = getIrcChannels()
    finally(function()
      setIrcNick(nick)
      setIrcServer(hostName, port, secure)
      setIrcChannels(channels)
    end)
  end

  -- setIrcServer takes a password but no getter of its own reads one back, so
  -- the specs for it go through the configuration option the same file is
  -- behind: getConfig("ircPassword") and setConfig("ircPassword", ...).
  local function restoreIrcConfigurationWithPassword()
    local nick = getIrcNick()
    local hostName, port, secure = getIrcServer()
    local channels = getIrcChannels()
    local password = getConfig("ircPassword")
    finally(function()
      setIrcNick(nick)
      setIrcServer(hostName, port, secure)
      setIrcChannels(channels)
      setConfig("ircPassword", password)
    end)
  end

  describe("getIrcNick, getIrcServer and getIrcChannels", function()
    it("report a nick, a server and a channel list without an IRC client", function()
      -- with nothing configured each getter falls back to a built-in default
      -- rather than to nil, which is what makes them safe to read before
      -- anything has been set
      local nick = getIrcNick()
      assert.is_string(nick)
      assert.is_true(#nick > 0)

      local hostName, port, secure = getIrcServer()
      assert.is_string(hostName)
      assert.is_true(#hostName > 0)
      assert.is_number(port)
      assert.is_true(port >= 1 and port <= 65535, tostring(port))
      assert.is_boolean(secure)

      local channels = getIrcChannels()
      assert.is_table(channels)
      assert.is_true(#channels > 0)
      for _, channel in ipairs(channels) do
        assert.is_string(channel)
      end
    end)

    it("keep the nick they make up when no nick was ever set", function()
      -- restartIrc() reads the nick again, so a made-up one must not change between reads
      local profileNickFile = getMudletHomeDir() .. "/irc_nick"
      local lastUsedNickFile = getMudletHomeDir() .. "/../../irc_nick"
      local nick = getIrcNick()
      local lastUsedNick
      local file = io.open(lastUsedNickFile, "rb")
      if file then
        lastUsedNick = file:read("*a")
        file:close()
      end
      finally(function()
        setIrcNick(nick)
        if lastUsedNick then
          local restored = io.open(lastUsedNickFile, "wb")
          restored:write(lastUsedNick)
          restored:close()
        else
          os.remove(lastUsedNickFile)
        end
      end)

      os.remove(profileNickFile)
      os.remove(lastUsedNickFile)
      local madeUp = getIrcNick()
      assert.is_truthy(madeUp:match("^Mudlet%d+$"), madeUp)
      assert.equals(madeUp, getIrcNick())
      assert.equals(madeUp, getConfig("ircNickName"))
    end)
  end)

  describe("setIrcNick", function()
    it("raises a Lua error when the nick is missing or not a string", function()
      assertArgError(function() setIrcNick() end, "setIrcNick: bad argument #1 type (nick as string expected")
      assertArgError(function() setIrcNick({}) end, "setIrcNick: bad argument #1 type (nick as string expected, got table!)")
    end)

    it("returns nil and a message for an empty nick, leaving the stored one alone", function()
      restoreIrcConfiguration()
      assert.is_true(setIrcNick("BustedKeptNick"))

      local ok, err = setIrcNick("")
      assert.is_nil(ok)
      assert.is_true(contains(err, "nick must not be empty"), tostring(err))
      assert.equals("BustedKeptNick", getIrcNick())
    end)

    it("refuses a nick that would inject a second IRC command", function()
      -- #10770: the stored nick is put on the wire as "NICK <nick>" when the
      -- client registers, and IrcConnection keeps only the first space-separated
      -- word of it - which leaves a line break inside that word free to end the
      -- NICK and start a command of the game's choosing.
      restoreIrcConfiguration()
      assert.is_true(setIrcNick("BustedNickKept"))

      -- the NUL is in here because the nick used to be read as a C string,
      -- which truncated it there and stored a nick nobody asked for
      for _, bad in ipairs({"bob\r\nQUIT :injected", "bob\nJOIN #evil", "bob\0evil", "bob and jane"}) do
        local ok, err = setIrcNick(bad)
        assert.is_nil(ok, "setIrcNick accepted " .. string.format("%q", bad))
        assert.is_true(contains(err, "unable to save nick name"), tostring(err))
        assert.equals("BustedNickKept", getIrcNick())
      end
    end)

    it("stores the nick where getIrcNick reads it back", function()
      restoreIrcConfiguration()
      assert.is_true(setIrcNick("BustedNickOne"))
      assert.equals("BustedNickOne", getIrcNick())

      assert.is_true(setIrcNick("BustedNickTwo"))
      assert.equals("BustedNickTwo", getIrcNick())
    end)
  end)

  describe("setIrcServer", function()
    it("raises a Lua error when the hostname or an optional argument is wrongly typed", function()
      assertArgError(function() setIrcServer() end, "setIrcServer: bad argument #1 type (hostname as string expected")
      assertArgError(function() setIrcServer({}) end, "setIrcServer: bad argument #1 type (hostname as string expected, got table!)")
      assertArgError(function() setIrcServer("irc.busted.invalid", {}) end, "port number")
      assertArgError(function() setIrcServer("irc.busted.invalid", 6667, "yes") end, "secure")
      assertArgError(function() setIrcServer("irc.busted.invalid", 6667, false, {}) end, "server password")
    end)

    it("returns nil and a message for an empty hostname or an out-of-range port", function()
      restoreIrcConfiguration()
      assert.is_true(setIrcServer("irc.busted-kept.invalid", 6690))

      local ok, err = setIrcServer("")
      assert.is_nil(ok)
      assert.is_true(contains(err, "hostname must not be empty"), tostring(err))

      ok, err = setIrcServer("irc.busted.invalid", 70000)
      assert.is_nil(ok)
      assert.is_true(contains(err, "invalid port number 70000"), tostring(err))

      ok, err = setIrcServer("irc.busted.invalid", 0)
      assert.is_nil(ok)
      assert.is_true(contains(err, "invalid port number 0"), tostring(err))

      -- a refused call stored nothing
      local hostName, port = getIrcServer()
      assert.equals("irc.busted-kept.invalid", hostName)
      assert.equals(6690, port)
    end)

    it("stores the hostname, port and secure flag where getIrcServer reads them back", function()
      restoreIrcConfiguration()
      -- it reports success as true plus a nil second value
      local ok, extra = setIrcServer("irc.busted-one.invalid", 6697, true)
      assert.is_true(ok)
      assert.is_nil(extra)

      local hostName, port, secure = getIrcServer()
      assert.equals("irc.busted-one.invalid", hostName)
      assert.equals(6697, port)
      assert.is_true(secure)

      -- the secure flag is stored, not merely defaulted: turn it back off
      assert.is_true(setIrcServer("irc.busted-two.invalid", 6668, false))
      hostName, port, secure = getIrcServer()
      assert.equals("irc.busted-two.invalid", hostName)
      assert.equals(6668, port)
      assert.is_false(secure)
    end)

    it("leaves the stored password alone when it is not passed", function()
      -- #9786: every call rewrote the password, so a script that changed the
      -- host or the port destroyed a credential it was never given.
      restoreIrcConfigurationWithPassword()

      assert.is_true(setIrcServer("irc.busted-password.invalid", 6667, false, "BustedSecret"))
      assert.equals("BustedSecret", getConfig("ircPassword"))

      -- the same server on another port, with the password argument left off
      assert.is_true(setIrcServer("irc.busted-password.invalid", 6668))
      assert.equals(6668, select(2, getIrcServer()))
      assert.equals("BustedSecret", getConfig("ircPassword"))

      -- and it is kept across a change of server too, because an argument that
      -- was not passed says nothing about the credential
      assert.is_true(setIrcServer("irc.busted-other.invalid", 6667))
      assert.equals("irc.busted-other.invalid", (getIrcServer()))
      assert.equals("BustedSecret", getConfig("ircPassword"))

      -- an empty string is how a script asks for the password to go
      assert.is_true(setIrcServer("irc.busted-other.invalid", 6667, false, ""))
      assert.equals("", getConfig("ircPassword"))
    end)

    it("refuses a server password that would inject a second IRC command", function()
      -- #10770: the stored password goes out as the trailing parameter of
      -- "PASS :<password>" at registration, so a line break in it is a whole
      -- command of its own, spaces and all.
      restoreIrcConfigurationWithPassword()
      assert.is_true(setIrcServer("irc.busted-passguard.invalid", 6667, false, "BustedKeptSecret"))

      local ok, err = setIrcServer("irc.busted-passguard.invalid", 6667, false, "hunter2\r\nPRIVMSG #evil :injected")
      assert.is_nil(ok)
      assert.is_true(contains(err, "unable to save password"), tostring(err))
      -- and the refusal does not hand the password to whoever is reading
      assert.is_false(contains(err, "hunter2"), tostring(err))
      assert.equals("BustedKeptSecret", getConfig("ircPassword"))
    end)

    it("stores nothing at all when the password is refused, not just the password", function()
      -- #10770 follow-up: the host, port and secure flag were written before the
      -- password was judged, so a refused call left the new server address paired
      -- with the old credential - a partial update, where the contract is that a
      -- refused call stores nothing.
      restoreIrcConfigurationWithPassword()
      assert.is_true(setIrcServer("irc.busted-allornothing.invalid", 6667, false, "BustedKeptSecret"))

      local ok = setIrcServer("irc.busted-changed.invalid", 6697, true, "hunter2\r\nPRIVMSG #evil :injected")
      assert.is_nil(ok)

      local hostName, port, secure = getIrcServer()
      assert.equals("irc.busted-allornothing.invalid", hostName)
      assert.equals(6667, port)
      assert.is_false(secure)
      assert.equals("BustedKeptSecret", getConfig("ircPassword"))
    end)

    it("keeps the stored password readable by its owner only", function()
      if getOS() == "windows" then
        pending("there are no POSIX permission bits to narrow")
        return
      end
      restoreIrcConfigurationWithPassword()
      local path = getMudletHomeDir() .. "/irc_password"
      local function openToEveryone()
        os.execute("chmod 644 '" .. (path:gsub("'", "'\\''")) .. "'")
        assert.equals("rw-r--r--", lfs.attributes(path, "permissions"), "could not stage a file open to everyone")
      end

      -- A save takes the mode of the file it replaces, whatever the umask, so
      -- saving over an open one shows whether the save itself narrows
      assert.is_true(setConfig("ircPassword", "BustedStaging"))
      openToEveryone()
      assert.is_true(setIrcServer("irc.busted-owneronly.invalid", 6667, false, "BustedOwnerSecret"))
      assert.equals("rw-------", lfs.attributes(path, "permissions"))

      -- and reading one that is open narrows it
      openToEveryone()
      assert.equals("BustedOwnerSecret", getConfig("ircPassword"))
      assert.equals("rw-------", lfs.attributes(path, "permissions"))
    end)

    it("falls back to port 6667 and an insecure connection when only a hostname is given", function()
      restoreIrcConfiguration()
      assert.is_true(setIrcServer("irc.busted-secure.invalid", 6697, true))

      assert.is_true(setIrcServer("irc.busted-default.invalid"))
      local hostName, port, secure = getIrcServer()
      assert.equals("irc.busted-default.invalid", hostName)
      assert.equals(6667, port)
      assert.is_false(secure)
    end)

    it("takes an explicit nil for any optional argument, as leaving it off does", function()
      -- #9787: a script forwarding optional variables passes nil for the ones
      -- it has no value for, and only the port accepted that
      restoreIrcConfigurationWithPassword()

      assert.is_true(setIrcServer("irc.busted-nil.invalid", 6697, true, "BustedNilSecret"))
      assert.equals("BustedNilSecret", getConfig("ircPassword"))

      assert.is_true(setIrcServer("irc.busted-nil.invalid", nil, nil, nil))
      local storedHost, storedPort, storedSecure = getIrcServer()
      assert.equals("irc.busted-nil.invalid", storedHost)
      -- a nil optional is the default, the same as leaving it off
      assert.equals(6667, storedPort)
      assert.is_false(storedSecure)
      -- except for the password, which a nil argument keeps as it is
      assert.equals("BustedNilSecret", getConfig("ircPassword"))
    end)
  end)

  describe("setIrcChannels", function()
    it("raises a Lua error when the channels are not a table", function()
      assertArgError(function() setIrcChannels("#mudlet") end, "setIrcChannels: bad argument #1 type (channels as table expected, got string!)")
      assertArgError(function() setIrcChannels() end, "setIrcChannels: bad argument #1 type (channels as table expected, got no value!)")
    end)

    it("returns nil and a message when no entry is a usable channel name", function()
      restoreIrcConfiguration()
      assert.is_true(setIrcChannels({"#busted-kept"}))

      local ok, err = setIrcChannels({})
      assert.is_nil(ok)
      assert.is_true(contains(err, "no (valid) channel names provided"), tostring(err))

      -- a channel name has to start with #, &, + or !, and only strings are read
      ok, err = setIrcChannels({"mudlet", 42, ""})
      assert.is_nil(ok)
      assert.is_true(contains(err, "no (valid) channel names provided"), tostring(err))
      assert.same({"#busted-kept"}, getIrcChannels())
    end)

    it("stores the channel list where getIrcChannels reads it back", function()
      restoreIrcConfiguration()
      assert.is_true(setIrcChannels({"#busted-one", "&busted-two", "+busted-three"}))
      assert.same({"#busted-one", "&busted-two", "+busted-three"}, getIrcChannels())
    end)

    it("keeps the usable channel names out of a mixed list and drops the rest", function()
      restoreIrcConfiguration()
      assert.is_true(setIrcChannels({"#busted-good", "busted-bad", "&busted-also-good"}))
      assert.same({"#busted-good", "&busted-also-good"}, getIrcChannels())
    end)

    it("drops a channel name carrying a space or a comma rather than storing two", function()
      -- #9789: the stored list is space-joined and the JOIN command is
      -- comma-joined, so a name holding either came back as two channels. An
      -- IRC channel name can hold neither, which puts them with the other
      -- unusable names above: dropped, and refused outright when nothing is
      -- left.
      restoreIrcConfiguration()
      assert.is_true(setIrcChannels({"#busted-spaced one", "#busted-plain"}))
      assert.same({"#busted-plain"}, getIrcChannels())

      assert.is_true(setIrcChannels({"#busted-a,#busted-b", "#busted-tabbed\tname", "#busted-plain-two"}))
      assert.same({"#busted-plain-two"}, getIrcChannels())

      local ok, err = setIrcChannels({"#busted only spaced"})
      assert.is_nil(ok)
      assert.is_true(contains(err, "no (valid) channel names provided"), tostring(err))
      assert.same({"#busted-plain-two"}, getIrcChannels())
    end)
  end)

  describe("getIrcConnectedHost and restartIrc without a client", function()
    -- Both of these read whether the profile has an IRC dialog, and nothing in
    -- the suite creates one - see the openIRC spec below for why. Should
    -- something start doing so, these are where it shows up first.
    --
    -- Which is also why only the failure half of getIrcConnectedHost's pair is
    -- checked here, arity included: the other half needs a client connected far
    -- enough for the server's RPL_YOURHOST, which is where #9788 was - it pushed
    -- true and the host name but returned only one of them.
    it("getIrcConnectedHost returns false and says there is no client", function()
      local ok, err = getIrcConnectedHost()
      assert.is_false(ok)
      assert.equals("no client active", err)
      assert.equals(2, select("#", getIrcConnectedHost()))
    end)

    it("restartIrc returns false", function()
      -- there is no client to restart, and it says so by returning false
      -- rather than by opening one
      assert.is_false(restartIrc(), "something in this run opened an IRC client")
    end)
  end)

  describe("sendIrc", function()
    -- Both arguments are checked before the IRC dialog would be created, so
    -- these calls open no client. A well-formed sendIrc() does create one,
    -- which is why there is no spec here for the delivery path.
    it("raises a Lua error when the target or the message is missing or wrongly typed", function()
      assertArgError(function() sendIrc() end, "sendIrc: bad argument #1 type (target as string expected")
      assertArgError(function() sendIrc("#mudlet") end, "sendIrc: bad argument #2 type (message as string expected")
      assertArgError(function() sendIrc({}, "hello") end, "sendIrc: bad argument #1 type (target as string expected, got table!)")
      assertArgError(function() sendIrc("#mudlet", {}) end, "sendIrc: bad argument #2 type (message as string expected, got table!)")
    end)

    -- #10770 and #10771: one sendIrc() is meant to be one IRC message, but the
    -- IRC line protocol ends a command at a CR or an LF, and the message used
    -- to be run through the IRC window's command parser as well - so both
    -- "MARK\r\nQUIT :injected-quit" and "/join #evil" put a command of the
    -- caller's choosing on the wire, and sendIrc returned true for each. The
    -- realistic caller is a script relaying game text to a channel, which hands
    -- that choice to the game server. A leading slash is now sent as the text it
    -- is (which needs a connected client, so it is checked in
    -- IrcMessageGuardTest); what cannot be sent at all is refused here, with nil
    -- plus a message.
    it("refuses a target or message that would inject a second IRC command", function()
      local function refused(target, message, needle)
        local ok, err = sendIrc(target, message)
        assert.is_nil(ok, "sendIrc accepted " .. string.format("%q, %q", target, message))
        assert.is_true(contains(err, needle), tostring(err))
      end

      refused("#mudlet", "MARK before\r\nQUIT :injected-quit", "must not contain a line break")
      refused("#mudlet", "MARK before\nPRIVMSG #evil :injected-lf", "must not contain a line break")
      refused("#mudlet", "MARK before\rinjected-cr", "must not contain a line break")
      refused("#mudlet", "MARK before\0injected-nul", "must not contain a line break")
      refused("#mudlet\r\nJOIN #evil", "MARK target injection", "must not contain a line break")
      refused("#mudlet\0#evil", "MARK target nul", "must not contain a line break")

      -- the refusal quotes what it refused, so it has to show those characters
      -- rather than break its own line with them
      local _, err = sendIrc("#mudlet", "MARK before\r\nQUIT :injected-quit")
      assert.is_true(contains(err, "MARK before\\r\\nQUIT"), tostring(err))

      -- the rest of the ways a target can confuse the line protocol: a space or
      -- a tab makes the server read more parameters than were meant, a leading
      -- colon makes the whole rest of the line one trailing parameter, an empty
      -- name in a target list is not a name, and an empty target used to be
      -- swapped for the first configured channel
      refused("#mudlet #evil", "MARK spaced target", "holds no spaces")
      refused("#mudlet\t#evil", "MARK tabbed target", "holds no spaces")
      refused(":#mudlet", "MARK colon target", "must not start with a colon")
      refused("#mudlet,", "MARK empty name in the list", "empty name in its list")
      refused("", "MARK empty target", "no target given")

      -- nothing to send is not a send that succeeded
      refused("#mudlet", "", "no message given to send")

      -- the refusals come before the IRC client is created, so none of the
      -- above left this run with one - which is what the specs above rely on
      local ok, clientError = getIrcConnectedHost()
      assert.is_false(ok, "a refused sendIrc opened an IRC client")
      assert.equals("no client active", clientError)
    end)
  end)

  describe("openIRC", function()
    it("opens the IRC client window", function()
      pending("openIRC creates the profile's IRC dialog and nothing in the Lua API closes it again. "
        .. "From then on the getters answer out of the copy the dialog read when it was constructed - "
        .. "a setIrcNick() while it is open is not seen by getIrcNick() until restartIrc() - so the "
        .. "round trips above would stop working for the rest of the run, and the dialog dials the "
        .. "configured server and raises a window over the specs that follow")
    end)
  end)
end)

describe("getNetworkLatency", function()
  it("reports zero on a profile whose game socket has never been timed", function()
    -- The latency comes from a connected game socket - the operating system's
    -- round trip for it, or a command timed to the game's reply - and nothing
    -- ahead of this in the suite connects one, so the untouched value is what
    -- this reads, which is also what pins it to the right member. A meaningful
    -- reading needs a game server.
    local latency = getNetworkLatency()
    assert.is_number(latency)
    assert.equals(0, latency)
  end)
end)

-- The connected-but-unnegotiated state, which nothing else in the suite can
-- reach: it runs with --offline, so every other send guard is only ever checked
-- in its disconnected form. CI/telnet-fixture-server.py accepts the connection
-- and then stays silent, so no telnet option is ever negotiated.
describe("sending protocol data to a game server that has not negotiated", function()
  local telnetDir = os.getenv("MUDLET_TEST_TELNET_DIR")
  local fixtureRequired = os.getenv("MUDLET_TEST_REQUIRE_TELNET_FIXTURE")

  -- IAC SB MSDP MSDP_VAR "REPORT" MSDP_VAL "HEALTH" IAC SE, which is what
  -- sendMSDP("REPORT", "HEALTH") is defined to put on the wire.
  local SUBNEGOTIATION = "fffa45015245504f5254024845414c5448fff0"

  local function readFile(path)
    local handle = io.open(path, "r")
    if not handle then
      return nil
    end
    local contents = handle:read("*a")
    handle:close()
    return contents
  end

  -- The fixture writes its port only once it is accepting, and removes it on the
  -- way out, so a readable port file means it is up.
  local function serverPort()
    if not telnetDir then
      return nil
    end
    local raw = readFile(telnetDir .. "/port")
    return raw and tonumber(raw:match("%d+"))
  end

  local function serverUnavailable()
    local reason
    if not serverPort() then
      reason = "telnet fixture not running (run CI/telnet-fixture-server.py with MUDLET_TEST_TELNET_DIR set)"
    elseif type(yajl) ~= "table" then
      reason = "the yajl Lua module is unavailable, so the fixture's capture file cannot be read"
    else
      return false
    end
    if fixtureRequired then
      assert.is_true(false, "MUDLET_TEST_REQUIRE_TELNET_FIXTURE is set but " .. reason .. " (MUDLET_TEST_TELNET_DIR=" .. tostring(telnetDir) .. ")")
    end
    pending(reason)
    return true
  end

  local function capture()
    local raw = readFile(telnetDir .. "/capture.json")
    if not raw or raw == "" then
      return nil
    end
    local ok, decoded = pcall(yajl.to_value, raw)
    if not ok or type(decoded) ~= "table" then
      return nil
    end
    return decoded
  end

  local function connectionCount()
    local seen = capture()
    return seen and seen.connections or 0
  end

  local function wireHex()
    local seen = capture()
    return seen and seen.received
  end

  local function waitUntil(predicate, timeoutMs)
    local step = 20
    for _ = 1, math.ceil((timeoutMs or 5000) / step) do
      if predicate() then
        return true
      end
      pumpEvents(step)
    end
    return predicate()
  end

  local function connected()
    local _, _, isConnected = getConnectionInfo()
    return isConnected
  end

  -- The kernel completes the handshake from the listen backlog before the
  -- fixture calls accept(), so Mudlet can be connected and writing while the
  -- capture still holds the previous connection's bytes. accept() clears them
  -- and bumps the counter in one write, so a count past the one noted before
  -- connecting is what makes these bytes this connection's.
  local function sawSubnegotiation(before)
    local seen = capture()
    return seen ~= nil and seen.connections > before and contains(seen.received, SUBNEGOTIATION)
  end

  local msdpNegotiated, protocolHandler

  before_each(function()
    disconnect()
    waitUntil(function() return not connected() end, 2000)
    msdpNegotiated = false
    protocolHandler = registerAnonymousEventHandler("sysProtocolEnabled", function(_, protocol)
      if protocol == "MSDP" then
        msdpNegotiated = true
      end
    end)
  end)

  -- Leaving the socket open would hand the next spec file a connected profile,
  -- which several of them assume they do not have.
  after_each(function()
    killAnonymousEventHandler(protocolHandler)
    disconnect()
    assert.is_true(waitUntil(function() return not connected() end, 2000),
                   "the telnet fixture connection outlived the spec")
  end)

  it("puts the subnegotiation on the wire while MSDP is still unnegotiated", function()
    if serverUnavailable() then return end
    local before = connectionCount()
    connectToServer("127.0.0.1", serverPort())
    assert.is_true(waitUntil(connected, 5000), "never connected to the telnet fixture")

    local ok, err = sendMSDP("REPORT", "HEALTH")
    assert.is_true(ok, "sendMSDP refused a connected socket: " .. tostring(err))
    assert.is_true(waitUntil(function() return sawSubnegotiation(before) end, 2000),
                   "the MSDP subnegotiation never reached the wire, saw: " .. tostring(wireHex()))
    assert.is_false(msdpNegotiated, "the fixture negotiated MSDP, so this no longer covers the unnegotiated state")
  end)

  it("is usable from a sysConnectionEvent handler, which runs before negotiation", function()
    if serverUnavailable() then return end

    -- What a package's connect handler does: subscribe to the variables it
    -- wants. sysConnectionEvent is raised on TCP connect, before the server can
    -- offer MSDP.
    local ran, result, failure = false, nil, nil
    local handler = registerAnonymousEventHandler("sysConnectionEvent", function()
      result, failure = sendMSDP("REPORT", "HEALTH")
      ran = true
    end)
    finally(function() killAnonymousEventHandler(handler) end)

    local before = connectionCount()
    connectToServer("127.0.0.1", serverPort())
    assert.is_true(waitUntil(function() return ran end, 5000), "the sysConnectionEvent handler never ran")
    assert.is_true(result, "sendMSDP refused inside sysConnectionEvent: " .. tostring(failure))
    assert.is_true(waitUntil(function() return sawSubnegotiation(before) end, 2000),
                   "the MSDP subnegotiation never reached the wire, saw: " .. tostring(wireHex()))
    assert.is_false(msdpNegotiated, "the fixture negotiated MSDP, so this no longer covers the unnegotiated state")
  end)

  it("puts the bytes after a NUL given to sendSocket on the wire", function()
    if serverUnavailable() then return end
    local before = connectionCount()
    connectToServer("127.0.0.1", serverPort())
    assert.is_true(waitUntil(connected, 5000), "never connected to the telnet fixture")

    local ok, err = sendSocket("SendSocketNul\0Tail|")
    assert.is_true(ok, "sendSocket refused a connected socket: " .. tostring(err))
    local wanted = ("SendSocketNul\0Tail|"):gsub(".", function(c) return string.format("%02x", c:byte()) end)
    assert.is_true(waitUntil(function()
      local seen = capture()
      return seen ~= nil and seen.connections > before and contains(seen.received, wanted)
    end, 2000), "the bytes after the NUL never reached the wire, saw: " .. tostring(wireHex()))
  end)

  it("sends telnet code tokens unparsed when sendSocket's second argument is nil", function()
    if serverUnavailable() then return end
    local before = connectionCount()
    connectToServer("127.0.0.1", serverPort())
    assert.is_true(waitUntil(connected, 5000), "never connected to the telnet fixture")

    local ok, err = sendSocket("SendSocketNilRaw<SOH>|", nil)
    assert.is_true(ok, "sendSocket refused a connected socket: " .. tostring(err))
    local wanted = ("SendSocketNilRaw<SOH>|"):gsub(".", function(c) return string.format("%02x", c:byte()) end)
    assert.is_true(waitUntil(function()
      local seen = capture()
      return seen ~= nil and seen.connections > before and contains(seen.received, wanted)
    end, 2000), "the <SOH> token did not reach the wire as typed, saw: " .. tostring(wireHex()))
  end)

  local function hex(text)
    return (text:gsub(".", function(c) return string.format("%02x", c:byte()) end))
  end

  -- sendData() keeps its converters from one command to the next, so a change
  -- of encoding part way through a session must still reach the wire
  it("encodes each command sent in the server encoding in force at the time", function()
    if serverUnavailable() then return end
    local original = getServerEncoding()
    finally(function() setServerEncoding(original) end)
    local before = connectionCount()
    connectToServer("127.0.0.1", serverPort())
    assert.is_true(waitUntil(connected, 5000), "never connected to the telnet fixture")

    local privet = "\208\191\209\128\208\184\208\178\208\181\209\130"
    local expected = {
      {"UTF-8", "SendEncUtf8 ", privet},
      {"WINDOWS-1251", "SendEnc1251 ", "\239\240\232\226\229\242"},
      {"KOI8-R", "SendEncKoi8 ", "\208\210\201\215\197\212"},
      -- Mudlet's own CP437 codec, which marks what it cannot carry with '?' where ICU's uses a control byte
      {"CP437", "SendEnc437 ", "??????"},
      {"ASCII", "SendEncAscii ", privet},
      {"WINDOWS-1251", "SendEnc1251Again ", "\239\240\232\226\229\242"},
      {"UTF-8", "SendEncUtf8Again ", privet},
    }
    for _, case in ipairs(expected) do
      assert.is_true(setServerEncoding(case[1]))
      send(case[2] .. privet, false)
    end
    for _, case in ipairs(expected) do
      local wanted = hex(case[2] .. case[3])
      assert.is_true(waitUntil(function()
        local seen = capture()
        return seen ~= nil and seen.connections > before and contains(seen.received, wanted)
      end, 2000), case[1] .. " did not put " .. wanted .. " on the wire, saw: " .. tostring(wireHex()))
    end
  end)

  it("warns once about a command the encoding cannot carry, and again once the encoding is chosen anew", function()
    local original = getServerEncoding()
    finally(function() setServerEncoding(original) end)
    local hangul = "\237\149\156\234\181\173\236\150\180"
    local function warningsSince(mark)
      local count = 0
      for _, line in ipairs(getLines("main", mark, getLastLineNumber("main") + 1)) do
        if line:find("unlikely to understand it", 1, true) then
          count = count + 1
        end
      end
      return count
    end

    assert.is_true(setServerEncoding("UTF-8"))
    assert.is_true(setServerEncoding("WINDOWS-1251"))
    local mark = getLastLineNumber("main")
    send("SendWarnFirst " .. hangul, false)
    assert.equals(1, warningsSince(mark), "Hangul cannot be sent in WINDOWS-1251")
    send("SendWarnRepeat " .. hangul, false)
    send("n", false)
    assert.equals(1, warningsSince(mark), "the warning is only given once per encoding")

    -- coming back from ASCII is choosing the encoding anew, which re-arms the warning
    assert.is_true(setServerEncoding("ASCII"))
    assert.is_true(setServerEncoding("WINDOWS-1251"))
    mark = getLastLineNumber("main")
    send("n", false)
    assert.equals(0, warningsSince(mark), "a command WINDOWS-1251 can carry was warned about")
    send("SendWarnAgain " .. hangul, false)
    assert.equals(1, warningsSince(mark), "the re-armed warning was not given")
  end)

  -- The profile is written before the connection is started, so it can be read
  -- back straight away. after_each closes the connection.
  --
  -- Starts from no saved address at all, so that the specs above, which connect
  -- to the fixture without saving, cannot have left its address behind to make
  -- these pass (or fail) for a reason of their own.
  local function clearSavedAddress(port)
    local directory = getMudletHomeDir()
    os.remove(directory .. "/url")
    os.remove(directory .. "/port")
    local host, storedPort = storedProfileAddress()
    assert.is_false(host == "127.0.0.1" and storedPort == tostring(port),
                    "the profile still reports the fixture's address, so this proves nothing")
  end

  it("saves the host and port to the profile when asked to", function()
    if serverUnavailable() then return end
    local port = serverPort()
    finally(preserveProfileAddress())
    clearSavedAddress(port)

    assert.is_true(connectToServer("127.0.0.1", port, true))
    local host, storedPort = storedProfileAddress()
    assert.equals("127.0.0.1", host)
    assert.equals(tostring(port), storedPort)
  end)

  it("leaves the profile alone when the save flag is false or left out", function()
    if serverUnavailable() then return end
    local port = serverPort()
    finally(preserveProfileAddress())
    clearSavedAddress(port)
    local hostBefore, portBefore = storedProfileAddress()

    assert.is_true(connectToServer("127.0.0.1", port, false))
    local host, storedPort = storedProfileAddress()
    assert.equals(hostBefore, host)
    assert.equals(portBefore, storedPort)

    disconnect()
    assert.is_true(waitUntil(function() return not connected() end, 2000))
    assert.is_true(connectToServer("127.0.0.1", port))
    host, storedPort = storedProfileAddress()
    assert.equals(hostBefore, host)
    assert.equals(portBefore, storedPort)
  end)

  it("accepts a string second argument to sendGMCP and sendATCP before the enabled check", function()
    if serverUnavailable() then return end
    connectToServer("127.0.0.1", serverPort())
    assert.is_true(waitUntil(connected, 5000), "never connected to the telnet fixture")

    local gmcp, gmcpErr = sendGMCP("Core.Supports.Set", "[\"Char 1\"]")
    assert.is_nil(gmcp)
    assert.is_true(contains(gmcpErr, "GMCP is not currently enabled"), tostring(gmcpErr))

    local atcp, atcpErr = sendATCP("Char.Login", "name password")
    assert.is_nil(atcp)
    assert.is_true(contains(atcpErr, "ATCP is not currently enabled"), tostring(atcpErr))
  end)

  -- sendGMCP and sendATCP keep the check sendMSDP does without: theirs has been
  -- there since 2018 and packages are written around it.
  it("still refuses sendGMCP and sendATCP, whose enabled-checks are wanted", function()
    if serverUnavailable() then return end
    connectToServer("127.0.0.1", serverPort())
    assert.is_true(waitUntil(connected, 5000), "never connected to the telnet fixture")

    local gmcp, gmcpErr = sendGMCP("Core.Hello")
    assert.is_nil(gmcp)
    assert.is_true(contains(gmcpErr, "GMCP is not currently enabled"), tostring(gmcpErr))

    local atcp, atcpErr = sendATCP("Core.Hello")
    assert.is_nil(atcp)
    assert.is_true(contains(atcpErr, "ATCP is not currently enabled"), tostring(atcpErr))
  end)

  it("still names a disconnect the user's when a sysDisconnectionEvent handler reconnects", function()
    if serverUnavailable() then return end
    connectToServer("127.0.0.1", serverPort())
    assert.is_true(waitUntil(connected, 5000), "never connected to the telnet fixture")

    local reconnected = false
    local handler
    handler = registerAnonymousEventHandler("sysDisconnectionEvent", function()
      killAnonymousEventHandler(handler)
      reconnected = true
      reconnect()
    end)
    finally(function() killAnonymousEventHandler(handler) end)

    local mark = getLastLineNumber("main")
    disconnect()
    assert.is_true(waitUntil(function() return reconnected end, 5000), "sysDisconnectionEvent never fired")
    local function linesSince()
      return table.concat(getLines("main", mark, getLastLineNumber("main") + 1), "\n")
    end
    -- Mudlet Web says "User Disconnected"
    local function reportedAsTheUsers()
      local lines = linesSince()
      return contains(lines, "Disconnected, as requested") or contains(lines, "User Disconnected")
    end
    assert.is_true(waitUntil(reportedAsTheUsers, 2000),
                   "the disconnect was not reported as the user's, saw: " .. linesSince())
  end)

  it("reports how long the connection lasted when a sysDisconnectionEvent handler reconnects", function()
    if serverUnavailable() then return end
    connectToServer("127.0.0.1", serverPort())
    assert.is_true(waitUntil(connected, 5000), "never connected to the telnet fixture")
    local lasted = 400
    pumpEvents(lasted)

    local reconnected = false
    local handler
    handler = registerAnonymousEventHandler("sysDisconnectionEvent", function()
      killAnonymousEventHandler(handler)
      reconnected = true
      reconnect()
    end)
    finally(function() killAnonymousEventHandler(handler) end)

    local mark = getLastLineNumber("main")
    disconnect()
    assert.is_true(waitUntil(function() return reconnected end, 5000), "sysDisconnectionEvent never fired")
    local function linesSince()
      return table.concat(getLines("main", mark, getLastLineNumber("main") + 1), "\n")
    end
    local function reportedTime()
      local hours, minutes, seconds, ms = linesSince():match("Connection time: (%d+):(%d+):(%d+)%.(%d+)")
      return hours and ((tonumber(hours) * 60 + tonumber(minutes)) * 60 + tonumber(seconds)) * 1000 + tonumber(ms)
    end
    assert.is_true(waitUntil(function() return reportedTime() ~= nil end, 2000),
                   "no connection time was reported, saw: " .. linesSince())
    assert.is_true(reportedTime() >= lasted,
                   "the connection lasted at least " .. lasted .. "ms, saw: " .. linesSince())
  end)

  -- The socket's error is left from whatever ended an earlier connection, and the one reconnect() drops is young
  it("names a live connection that reconnect() drops the user's, not the game's", function()
    if serverUnavailable() then return end
    connectToServer("127.0.0.1", serverPort())
    assert.is_true(waitUntil(connected, 5000), "never connected to the telnet fixture")

    local mark = getLastLineNumber("main")
    reconnect()
    assert.is_true(waitUntil(connected, 5000), "reconnect() never connected again")
    local lines = table.concat(getLines("main", mark, getLastLineNumber("main") + 1), "\n")
    -- Mudlet Web says "User Disconnected"
    assert.is_true(contains(lines, "Disconnected, as requested") or contains(lines, "User Disconnected"), lines)
    assert.is_false(contains(lines, "rejected by server"), lines)
  end)

  it("still names a connection reconnect() drops the user's when a sysDisconnectionEvent handler reconnects too", function()
    if serverUnavailable() then return end
    connectToServer("127.0.0.1", serverPort())
    assert.is_true(waitUntil(connected, 5000), "never connected to the telnet fixture")

    local handler
    handler = registerAnonymousEventHandler("sysDisconnectionEvent", function()
      killAnonymousEventHandler(handler)
      reconnect()
    end)
    finally(function() killAnonymousEventHandler(handler) end)

    local mark = getLastLineNumber("main")
    reconnect()
    assert.is_true(waitUntil(connected, 5000), "reconnect() never connected again")
    local lines = table.concat(getLines("main", mark, getLastLineNumber("main") + 1), "\n")
    -- Mudlet Web says "User Disconnected"
    assert.is_true(contains(lines, "Disconnected, as requested") or contains(lines, "User Disconnected"), lines)
    assert.is_false(contains(lines, "rejected by server"), lines)
  end)
end)

-- A chat connection belongs to the profile whose server made it and must close
-- with that profile, or it reads the far end's next message into a profile
-- that is gone. Lua cannot start a chat server (mmcp.startServer is not
-- registered), so a second profile auto-starts one from its saved settings and
-- this one calls it.
describe("MMCP chat with a profile that closes", function()
  local name = "mudlet-spec-mmcp-closing"
  local peerName = "SpecClosingPeer"
  local profileDirectory = getMudletHomeDir():match("^(.*)[/\\]") .. "/" .. name
  -- written into the profile this spec makes, so a profile of the same name
  -- that it did not make is never deleted
  local fixtureMarker = profileDirectory .. "/mudlet-spec-fixture"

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

  local function loaded()
    local entry = getProfiles()[name]
    return entry ~= nil and entry.loaded
  end

  local function waitUntil(predicate)
    for _ = 1, 100 do
      if predicate() then
        return true
      end
      pumpEvents(50)
    end
    return predicate()
  end

  local function peerConnected()
    for _, client in ipairs(mmcp.getClientList() or {}) do
      if client.name == peerName then
        return true
      end
    end
    return false
  end

  it("should hang up its calls when the profile running the server closes", function()
    if not os.getenv("MUDLET_TEST_MODE") then
      pending("waiting for the chat traffic needs pumpEvents(), which is refused outside MUDLET_TEST_MODE")
      return
    end
    if lfs.attributes(fixtureMarker) then
      removeTree(profileDirectory)
    end
    assert.is_nil(lfs.attributes(profileDirectory), "a profile named " .. name .. " already exists and is not this spec's to delete")
    finally(function()
      if peerConnected() then
        mmcp.disconnect(peerName)
        waitUntil(function() return not peerConnected() end)
      end
      if loaded() then
        closeProfile(name)
        waitUntil(function() return not loaded() end)
      end
      if lfs.attributes(fixtureMarker) then
        removeTree(profileDirectory)
      end
    end)

    -- a port of its own, so a server left over from another run is not called;
    -- math.random is unseeded here and would give every run the same one;
    -- and under 32768, where Linux's ephemeral range starts, as a port lent to an outgoing socket cannot be listened on
    local port = 20000 + os.time() % 12000
    lfs.mkdir(profileDirectory)
    io.open(fixtureMarker, "w"):close()
    lfs.mkdir(profileDirectory .. "/current")
    local file = io.open(profileDirectory .. "/current/2026-01-01#00-00-00.xml", "w")
    file:write(string.format([[<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE MudletPackage>
<MudletPackage version="1.001">
  <HostPackage>
    <Host>
      <name>%s</name>
      <MMCP chatName="%s" chatPort="%d" chatPrefix="" autostartServer="yes" allowPeekRequests="no" prefixEmotes="no" chatMessageNewline="no" autoAcceptCalls="yes" snoopInMain="no"/>
    </Host>
  </HostPackage>
</MudletPackage>
]], name, peerName, port))
    file:close()

    assert.is_true(loadProfile(name, true))
    assert.is_true(mmcp.call("127.0.0.1", port))
    assert.is_true(waitUntil(peerConnected), "the other profile's chat server did not accept the call")

    assert.is_true(closeProfile(name))
    assert.is_true(waitUntil(function() return not loaded() end))
    -- an end left open by the closed profile would read this into freed memory
    mmcp.chatAll("are you still there?")
    assert.is_true(waitUntil(function() return not peerConnected() end), "the closed profile's end of the call was left open")
  end)
end)

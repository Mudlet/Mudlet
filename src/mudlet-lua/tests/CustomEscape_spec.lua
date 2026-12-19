-- setCustomEscapeDelimiters() and clearCustomEscapeDelimiters() register
-- profile-scoped in-band escape sequence delimiters and dispatch parsed
-- non-visual payloads via sysCustomEscapeReceived.
describe("Tests custom in-band escape delimiter hooks", function()
  local received = {}
  local handlerId
  local mark

  local function findRecentLine(needle)
    local lastLine = getLastLineNumber("main")
    local lines = getLines("main", mark, lastLine + 1)
    for i = #lines, 1, -1 do
      if lines[i]:find(needle, 1, true) then
        return lines[i]
      end
    end
    return nil
  end

  local function feed(data)
    local ok, msg = feedTelnet(data)
    assert.is_true(ok, "feedTelnet failed: " .. tostring(msg))
  end

  before_each(function()
    mark = getLastLineNumber("main")
    received = {}
    clearCustomEscapeDelimiters()
    handlerId = registerAnonymousEventHandler("sysCustomEscapeReceived", function(eventName, code, arg, body)
      received[#received + 1] = { eventName = eventName, code = code, arg = arg, body = body }
    end)
  end)

  after_each(function()
    if handlerId then
      killAnonymousEventHandler(handlerId)
      handlerId = nil
    end
    clearCustomEscapeDelimiters()
  end)

  it("validates delimiter and visualCodes arguments", function()
    assert.are.same({ nil, "openSeq must be a string" }, { setCustomEscapeDelimiters(nil, "\27>") })
    assert.are.same({ nil, "closeSeq must be a string" }, { setCustomEscapeDelimiters("\27<", nil) })
    assert.are.same({ nil, "openSeq and closeSeq must not be empty" }, { setCustomEscapeDelimiters("", "\27>") })
    assert.are.same({ nil, "openSeq and closeSeq must not be empty" }, { setCustomEscapeDelimiters("\27<", "") })
    assert.are.same({ nil, "argSep must be a string or nil" }, { setCustomEscapeDelimiters("\27<", "\27>", true) })
    assert.are.same({ nil, "visualCodes must be a table or nil" }, { setCustomEscapeDelimiters("\27<", "\27>", "\27|", "bad") })
    assert.are.same({ nil, "visualCodes entries must be strings or nil" }, { setCustomEscapeDelimiters("\27<", "\27>", "\27|", { fg = {} }) })
    assert.are.same({ nil, "visualCodes.inlineCodes must be a table or nil" }, { setCustomEscapeDelimiters("\27<", "\27>", "\27|", { inlineCodes = "30" }) })
    assert.are.same({ nil, "visualCodes.inlineCodes entries must be strings" }, { setCustomEscapeDelimiters("\27<", "\27>", "\27|", { inlineCodes = { {} } }) })
  end)

  it("raises sysCustomEscapeReceived with code, arg, and body and respects inlineCodes", function()
    setCustomEscapeDelimiters("\27<", "\27>", "\27|", {
      reset = "00",
      fg = "20",
      inlineCodes = { "30" },
    })

    feed("CustomEscapeProbe1 \27<10chan_chat\27|\27<20FF0000\27|Alert\27>20\27>10\27<30cmd\27|Link\27>30!\r\n")

    assert.are.equal(2, #received)
    assert.are.same({
      eventName = "sysCustomEscapeReceived",
      code = "10",
      arg = "chan_chat",
      body = "#FF0000Alert#c0c0c0",
    }, received[1])
    assert.are.same({
      eventName = "sysCustomEscapeReceived",
      code = "30",
      arg = "cmd",
      body = "Link",
    }, received[2])

    assert.are.equal("CustomEscapeProbe1 Link!", findRecentLine("CustomEscapeProbe1"))
  end)

  it("resets stale open frames on clearCustomEscapeDelimiters", function()
    setCustomEscapeDelimiters("\27<", "\27>", "\27|")
    feed("\27<50incomplete\r\n")
    clearCustomEscapeDelimiters()
    setCustomEscapeDelimiters("\27<", "\27>", "\27|")
    feed("CustomEscapeProbe2 visible\r\n")

    assert.are.equal("CustomEscapeProbe2 visible", findRecentLine("CustomEscapeProbe2"))
  end)
end)

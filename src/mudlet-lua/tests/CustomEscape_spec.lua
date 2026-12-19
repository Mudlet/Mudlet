-- setCustomEscapeDelimiters() and clearCustomEscapeDelimiters() register
-- profile-scoped in-band escape sequence delimiters and dispatch parsed
-- non-visual payloads via sysCustomEscapeReceived.
describe("Tests custom in-band escape delimiter hooks", function()
  local received = {}
  local handlerId

  before_each(function()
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
    assert.has_error(function() setCustomEscapeDelimiters(nil, "\27>") end)
    assert.has_error(function() setCustomEscapeDelimiters("\27<", nil) end)
    assert.has_error(function() setCustomEscapeDelimiters("", "\27>") end)
    assert.has_error(function() setCustomEscapeDelimiters("\27<", "") end)
    assert.has_error(function() setCustomEscapeDelimiters("\27<", "\27>", true) end)
    assert.has_error(function() setCustomEscapeDelimiters("\27<", "\27>", "\27|", "bad") end)
    assert.has_error(function() setCustomEscapeDelimiters("\27<", "\27>", "\27|", { fg = {} }) end)
    assert.has_error(function() setCustomEscapeDelimiters("\27<", "\27>", "\27|", { inlineCodes = "30" }) end)
    assert.has_error(function() setCustomEscapeDelimiters("\27<", "\27>", "\27|", { inlineCodes = { {} } }) end)
  end)

  it("raises sysCustomEscapeReceived with code, arg, and body and respects inlineCodes", function()
    setCustomEscapeDelimiters("\27<", "\27>", "\27|", {
      reset = "00",
      fg = "20",
      inlineCodes = { "30" },
    })

    receive("Hello \27<10chan_chat\27|\27<20FF0000\27|Alert\27>20\27>10\27<30cmd\27|Link\27>30!\n")

    assert.are.equal(2, #received)
    assert.are.same({
      eventName = "sysCustomEscapeReceived",
      code = "10",
      arg = "chan_chat",
      body = "#FF0000Alert",
    }, received[1])
    assert.are.same({
      eventName = "sysCustomEscapeReceived",
      code = "30",
      arg = "cmd",
      body = "Link",
    }, received[2])

    local lastLine = getLines(getLastLineNumber(), getLastLineNumber())[1]
    assert.are.equal("Hello Link!", lastLine)
  end)

  it("resets stale open frames on clearCustomEscapeDelimiters", function()
    setCustomEscapeDelimiters("\27<", "\27>", "\27|")
    receive("\27<50incomplete")
    clearCustomEscapeDelimiters()
    setCustomEscapeDelimiters("\27<", "\27>", "\27|")
    receive("Visible line\n")

    local lastLine = getLines(getLastLineNumber(), getLastLineNumber())[1]
    assert.are.equal("Visible line", lastLine)
  end)
end)

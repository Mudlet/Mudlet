-- Specs for the media and text-to-speech Lua APIs.
--
-- Both families were previously homed in other domain spec files: the media
-- contracts in Networking_spec.lua and the text-to-speech ones in
-- Miscallaneous_spec.lua. They live here now so the audio side of the API has
-- one home.
--
-- The contract specs check what is deterministic without any backend at all:
-- argument validation and the nil+message / hard-error shapes. The effect specs
-- need a backend, so they play a WAV these specs generate into the profile's
-- media directory and drive Qt's mock speech engine, and they skip cleanly
-- where neither is available. Nothing here mocks a real API function.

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

describe("Media playback functions validate their parameters", function()
  -- None of these reach playMedia()/stopMedia() on a real file, so no playback
  -- is started: each returns before the media engine is touched.
  describe("playSoundFile", function()
    it("raises a Lua error when called with no arguments", function()
      assertArgError(function() playSoundFile() end, "playSoundFile: need at least one argument")
    end)

    it("raises a Lua error when the table form has no name", function()
      assert.has_error(function() playSoundFile({}) end)
    end)

    it("raises a Lua error for a negative fadein in the table form", function()
      assert.has_error(function() playSoundFile({name = "x.wav", fadein = -1}) end)
    end)

    it("raises a Lua error naming the field for a negative fadeout, start or finish in the table form", function()
      assertArgError(function() playSoundFile({name = "x.wav", fadeout = -1}) end, "playSoundFile: bad argument range for fadeout")
      assertArgError(function() playSoundFile({name = "x.wav", start = -1}) end, "playSoundFile: bad argument range for start")
      assertArgError(function() playSoundFile({name = "x.wav", finish = -1}) end, "playSoundFile: bad argument range for finish")
    end)

    it("returns nil when the ordered form supplies no filename", function()
      local ok, err = playSoundFile(nil)
      assert.is_nil(ok)
      assert.is_true(contains(err, "missing argument 1"))
    end)
  end)

  describe("playMusicFile", function()
    it("raises a Lua error when called with no arguments", function()
      assertArgError(function() playMusicFile() end, "playMusicFile: need at least one argument")
    end)

    it("raises a Lua error when the table form has no name", function()
      assert.has_error(function() playMusicFile({}) end)
    end)

    it("raises a Lua error for a negative fadeout in the table form", function()
      assert.has_error(function() playMusicFile({name = "x.mp3", fadeout = -5}) end)
    end)

    it("raises a Lua error naming the field for a negative fadein, start or finish in the table form", function()
      assertArgError(function() playMusicFile({name = "x.mp3", fadein = -1}) end, "playMusicFile: bad argument range for fadein")
      assertArgError(function() playMusicFile({name = "x.mp3", start = -1}) end, "playMusicFile: bad argument range for start")
      assertArgError(function() playMusicFile({name = "x.mp3", finish = -1}) end, "playMusicFile: bad argument range for finish")
    end)

    it("raises a clean, non-doubled error when continue is not a boolean", function()
      -- Regression #9547 (same defect class): the field publicName must not carry
      -- "must be boolean", which errorArgumentType would then double.
      local ok, err = pcall(function() playMusicFile({name = "x.mp3", continue = "yes"}) end)
      assert.is_false(ok)
      assert.is_true(contains(err, "value for continue as boolean expected, got string!"), tostring(err))
      assert.is_false(contains(err, "must be boolean"), tostring(err))
    end)
  end)

  describe("playVideoFile", function()
    -- playVideoFileAsTableArgument shared the identical doubled-message defect on
    -- its continue/stream/close boolean fields (#9547 defect class).
    it("raises a clean, non-doubled error when continue is not a boolean", function()
      local ok, err = pcall(function() playVideoFile({name = "x.mp4", continue = "yes"}) end)
      assert.is_false(ok)
      assert.is_true(contains(err, "value for continue as boolean expected, got string!"), tostring(err))
      assert.is_false(contains(err, "must be boolean"), tostring(err))
    end)

    it("raises a clean, non-doubled error when stream is not a boolean", function()
      local ok, err = pcall(function() playVideoFile({name = "x.mp4", stream = "yes"}) end)
      assert.is_false(ok)
      assert.is_true(contains(err, "value for stream as boolean expected, got string!"), tostring(err))
      assert.is_false(contains(err, "must be boolean"), tostring(err))
    end)

    it("raises a clean, non-doubled error when close is not a boolean", function()
      local ok, err = pcall(function() playVideoFile({name = "x.mp4", close = "yes"}) end)
      assert.is_false(ok)
      assert.is_true(contains(err, "value for close as boolean expected, got string!"), tostring(err))
      assert.is_false(contains(err, "must be boolean"), tostring(err))
    end)

    it("raises a Lua error when the table form has no name", function()
      assertArgError(function() playVideoFile({key = "k"}) end, "playVideoFile: missing name")
    end)

    it("raises a Lua error naming the field for a negative start or finish in the table form", function()
      assertArgError(function() playVideoFile({name = "x.mp4", start = -1}) end, "playVideoFile: bad argument range for start")
      assertArgError(function() playVideoFile({name = "x.mp4", finish = -1}) end, "playVideoFile: bad argument range for finish")
    end)

    it("raises a Lua error when a numeric field in the table form is not a number", function()
      assertArgError(function() playVideoFile({name = "x.mp4", volume = "loud"}) end, "value for volume as number expected, got string!")
      assertArgError(function() playVideoFile({name = "x.mp4", loops = {}}) end, "value for loops as number expected, got table!")
    end)

    -- After the arguments are checked, so a mistake in them still raises
    it("says so when there is no main window to play a video in", function()
      -- getMousePosition() has no answer only when there is no main window
      if getMousePosition() then
        pending("there is a main window")
      end
      local played, err = playVideoFile({name = "x.mp4"})
      assert.is_nil(played)
      assert.are.equal("the profile has no main window", err)
    end)
  end)

  describe("getPlayingSounds", function()
    it("raises a clean, non-doubled error when priority is not an integer", function()
      -- Regression #9547 (same defect class): "value for priority must be integer"
      -- doubled into "must be integer as number expected".
      local ok, err = pcall(function() getPlayingSounds({priority = "high"}) end)
      assert.is_false(ok)
      assert.is_true(contains(err, "value for priority as number expected, got string!"), tostring(err))
      assert.is_false(contains(err, "must be integer"), tostring(err))
    end)
  end)

  describe("pauseSounds", function()
    it("raises a Lua error when the single argument is not a table", function()
      assertArgError(function() pauseSounds(5) end, "pauseSounds: needs to be a table")
    end)
  end)

  describe("pauseMusic", function()
    it("raises a Lua error when the single argument is not a table", function()
      assertArgError(function() pauseMusic("all") end, "pauseMusic: needs to be a table")
    end)
  end)

  describe("stopSounds", function()
    it("returns true when stopping everything with no arguments", function()
      assert.is_true(stopSounds())
      assert.equals(0, #getPlayingSounds())
    end)

    it("raises a Lua error for a negative fadeout in the table form", function()
      assert.has_error(function() stopSounds({fadeout = -1}) end)
    end)

    it("raises a clean, non-doubled error when priority is not an integer", function()
      -- Regression #9547 (same defect class, adjacent field in this very parser):
      -- "value for priority must be integer" doubled the type constraint.
      local ok, err = pcall(function() stopSounds({priority = "high"}) end)
      assert.is_false(ok)
      assert.is_true(contains(err, "value for priority as number expected, got string!"), tostring(err))
      assert.is_false(contains(err, "must be integer"), tostring(err))
    end)

    it("raises a clean, non-doubled error when fadeaway is not a boolean", function()
      -- Regression #9547: the message must not double "boolean" (the field's
      -- publicName previously carried "must be boolean" while the type validator
      -- also appended "as boolean expected"). It is reported like the sibling
      -- table-field validations in this parser (fadeout, name, key).
      local ok, err = pcall(function() stopSounds({fadeaway = "yes"}) end)
      assert.is_false(ok)
      assert.is_true(contains(err, "value for fadeaway as boolean expected, got string!"), tostring(err))
      assert.is_false(contains(err, "must be boolean"), tostring(err))
    end)
  end)

  -- stopMusic and stopVideos parse the same table shape and shared the identical
  -- doubled-"boolean" fadeaway defect fixed for stopSounds (#9547).
  describe("stopMusic", function()
    it("raises a clean, non-doubled error when fadeaway is not a boolean", function()
      local ok, err = pcall(function() stopMusic({fadeaway = "yes"}) end)
      assert.is_false(ok)
      assert.is_true(contains(err, "value for fadeaway as boolean expected, got string!"), tostring(err))
      assert.is_false(contains(err, "must be boolean"), tostring(err))
    end)
  end)

  describe("stopVideos", function()
    it("raises a clean, non-doubled error when fadeaway is not a boolean", function()
      local ok, err = pcall(function() stopVideos({fadeaway = "yes"}) end)
      assert.is_false(ok)
      assert.is_true(contains(err, "value for fadeaway as boolean expected, got string!"), tostring(err))
      assert.is_false(contains(err, "must be boolean"), tostring(err))
    end)
  end)
end)

describe("Media load functions validate their parameters", function()
  -- loadMusicFile/loadSoundFile/loadVideoFile are one preload request behind
  -- three names: they share a pair of parsers, each call stamping its own media
  -- type on the request, and loadVideoFile takes the table form only. Nothing
  -- here names a file that exists, so no preload gets as far as the media
  -- engine.
  it("each raises a Lua error when called with no arguments", function()
    assertArgError(function() loadMusicFile() end, "loadMusicFile: need at least one argument")
    assertArgError(function() loadSoundFile() end, "loadSoundFile: need at least one argument")
    assertArgError(function() loadVideoFile() end, "loadVideoFile: need at least one argument")
  end)

  it("loadVideoFile raises a Lua error when its argument is not a table", function()
    -- the video calls take the table form only
    assertArgError(function() loadVideoFile("busted-media-absent.mkv") end, "loadVideoFile: needs to be a table")
  end)

  it("the ordered form returns nil when it is given no file name", function()
    local ok, err = loadSoundFile(nil)
    assert.is_nil(ok)
    assert.is_true(contains(err, "missing argument 1"), tostring(err))

    ok, err = loadMusicFile("")
    assert.is_nil(ok)
    assert.is_true(contains(err, "missing argument 1"), tostring(err))
  end)

  it("the table form raises a Lua error naming the load that was called", function()
    -- the three share one table parser, so each has to name its own caller
    assertArgError(function() loadSoundFile({}) end, "loadSoundFile: missing name")
    assertArgError(function() loadMusicFile({}) end, "loadMusicFile: missing name")
    assertArgError(function() loadVideoFile({}) end, "loadVideoFile: missing name")
  end)

  it("the ordered form raises a Lua error when the url is not a string", function()
    assertArgError(function() loadSoundFile("busted-media-absent.wav", {}) end, "url as string expected, got table!")
  end)

  it("the table form raises a Lua error for a wrongly typed name or url", function()
    assertArgError(function() loadMusicFile({name = {}}) end, "value for name as string expected, got table!")
    assertArgError(function() loadMusicFile({name = "busted-media-absent.mp3", url = {}}) end, "value for url as string expected, got table!")
  end)
end)

describe("Media query and stop functions validate their parameters", function()
  -- The video calls, the pause calls and the paused-media queries take a table
  -- and nothing else; the sound and music queries and stops take either form.
  -- pauseSounds and pauseMusic have this same refusal checked above
  local tableOnly = {
    "getPlayingVideos", "getPausedSounds", "getPausedMusic", "getPausedVideos",
    "pauseVideos", "stopVideos",
  }

  for _, fnName in ipairs(tableOnly) do
    it(fnName .. " raises a Lua error when its argument is not a table", function()
      assertArgError(function() _G[fnName](5) end, fnName .. ": needs to be a table")
    end)
  end

  it("the ordered query forms raise a Lua error for a wrongly typed filter", function()
    assertArgError(function() getPlayingSounds("busted-media-absent.wav", {}) end, "key as string expected, got table!")
    assertArgError(function() getPlayingSounds("busted-media-absent.wav", "k", {}) end, "tag as string expected, got table!")
    assertArgError(function() getPlayingSounds("busted-media-absent.wav", "k", "t", "loud") end, "priority as number expected, got string!")
    assertArgError(function() getPlayingMusic("busted-media-absent.mp3", {}) end, "key as string expected, got table!")
  end)

  it("the table query forms raise a Lua error for a wrongly typed filter", function()
    assertArgError(function() getPlayingMusic({name = {}}) end, "value for name as string expected, got table!")
    assertArgError(function() getPausedSounds({key = {}}) end, "value for key as string expected, got table!")
    assertArgError(function() getPausedMusic({tag = {}}) end, "value for tag as string expected, got table!")
    assertArgError(function() getPausedVideos({name = {}}) end, "value for name as string expected, got table!")
    assertArgError(function() getPlayingVideos({key = {}}) end, "value for key as string expected, got table!")
  end)

  it("the ordered stop forms raise a Lua error for a wrongly typed argument", function()
    assertArgError(function() stopSounds("busted-media-absent.wav", "k", "t", "loud") end, "priority as number expected, got string!")
    assertArgError(function() stopSounds("busted-media-absent.wav", "k", "t", 10, "yes") end, "fadeaway as boolean expected, got string!")
    assertArgError(function() stopMusic("busted-media-absent.mp3", "k", "t", "yes") end, "fadeaway as boolean expected, got string!")
    assertArgError(function() stopMusic("busted-media-absent.mp3", "k", "t", true, -1) end, "bad argument range for fadeout")
  end)

  it("the table pause and stop forms raise a Lua error for a wrongly typed filter", function()
    assertArgError(function() pauseSounds({name = {}}) end, "value for name as string expected, got table!")
    assertArgError(function() pauseMusic({key = {}}) end, "value for key as string expected, got table!")
    assertArgError(function() pauseVideos({tag = {}}) end, "value for tag as string expected, got table!")
    assertArgError(function() stopVideos({name = {}}) end, "value for name as string expected, got table!")
  end)

  it("the ordered play forms raise a Lua error for a wrongly typed argument", function()
    assertArgError(function() playMusicFile("busted-media-absent.mp3", {}) end, "volume as number expected, got table!")
    assertArgError(function() playMusicFile("busted-media-absent.mp3", 50, 0, 0, 0, 1, {}) end, "key as string expected, got table!")
    assertArgError(function() playSoundFile("busted-media-absent.wav", 50, 0, 0, 0, 1, "k", {}) end, "tag as string expected, got table!")
  end)

  it("a numeric key in a table argument does not stop the rest of it being read", function()
    -- Reading a numeric key with lua_tostring() converts it in place, and the
    -- step of the iteration that follows then refuses the key it is handed, so
    -- every table parser reads its keys from a copy. Lua walks a table's array
    -- part first, which puts the numeric key ahead of the named ones here.
    assert.is_true(playSoundFile({[1] = "junk", name = "busted-media-absent.wav"}))
    assert.is_true(stopSounds({[1] = "junk", key = "busted-media-no-such-key"}))
    assert.is_table(getPlayingMusic({[1] = "junk", name = "busted-media-absent.mp3"}))
    assert.is_table(getPausedVideos({[1] = "junk", key = "busted-media-no-such-key"}))
  end)

  it("the ordered play forms refuse a negative fade, start or finish and name the call", function()
    -- #9785: the music parser's four range messages all named playSoundFile
    -- name[,volume][,fadein][,fadeout][,start][,loops][,key][,tag][,continue][,url][,finish]
    assertArgError(function() playMusicFile("busted-media-absent.mp3", 50, -1) end, "playMusicFile: bad argument range for fadein")
    assertArgError(function() playMusicFile("busted-media-absent.mp3", 50, 0, -1) end, "playMusicFile: bad argument range for fadeout")
    assertArgError(function() playMusicFile("busted-media-absent.mp3", 50, 0, 0, -1) end, "playMusicFile: bad argument range for start")
    assertArgError(function() playMusicFile("busted-media-absent.mp3", 50, 0, 0, 0, 1, "k", "t", false, nil, -1) end, "playMusicFile: bad argument range for finish")
    assertArgError(function() playSoundFile("busted-media-absent.wav", 50, 0, -1) end, "playSoundFile: bad argument range for fadeout")
  end)

  it("the ordered play forms refuse a wrongly typed priority or url and a negative finish", function()
    -- the tail of the ordered forms, past the arguments every other spec stops at
    assertArgError(function() playSoundFile("busted-media-absent.wav", 50, 0, 0, 0, 1, "k", "t", "loud") end, "priority as number expected, got string!")
    assertArgError(function() playSoundFile("busted-media-absent.wav", 50, 0, 0, 0, 1, "k", "t", 50, {}) end, "url as string expected, got table!")
    assertArgError(function() playSoundFile("busted-media-absent.wav", 50, 0, 0, 0, 1, "k", "t", 50, "http://127.0.0.1:1/media", -1) end, "playSoundFile: bad argument range for finish")
    assertArgError(function() playMusicFile("busted-media-absent.mp3", 50, 0, 0, 0, 1, "k", "t", false, {}) end, "url as string expected, got table!")
  end)

  it("every query returns an empty table while nothing is playing", function()
    -- with everything stopped, each of the six queries answers with a table
    -- rather than with nil or a false-plus-message pair
    assert.is_true(stopSounds())
    assert.is_true(stopMusic())
    assert.is_true(stopVideos())

    for _, query in ipairs({getPlayingSounds, getPlayingMusic, getPlayingVideos, getPausedSounds, getPausedMusic, getPausedVideos}) do
      local result = query()
      assert.is_table(result)
      assert.equals(0, #result)
      -- and the same with a filter that matches nothing
      assert.same({}, query({key = "busted-media-no-such-key"}))
    end
  end)
end)

describe("Media functions refuse a wrongly typed value in every position", function()
  -- The specs above spot-check a few arguments each. Every parser here checks
  -- each position and field on its own, so the exhaustive pass is cheap: each
  -- call below is refused before the media engine is touched, and the message
  -- has to name the position or field that was wrong - a check that went
  -- missing would let the call through, and one that named the wrong field
  -- would be caught by the substring.
  local wrongValue = {string = true, number = "busted", boolean = "busted"}
  local gotType = {string = "boolean", number = "string", boolean = "string"}

  -- ordered forms: the arguments by position, as name = expected type
  local ordered = {
    playSoundFile = {"string", "number", "number", "number", "number", "number", "string", "string", "number", "string", "number",
      names = {"name", "volume", "fadein", "fadeout", "start", "loops", "key", "tag", "priority", "url", "finish"}},
    playMusicFile = {"string", "number", "number", "number", "number", "number", "string", "string", "boolean", "string", "number",
      names = {"name", "volume", "fadein", "fadeout", "start", "loops", "key", "tag", "continue", "url", "finish"}},
    loadSoundFile = {"string", "string", names = {"name", "url"}},
    loadMusicFile = {"string", "string", names = {"name", "url"}},
    getPlayingSounds = {"string", "string", "string", "number", names = {"name", "key", "tag", "priority"}},
    getPlayingMusic = {"string", "string", "string", names = {"name", "key", "tag"}},
    stopSounds = {"string", "string", "string", "number", "boolean", "number", names = {"name", "key", "tag", "priority", "fadeaway", "fadeout"}},
    stopMusic = {"string", "string", "string", "boolean", "number", names = {"name", "key", "tag", "fadeaway", "fadeout"}},
  }

  for fnName, positions in pairs(ordered) do
    it(fnName .. " names the ordered argument that has the wrong type", function()
      for position, expectedType in ipairs(positions) do
        -- the positions before it are left nil, which every ordered parser
        -- skips, so the only value it sees is the wrong one
        local args = {}
        args[position] = wrongValue[expectedType]
        local ok, err = pcall(_G[fnName], unpack(args, 1, position))
        assert.is_false(ok, fnName .. " accepted a " .. gotType[expectedType] .. " for argument " .. position)
        local expected = ("bad argument #%d type (%s as %s expected, got %s!)"):format(position, positions.names[position], expectedType, gotType[expectedType])
        assert.is_true(contains(err, expected), fnName .. ": " .. tostring(err))
      end
    end)
  end

  local text, number, flag = "string", "number", "boolean"
  local tableForms = {
    playSoundFile = {name = text, url = text, key = text, tag = text, caption = text, volume = number, fadein = number, fadeout = number,
      start = number, finish = number, loops = number, priority = number},
    playMusicFile = {name = text, url = text, key = text, tag = text, caption = text, volume = number, fadein = number, fadeout = number,
      start = number, finish = number, loops = number, continue = flag},
    playVideoFile = {name = text, url = text, key = text, tag = text, volume = number, start = number, finish = number, loops = number,
      continue = flag, stream = flag, close = flag},
    loadSoundFile = {name = text, url = text},
    loadMusicFile = {name = text, url = text},
    loadVideoFile = {name = text, url = text},
    getPlayingSounds = {name = text, key = text, tag = text, priority = number},
    getPlayingMusic = {name = text, key = text, tag = text},
    getPlayingVideos = {name = text, key = text, tag = text},
    getPausedSounds = {name = text, key = text, tag = text, priority = number},
    updateSounds = {name = text, key = text, tag = text, volume = number, duration = number, pan = number},
    updateMusic = {name = text, key = text, tag = text, volume = number, duration = number},
    getPausedMusic = {name = text, key = text, tag = text},
    getPausedVideos = {name = text, key = text, tag = text},
    pauseSounds = {name = text, key = text, tag = text},
    pauseMusic = {name = text, key = text, tag = text},
    pauseVideos = {name = text, key = text, tag = text},
    stopSounds = {name = text, key = text, tag = text, priority = number, fadeaway = flag, fadeout = number},
    stopMusic = {name = text, key = text, tag = text, fadeaway = flag, fadeout = number},
    stopVideos = {name = text, key = text, tag = text, fadeaway = flag, fadeout = number},
  }

  for fnName, fields in pairs(tableForms) do
    it(fnName .. " names the table field that has the wrong type", function()
      for field, expectedType in pairs(fields) do
        local ok, err = pcall(_G[fnName], {[field] = wrongValue[expectedType]})
        assert.is_false(ok, fnName .. " accepted a " .. gotType[expectedType] .. " for " .. field)
        local expected = ("value for %s as %s expected, got %s!"):format(field, expectedType, gotType[expectedType])
        assert.is_true(contains(err, expected), fnName .. ": " .. tostring(err))
      end

      -- a key that is neither a name nor a number cannot be read at all
      local ok, err = pcall(_G[fnName], {[true] = "busted"})
      assert.is_false(ok, fnName .. " accepted a boolean table key")
      assert.is_true(contains(err, "table keys as string expected, got boolean!"), fnName .. ": " .. tostring(err))
    end)
  end

  it("playVideoFile raises a Lua error when called with nothing or with something other than a table", function()
    assertArgError(function() playVideoFile() end, "playVideoFile: need at least one argument")
    assertArgError(function() playVideoFile("busted-media-absent.mp4") end, "playVideoFile: needs to be a table")
  end)
end)

describe("Media playback effects with a generated sound file", function()
  -- The API media functions play files out of the profile's own media
  -- directory, so instead of shipping a binary fixture these specs write a
  -- short WAV there: 150ms of 8 bit, 8kHz mono silence, which every decoder
  -- accepts and which keeps a play-to-finish round trip under a fifth of a
  -- second.
  --
  -- Playback needs Qt Multimedia to actually run a player. It does so without
  -- any audio device - verified locally with PulseAudio and ALSA made
  -- unreachable, where the ffmpeg backend still drives the player from start
  -- to finish - which is the situation on CI. Should an environment turn up
  -- where it cannot, the canary in mediaPlaybackUnavailable() pends these
  -- specs instead of failing them.
  -- Two files: a short one for the spec that waits for playback to end on its
  -- own, and a long one for the specs that have to still be playing when they
  -- stop or pause it, so a slow runner cannot turn a natural finish into a
  -- spurious failure.
  -- A second long file so a spec can tell one playback from another by name.
  local soundFile = "busted-media-tone.wav"
  local longSoundFile = "busted-media-hold.wav"
  local otherLongSoundFile = "busted-media-hold-other.wav"
  local mediaDirectory = getMudletHomeDir() .. "/media"
  local playbackObserved
  -- Long enough to show something did not happen: a start or a failed load lands
  -- within a few ms of the request once the backend is warm, a 150ms loop's next pass within 150ms.
  local quietMilliseconds = 500

  local function littleEndian(value, byteCount)
    local bytes = {}
    for _ = 1, byteCount do
      bytes[#bytes + 1] = string.char(value % 256)
      value = math.floor(value / 256)
    end
    return table.concat(bytes)
  end

  local function silentWav(milliseconds)
    local sampleRate = 8000
    -- 128 is silence for unsigned 8 bit samples
    local samples = string.rep(string.char(128), math.floor(sampleRate * milliseconds / 1000))
    local format = "fmt " .. littleEndian(16, 4) .. littleEndian(1, 2) .. littleEndian(1, 2)
      .. littleEndian(sampleRate, 4) .. littleEndian(sampleRate, 4) .. littleEndian(1, 2) .. littleEndian(8, 2)
    local data = "data" .. littleEndian(#samples, 4) .. samples
    local body = "WAVE" .. format .. data
    return "RIFF" .. littleEndian(#body, 4) .. body
  end

  local function writeMediaFile(name, milliseconds)
    lfs.mkdir(mediaDirectory)
    local handle = io.open(mediaDirectory .. "/" .. name, "wb")
    assert.is_not_nil(handle, "could not write the media fixture " .. name)
    handle:write(silentWav(milliseconds))
    handle:close()
  end

  local function writeSoundFiles()
    writeMediaFile(soundFile, 150)
    writeMediaFile(longSoundFile, 10000)
    writeMediaFile(otherLongSoundFile, 10000)
  end

  -- Cleanups to run at the end of the current spec. busted's finally() holds
  -- one function rather than a list (busted/init.lua: `env.finally =
  -- function(fn) finally = fn end`), so a spec that has two things to undo -
  -- and several here do - would keep only the last of them. after_each drains
  -- this instead, in reverse, and runs whatever a failed spec got as far as
  -- registering.
  local cleanups = {}

  local function onCleanup(undo)
    cleanups[#cleanups + 1] = undo
  end

  local function writeTemporaryMedia(files)
    lfs.mkdir(mediaDirectory)
    for name, contents in pairs(files) do
      local path = mediaDirectory .. "/" .. name
      local handle = assert(io.open(path, "wb"))
      handle:write(contents)
      handle:close()
      onCleanup(function() os.remove(path) end)
    end
  end

  -- purgeMediaCache() empties the whole media directory, not just the fixtures
  -- these specs wrote, and the self-test profile persists between runs on a
  -- developer's machine. Anything else already in there is moved aside for the
  -- duration of the spec and put back afterwards.
  local function preserveMediaDirectory()
    local stash = getMudletHomeDir() .. "/busted-media-stash"
    local preserved = {}
    for entry in lfs.dir(mediaDirectory) do
      if entry ~= "." and entry ~= ".." and entry ~= soundFile and entry ~= longSoundFile and entry ~= otherLongSoundFile then
        preserved[#preserved + 1] = entry
      end
    end
    if #preserved == 0 then
      return
    end
    lfs.mkdir(stash)
    for _, entry in ipairs(preserved) do
      os.rename(mediaDirectory .. "/" .. entry, stash .. "/" .. entry)
    end
    onCleanup(function()
      lfs.mkdir(mediaDirectory)
      for _, entry in ipairs(preserved) do
        os.rename(stash .. "/" .. entry, mediaDirectory .. "/" .. entry)
      end
      lfs.rmdir(stash)
    end)
  end

  -- Collects every occurrence of a media event for the duration of one spec.
  -- stopSounds() and pauseSounds() change the player's state inside the call
  -- itself, so the matching event is raised before a waitForEvent() could be
  -- armed; a handler sees those as well as the asynchronous ones.
  -- Given fileName, only the events whose first argument names it.
  local function collect(eventName, into, fileName)
    local handler = registerAnonymousEventHandler(eventName, function(_, file, path, mediaType, key, tag)
      if fileName and not contains(file, fileName) then
        return
      end
      into[#into + 1] = {file = file, path = path, mediaType = mediaType, key = key, tag = tag}
    end)
    onCleanup(function() killAnonymousEventHandler(handler) end)
  end

  -- Waits until collected holds count entries. A media event can be raised
  -- inside the call that caused it, so waiting has to start with a look.
  local function waitForCount(eventName, collected, count)
    for _ = 1, 5 do
      if #collected >= count then
        return
      end
      waitForEvent(eventName, 1000)
    end
  end

  -- The media events carry QUrl::path(), which puts a slash in front of a
  -- drive-lettered Windows path ("/C:/..."). Take that back off so one
  -- expected value works on every platform.
  local function eventPath(path)
    return (tostring(path):gsub("^/(%a:/)", "%1"))
  end

  -- CI sets this so a missing playback turns into a failure there rather than
  -- into a green skip; a developer's machine without a media backend still
  -- passes.
  local requireMedia = os.getenv("MUDLET_TEST_REQUIRE_MEDIA")

  -- Returns true when the caller must stop because this environment has no
  -- working media backend at all. Runs one throwaway playback to find out, and
  -- takes its fixtures back out of the profile when there is no point keeping
  -- them.
  local function mediaPlaybackUnavailable()
    if playbackObserved == nil then
      writeSoundFiles()
      playSoundFile({name = soundFile, key = "busted-media-canary"})
      playbackObserved = waitForEvent("sysMediaStarted", 5000) ~= nil
      stopSounds()
      if not playbackObserved then
        os.remove(mediaDirectory .. "/" .. soundFile)
        os.remove(mediaDirectory .. "/" .. longSoundFile)
        os.remove(mediaDirectory .. "/" .. otherLongSoundFile)
      end
    end
    if playbackObserved then
      return false
    end
    if requireMedia then
      assert.is_true(false, "MUDLET_TEST_REQUIRE_MEDIA is set but playing a sound raised no sysMediaStarted event")
    end
    pending("Qt Multimedia did not start playback in this environment")
    return true
  end

  -- The fixture server of CI/http-fixture-server.py, when the harness started
  -- one and handed its ephemeral port over. A preload's observable effect is
  -- the fetch it starts for a file the profile does not have, so the specs
  -- below that name a url are the media ones that need a server to talk to. A
  -- GET below /media for a .wav is answered with generated silence rather than
  -- from disk.
  local httpPort = os.getenv("MUDLET_TEST_HTTP_PORT")
  local requireFixture = os.getenv("MUDLET_TEST_REQUIRE_HTTP_FIXTURE")
  -- the file CI/http-fixtures/ serves, and its contents
  local fixtureFile = "fixture.txt"
  local fixtureBody = "Mudlet self-test HTTP fixture.\n"

  local function noFixtureServer()
    if httpPort then
      return false
    end
    if requireFixture then
      assert.is_true(false, "MUDLET_TEST_REQUIRE_HTTP_FIXTURE is set but MUDLET_TEST_HTTP_PORT is not - the fixture server was not started")
    end
    pending("no local HTTP fixture server (set MUDLET_TEST_HTTP_PORT)")
    return true
  end

  -- The url a media request is given is a directory: TMedia appends the file
  -- name to it.
  local function fixtureUrl()
    return "http://127.0.0.1:" .. httpPort
  end

  local function readFile(path)
    local handle = io.open(path, "rb")
    if not handle then
      return nil
    end
    local contents = handle:read("*a")
    handle:close()
    return contents
  end

  -- Video playback draws into a widget the request names with its key:
  -- TMainConsole::setupVideoOutput() looks that key up among the profile's
  -- labels and user windows, and refuses the request when it finds neither. The
  -- label is not deleted afterwards, because the player that was handed its
  -- video widget outlives the spec - it is only hidden again, so it does not
  -- sit over the main console for every spec that runs later.
  local videoLabel = "busted-media-video-label"
  local videoLabelReady

  -- Handing a player that widget is the only thing this suite does that brings
  -- a GL context up: Qt loads its XCB GL integration, and Mesa initialises and
  -- then - at shutdown, with the context - unloads a driver. On the leak job's
  -- Mesa that driver initialisation leaks around 240 bytes, and by the time
  -- LeakSanitizer looks, the library holding the allocating frame is gone, so
  -- no leak: line in asan-suppressions.txt can name it. That file asks for
  -- exactly this: keep the context from being created test-side, which is also
  -- why Other_spec leaves show3dMapView alone. The refusal spec below needs no
  -- widget and no context, and every leg without leak checking - Windows CI and
  -- a developer's own run - still plays the video.
  local leakChecked = (os.getenv("ASAN_OPTIONS") or ""):find("detect_leaks=1", 1, true) ~= nil

  local function videoWidgetUnavailable()
    if leakChecked then
      pending("a video widget's GL context leaks in this job's GL driver, where nothing is left to suppress by name")
      return true
    end
    return false
  end

  local function withVideoLabel()
    if not videoLabelReady then
      createLabel(videoLabel, 0, 0, 40, 40, 1)
      assert.equals("label", windowType(videoLabel))
      videoLabelReady = true
    end
    onCleanup(function() hideWindow(videoLabel) end)
  end

  after_each(function()
    -- before the stops below, not after: a spec's own event handlers have to
    -- be gone before anything raises sysMediaFinished at them, or a handler
    -- that starts a sound of its own leaves one playing into the next spec
    for index = #cleanups, 1, -1 do
      cleanups[index]()
    end
    cleanups = {}

    stopSounds()
    stopMusic()
    stopVideos()
  end)

  it("playSoundFile plays the file and reports it from start to finish", function()
    if mediaPlaybackUnavailable() then
      return
    end
    writeSoundFiles()
    assert.is_true(playSoundFile({name = soundFile, key = "busted-key", tag = "busted-tag"}))

    local event, file, path, mediaType, key, tag = waitForEvent("sysMediaStarted", 5000)
    assert.equals("sysMediaStarted", event)
    assert.equals(soundFile, file)
    assert.equals(mediaDirectory .. "/" .. soundFile, eventPath(path))
    assert.equals("sound", mediaType)
    assert.equals("busted-key", key)
    assert.equals("busted-tag", tag)

    local finishedEvent, finishedFile, _, finishedType, finishedKey = waitForEvent("sysMediaFinished", 5000)
    assert.equals("sysMediaFinished", finishedEvent)
    assert.equals(soundFile, finishedFile)
    assert.equals("sound", finishedType)
    assert.equals("busted-key", finishedKey)
    assert.equals(0, #getPlayingSounds())
  end)

  it("playSoundFile refuses an MP3 that turns from stereo to mono, which crashes Qt's FFmpeg backend", function()
    if mediaPlaybackUnavailable() then
      return
    end
    -- Silent 128 kbps MPEG-1 layer III frames, about 40 to a second, cycling through the given channel modes, at
    -- 44.1 kHz or, given rate 1, 48 kHz
    local function frames(modes, count, rate)
      rate = rate or 0
      local out = {}
      for i = 1, count do
        out[i] = string.char(0xFF, 0xFB, 0x90 + rate * 4, modes[(i - 1) % #modes + 1] * 64) .. string.rep("\0", rate == 0 and 413 or 380)
      end
      return table.concat(out)
    end
    local stereo, jointStereo, mono = 0, 1, 3
    local tagged = frames({stereo}, 80)
    -- a frame header inside the last frame's data, which no frame follows, then an ID3v1 tag
    tagged = tagged:sub(1, -21) .. string.char(0xFF, 0xFB, 0x90, mono * 64) .. string.rep("\0", 16) .. "TAG" .. string.rep("\0", 125)
    local files = {
      ["busted-turns-mono.mp3"] = frames({stereo, jointStereo}, 40) .. frames({mono}, 40),
      ["busted-turns-mono-48k.mp3"] = frames({stereo}, 40) .. frames({mono}, 40, 1),
      ["busted-turns-mono-last.mp3"] = frames({stereo}, 40) .. frames({mono}, 1),
      ["busted-turns-mono-last-48k.mp3"] = frames({stereo}, 40) .. frames({mono}, 1, 1),
      -- playback can start in the stereo part
      ["busted-mono-stereo-mono.mp3"] = frames({mono}, 20) .. frames({stereo}, 20) .. frames({mono}, 20),
      ["busted-turns-mono-padded.mp3"] = string.rep("\0", 100000) .. frames({stereo}, 40) .. frames({mono}, 40),
      ["busted-wildcard-a.mp3"] = frames({stereo}, 20) .. frames({mono}, 20),
      ["busted-wildcard-b.mp3"] = frames({stereo}, 40),
      ["busted-turns-stereo.mp3"] = frames({mono}, 40) .. frames({stereo}, 40),
      ["busted-stereo-tagged.mp3"] = tagged,
    }
    writeTemporaryMedia(files)
    local started = {}
    collect("sysMediaStarted", started)

    for _, name in ipairs({"busted-turns-mono.mp3", "busted-turns-mono-48k.mp3", "busted-turns-mono-last.mp3", "busted-turns-mono-last-48k.mp3",
                          "busted-mono-stereo-mono.mp3", "busted-turns-mono-padded.mp3"}) do
      playSoundFile({name = name})
    end
    -- past the first second, where the mono frames would reach the resampler
    pumpEvents(2000)
    assert.equals(0, #started)

    for i, name in ipairs({"busted-turns-stereo.mp3", "busted-stereo-tagged.mp3"}) do
      playSoundFile({name = name})
      assert.equals("sysMediaFinished", (waitForEvent("sysMediaFinished", 5000)))
      assert.equals(i, #started)
      assert.equals(name, started[i].file)
    end

    -- a wildcard passes over a refused match to one that plays
    for i = 3, 6 do
      playSoundFile({name = "busted-wildcard-*.mp3"})
      assert.equals("sysMediaFinished", (waitForEvent("sysMediaFinished", 5000)))
      assert.equals("busted-wildcard-b.mp3", started[i].file)
    end
  end)

  it("playSoundFile refuses any sound that drops to fewer channels, whatever its name", function()
    if mediaPlaybackUnavailable() then
      return
    end
    local function mp3Frames(mode, count)
      return (string.char(0xFF, 0xFB, 0x90, mode * 64) .. string.rep("\0", 413)):rep(count)
    end
    -- silent AAC frames at 48 kHz, each with an ADTS header that gives the channel configuration
    local function aacFrames(channels, count)
      local payload = channels == 1 and string.char(0x01, 0x18, 0x20, 0x07) or string.char(0x21, 0x10, 0x04, 0x60, 0x8C, 0x1C)
      local length = 7 + #payload
      return (string.char(0xFF, 0xF1, 0x4C, channels * 64, math.floor(length / 8), length % 8 * 32 + 0x1F, 0xFC) .. payload):rep(count)
    end
    local function oggPage(flags, body)
      return "OggS\0" .. string.char(flags) .. string.rep("\0", 20) .. string.char(1, #body) .. body
    end
    local function vorbisHeader(channels)
      return oggPage(2, "\1vorbis" .. string.rep("\0", 4) .. string.char(channels) .. string.rep("\0", 18))
    end
    local audio = oggPage(0, string.rep("\0", 40))
    local stereo, mono = 0, 3
    local files = {
      ["busted-drops-mp3.wav"] = mp3Frames(stereo, 40) .. mp3Frames(mono, 40),
      ["busted-drops-padded-mp3.wav"] = string.rep("\0", 100000) .. mp3Frames(stereo, 40) .. mp3Frames(mono, 40),
      ["busted-drops.aac"] = aacFrames(2, 40) .. aacFrames(1, 40),
      ["busted-drops.ogg"] = vorbisHeader(2) .. audio .. vorbisHeader(1) .. audio,
      ["busted-two-tracks.ogg"] = vorbisHeader(2) .. vorbisHeader(1) .. audio,
      ["busted-rises.aac"] = aacFrames(1, 40) .. aacFrames(2, 40),
    }
    writeTemporaryMedia(files)
    local started = {}
    collect("sysMediaStarted", started)

    local function refused(name)
      playSoundFile({name = name})
      return table.concat(getLines(getLineCount() - 8, getLineCount())):find(name, 1, true) ~= nil
    end

    for _, name in ipairs({"busted-drops-mp3.wav", "busted-drops-padded-mp3.wav", "busted-drops.aac", "busted-drops.ogg"}) do
      assert.is_true(refused(name), name .. " was not refused")
    end
    assert.is_false(refused("busted-two-tracks.ogg"))
    pumpEvents(2000)
    assert.equals(0, #started)

    playSoundFile({name = "busted-rises.aac"})
    assert.equals("sysMediaFinished", (waitForEvent("sysMediaFinished", 5000)))
    assert.equals("busted-rises.aac", started[1].file)
  end)

  it("playSoundFile plays a file given in the ordered argument form", function()
    if mediaPlaybackUnavailable() then
      return
    end
    writeSoundFiles()
    -- name[,volume]: the ordered form has its own parser, and it is the form
    -- most scripts use
    assert.is_true(playSoundFile(longSoundFile, 80))
    assert.equals("sysMediaStarted", (waitForEvent("sysMediaStarted", 5000)))

    local playing = getPlayingSounds()
    assert.equals(1, #playing)
    assert.equals(longSoundFile, playing[1].name)
    assert.equals(80, playing[1].volume)
  end)

  it("getPlayingSounds lists the sound that is playing", function()
    if mediaPlaybackUnavailable() then
      return
    end
    writeSoundFiles()
    assert.is_true(playSoundFile({name = longSoundFile, key = "busted-listed", tag = "busted-listed-tag"}))
    assert.equals("sysMediaStarted", (waitForEvent("sysMediaStarted", 5000)))

    local playing = getPlayingSounds()
    assert.equals(1, #playing)
    assert.equals(longSoundFile, playing[1].name)
    assert.equals("busted-listed", playing[1].key)
    assert.equals("busted-listed-tag", playing[1].tag)
    assert.is_number(playing[1].volume)
  end)

  it("stopSounds stops the sound and reports it as finished", function()
    if mediaPlaybackUnavailable() then
      return
    end
    local finished = {}
    collect("sysMediaFinished", finished)

    writeSoundFiles()
    assert.is_true(playSoundFile({name = longSoundFile, key = "busted-stopped"}))
    assert.equals("sysMediaStarted", (waitForEvent("sysMediaStarted", 5000)))
    assert.equals(1, #getPlayingSounds())

    assert.is_true(stopSounds())
    if #finished == 0 then
      waitForEvent("sysMediaFinished", 5000)
    end
    -- the file runs for ten seconds, so a finish reported this soon after the
    -- start is the stop taking effect rather than the file running out
    assert.equals(1, #finished)
    assert.equals("busted-stopped", finished[1].key)
    assert.equals(0, #getPlayingSounds())
  end)

  it("pauseSounds parks the sound and playing it again resumes it", function()
    if mediaPlaybackUnavailable() then
      return
    end
    local paused = {}
    collect("sysMediaPaused", paused)

    writeSoundFiles()
    assert.is_true(playSoundFile({name = longSoundFile, key = "busted-paused"}))
    assert.equals("sysMediaStarted", (waitForEvent("sysMediaStarted", 5000)))

    assert.is_true(pauseSounds())
    if #paused == 0 then
      -- the backend here reports the pause inside the call; wait in case
      -- another one reports it a turn later
      waitForEvent("sysMediaPaused", 5000)
    end
    assert.equals(1, #paused)
    assert.equals("busted-paused", paused[1].key)
    assert.equals(0, #getPlayingSounds())
    local pausedSounds = getPausedSounds()
    assert.equals(1, #pausedSounds)
    assert.equals(longSoundFile, pausedSounds[1].name)

    -- playing the same file again resumes the paused player rather than
    -- starting a second one
    playSoundFile({name = longSoundFile, key = "busted-paused"})
    assert.equals(1, #getPlayingSounds())
    assert.equals(0, #getPausedSounds())
  end)

  it("playing a different sound while one is paused ends the paused one and starts the new one", function()
    if mediaPlaybackUnavailable() then
      return
    end
    local finished, started = {}, {}
    collect("sysMediaFinished", finished)
    collect("sysMediaStarted", started)

    writeSoundFiles()
    assert.is_true(playSoundFile({name = longSoundFile, key = "busted-parked", tag = "busted-parked-tag"}))
    waitForCount("sysMediaStarted", started, 1)
    assert.is_true(pauseSounds())
    assert.equals(1, #getPausedSounds())

    assert.is_true(playSoundFile({name = otherLongSoundFile, key = "busted-replacement"}))

    assert.equals(1, #finished)
    assert.equals(longSoundFile, finished[1].file)
    assert.equals("busted-parked", finished[1].key)
    assert.equals("busted-parked-tag", finished[1].tag)

    waitForCount("sysMediaStarted", started, 2)
    assert.equals(2, #started)
    assert.equals(otherLongSoundFile, started[2].file)
    local playing = getPlayingSounds()
    assert.equals(1, #playing)
    assert.equals(otherLongSoundFile, playing[1].name)
    assert.equals(0, #getPausedSounds())
  end)

  it("playing different music while some is paused ends the paused track", function()
    if mediaPlaybackUnavailable() then
      return
    end
    local finished, started = {}, {}
    collect("sysMediaFinished", finished)
    collect("sysMediaStarted", started)

    writeSoundFiles()
    assert.is_true(playMusicFile({name = longSoundFile, key = "busted-music-parked", tag = "busted-music-parked-tag"}))
    waitForCount("sysMediaStarted", started, 1)
    assert.is_true(pauseMusic())
    assert.equals(1, #getPausedMusic())

    assert.is_true(playMusicFile({name = otherLongSoundFile, key = "busted-music-new"}))

    assert.equals(1, #finished)
    assert.equals(longSoundFile, finished[1].file)
    assert.equals("busted-music-parked", finished[1].key)
    assert.equals("busted-music-parked-tag", finished[1].tag)

    waitForCount("sysMediaStarted", started, 2)
    local music = getPlayingMusic()
    assert.equals(1, #music)
    assert.equals(otherLongSoundFile, music[1].name)
    assert.equals(0, #getPausedMusic())
  end)

  it("a request refused on priority leaves the paused sound it would have taken over", function()
    if mediaPlaybackUnavailable() then
      return
    end
    local finished, started = {}, {}
    collect("sysMediaFinished", finished)
    collect("sysMediaStarted", started)

    writeSoundFiles()
    -- first, because a priority of its own would stop every sound that has none
    assert.is_true(playSoundFile({name = otherLongSoundFile, key = "busted-priority-loud", priority = 90}))
    waitForCount("sysMediaStarted", started, 1)
    assert.is_true(playSoundFile({name = longSoundFile, key = "busted-priority-parked"}))
    waitForCount("sysMediaStarted", started, 2)
    assert.is_true(pauseSounds({key = "busted-priority-parked"}))
    assert.equals(1, #getPausedSounds())
    assert.equals(1, #getPlayingSounds())

    -- refused, since the sound already playing is louder - and a paused player
    -- is what a request is handed before anything else in the pool
    assert.is_true(playSoundFile({name = soundFile, key = "busted-priority-refused", priority = 10}))

    assert.equals(0, #getPlayingSounds({key = "busted-priority-refused"}))
    assert.equals(0, #finished)
    local paused = getPausedSounds()
    assert.equals(1, #paused)
    assert.equals(longSoundFile, paused[1].name)
    assert.equals("busted-priority-parked", paused[1].key)
  end)

  it("a finite loop count plays every pass and reports each one", function()
    if mediaPlaybackUnavailable() then
      return
    end
    local finished, started = {}, {}
    collect("sysMediaFinished", finished)
    collect("sysMediaStarted", started)

    writeSoundFiles()
    assert.is_true(playSoundFile({name = soundFile, key = "busted-looped", tag = "busted-looped-tag", loops = 2}))
    waitForCount("sysMediaFinished", finished, 2)

    assert.equals(2, #started)
    assert.equals(2, #finished)
    for _, pass in ipairs(finished) do
      assert.equals(soundFile, pass.file)
      assert.equals("busted-looped", pass.key)
      assert.equals("busted-looped-tag", pass.tag)
    end
    assert.equals(0, #getPlayingSounds())
  end)

  it("a huge finite loop count returns promptly", function()
    if mediaPlaybackUnavailable() then
      return
    end
    writeSoundFiles()
    local started = os.clock()
    assert.is_true(playSoundFile({name = soundFile, key = "busted-many-loops", loops = 10000000}))
    assert.is_true(os.clock() - started < 0.5)
    assert.is_not_nil(waitForEvent("sysMediaStarted", 5000))
  end)

  it("asking again for looping music that is playing replaces the passes still queued", function()
    if mediaPlaybackUnavailable() then
      return
    end
    local finished, started = {}, {}
    collect("sysMediaFinished", finished)
    collect("sysMediaStarted", started)

    local secondFile = "busted-media-second.wav"
    writeMediaFile(secondFile, 500)
    onCleanup(function() os.remove(mediaDirectory .. "/" .. secondFile) end)
    assert.is_true(playMusicFile({name = secondFile, key = "busted-requeued", loops = 3}))
    waitForCount("sysMediaStarted", started, 1)

    -- continue keeps the pass that is playing and counts it as one of the two
    assert.is_true(playMusicFile({name = secondFile, key = "busted-requeued", loops = 2}))
    waitForCount("sysMediaFinished", finished, 2)
    waitForEvent("sysMediaStarted", quietMilliseconds)
    assert.equals(2, #started)
    assert.equals(2, #finished)
    assert.equals(0, #getPlayingMusic())
  end)

  it("a start position begins playback part way into the file", function()
    if mediaPlaybackUnavailable() then
      return
    end
    local finished = {}
    collect("sysMediaFinished", finished)

    writeSoundFiles()
    assert.is_true(playSoundFile({name = longSoundFile, start = 9700, key = "busted-started-late"}))
    assert.equals("sysMediaStarted", (waitForEvent("sysMediaStarted", 5000)))

    -- 300ms of the ten second file is left after the start position, so a
    -- finish inside waitForCount's five seconds is the seek having taken
    -- effect: a start position that was ignored plays all ten.
    waitForCount("sysMediaFinished", finished, 1)
    assert.equals(1, #finished)
    assert.equals("busted-started-late", finished[1].key)
    assert.equals(0, #getPlayingSounds())
  end)

  it("a start position and a finish position play the window between them", function()
    if mediaPlaybackUnavailable() then
      return
    end
    local finished = {}
    collect("sysMediaFinished", finished)

    writeSoundFiles()
    -- The finish position is measured from the start of the file rather than
    -- from the start position, so this is 400ms of playing from 5000ms in.
    assert.is_true(playSoundFile({name = longSoundFile, start = 5000, finish = 5400, key = "busted-window"}))
    assert.equals("sysMediaStarted", (waitForEvent("sysMediaStarted", 5000)))

    waitForCount("sysMediaFinished", finished, 1)
    assert.equals(1, #finished)
    assert.equals("busted-window", finished[1].key)
    assert.equals(0, #getPlayingSounds())
  end)

  it("a start position past the end of the file plays the file instead of hanging", function()
    if mediaPlaybackUnavailable() then
      return
    end
    local finished = {}
    collect("sysMediaFinished", finished)

    writeSoundFiles()
    -- Seeking to or past the end leaves the player sitting at its last frame with no
    -- end-of-media, so nothing would ever release it or send sysMediaFinished. A server
    -- is free to name a start longer than the track, so an out of range one is dropped.
    assert.is_true(playSoundFile({name = soundFile, start = 60000, key = "busted-start-past-end"}))
    assert.equals("sysMediaStarted", (waitForEvent("sysMediaStarted", 5000)))

    waitForCount("sysMediaFinished", finished, 1)
    assert.equals(1, #finished)
    assert.equals("busted-start-past-end", finished[1].key)
    assert.equals(0, #getPlayingSounds())
  end)

  it("a sysMediaFinished handler that starts a sound leaves the caller's own request playing", function()
    if mediaPlaybackUnavailable() then
      return
    end
    writeSoundFiles()

    -- A player joins the pool only once the play() that made it has returned,
    -- so warming several up - each started while the one before it is playing -
    -- is what puts the re-entrant call in reach of the one being set up below.
    local warmed = {}
    collect("sysMediaStarted", warmed)
    for index, key in ipairs({"busted-warm-one", "busted-warm-two", "busted-warm-three"}) do
      assert.is_true(playSoundFile({name = longSoundFile, key = key}))
      waitForCount("sysMediaStarted", warmed, index)
    end
    assert.equals(3, #getPlayingSounds())
    assert.is_true(stopSounds())

    local reentered = 0
    local handler = registerAnonymousEventHandler("sysMediaFinished", function()
      reentered = reentered + 1
      playSoundFile({name = otherLongSoundFile, key = "busted-handler-sound"})
    end)
    onCleanup(function() killAnonymousEventHandler(handler) end)

    assert.is_true(playSoundFile({name = longSoundFile, key = "busted-quiet", priority = 10}))
    -- stops the sound above while it is still loading, which raises
    -- sysMediaFinished into the handler from inside this very call
    assert.is_true(playSoundFile({name = longSoundFile, key = "busted-loud", priority = 90, loops = 3}))

    assert.is_true(reentered > 0, "the priority stop raised no sysMediaFinished, so nothing re-entered")
    local loud = getPlayingSounds({key = "busted-loud"})
    assert.equals(1, #loud)
    assert.equals(longSoundFile, loud[1].name)
    assert.is_true(#getPlayingSounds({key = "busted-handler-sound"}) > 0)
  end)

  it("the key filter picks out which sound is listed and stopped", function()
    if mediaPlaybackUnavailable() then
      return
    end
    writeSoundFiles()
    assert.is_true(playSoundFile({name = longSoundFile, key = "busted-filter"}))
    assert.equals("sysMediaStarted", (waitForEvent("sysMediaStarted", 5000)))

    assert.equals(1, #getPlayingSounds({key = "busted-filter"}))
    assert.equals(0, #getPlayingSounds({key = "busted-other-key"}))

    -- a stop aimed at another key leaves this sound alone
    assert.is_true(stopSounds({key = "busted-other-key"}))
    assert.equals(1, #getPlayingSounds())

    assert.is_true(stopSounds({key = "busted-filter"}))
    assert.equals(0, #getPlayingSounds())
  end)

  it("playMusicFile reports the music type and stopMusic ends it", function()
    if mediaPlaybackUnavailable() then
      return
    end
    writeSoundFiles()
    assert.is_true(playMusicFile({name = longSoundFile, key = "busted-music"}))

    local event, file, _, mediaType, key = waitForEvent("sysMediaStarted", 5000)
    assert.equals("sysMediaStarted", event)
    assert.equals(longSoundFile, file)
    assert.equals("music", mediaType)
    assert.equals("busted-music", key)

    local music = getPlayingMusic()
    assert.equals(1, #music)
    assert.equals(longSoundFile, music[1].name)
    assert.equals("busted-music", music[1].key)
    -- sounds and music are tracked separately
    assert.equals(0, #getPlayingSounds())

    assert.is_true(stopMusic())
    assert.equals(0, #getPlayingMusic())
  end)

  it("pauseMusic parks the music and playing it again resumes it", function()
    if mediaPlaybackUnavailable() then
      return
    end
    writeSoundFiles()
    assert.is_true(playMusicFile({name = longSoundFile, key = "busted-music-paused"}))
    assert.equals("sysMediaStarted", (waitForEvent("sysMediaStarted", 5000)))

    assert.is_true(pauseMusic())
    assert.equals(0, #getPlayingMusic())
    assert.equals(1, #getPausedMusic())
    assert.equals(longSoundFile, getPausedMusic()[1].name)

    playMusicFile({name = longSoundFile, key = "busted-music-paused"})
    assert.equals(1, #getPlayingMusic())
    assert.equals(0, #getPausedMusic())
  end)

  it("playing music that is already playing restarts it only when continue is false (#6264)", function()
    if mediaPlaybackUnavailable() then
      return
    end
    local finished, started = {}, {}
    collect("sysMediaFinished", finished)
    collect("sysMediaStarted", started)

    writeSoundFiles()
    assert.is_true(playMusicFile({name = longSoundFile, key = "busted-continue"}))
    waitForCount("sysMediaStarted", started, 1)
    assert.equals(1, #started)

    -- continue defaults to true, so asking for the track that is already
    -- playing leaves it alone. A silent restart reuses the same player and
    -- raises no sysMediaFinished, so wait out the start that must not arrive.
    assert.is_true(playMusicFile({name = longSoundFile, key = "busted-continue"}))
    waitForEvent("sysMediaStarted", quietMilliseconds)
    assert.equals(1, #started)
    assert.equals(1, #getPlayingMusic())
    assert.equals(0, #finished)

    -- the restart stops the track inside the call, so its ending is reported
    -- before there is anything to wait for
    assert.is_true(playMusicFile({name = longSoundFile, key = "busted-continue", continue = false}))
    assert.equals(1, #finished)
    assert.equals(longSoundFile, finished[1].file)

    waitForCount("sysMediaStarted", started, 2)
    assert.equals(2, #started)
    assert.equals(1, #getPlayingMusic())
  end)

  it("playSoundFile starts nothing for a file the media directory does not have", function()
    if mediaPlaybackUnavailable() then
      return
    end
    -- the return value only says the request was understood; with no file and
    -- no download url configured there is nothing to play
    assert.is_true(playSoundFile("busted-media-absent.wav"))
    assert.equals(0, #getPlayingSounds())
  end)

  it("purgeMediaCache empties the profile's media directory", function()
    if mediaPlaybackUnavailable() then
      return
    end
    writeSoundFiles()
    preserveMediaDirectory()
    local soundPath = mediaDirectory .. "/" .. soundFile
    assert.is_not_nil(lfs.attributes(soundPath, "mode"))
    assert.is_true(playSoundFile({name = longSoundFile, key = "busted-purged"}))
    assert.equals("sysMediaStarted", (waitForEvent("sysMediaStarted", 5000)))

    assert.is_true(purgeMediaCache())
    -- it stops every player before removing the directory
    assert.equals(0, #getPlayingSounds())
    assert.is_nil(lfs.attributes(soundPath, "mode"))
  end)

  it("purgeMediaCache returns nil and a message when it cannot empty the directory", function()
    if getOS() == "windows" then
      pending("staging an undeletable file needs chmod")
      return
    end
    writeSoundFiles()
    preserveMediaDirectory()

    local lockedDirectory = mediaDirectory .. "/busted-media-locked"
    lfs.mkdir(lockedDirectory)
    local pinnedFile = lockedDirectory .. "/busted-media-pinned.wav"
    local handle = io.open(pinnedFile, "wb")
    assert.is_not_nil(handle, "could not write the pinned media fixture")
    handle:write("pinned")
    handle:close()
    os.execute("chmod 500 '" .. lockedDirectory .. "'")
    onCleanup(function()
      os.execute("chmod 700 '" .. lockedDirectory .. "'")
      os.remove(pinnedFile)
      lfs.rmdir(lockedDirectory)
    end)

    if os.remove(pinnedFile) then
      pending("this user can delete files out of a directory it cannot write")
      return
    end

    local ok, err = purgeMediaCache()
    assert.is_nil(ok)
    assert.is_true(contains(err, mediaDirectory), tostring(err))
    -- a purge that half happened, not one that did not happen
    assert.is_nil(lfs.attributes(mediaDirectory .. "/" .. soundFile, "mode"))
  end)

  it("a media url that is not http(s) reports a download error", function()
    local errors = {}
    local handler = registerAnonymousEventHandler("sysDownloadError", function(_, message, path)
      errors[#errors + 1] = {message = message, path = path}
    end)
    onCleanup(function() killAnonymousEventHandler(handler) end)

    -- a file the media directory does not have, so the url is the only way to get it
    assert.is_true(playSoundFile({name = "busted-media-absent-scheme.wav", url = "ftp://example.invalid/sounds"}))
    waitForCount("sysDownloadError", errors, 1)
    assert.equals(1, #errors)
    assert.is_true(contains(errors[1].message, "http"), tostring(errors[1].message))
    assert.is_true(contains(errors[1].path, "busted-media-absent-scheme.wav"), tostring(errors[1].path))
  end)

  it("loadSoundFile fetches a file the media directory does not have and keeps it", function()
    if noFixtureServer() then
      return
    end
    local downloaded = mediaDirectory .. "/" .. fixtureFile
    lfs.mkdir(mediaDirectory)
    -- the download has to be the only file of that name, and a reused profile
    -- may well have one of its own already
    preserveMediaDirectory()
    os.remove(downloaded)
    onCleanup(function() os.remove(downloaded) end)

    local done = {}
    collect("sysDownloadDone", done)
    assert.is_true(loadSoundFile({name = fixtureFile, url = fixtureUrl()}))
    waitForCount("sysDownloadDone", done, 1)

    assert.equals(1, #done)
    assert.equals(fixtureBody, readFile(downloaded))
  end)

  it("loadMusicFile fetches from the url given in the ordered argument form", function()
    if noFixtureServer() then
      return
    end
    -- name[,url]: the ordered form has a parser of its own
    local downloaded = mediaDirectory .. "/" .. fixtureFile
    lfs.mkdir(mediaDirectory)
    -- the download has to be the only file of that name, and a reused profile
    -- may well have one of its own already
    preserveMediaDirectory()
    os.remove(downloaded)
    onCleanup(function() os.remove(downloaded) end)

    local done = {}
    collect("sysDownloadDone", done)
    assert.is_true(loadMusicFile(fixtureFile, fixtureUrl()))
    waitForCount("sysDownloadDone", done, 1)

    assert.equals(1, #done)
    assert.equals(fixtureBody, readFile(downloaded))
  end)

  describe("media download events take the shape of downloadFile's", function()
    -- Every argument of each event for a file whose path contains name, packed so a trailing nil still counts
    local function captureFor(eventName, name)
      local captured = {}
      local handler = registerAnonymousEventHandler(eventName, function(...)
        local args = {n = select("#", ...), ...}
        if contains(tostring(args[eventName == "sysDownloadDone" and 2 or 3]), name) then
          captured[#captured + 1] = args
        end
      end)
      onCleanup(function() killAnonymousEventHandler(handler) end)
      return captured
    end

    it("sysDownloadDone carries file, bytes, response and a nil request id", function()
      if noFixtureServer() then
        return
      end
      local downloaded = mediaDirectory .. "/" .. fixtureFile
      lfs.mkdir(mediaDirectory)
      preserveMediaDirectory()
      os.remove(downloaded)
      onCleanup(function() os.remove(downloaded) end)

      local done = captureFor("sysDownloadDone", fixtureFile)
      assert.is_true(loadSoundFile({name = fixtureFile, url = fixtureUrl()}))
      waitForCount("sysDownloadDone", done, 1)

      assert.equals(1, #done)
      local args = done[1]
      assert.equals(5, args.n)
      assert.equals(#fixtureBody, args[3])
      assert.equals("table", type(args[4]))
      assert.equals(200, args[4].status)
      assert.equals("1", args[4].cookies["mudlet-fixture"])
      assert.is_nil(args[5])
    end)

    it("a failed download carries message, file, url, response, body and a nil request id", function()
      if noFixtureServer() then
        return
      end
      local name = "busted-media-missing.wav"
      local errors = captureFor("sysDownloadError", name)
      -- /missing is not below /media, so the fixture server answers 404
      assert.is_true(loadSoundFile({name = name, url = fixtureUrl() .. "/missing"}))
      waitForCount("sysDownloadError", errors, 1)

      assert.equals(1, #errors)
      local args = errors[1]
      assert.equals(7, args.n)
      assert.equals(fixtureUrl() .. "/missing/" .. name, args[4])
      assert.equals("table", type(args[5]))
      assert.equals(404, args[5].status)
      assert.equals("string", type(args[6]))
      assert.is_nil(args[7])
    end)

    it("a refused url carries message, file, url and nil for the response, body and request id", function()
      local name = "busted-media-refused-shape.wav"
      local errors = captureFor("sysDownloadError", name)
      assert.is_true(loadSoundFile({name = name, url = "ftp://example.invalid/sounds"}))
      waitForCount("sysDownloadError", errors, 1)

      assert.equals(1, #errors)
      local args = errors[1]
      assert.equals(7, args.n)
      assert.equals("ftp://example.invalid/sounds/" .. name, args[4])
      assert.is_nil(args[5])
      assert.is_nil(args[6])
      assert.is_nil(args[7])
    end)
  end)

  it("a preload from a url keeps the file without playing it", function()
    if noFixtureServer() then
      return
    end
    if mediaPlaybackUnavailable() then
      return
    end
    -- #9783: the download's completion played what it had just written. The
    -- fixture server answers this path with MEDIA_SECONDS of silence, long
    -- enough that a playback which started would still be running here.
    local downloadName = "busted-media-download.wav"
    local downloaded = mediaDirectory .. "/" .. downloadName
    lfs.mkdir(mediaDirectory)
    os.remove(downloaded)
    onCleanup(function() os.remove(downloaded) end)

    local done = {}
    collect("sysDownloadDone", done)
    assert.is_true(loadSoundFile({name = downloadName, url = fixtureUrl() .. "/media"}))
    waitForCount("sysDownloadDone", done, 1)
    assert.equals(1, #done)

    -- the playback this must not start would begin after the event above, and a
    -- preloaded one raises no sysMediaStarted to wait for, so give the player
    -- the turns it would need to reach the playing state
    pumpEvents(quietMilliseconds)
    assert.equals(0, #getPlayingSounds())
    assert.equals(0, #getPlayingMusic())
    assert.equals(0, #getPlayingVideos())

    assert.is_not_nil(lfs.attributes(downloaded, "mode"), "the preload did not keep the file it downloaded")
  end)

  it("a sound preload leaves paused music of the same name paused", function()
    if mediaPlaybackUnavailable() then
      return
    end
    -- #9784: what a load is filed as decides which players it can reach.
    -- playMedia() looks for a paused player to resume before it does anything
    -- else, among the players of the type the request carries - and a load that
    -- carried no type at all searched all three of the API lists, so a sound
    -- preload took over music.
    local paused = {}
    collect("sysMediaPaused", paused)

    writeSoundFiles()
    assert.is_true(playMusicFile({name = longSoundFile, key = "busted-load-typed"}))
    assert.equals("sysMediaStarted", (waitForEvent("sysMediaStarted", 5000)))
    assert.is_true(pauseMusic())
    waitForCount("sysMediaPaused", paused, 1)
    assert.equals(1, #getPausedMusic())

    -- both parsers stamp the type, and each has its own copy of that line
    assert.is_true(loadSoundFile({name = longSoundFile}))
    assert.is_true(loadSoundFile(longSoundFile))
    assert.equals(1, #getPausedMusic())
    assert.equals(0, #getPlayingMusic())
    assert.equals(0, #getPlayingSounds())
  end)

  it("a play with a url plays the file once the download lands", function()
    if noFixtureServer() then
      return
    end
    if mediaPlaybackUnavailable() then
      return
    end
    -- the other half of #9783's guard: a request that is not a preload still
    -- has to play what it fetched, or the fix would have taken playback away
    -- from every play*File() that names a url
    local downloadName = "busted-media-play.wav"
    local downloaded = mediaDirectory .. "/" .. downloadName
    lfs.mkdir(mediaDirectory)
    os.remove(downloaded)
    onCleanup(function() os.remove(downloaded) end)

    assert.is_true(playSoundFile({name = downloadName, url = fixtureUrl() .. "/media", volume = 60, key = "busted-media-played"}))
    assert.equals("sysMediaStarted", (waitForEvent("sysMediaStarted", 10000)))

    local playing = getPlayingSounds()
    assert.equals(1, #playing)
    assert.equals(downloadName, playing[1].name)
  end)

  it("an update sent while the file is still downloading reaches the sound once it plays", function()
    if noFixtureServer() then
      return
    end
    if mediaPlaybackUnavailable() then
      return
    end
    local downloadName = "busted-media-update-download.wav"
    local downloaded = mediaDirectory .. "/" .. downloadName
    lfs.mkdir(mediaDirectory)
    os.remove(downloaded)
    onCleanup(function() os.remove(downloaded) end)
    onCleanup(function() stopSounds() end)

    assert.is_true(playSoundFile({name = downloadName, url = fixtureUrl() .. "/media", volume = 60, key = "busted-media-update-download"}))
    -- a game sends its Play and the first Update together, well before the file can have arrived
    assert.is_true(updateSounds({key = "busted-media-update-download", pan = 40, volume = 20}))
    assert.equals("sysMediaStarted", (waitForEvent("sysMediaStarted", 10000)))

    local playing = getPlayingSounds({key = "busted-media-update-download"})
    assert.equals(1, #playing)
    assert.equals(40, playing[1].pan)
    assert.equals(20, playing[1].volume)
  end)

  local function waitForPlaying(key)
    for _ = 1, 20 do
      if #getPlayingSounds({key = key}) > 0 then
        return
      end
      waitForEvent("sysMediaStarted", 500)
    end
  end

  it("a stop sent while the file is still downloading keeps the sound from starting once it lands", function()
    if noFixtureServer() then
      return
    end
    if mediaPlaybackUnavailable() then
      return
    end
    local downloadName = "busted-media-stop-download.wav"
    local downloaded = mediaDirectory .. "/" .. downloadName
    lfs.mkdir(mediaDirectory)
    os.remove(downloaded)
    onCleanup(function() os.remove(downloaded) end)
    onCleanup(function() stopSounds() end)
    local done, started = {}, {}
    collect("sysDownloadDone", done)
    collect("sysMediaStarted", started)

    assert.is_true(playSoundFile({name = downloadName, url = fixtureUrl() .. "/media", volume = 60, key = "busted-media-stop-download"}))
    assert.is_true(stopSounds({key = "busted-media-stop-download"}))
    waitForCount("sysDownloadDone", done, 1)
    waitForEvent("sysMediaStarted", quietMilliseconds)

    assert.equals(1, #done)
    assert.equals(0, #started)
    assert.equals(0, #getPlayingSounds())
    -- still saved, so the next play of it needs no download
    assert.is_not_nil(lfs.attributes(downloaded, "mode"), "the stopped download did not keep its file")
  end)

  it("an update sent after a stop does not start the download it stopped", function()
    if noFixtureServer() then
      return
    end
    if mediaPlaybackUnavailable() then
      return
    end
    local downloadName = "busted-media-stop-update-download.wav"
    local downloaded = mediaDirectory .. "/" .. downloadName
    lfs.mkdir(mediaDirectory)
    os.remove(downloaded)
    onCleanup(function() os.remove(downloaded) end)
    onCleanup(function() stopSounds() end)
    local done, started = {}, {}
    collect("sysDownloadDone", done)
    collect("sysMediaStarted", started)

    assert.is_true(playSoundFile({name = downloadName, url = fixtureUrl() .. "/media", volume = 60, key = "busted-media-stop-update-download"}))
    assert.is_true(stopSounds({key = "busted-media-stop-update-download"}))
    assert.is_true(updateSounds({key = "busted-media-stop-update-download", pan = 20, volume = 40}))
    waitForCount("sysDownloadDone", done, 1)
    waitForEvent("sysMediaStarted", quietMilliseconds)

    assert.equals(1, #done)
    assert.equals(0, #started)
    assert.equals(0, #getPlayingSounds())
  end)

  it("a stop from a sysDownloadDone handler keeps the downloaded sound from starting", function()
    if noFixtureServer() then
      return
    end
    if mediaPlaybackUnavailable() then
      return
    end
    local downloadName = "busted-media-stop-on-done.wav"
    local downloaded = mediaDirectory .. "/" .. downloadName
    lfs.mkdir(mediaDirectory)
    os.remove(downloaded)
    onCleanup(function() os.remove(downloaded) end)
    onCleanup(function() stopSounds() end)
    local done, started = {}, {}
    local handler = registerAnonymousEventHandler("sysDownloadDone", function(_, path)
      if contains(path, downloadName) then
        done[#done + 1] = path
        stopSounds({key = "busted-media-stop-on-done"})
      end
    end)
    onCleanup(function() killAnonymousEventHandler(handler) end)
    collect("sysMediaStarted", started)

    assert.is_true(playSoundFile({name = downloadName, url = fixtureUrl() .. "/media", volume = 60, key = "busted-media-stop-on-done"}))
    waitForCount("sysDownloadDone", done, 1)
    waitForEvent("sysMediaStarted", quietMilliseconds)

    assert.equals(1, #done)
    assert.equals(0, #started)
    assert.equals(0, #getPlayingSounds())
  end)

  it("a stop for other media leaves a file still downloading to play once it lands", function()
    if noFixtureServer() then
      return
    end
    if mediaPlaybackUnavailable() then
      return
    end
    local downloadName = "busted-media-stop-other-download.wav"
    local downloaded = mediaDirectory .. "/" .. downloadName
    lfs.mkdir(mediaDirectory)
    os.remove(downloaded)
    onCleanup(function() os.remove(downloaded) end)
    onCleanup(function() stopSounds() end)

    assert.is_true(playSoundFile({name = downloadName, url = fixtureUrl() .. "/media", volume = 60, key = "busted-media-stop-other-download"}))
    assert.is_true(stopSounds({key = "busted-media-some-other-key"}))
    assert.is_true(stopMusic())
    assert.equals("sysMediaStarted", (waitForEvent("sysMediaStarted", 10000)))
    assert.equals(1, #getPlayingSounds({key = "busted-media-stop-other-download"}))
  end)

  it("purgeMediaCache keeps a file still downloading from starting once it lands", function()
    if noFixtureServer() then
      return
    end
    if mediaPlaybackUnavailable() then
      return
    end
    local downloadName = "busted-media-purge-download.wav"
    local downloaded = mediaDirectory .. "/" .. downloadName
    lfs.mkdir(mediaDirectory)
    preserveMediaDirectory()
    onCleanup(function() os.remove(downloaded) end)
    onCleanup(function() stopSounds() end)
    local done, started = {}, {}
    collect("sysDownloadDone", done)
    collect("sysMediaStarted", started)

    assert.is_true(playSoundFile({name = downloadName, url = fixtureUrl() .. "/media", volume = 60, key = "busted-media-purge-download"}))
    assert.is_true(purgeMediaCache())
    -- Otherwise the download fails to save and raises sysDownloadError, so would never play anyway
    lfs.mkdir(mediaDirectory)
    waitForCount("sysDownloadDone", done, 1)
    waitForEvent("sysMediaStarted", quietMilliseconds)

    assert.equals(1, #done)
    assert.equals(0, #started, "the purge did not reach the file still downloading")
  end)

  it("an MSP Off keeps an MSP sound still downloading from starting once it lands", function()
    if noFixtureServer() then
      return
    end
    if mediaPlaybackUnavailable() then
      return
    end
    local downloadName = "busted-msp-off-download.wav"
    local downloaded = mediaDirectory .. "/" .. downloadName
    lfs.mkdir(mediaDirectory)
    os.remove(downloaded)
    onCleanup(function() os.remove(downloaded) end)
    onCleanup(function() stopSounds() end)
    feedTelnet("<T_IAC><T_DO><O_MSP>")
    onCleanup(function() feedTelnet("<T_IAC><T_DONT><O_MSP>") end)
    local done, started = {}, {}
    collect("sysDownloadDone", done)
    collect("sysMediaStarted", started)

    assert.is_true(receiveMSP("!!SOUND(" .. downloadName .. " U=" .. fixtureUrl() .. "/media/)"))
    assert.is_true(receiveMSP("!!SOUND(Off)"))
    waitForCount("sysDownloadDone", done, 1)
    waitForEvent("sysMediaStarted", quietMilliseconds)

    assert.equals(1, #done, "the MSP sound never reached the download, so this proves nothing")
    assert.equals(0, #started, "the MSP Off did not reach the sound still downloading")
  end)

  it("a play with a priority leaves lower-priority and unprioritized files still downloading to play once they land", function()
    if noFixtureServer() then
      return
    end
    if mediaPlaybackUnavailable() then
      return
    end
    writeSoundFiles()
    local downloads = {
      {name = "busted-media-priority-lower-download.wav", key = "busted-media-priority-lower-download", priority = 30},
      {name = "busted-media-priority-unset-download.wav", key = "busted-media-priority-unset-download"},
    }
    lfs.mkdir(mediaDirectory)
    for _, download in ipairs(downloads) do
      local downloaded = mediaDirectory .. "/" .. download.name
      os.remove(downloaded)
      onCleanup(function() os.remove(downloaded) end)
    end
    onCleanup(function() stopSounds() end)
    local done, played = {}, {}
    collect("sysDownloadDone", done)
    collect("sysMediaStarted", played)
    -- What a player stopped while it is still loading raises instead of a start
    collect("sysMediaFinished", played)
    local function waitForPlayer(key)
      local function seen()
        for _, event in ipairs(played) do
          if event.key == key then
            return true
          end
        end
        return false
      end
      for _ = 1, 20 do
        if seen() then
          return true
        end
        waitForEvent("sysMediaStarted", 500)
      end
      return seen()
    end

    for _, download in ipairs(downloads) do
      assert.is_true(playSoundFile({name = download.name, url = fixtureUrl() .. "/media", volume = 60, priority = download.priority, key = download.key}))
    end
    assert.is_true(playSoundFile({name = longSoundFile, volume = 60, priority = 50, key = "busted-media-priority-local"}))
    -- Still playing, it would outrank the lower-priority download when it lands
    assert.is_true(stopSounds({key = "busted-media-priority-local"}))
    waitForCount("sysDownloadDone", done, 2)
    -- Not a check that both still play: when the unprioritized download lands first, the
    -- priority 30 one landing after it stops it, as any play with a priority does
    for _, download in ipairs(downloads) do
      assert.is_true(waitForPlayer(download.key), "a play with a priority kept " .. download.name .. " from starting")
    end
  end)

  it("a play with a priority leaves a higher-priority file still downloading to play once it lands", function()
    if noFixtureServer() then
      return
    end
    if mediaPlaybackUnavailable() then
      return
    end
    writeSoundFiles()
    local downloadName = "busted-media-priority-higher-download.wav"
    local downloaded = mediaDirectory .. "/" .. downloadName
    lfs.mkdir(mediaDirectory)
    os.remove(downloaded)
    onCleanup(function() os.remove(downloaded) end)
    onCleanup(function() stopSounds() end)

    assert.is_true(playSoundFile({name = downloadName, url = fixtureUrl() .. "/media", volume = 60, priority = 80, key = "busted-media-priority-higher"}))
    assert.is_true(playSoundFile({name = longSoundFile, volume = 60, priority = 50, key = "busted-media-priority-lower-local"}))
    waitForPlaying("busted-media-priority-higher")
    assert.equals(1, #getPlayingSounds({key = "busted-media-priority-higher"}))
  end)

  it("a stop with a priority keeps only files still downloading at or below it from playing", function()
    if noFixtureServer() then
      return
    end
    if mediaPlaybackUnavailable() then
      return
    end
    local above = {name = "busted-media-stop-priority-above.wav", key = "busted-media-stop-priority-above", priority = 80}
    local below = {name = "busted-media-stop-priority-below.wav", key = "busted-media-stop-priority-below", priority = 30}
    lfs.mkdir(mediaDirectory)
    for _, download in ipairs({above, below}) do
      local downloaded = mediaDirectory .. "/" .. download.name
      os.remove(downloaded)
      onCleanup(function() os.remove(downloaded) end)
    end
    onCleanup(function() stopSounds() end)
    local done = {}
    collect("sysDownloadDone", done)

    for _, download in ipairs({above, below}) do
      assert.is_true(playSoundFile({name = download.name, url = fixtureUrl() .. "/media", volume = 60, priority = download.priority, key = download.key}))
    end
    assert.is_true(stopSounds({priority = 50}))
    waitForCount("sysDownloadDone", done, 2)
    waitForPlaying(above.key)
    waitForEvent("sysMediaStarted", quietMilliseconds)

    assert.equals(1, #getPlayingSounds({key = above.key}))
    assert.equals(0, #getPlayingSounds({key = below.key}))
  end)

  it("loadVideoFile reports a download error for a url it cannot fetch from", function()
    -- The preload reaches the same fetch as a play would, so the refusal of a
    -- url that is not http(s) is where a spec can see a load act on its url
    -- without a server to answer it.
    local errors = {}
    local handler = registerAnonymousEventHandler("sysDownloadError", function(_, message, path)
      errors[#errors + 1] = {message = message, path = path}
    end)
    onCleanup(function() killAnonymousEventHandler(handler) end)

    assert.is_true(loadVideoFile({name = "busted-media-absent-load.mkv", url = "ftp://example.invalid/videos"}))
    waitForCount("sysDownloadError", errors, 1)

    -- picked out by name rather than by position: the collector sees every
    -- download error, not only this one's
    local reported
    for _, failure in ipairs(errors) do
      if contains(failure.path, "busted-media-absent-load.mkv") then
        reported = failure
      end
    end
    assert.is_not_nil(reported, "no download error named the file the load asked for")
    assert.is_true(contains(reported.message, "http"), tostring(reported.message))
  end)

  it("playMusicFile starts a track given in the ordered argument form", function()
    if mediaPlaybackUnavailable() then
      return
    end
    writeSoundFiles()
    -- name[,volume][,fadein][,fadeout][,start][,loops][,key][,tag]
    assert.is_true(playMusicFile(longSoundFile, 70, 0, 0, 0, 1, "busted-music-ordered", "busted-music-ordered-tag"))
    assert.equals("sysMediaStarted", (waitForEvent("sysMediaStarted", 5000)))

    local music = getPlayingMusic()
    assert.equals(1, #music)
    assert.equals(longSoundFile, music[1].name)
    assert.equals(70, music[1].volume)
    assert.equals("busted-music-ordered", music[1].key)
    assert.equals("busted-music-ordered-tag", music[1].tag)
  end)

  it("getPlayingMusic filters by name in both argument forms", function()
    if mediaPlaybackUnavailable() then
      return
    end
    writeSoundFiles()
    assert.is_true(playMusicFile({name = longSoundFile, key = "busted-music-filter"}))
    assert.equals("sysMediaStarted", (waitForEvent("sysMediaStarted", 5000)))

    -- name[,key][,tag] as ordered arguments
    assert.equals(1, #getPlayingMusic(longSoundFile))
    assert.equals(1, #getPlayingMusic(longSoundFile, "busted-music-filter"))
    assert.equals(0, #getPlayingMusic(longSoundFile, "busted-music-elsewhere"))
    assert.equals(0, #getPlayingMusic(otherLongSoundFile))
    -- and the same filters as a table
    assert.equals(1, #getPlayingMusic({name = longSoundFile}))
    assert.equals(0, #getPlayingMusic({key = "busted-music-elsewhere"}))
  end)

  it("getPlayingSounds filters by name, key and tag in the ordered argument form", function()
    if mediaPlaybackUnavailable() then
      return
    end
    writeSoundFiles()
    assert.is_true(playSoundFile({name = longSoundFile, key = "busted-ordered-key", tag = "busted-ordered-tag"}))
    assert.equals("sysMediaStarted", (waitForEvent("sysMediaStarted", 5000)))

    -- name[,key][,tag][,priority]
    assert.equals(1, #getPlayingSounds(longSoundFile))
    assert.equals(1, #getPlayingSounds(longSoundFile, "busted-ordered-key", "busted-ordered-tag"))
    assert.equals(0, #getPlayingSounds(longSoundFile, "busted-ordered-key", "busted-other-tag"))
    assert.equals(0, #getPlayingSounds(otherLongSoundFile))
  end)

  it("stopSounds stops only the sound named in the ordered argument form", function()
    if mediaPlaybackUnavailable() then
      return
    end
    local started = {}
    collect("sysMediaStarted", started)

    writeSoundFiles()
    assert.is_true(playSoundFile({name = longSoundFile, key = "busted-stop-named"}))
    waitForCount("sysMediaStarted", started, 1)
    assert.is_true(playSoundFile({name = otherLongSoundFile, key = "busted-stop-spared"}))
    waitForCount("sysMediaStarted", started, 2)
    assert.equals(2, #getPlayingSounds())

    -- name[,key][,tag][,priority][,fadeaway][,fadeout]
    assert.is_true(stopSounds(longSoundFile))
    local playing = getPlayingSounds()
    assert.equals(1, #playing)
    assert.equals(otherLongSoundFile, playing[1].name)
  end)

  it("stopMusic stops only the track named in the ordered argument form", function()
    if mediaPlaybackUnavailable() then
      return
    end
    local started = {}
    collect("sysMediaStarted", started)

    writeSoundFiles()
    assert.is_true(playMusicFile({name = longSoundFile, key = "busted-music-stop-named"}))
    waitForCount("sysMediaStarted", started, 1)
    assert.is_true(playMusicFile({name = otherLongSoundFile, key = "busted-music-stop-spared"}))
    waitForCount("sysMediaStarted", started, 2)
    assert.equals(2, #getPlayingMusic())

    -- name[,key][,tag][,fadeaway][,fadeout]
    assert.is_true(stopMusic(longSoundFile))
    local music = getPlayingMusic()
    assert.equals(1, #music)
    assert.equals(otherLongSoundFile, music[1].name)
  end)

  it("stopMusic stops only the track its table form names", function()
    if mediaPlaybackUnavailable() then
      return
    end
    -- stopMusic's table parser had only ever been reached with an argument it
    -- refuses, so the filter it builds - and the stop it then performs - had
    -- nothing holding them.
    local started = {}
    collect("sysMediaStarted", started)

    writeSoundFiles()
    assert.is_true(playMusicFile({name = longSoundFile, key = "busted-music-table-stopped"}))
    waitForCount("sysMediaStarted", started, 1)
    assert.is_true(playMusicFile({name = otherLongSoundFile, key = "busted-music-table-spared"}))
    waitForCount("sysMediaStarted", started, 2)
    assert.equals(2, #getPlayingMusic())

    -- a key that matches nothing stops nothing
    assert.is_true(stopMusic({key = "busted-music-table-absent"}))
    assert.equals(2, #getPlayingMusic())

    assert.is_true(stopMusic({key = "busted-music-table-stopped"}))
    local music = getPlayingMusic()
    assert.equals(1, #music)
    assert.equals(otherLongSoundFile, music[1].name)
    assert.equals("busted-music-table-spared", music[1].key)
  end)

  it("pauseMusic and getPausedMusic take the same key filter", function()
    if mediaPlaybackUnavailable() then
      return
    end
    local started = {}
    collect("sysMediaStarted", started)

    writeSoundFiles()
    assert.is_true(playMusicFile({name = longSoundFile, key = "busted-music-parked-key"}))
    waitForCount("sysMediaStarted", started, 1)
    assert.is_true(playMusicFile({name = otherLongSoundFile, key = "busted-music-playing-key"}))
    waitForCount("sysMediaStarted", started, 2)

    assert.is_true(pauseMusic({key = "busted-music-parked-key"}))
    assert.equals(1, #getPlayingMusic())
    local paused = getPausedMusic()
    assert.equals(1, #paused)
    assert.equals(longSoundFile, paused[1].name)
    assert.equals(1, #getPausedMusic({key = "busted-music-parked-key"}))
    assert.equals(0, #getPausedMusic({key = "busted-music-playing-key"}))
  end)

  it("getPausedSounds takes the same key filter as the sound that was paused", function()
    if mediaPlaybackUnavailable() then
      return
    end
    local started = {}
    collect("sysMediaStarted", started)

    writeSoundFiles()
    assert.is_true(playSoundFile({name = longSoundFile, key = "busted-sound-parked-key"}))
    waitForCount("sysMediaStarted", started, 1)
    assert.is_true(pauseSounds({key = "busted-sound-parked-key"}))

    assert.equals(1, #getPausedSounds({key = "busted-sound-parked-key"}))
    assert.equals(0, #getPausedSounds({key = "busted-sound-never-played"}))
    assert.equals(0, #getPausedSounds({name = otherLongSoundFile}))
  end)

  it("playVideoFile plays into the label its key names and the video family reports it", function()
    if videoWidgetUnavailable() or mediaPlaybackUnavailable() then
      return
    end
    -- The file is the same silent WAV the sound specs use: what makes this a
    -- video request is the type it is made as, which is what decides the widget
    -- setup, the list it is tracked in and the media type its events carry. A
    -- decodable picture would only change what the video widget draws.
    withVideoLabel()
    writeSoundFiles()
    assert.equals(0, #getPlayingVideos())

    assert.is_true(playVideoFile({name = longSoundFile, key = videoLabel, tag = "busted-video-tag"}))
    local event, file, _, mediaType, key, tag = waitForEvent("sysMediaStarted", 5000)
    assert.equals("sysMediaStarted", event)
    assert.equals(longSoundFile, file)
    assert.equals("video", mediaType)
    assert.equals(videoLabel, key)
    assert.equals("busted-video-tag", tag)

    local playing = getPlayingVideos()
    assert.equals(1, #playing)
    assert.equals(longSoundFile, playing[1].name)
    assert.equals(videoLabel, playing[1].key)
    -- videos are tracked apart from sounds and music
    assert.equals(0, #getPlayingSounds())
    assert.equals(0, #getPlayingMusic())
    assert.equals(1, #getPlayingVideos({key = videoLabel}))
    assert.equals(0, #getPlayingVideos({key = "busted-video-other-key"}))

    assert.is_true(pauseVideos())
    assert.equals(0, #getPlayingVideos())
    local paused = getPausedVideos()
    assert.equals(1, #paused)
    assert.equals(longSoundFile, paused[1].name)
    assert.equals(1, #getPausedVideos({name = longSoundFile}))

    -- resumed by playing the same file again, like sounds and music are
    assert.is_true(playVideoFile({name = longSoundFile, key = videoLabel}))
    assert.equals(1, #getPlayingVideos())
    assert.equals(0, #getPausedVideos())

    assert.is_true(stopVideos())
    assert.equals(0, #getPlayingVideos())
  end)

  it("the video pause and stop table forms act only on the key they name", function()
    if videoWidgetUnavailable() or mediaPlaybackUnavailable() then
      return
    end
    -- pauseVideos and stopVideos take a table and nothing else, and every spec
    -- so far reached their parsers either with an argument they refuse or with
    -- no argument at all - which is a different branch of the public call that
    -- never enters the parser. Neither filter had a covering assertion.
    withVideoLabel()
    writeSoundFiles()
    assert.is_true(playVideoFile({name = longSoundFile, key = videoLabel}))
    assert.equals("sysMediaStarted", (waitForEvent("sysMediaStarted", 5000)))
    assert.equals(1, #getPlayingVideos())

    -- a filter naming another key leaves the video playing
    assert.is_true(pauseVideos({key = "busted-video-table-absent"}))
    assert.equals(1, #getPlayingVideos())
    assert.equals(0, #getPausedVideos())

    assert.is_true(pauseVideos({key = videoLabel}))
    assert.equals(0, #getPlayingVideos())
    assert.equals(1, #getPausedVideos())

    -- resumed by playing the same file again, so the stop below has something
    -- left to stop
    assert.is_true(playVideoFile({name = longSoundFile, key = videoLabel}))
    assert.equals(1, #getPlayingVideos())

    assert.is_true(stopVideos({key = "busted-video-table-absent"}))
    assert.equals(1, #getPlayingVideos())

    assert.is_true(stopVideos({key = videoLabel}))
    assert.equals(0, #getPlayingVideos())
  end)

  it("a video asked to close takes its label off screen when it ends", function()
    if videoWidgetUnavailable() or mediaPlaybackUnavailable() then
      return
    end
    -- close = true asks for the label the video is drawn into to be taken back
    -- when the track ends, and no other spec passes it - so without this one
    -- TMedia never reaches the emit behind it. What TMainConsole does with that
    -- is hide the label, not the video widget on it, which is why windowVisible
    -- can see the far end of the wire at all: cut the emit or the connect and
    -- the assertion below stays true.
    withVideoLabel()
    writeSoundFiles()

    local finished = {}
    collect("sysMediaFinished", finished)

    assert.is_true(playVideoFile({name = longSoundFile, key = videoLabel, tag = "busted-video-close", close = true}))
    assert.equals("sysMediaStarted", (waitForEvent("sysMediaStarted", 5000)))
    assert.equals(1, #getPlayingVideos())
    assert.is_true(windowVisible(videoLabel), "the label was off screen while the video played, so hiding it again could not be observed")

    assert.is_true(stopVideos())
    assert.equals(0, #getPlayingVideos())

    -- Waited on by tag, not by count: nothing says the only ending this handler
    -- hears is this spec's, and a wait for one event would return on someone
    -- else's and then look for a tag that has not arrived yet.
    local ended
    for _ = 1, 5 do
      for _, event in ipairs(finished) do
        if event.tag == "busted-video-close" then
          ended = event
        end
      end
      if ended then
        break
      end
      waitForEvent("sysMediaFinished", 1000)
    end
    assert.is_not_nil(ended, "the video that asked to close raised no sysMediaFinished of its own")
    assert.equals(longSoundFile, ended.file)
    assert.equals("video", ended.mediaType)
    assert.equals(videoLabel, ended.key)

    -- The ending is announced from inside the stop, but the hide is not: it runs
    -- a turn later from the deferred release, so it needs a wait of its own.
    local hidden = false
    for _ = 1, 10 do
      if not windowVisible(videoLabel) then
        hidden = true
        break
      end
      pumpEvents(100)
    end
    assert.is_true(hidden, "a stopped video left its label on screen: TMedia::signal_hideVideoOutput no longer reaches TMainConsole::hideVideoOutput")
  end)

  it("a video that never asked to close leaves its label on screen", function()
    if videoWidgetUnavailable() or mediaPlaybackUnavailable() then
      return
    end
    -- The other side of the same gate. Without it, a hide that fired for every
    -- ending would satisfy the spec above just as well.
    withVideoLabel()
    writeSoundFiles()

    assert.is_true(playVideoFile({name = longSoundFile, key = videoLabel}))
    assert.equals("sysMediaStarted", (waitForEvent("sysMediaStarted", 5000)))
    assert.is_true(windowVisible(videoLabel))

    assert.is_true(stopVideos())
    assert.equals(0, #getPlayingVideos())

    -- Long enough to outlast a deferred turn that ran and did nothing - it is a
    -- singleShot(0), so this much event loop is many turns. VideoOutputHideTest
    -- pins the same case against the release actually having happened, which is
    -- not observable from here.
    pumpEvents(quietMilliseconds)
    assert.is_true(windowVisible(videoLabel), "a video that never asked to close still took its label off screen when it stopped")
  end)

  it("a video asked to close leaves the miniconsole it played in on screen", function()
    if videoWidgetUnavailable() or mediaPlaybackUnavailable() then
      return
    end
    -- close = true takes back only a label: the gate on it reads which kind of
    -- widget the video went to, so it has to be told a miniconsole is not one.
    local videoWindow = "busted-media-video-window"
    createMiniConsole(videoWindow, 0, 0, 40, 40)
    showWindow(videoWindow)
    onCleanup(function() hideWindow(videoWindow) end)
    writeSoundFiles()

    assert.is_true(playVideoFile({name = longSoundFile, key = videoWindow, close = true}))
    assert.equals("sysMediaStarted", (waitForEvent("sysMediaStarted", 5000)))
    assert.is_true(windowVisible(videoWindow))
    -- Asked again while it plays, the request's own settings replace the player's
    assert.is_true(playVideoFile({name = longSoundFile, key = videoWindow, close = true}))
    assert.equals(1, #getPlayingVideos())

    assert.is_true(stopVideos())
    assert.equals(0, #getPlayingVideos())

    pumpEvents(quietMilliseconds)
    assert.is_true(windowVisible(videoWindow), "a video asked to close took the miniconsole it played in off screen")
  end)

  it("the closing caption of a stop is printed a turn after the call, not inside it", function()
    if mediaPlaybackUnavailable() then
      return
    end
    -- TMedia::releaseMediaSourceAfterEvents() ends a playback one event-loop
    -- turn late, so that a looping track's EndOfMedia can still restart it
    -- (#9566). No event can see that deferral - on a backend that reports the
    -- stop synchronously sysMediaFinished is raised from inside the call, and
    -- on one that does not it merely arrives later - but the closing caption is
    -- the other half of the same ending, and the deferred turn is what prints
    -- it. Closed captions are off by default, so turning them on is what makes
    -- it reachable at all.
    local captionKey = "busted-caption-deferred"
    local wasCaptioned = getConfig("enableClosedCaption")
    onCleanup(function() setConfig("enableClosedCaption", wasCaptioned) end)
    assert.is_true(setConfig("enableClosedCaption", true))

    -- Counted by key, not by line delta: the window between mark and the last
    -- line does receive captions from other specs, because a playback stopped
    -- in an earlier one prints its own caption a turn later, by which time
    -- captions are on. The key filter is what keeps those out, so do not
    -- simplify this into a line count. Counted from the buffer's last line
    -- rather than from the one after it, too: that line is still open, so the
    -- first caption completes it instead of starting a line of its own.
    local mark = getLastLineNumber("main")
    local function captionCount()
      local last = getLastLineNumber("main")
      if last < mark then
        return 0
      end
      local seen = 0
      for _, line in ipairs(getLines("main", mark, last + 1)) do
        if line:find(captionKey, 1, true) then
          seen = seen + 1
        end
      end
      return seen
    end

    local finished = {}
    collect("sysMediaFinished", finished)

    writeSoundFiles()
    assert.is_true(playSoundFile({name = longSoundFile, key = captionKey}))
    assert.equals("sysMediaStarted", (waitForEvent("sysMediaStarted", 5000)))
    -- the opening caption is printed by the same handler that raised the event
    -- waited for above, so let that turn run out before counting
    pumpEvents(250)
    local opened = captionCount()
    assert.equals(1, opened, "the opening caption did not reach the console")

    assert.is_true(stopSounds())
    -- checked before anything is waited on: nothing may have printed yet
    assert.equals(opened, captionCount(), "the closing caption was printed inside the stop instead of a turn later")

    if #finished == 0 then
      waitForEvent("sysMediaFinished", 5000)
    end
    pumpEvents(250)
    assert.equals(opened + 1, captionCount(), "the deferred turn printed no closing caption")
  end)

  it("playVideoFile starts nothing when its key names no widget to draw into", function()
    if mediaPlaybackUnavailable() then
      return
    end
    writeSoundFiles()
    -- The request is understood, so it reports success; the widget lookup then
    -- turns up nothing and the playback never starts. Nothing but the video
    -- list says so, which is why this is worth holding to.
    assert.is_true(playVideoFile({name = longSoundFile, key = "busted-media-no-such-widget"}))
    assert.equals(0, #getPlayingVideos())
    assert.equals(0, #getPausedVideos())
  end)

  it("playSoundFile clamps a volume outside 1 to 100 and reports the clamped value", function()
    if mediaPlaybackUnavailable() then
      return
    end
    writeSoundFiles()
    -- the table form and the ordered form clamp in parsers of their own, so
    -- each is asked for a volume no player could be set to
    assert.is_true(playSoundFile({name = longSoundFile, key = "busted-volume-high", volume = 150}))
    assert.equals("sysMediaStarted", (waitForEvent("sysMediaStarted", 5000)))
    local loud = getPlayingSounds({key = "busted-volume-high"})
    assert.equals(1, #loud)
    assert.equals(100, loud[1].volume)

    assert.is_true(stopSounds())
    assert.equals(0, #getPlayingSounds())

    assert.is_true(playSoundFile(longSoundFile, -20, nil, nil, nil, nil, "busted-volume-low"))
    assert.equals("sysMediaStarted", (waitForEvent("sysMediaStarted", 5000)))
    local quiet = getPlayingSounds({key = "busted-volume-low"})
    assert.equals(1, #quiet)
    assert.equals(1, quiet[1].volume)
  end)

  it("playSoundFile clamps a priority outside 1 to 100 and reports the clamped value", function()
    if mediaPlaybackUnavailable() then
      return
    end
    writeSoundFiles()
    assert.is_true(playSoundFile({name = longSoundFile, key = "busted-priority-high", priority = 500}))
    assert.equals("sysMediaStarted", (waitForEvent("sysMediaStarted", 5000)))
    local top = getPlayingSounds({key = "busted-priority-high"})
    assert.equals(1, #top)
    assert.equals(100, top[1].priority)

    assert.is_true(stopSounds())
    assert.equals(0, #getPlayingSounds())

    assert.is_true(playSoundFile({name = longSoundFile, key = "busted-priority-low", priority = -5}))
    assert.equals("sysMediaStarted", (waitForEvent("sysMediaStarted", 5000)))
    local bottom = getPlayingSounds({key = "busted-priority-low"})
    assert.equals(1, #bottom)
    assert.equals(1, bottom[1].priority)
  end)

  it("a loop count of zero or below minus one plays a single pass", function()
    if mediaPlaybackUnavailable() then
      return
    end
    local finished, started = {}, {}
    collect("sysMediaFinished", finished)
    collect("sysMediaStarted", started)

    writeSoundFiles()
    -- -1 asks for an endless repeat and anything above zero for that many
    -- passes; zero and everything below -1 mean nothing, and fall back to a
    -- single pass rather than to a playlist with no entries in it
    assert.is_true(playSoundFile({name = soundFile, key = "busted-loops-zero", loops = 0}))
    waitForCount("sysMediaFinished", finished, 1)
    assert.equals(1, #started)
    assert.equals(1, #finished)

    assert.is_true(playSoundFile(soundFile, 50, nil, nil, nil, -5, "busted-loops-negative"))
    waitForCount("sysMediaFinished", finished, 2)
    assert.equals(2, #started)
    assert.equals(2, #finished)
  end)

  it("the priority filter names a ceiling for which sound is listed and stopped", function()
    if mediaPlaybackUnavailable() then
      return
    end
    local finished = {}
    collect("sysMediaFinished", finished)

    writeSoundFiles()
    assert.is_true(playSoundFile({name = longSoundFile, key = "busted-priority-ceiling", priority = 90}))
    assert.equals("sysMediaStarted", (waitForEvent("sysMediaStarted", 5000)))

    -- name[,key][,tag][,priority]: a player whose own priority is above the one
    -- asked for is passed over, by the query and by the stop alike
    assert.equals(0, #getPlayingSounds(nil, nil, nil, 10))
    assert.equals(1, #getPlayingSounds(nil, nil, nil, 95))

    assert.is_true(stopSounds(nil, nil, nil, 10))
    pumpEvents(250)
    assert.equals(0, #finished)
    assert.equals(1, #getPlayingSounds())

    assert.is_true(stopSounds(nil, nil, nil, 95))
    waitForCount("sysMediaFinished", finished, 1)
    assert.equals(1, #finished)
    assert.equals("busted-priority-ceiling", finished[1].key)
  end)

  it("a stop takes a sound at its own priority, while a prioritised play leaves a copy at its priority playing", function()
    if mediaPlaybackUnavailable() then
      return
    end
    local started, finished = {}, {}
    collect("sysMediaStarted", started)
    collect("sysMediaFinished", finished)
    writeSoundFiles()

    -- making room for a prioritised play takes only what is below it, so a second copy at the same
    -- priority starts alongside the first
    assert.is_true(playSoundFile({name = longSoundFile, key = "busted-same-priority-1", priority = 60}))
    assert.is_true(playSoundFile({name = longSoundFile, key = "busted-same-priority-2", priority = 60}))
    waitForCount("sysMediaStarted", started, 2)
    assert.equals(2, #getPlayingSounds())

    -- a stop takes its priority and below, as Client.Media.Stop's does
    assert.is_true(stopSounds({priority = 59}))
    pumpEvents(250)
    assert.equals(2, #getPlayingSounds(), "a stop below the sounds' priority took them")
    assert.is_true(stopSounds({priority = 60}))
    waitForCount("sysMediaFinished", finished, 2)
    assert.equals(0, #getPlayingSounds(), "a stop at the sounds' own priority left them playing")
  end)

  it("a sound played under the key of one already playing replaces it", function()
    if mediaPlaybackUnavailable() then
      return
    end
    local finished, started = {}, {}
    collect("sysMediaFinished", finished)
    collect("sysMediaStarted", started)

    writeSoundFiles()
    -- Sounds are not matched to a player already holding one the way music is,
    -- so two of them play at once unless something ends the first. A shared key
    -- is what does, and only because the file behind it differs.
    assert.is_true(playSoundFile({name = longSoundFile, key = "busted-key-swap"}))
    waitForCount("sysMediaStarted", started, 1)

    assert.is_true(playSoundFile({name = otherLongSoundFile, key = "busted-key-swap"}))
    waitForCount("sysMediaStarted", started, 2)
    waitForCount("sysMediaFinished", finished, 1)

    assert.equals(1, #finished)
    assert.equals(longSoundFile, finished[1].file)
    local playing = getPlayingSounds({key = "busted-key-swap"})
    assert.equals(1, #playing)
    assert.equals(otherLongSoundFile, playing[1].name)
  end)

  it("a sound with a priority is replaced by another played under its key", function()
    if mediaPlaybackUnavailable() then
      return
    end
    local finished, started = {}, {}
    collect("sysMediaFinished", finished)
    collect("sysMediaStarted", started)

    writeSoundFiles()
    -- the sound is stopped by its own details, priority and all, so it is under that stop
    assert.is_true(playSoundFile({name = longSoundFile, key = "busted-key-swap-priority", priority = 60}))
    waitForCount("sysMediaStarted", started, 1)

    assert.is_true(playSoundFile({name = otherLongSoundFile, key = "busted-key-swap-priority"}))
    waitForCount("sysMediaStarted", started, 2)
    waitForCount("sysMediaFinished", finished, 1)

    assert.equals(1, #finished, "a sound with a priority kept playing once another took its key")
    assert.equals(longSoundFile, finished[1].file)
    local playing = getPlayingSounds({key = "busted-key-swap-priority"})
    assert.equals(1, #playing)
    assert.equals(otherLongSoundFile, playing[1].name)
  end)

  it("a sound named by an absolute path is copied into the profile's media directory", function()
    if mediaPlaybackUnavailable() then
      return
    end
    -- Only the API may name a file outside the media directory. TMedia copies
    -- it in under _profile/ and the folders it came from, plays the copy, and
    -- answers every later request for it under the name the copy has.
    local outsideName = "busted-media-outside.wav"
    local outside = getMudletHomeDir() .. "/" .. outsideName
    local handle = io.open(outside, "wb")
    assert.is_not_nil(handle, "could not write the media fixture " .. outsideName)
    handle:write(silentWav(10000))
    handle:close()
    onCleanup(function() os.remove(outside) end)

    local copied = mediaDirectory .. "/_profile/" .. outsideName
    lfs.mkdir(mediaDirectory)
    onCleanup(function() lfs.rmdir(mediaDirectory .. "/_profile") end)
    os.remove(copied)
    onCleanup(function() os.remove(copied) end)

    assert.is_true(playSoundFile({name = outside, key = "busted-absolute"}))
    local event, file, path = waitForEvent("sysMediaStarted", 5000)
    assert.equals("sysMediaStarted", event)
    assert.equals(outsideName, file)
    assert.equals(copied, eventPath(path))
    assert.is_not_nil(lfs.attributes(copied, "mode"), "the absolute path was played without being copied in")

    local playing = getPlayingSounds({name = outside})
    assert.equals(1, #playing)
    assert.equals("_profile/" .. outsideName, playing[1].name)
  end)

  -- An absolute path plays from the copy made of it in the media directory,
  -- so every call that names the absolute path again has to turn it into the
  -- copy's name to match. The pause, resume and stop tests below each reach
  -- one of those calls only, naming the playback by its key everywhere else.
  local function writeOutsideFile(fileName, subdirectory, milliseconds)
    local directory = getMudletHomeDir() .. (subdirectory and ("/" .. subdirectory) or "")
    lfs.mkdir(directory)
    -- registered first, so it runs after the file in it has gone
    if subdirectory then
      onCleanup(function() lfs.rmdir(directory) end)
    end
    local path = directory .. "/" .. fileName
    local handle = io.open(path, "wb")
    assert.is_not_nil(handle, "could not write the media fixture " .. fileName)
    handle:write(silentWav(milliseconds or 10000))
    handle:close()
    onCleanup(function() os.remove(path) end)
    local copied = mediaDirectory .. "/_profile/" .. (subdirectory and (subdirectory .. "/") or "") .. fileName
    lfs.mkdir(mediaDirectory)
    onCleanup(function() lfs.rmdir(mediaDirectory .. "/_profile") end)
    if subdirectory then
      onCleanup(function() lfs.rmdir(mediaDirectory .. "/_profile/" .. subdirectory) end)
    end
    os.remove(copied)
    onCleanup(function() os.remove(copied) end)
    return path, copied
  end

  it("pauseSounds pauses a sound named by the absolute path it was played from", function()
    if mediaPlaybackUnavailable() then
      return
    end
    local outsideName = "busted-media-outside-pause.wav"
    local outside = writeOutsideFile(outsideName)
    onCleanup(function() stopSounds() end)

    assert.is_true(playSoundFile({name = outside, key = "busted-absolute-pause"}))
    assert.equals("sysMediaStarted", (waitForEvent("sysMediaStarted", 5000)))

    assert.is_true(pauseSounds({name = outside}))
    local paused = getPausedSounds({key = "busted-absolute-pause"})
    assert.equals(1, #paused, "pausing by the absolute path left the copy playing")
    assert.equals(1, #getPausedSounds({name = outside}), "the paused copy was not found by the absolute path")
    assert.equals("_profile/" .. outsideName, paused[1].name)
  end)

  it("updateSounds moves a sound named by the absolute path it was played from, or by its bare name", function()
    if mediaPlaybackUnavailable() then
      return
    end
    local outsideName = "busted-media-outside-update.wav"
    local outside = writeOutsideFile(outsideName)
    onCleanup(function() stopSounds() end)

    assert.is_true(playSoundFile({name = outside, key = "busted-absolute-update"}))
    assert.equals("sysMediaStarted", (waitForEvent("sysMediaStarted", 5000)))

    assert.is_true(updateSounds({name = outside, pan = 30}))
    assert.equals(30, getPlayingSounds({key = "busted-absolute-update"})[1].pan, "updating by the absolute path left the copy where it was")
    assert.is_true(updateSounds({name = outsideName, pan = -30}))
    assert.equals(-30, getPlayingSounds({key = "busted-absolute-update"})[1].pan, "updating by the bare name left the copy where it was")
  end)

  it("playing a paused sound's absolute path again resumes it", function()
    if mediaPlaybackUnavailable() then
      return
    end
    local outside = writeOutsideFile("busted-media-outside-resume.wav")
    onCleanup(function() stopSounds() end)
    local finished = {}
    collect("sysMediaFinished", finished)

    assert.is_true(playSoundFile({name = outside, key = "busted-absolute-resume"}))
    assert.equals("sysMediaStarted", (waitForEvent("sysMediaStarted", 5000)))
    assert.is_true(pauseSounds({key = "busted-absolute-resume"}))
    assert.equals(1, #getPausedSounds({key = "busted-absolute-resume"}))

    assert.is_true(playSoundFile({name = outside, key = "busted-absolute-resume"}))
    pumpEvents(250)
    assert.equals(0, #getPausedSounds(), "playing the absolute path again left the copy paused")
    assert.equals(0, #finished, "playing the absolute path again ended the paused copy instead of resuming it")
    assert.equals(1, #getPlayingSounds({key = "busted-absolute-resume"}))
  end)

  it("stopSounds and stopMusic stop what was played from an absolute path", function()
    if mediaPlaybackUnavailable() then
      return
    end
    local outsideName = "busted-media-outside-stop.wav"
    local outside = writeOutsideFile(outsideName)
    local finished = {}
    collect("sysMediaFinished", finished)

    local cases = {
      {play = playSoundFile, stop = stopSounds, query = getPlayingSounds, key = "busted-absolute-stop-sound"},
      {play = playMusicFile, stop = stopMusic, query = getPlayingMusic, key = "busted-absolute-stop-music"},
    }
    for index, case in ipairs(cases) do
      onCleanup(function() case.stop() end)
      assert.is_true(case.play({name = outside, key = case.key}))
      assert.equals("sysMediaStarted", (waitForEvent("sysMediaStarted", 5000)))

      assert.is_true(case.stop({name = outside}))
      waitForCount("sysMediaFinished", finished, index)
      assert.equals(index, #finished, "stopping " .. case.key .. " by the absolute path left the copy playing")
      assert.equals(outsideName, finished[index].file)
      assert.equals(0, #case.query())
    end
  end)

  it("an absolute path given with a backslash separator is stopped under that same path", function()
    if mediaPlaybackUnavailable() then
      return
    end
    -- the Lua functions turn a backslash into a slash before the media engine
    -- sees the name, so play and stop both get the plain absolute path and the
    -- stop has to turn it into the copy's name as the one above does
    local outsideName = "busted-media-outside-backslash.wav"
    local outside = writeOutsideFile(outsideName, "busted-media-outside-dir")
    local asWritten = outside:gsub("/(busted%-media%-outside%-backslash%.wav)$", "\\%1")
    assert.are_not.equals(outside, asWritten)
    onCleanup(function() stopSounds() end)
    local finished = {}
    collect("sysMediaFinished", finished)

    assert.is_true(playSoundFile({name = asWritten, key = "busted-absolute-backslash"}))
    assert.equals("sysMediaStarted", (waitForEvent("sysMediaStarted", 5000)))

    assert.is_true(stopSounds({name = asWritten}))
    waitForCount("sysMediaFinished", finished, 1)
    assert.equals(1, #finished, "stopping by the path given with a backslash left the copy playing")
  end)

  it("two files sharing a name in different folders each play their own copy", function()
    if mediaPlaybackUnavailable() then
      return
    end
    local sand, sandCopy = writeOutsideFile("busted-media-shared.wav", "busted-media-sand")
    -- a longer file, so the two copies can be told apart by size
    local sword, swordCopy = writeOutsideFile("busted-media-shared.wav", "busted-media-sword", 20000)
    onCleanup(function() stopSounds() end)
    local finished = {}
    collect("sysMediaFinished", finished)

    assert.is_true(playSoundFile({name = sand, key = "busted-shared-sand"}))
    local _, _, sandPath = waitForEvent("sysMediaStarted", 5000)
    assert.is_true(playSoundFile({name = sword, key = "busted-shared-sword"}))
    local _, _, swordPath = waitForEvent("sysMediaStarted", 5000)

    assert.equals(sandCopy, eventPath(sandPath))
    assert.equals(swordCopy, eventPath(swordPath), "the second file played the first one's copy")
    assert.are_not.equals(lfs.attributes(sandCopy, "size"), lfs.attributes(swordCopy, "size"))

    assert.equals(1, #getPlayingSounds({name = sand}))
    assert.is_true(stopSounds({name = sand}))
    waitForCount("sysMediaFinished", finished, 1)
    pumpEvents(250)
    assert.equals(1, #finished, "stopping one file stopped the other one sharing its name")
    assert.equals("busted-shared-sand", finished[1].key)
    assert.equals(1, #getPlayingSounds({name = sword}))
  end)

  it("playing a file does not resume a paused one sharing its name", function()
    if mediaPlaybackUnavailable() then
      return
    end
    local sand = writeOutsideFile("busted-media-shared-paused.wav", "busted-media-sand-paused")
    local sword, swordCopy = writeOutsideFile("busted-media-shared-paused.wav", "busted-media-sword-paused")
    onCleanup(function() stopSounds() end)

    assert.is_true(playSoundFile({name = sand, key = "busted-shared-paused-sand"}))
    assert.equals("sysMediaStarted", (waitForEvent("sysMediaStarted", 5000)))
    assert.is_true(pauseSounds({key = "busted-shared-paused-sand"}))

    assert.is_true(playSoundFile({name = sword, key = "busted-shared-paused-sword"}))
    local _, _, path = waitForEvent("sysMediaStarted", 5000)
    assert.equals(swordCopy, eventPath(path), "playing the second file resumed the first")
    -- as playing any other sound does, it ended the paused one
    assert.equals(0, #getPausedSounds({key = "busted-shared-paused-sand"}))
  end)

  -- A script can name the file alone, though its copy is filed under the folders it came from
  it("a sound played from an absolute path is found by its bare name, and captioned with it", function()
    if mediaPlaybackUnavailable() then
      return
    end
    local key = "busted-absolute-bare-name"
    local wasCaptioned = getConfig("enableClosedCaption")
    onCleanup(function() setConfig("enableClosedCaption", wasCaptioned) end)
    assert.is_true(setConfig("enableClosedCaption", true))
    local outsideName = "busted-media-bare-name.wav"
    local outside = writeOutsideFile(outsideName, "busted-media-bare-dir")
    onCleanup(function() stopSounds() end)
    local finished = {}
    collect("sysMediaFinished", finished)

    local mark = getLastLineNumber("main")
    assert.is_true(playSoundFile({name = outside, key = key}))
    assert.equals("sysMediaStarted", (waitForEvent("sysMediaStarted", 5000)))
    -- as in the closing-caption spec above, let the turn that printed the caption run out before reading it
    pumpEvents(250)
    local caption
    for _, line in ipairs(getLines("main", mark, getLastLineNumber("main") + 1)) do
      if line:find(key, 1, true) then
        caption = line
      end
    end
    assert.is_truthy(caption and caption:find('"' .. outsideName .. '"', 1, true), "the caption did not name the file itself: " .. tostring(caption))

    assert.equals(1, #getPlayingSounds({name = outsideName}), "the bare name did not find the sound played from an absolute path")
    assert.is_true(pauseSounds({name = outsideName}))
    assert.equals(1, #getPausedSounds({name = outsideName}), "the bare name did not pause the sound played from an absolute path")
    assert.is_true(stopSounds({name = outsideName}))
    waitForCount("sysMediaFinished", finished, 1)
    assert.equals(1, #finished, "the bare name did not stop the sound played from an absolute path")
    assert.equals(key, finished[1].key)
  end)

  -- Stops and queries match a bare name to a file played from an absolute path; a play must not, or a
  -- media-folder file would resume another folder's paused file of the same name
  it("playing a media-folder file by its bare name does not resume a paused file of that name from elsewhere", function()
    if mediaPlaybackUnavailable() then
      return
    end
    local sharedName = "busted-media-bare-resume.wav"
    local outside = writeOutsideFile(sharedName, "busted-media-bare-resume-dir")
    local inMedia = mediaDirectory .. "/" .. sharedName
    local handle = io.open(inMedia, "wb")
    assert.is_not_nil(handle, "could not write the media fixture " .. inMedia)
    handle:write(silentWav(10000))
    handle:close()
    onCleanup(function() os.remove(inMedia) end)
    onCleanup(function() stopSounds() end)

    assert.is_true(playSoundFile({name = outside, key = "busted-bare-resume-outside"}))
    assert.equals("sysMediaStarted", (waitForEvent("sysMediaStarted", 5000)))
    assert.is_true(pauseSounds({key = "busted-bare-resume-outside"}))

    assert.is_true(playSoundFile({name = sharedName, key = "busted-bare-resume-media"}))
    local _, _, path, _, key = waitForEvent("sysMediaStarted", 5000)
    assert.equals("busted-bare-resume-media", key, "playing the media-folder file resumed the other folder's paused copy")
    assert.equals(inMedia, eventPath(path))
  end)

  it("a sound named by a path through a symlink is matched by its real path", function()
    if mediaPlaybackUnavailable() then
      return
    end
    if not lfs.link then
      pending("this lfs has no link()")
      return
    end
    local real = writeOutsideFile("busted-media-linked.wav", "busted-media-real")
    local linkDirectory = getMudletHomeDir() .. "/busted-media-link"
    -- a Windows directory link is removed with rmdir, anything else with remove
    local function removeLink()
      os.remove(linkDirectory)
      lfs.rmdir(linkDirectory)
    end
    removeLink()
    if not lfs.link(getMudletHomeDir() .. "/busted-media-real", linkDirectory, true) then
      pending("this system would not make a symbolic link here")
      return
    end
    onCleanup(removeLink)
    onCleanup(function() stopSounds() end)
    local finished = {}
    collect("sysMediaFinished", finished)
    local throughLink = linkDirectory .. "/busted-media-linked.wav"

    assert.is_true(playSoundFile({name = throughLink, key = "busted-linked"}))
    assert.equals("sysMediaStarted", (waitForEvent("sysMediaStarted", 5000)))
    assert.is_true(stopSounds({name = real}))
    waitForCount("sysMediaFinished", finished, 1)
    assert.equals(1, #finished, "stopping by the real path left the sound played through the symlink playing")

    -- and by the path it was played from once that no longer leads to it
    assert.is_true(playSoundFile({name = throughLink, key = "busted-linked-gone"}))
    assert.equals("sysMediaStarted", (waitForEvent("sysMediaStarted", 5000)))
    removeLink()
    assert.is_true(stopSounds({name = throughLink}))
    waitForCount("sysMediaFinished", finished, 2)
    assert.equals(2, #finished, "the path a sound was played from stopped matching once its symlink was removed")
  end)

  it("a file already in the media directory plays where it is", function()
    if mediaPlaybackUnavailable() then
      return
    end
    local subdirectory = mediaDirectory .. "/busted-media-in-media"
    lfs.mkdir(mediaDirectory)
    lfs.mkdir(subdirectory)
    onCleanup(function() lfs.rmdir(subdirectory) end)
    local inMedia = subdirectory .. "/busted-media-in-media.wav"
    local handle = io.open(inMedia, "wb")
    assert.is_not_nil(handle, "could not write the media fixture " .. inMedia)
    handle:write(silentWav(10000))
    handle:close()
    onCleanup(function() os.remove(inMedia) end)
    onCleanup(function() stopSounds() end)
    local finished = {}
    collect("sysMediaFinished", finished)

    assert.is_true(playSoundFile({name = inMedia, key = "busted-in-media"}))
    local _, _, path = waitForEvent("sysMediaStarted", 5000)
    assert.equals(inMedia, eventPath(path))
    assert.is_nil(lfs.attributes(mediaDirectory .. "/busted-media-in-media.wav"), "a file already in the media directory was copied")
    assert.equals("busted-media-in-media/busted-media-in-media.wav", getPlayingSounds({name = inMedia})[1].name)

    assert.is_true(stopSounds({name = "busted-media-in-media/busted-media-in-media.wav"}))
    waitForCount("sysMediaFinished", finished, 1)
    assert.equals(1, #finished, "the relative name did not stop the file played by its absolute path")
  end)

  it("a missing absolute path plays nothing and leaves no folders behind", function()
    if mediaPlaybackUnavailable() then
      return
    end
    local missing = getMudletHomeDir() .. "/busted-media-no-such-folder/busted-media-missing.wav"
    assert.is_true(playSoundFile({name = missing, key = "busted-missing"}))
    pumpEvents(250)
    assert.equals(0, #getPlayingSounds({key = "busted-missing"}))
    assert.is_nil(lfs.attributes(mediaDirectory .. "/_profile/busted-media-no-such-folder"), "a missing file had folders made for its copy")
  end)

  it("a file played by its full path and then deleted still plays the copy made of it", function()
    if mediaPlaybackUnavailable() then
      return
    end
    local outsideName = "busted-media-gone.wav"
    local outside = writeOutsideFile(outsideName)
    onCleanup(function() stopSounds() end)

    assert.is_true(playSoundFile({name = outside, key = "busted-gone"}))
    assert.equals("sysMediaStarted", (waitForEvent("sysMediaStarted", 5000)))
    assert.is_true(stopSounds())
    pumpEvents(250)
    assert.is_true(os.remove(outside))

    -- a path ending in a separator names no file, so it has no copy either; tried once the file has gone,
    -- as Windows drops a trailing "." and would open the file itself
    assert.is_true(playSoundFile({name = outside .. "/", key = "busted-gone-separator"}))
    assert.is_true(playSoundFile({name = outside .. "/.", key = "busted-gone-separator"}))
    pumpEvents(250)
    assert.equals(0, #getPlayingSounds({key = "busted-gone-separator"}))

    assert.is_true(playSoundFile({name = outside, key = "busted-gone"}))
    assert.equals("sysMediaStarted", (waitForEvent("sysMediaStarted", 5000)), "the copy of a deleted file did not play")
    assert.equals("_profile/" .. outsideName, getPlayingSounds({key = "busted-gone"})[1].name)
  end)

  it("a file played through a symlinked folder and then deleted still plays the copy made of it", function()
    if mediaPlaybackUnavailable() then
      return
    end
    if not lfs.link then
      pending("this lfs has no link()")
      return
    end
    local real = writeOutsideFile("busted-media-linked-gone.wav", "busted-media-real-gone")
    local linkDirectory = getMudletHomeDir() .. "/busted-media-link-gone"
    local function removeLink()
      os.remove(linkDirectory)
      lfs.rmdir(linkDirectory)
    end
    removeLink()
    if not lfs.link(getMudletHomeDir() .. "/busted-media-real-gone", linkDirectory, true) then
      pending("this system would not make a symbolic link here")
      return
    end
    onCleanup(removeLink)
    onCleanup(function() stopSounds() end)
    local throughLink = linkDirectory .. "/busted-media-linked-gone.wav"

    assert.is_true(playSoundFile({name = throughLink, key = "busted-linked-gone-copy"}))
    assert.equals("sysMediaStarted", (waitForEvent("sysMediaStarted", 5000)))
    assert.is_true(stopSounds())
    pumpEvents(250)
    -- the copy is filed under the real folder; with the file gone, the link still leads there
    assert.is_true(os.remove(real))

    assert.is_true(playSoundFile({name = throughLink, key = "busted-linked-gone-copy"}))
    assert.equals("sysMediaStarted", (waitForEvent("sysMediaStarted", 5000)), "the copy of a deleted file played through a symlink did not play")
    assert.equals("_profile/busted-media-real-gone/busted-media-linked-gone.wav", getPlayingSounds({key = "busted-linked-gone-copy"})[1].name)
  end)

  it("a full path whose file has gone plays the copy an older Mudlet kept under its bare name", function()
    if mediaPlaybackUnavailable() then
      return
    end
    -- before copies kept their folders, a file played by its full path was copied to the media folder's root
    local bareName = "busted-media-old-copy.wav"
    writeMediaFile(bareName, 10000)
    onCleanup(function() os.remove(mediaDirectory .. "/" .. bareName) end)
    onCleanup(function() stopSounds() end)
    local gone = getMudletHomeDir() .. "/busted-media-moved-away/" .. bareName

    assert.is_true(playSoundFile({name = gone, key = "busted-old-copy"}))
    assert.equals("sysMediaStarted", (waitForEvent("sysMediaStarted", 5000)), "the old copy of a file that has gone did not play")
    assert.equals(bareName, getPlayingSounds({key = "busted-old-copy"})[1].name)
    assert.is_nil(lfs.attributes(mediaDirectory .. "/_profile/busted-media-moved-away"), "a file that has gone had folders made for a copy")
    -- the path it was played by still names it
    assert.is_true(stopSounds({name = gone}))
    pumpEvents(250)
    assert.equals(0, #getPlayingSounds({key = "busted-old-copy"}))
  end)

  it("an absolute path that ends in a separator names no file and matches none", function()
    if mediaPlaybackUnavailable() then
      return
    end
    writeSoundFiles()
    onCleanup(function() stopSounds() end)
    local finished = {}
    collect("sysMediaFinished", finished)

    -- such a path names no file, and must not be turned into a name that
    -- matches a playback
    local directory = getMudletHomeDir() .. "/busted-media-no-such-dir/"
    assert.is_true(playSoundFile({name = longSoundFile, key = "busted-directory-one"}))
    assert.equals("sysMediaStarted", (waitForEvent("sysMediaStarted", 5000)))
    assert.is_true(playSoundFile({name = otherLongSoundFile, key = "busted-directory-two"}))
    assert.equals("sysMediaStarted", (waitForEvent("sysMediaStarted", 5000)))

    assert.is_true(stopSounds({name = directory}))
    pumpEvents(300)
    assert.equals(0, #finished, "a stop naming a directory ended " .. #finished .. " sounds")

    assert.is_true(pauseSounds({name = directory}))
    pumpEvents(200)
    assert.equals(0, #getPausedSounds(), "a pause naming a directory paused a sound")

    assert.is_true(pauseSounds({key = "busted-directory-one"}))
    assert.equals(1, #getPausedSounds())
    playSoundFile({name = directory})
    pumpEvents(250)
    assert.equals(1, #getPausedSounds(), "playing a directory resumed the paused sound")
  end)

  it("a wildcard in the file name is resolved against the media directory", function()
    if mediaPlaybackUnavailable() then
      return
    end
    local started = {}
    collect("sysMediaStarted", started)

    writeSoundFiles()
    -- '?' stands for one character and '*' for any run of them, and what plays
    -- is a file the pattern matched, so the event names that rather than the
    -- pattern
    assert.is_true(playSoundFile({name = "busted-media-h?ld.wav", key = "busted-wildcard"}))
    local event, file = waitForEvent("sysMediaStarted", 5000)
    assert.equals("sysMediaStarted", event)
    assert.equals(longSoundFile, file)

    assert.is_true(stopSounds())
    assert.equals(0, #getPlayingSounds())

    -- a wildcard is resolved against the directory and never falls through to
    -- the fetch a plain name would, so one that matches nothing has nowhere
    -- else to go and plays nothing
    assert.is_true(playSoundFile({name = "busted-media-nothing-*.wav", key = "busted-wildcard-miss"}))
    pumpEvents(500)
    assert.equals(1, #started)
    assert.equals(0, #getPlayingSounds())
  end)

  it("a wildcard under a sub-directory is searched there first and in the media root after", function()
    if mediaPlaybackUnavailable() then
      return
    end
    writeSoundFiles()
    -- The media specification lets a request name a sub-directory. What is
    -- looked for in there is the pattern with the directory taken off it, and a
    -- pattern that matches nothing there falls back to the media root.
    local subDirectory = mediaDirectory .. "/busted-media-sub"
    lfs.mkdir(subDirectory)
    local nested = subDirectory .. "/busted-media-nested.wav"
    local handle = io.open(nested, "wb")
    assert.is_not_nil(handle, "could not write the nested media fixture")
    handle:write(silentWav(10000))
    handle:close()
    onCleanup(function()
      os.remove(nested)
      lfs.rmdir(subDirectory)
    end)

    assert.is_true(playSoundFile({name = "busted-media-sub/busted-media-n?sted.wav", key = "busted-sub-hit"}))
    local event, file, path = waitForEvent("sysMediaStarted", 5000)
    assert.equals("sysMediaStarted", event)
    assert.equals("busted-media-nested.wav", file)
    assert.equals(nested, eventPath(path))

    assert.is_true(stopSounds())
    assert.equals(0, #getPlayingSounds())

    assert.is_true(playSoundFile({name = "busted-media-sub/busted-media-h?ld.wav", key = "busted-sub-fallback"}))
    local fallbackEvent, fallbackFile, fallbackPath = waitForEvent("sysMediaStarted", 5000)
    assert.equals("sysMediaStarted", fallbackEvent)
    assert.equals(longSoundFile, fallbackFile)
    assert.equals(mediaDirectory .. "/" .. longSoundFile, eventPath(fallbackPath))
  end)

  it("a finish position ends the sound before the file runs out", function()
    if mediaPlaybackUnavailable() then
      return
    end
    local finished = {}
    collect("sysMediaFinished", finished)

    writeSoundFiles()
    -- name[,volume][,fadein][,fadeout][,start][,loops][,key][,tag][,priority][,url][,finish]
    -- The file holds ten seconds of silence, so a finish this soon is what ends
    -- it. The url is carried but never fetched from, because the media
    -- directory already has the file, and it names a closed local port so that
    -- a fixture going missing cannot turn this into an outbound request.
    assert.is_true(playSoundFile(longSoundFile, 50, nil, nil, nil, nil, "busted-finish", nil, 50, "http://127.0.0.1:1/media", 300))
    assert.equals("sysMediaStarted", (waitForEvent("sysMediaStarted", 5000)))

    waitForCount("sysMediaFinished", finished, 1)
    assert.equals(1, #finished)
    assert.equals("busted-finish", finished[1].key)
    assert.equals(0, #getPlayingSounds())
  end)

  it("a finish position ends each pass of a loop count, not the whole request", function()
    if mediaPlaybackUnavailable() then
      return
    end
    local finished, started = {}, {}
    collect("sysMediaFinished", finished)
    collect("sysMediaStarted", started)

    writeSoundFiles()
    assert.is_true(playSoundFile({name = longSoundFile, finish = 300, loops = 3, key = "busted-finish-loops"}))
    waitForCount("sysMediaFinished", finished, 3)
    waitForEvent("sysMediaStarted", quietMilliseconds)
    assert.equals(3, #started)
    assert.equals(3, #finished)
    assert.equals(0, #getPlayingSounds())
  end)

  it("a finish position with endless loops repeats the stretch before it until stopped", function()
    if mediaPlaybackUnavailable() then
      return
    end
    local started = {}
    collect("sysMediaStarted", started)

    writeSoundFiles()
    -- Each pass is 300ms from 8000ms in, so three starts fit inside waitForCount's
    -- five seconds only if every later pass also seeks to the start: one from the
    -- top of the file plays 8300ms before the next begins.
    assert.is_true(playMusicFile({name = longSoundFile, start = 8000, finish = 8300, loops = -1, key = "busted-finish-forever"}))
    waitForCount("sysMediaStarted", started, 3)
    assert.is_true(#started >= 3)
    assert.equals(1, #getPlayingMusic({key = "busted-finish-forever"}))
    assert.is_true(stopMusic({key = "busted-finish-forever"}))
    local startedBeforeStop = #started
    waitForEvent("sysMediaStarted", quietMilliseconds)
    assert.equals(startedBeforeStop, #started, "a pass started after the loop was stopped")
    assert.equals(0, #getPlayingMusic({key = "busted-finish-forever"}))
  end)

  it("a sysMediaFinished handler between finish-ended passes can stop the rest", function()
    if mediaPlaybackUnavailable() then
      return
    end
    local finished, started = {}, {}
    collect("sysMediaFinished", finished)
    collect("sysMediaStarted", started)
    local handler = registerAnonymousEventHandler("sysMediaFinished", function(_, _, _, _, key)
      if key == "busted-finish-stopped" then
        stopSounds({key = "busted-finish-stopped"})
      end
    end)
    onCleanup(function() killAnonymousEventHandler(handler) end)

    writeSoundFiles()
    assert.is_true(playSoundFile({name = longSoundFile, finish = 300, loops = 3, key = "busted-finish-stopped"}))
    waitForCount("sysMediaFinished", finished, 1)
    waitForEvent("sysMediaStarted", quietMilliseconds)
    assert.equals(1, #started, "a pass started after the handler stopped the sound")
    assert.equals(0, #getPlayingSounds({key = "busted-finish-stopped"}))
  end)

  it("a sound a sysMediaFinished handler plays between finish-ended passes leaves the loop its passes", function()
    if mediaPlaybackUnavailable() then
      return
    end
    local finished, started = {}, {}
    collect("sysMediaFinished", finished)
    collect("sysMediaStarted", started)
    local handler
    handler = registerAnonymousEventHandler("sysMediaFinished", function(_, _, _, _, key)
      if key == "busted-finish-handed-over" then
        killAnonymousEventHandler(handler)
        playSoundFile({name = soundFile, loops = 2, key = "busted-finish-taken-over"})
      end
    end)
    onCleanup(function() killAnonymousEventHandler(handler) end)

    writeSoundFiles()
    assert.is_true(playSoundFile({name = longSoundFile, finish = 300, loops = 3, key = "busted-finish-handed-over"}))
    waitForCount("sysMediaFinished", finished, 5)
    waitForEvent("sysMediaStarted", quietMilliseconds)
    local counts = {}
    for _, event in ipairs(finished) do
      counts["finished " .. event.key] = (counts["finished " .. event.key] or 0) + 1
    end
    for _, event in ipairs(started) do
      counts["started " .. event.key] = (counts["started " .. event.key] or 0) + 1
    end
    assert.same({
      ["started busted-finish-handed-over"] = 3,
      ["finished busted-finish-handed-over"] = 3,
      ["started busted-finish-taken-over"] = 2,
      ["finished busted-finish-taken-over"] = 2,
    }, counts)
  end)

  it("another file a sysMediaFinished handler plays under the key replaces the rest of a finish-ended loop", function()
    if mediaPlaybackUnavailable() then
      return
    end
    local finished, started = {}, {}
    collect("sysMediaFinished", finished)
    collect("sysMediaStarted", started)
    local handler
    handler = registerAnonymousEventHandler("sysMediaFinished", function(_, _, _, _, key)
      if key == "busted-finish-replaced" then
        killAnonymousEventHandler(handler)
        playSoundFile({name = soundFile, key = "busted-finish-replaced"})
      end
    end)
    onCleanup(function() killAnonymousEventHandler(handler) end)

    writeSoundFiles()
    assert.is_true(playSoundFile({name = longSoundFile, finish = 300, loops = -1, key = "busted-finish-replaced"}))
    waitForCount("sysMediaFinished", finished, 2)
    waitForEvent("sysMediaStarted", quietMilliseconds)
    assert.equals(2, #started, "the loop started another pass after it was replaced")
    assert.equals(2, #finished)
    assert.equals(0, #getPlayingSounds({key = "busted-finish-replaced"}))
  end)

  it("the same music a sysMediaFinished handler plays under the key replaces a finish-ended loop", function()
    if mediaPlaybackUnavailable() then
      return
    end
    local started = {}
    collect("sysMediaStarted", started)
    local handler
    handler = registerAnonymousEventHandler("sysMediaFinished", function(_, _, _, _, key)
      if key == "busted-finish-replayed" then
        killAnonymousEventHandler(handler)
        playMusicFile({name = longSoundFile, key = "busted-finish-replayed"})
      end
    end)
    onCleanup(function()
      killAnonymousEventHandler(handler)
      stopMusic({key = "busted-finish-replayed"})
    end)

    writeSoundFiles()
    assert.is_true(playMusicFile({name = longSoundFile, finish = 300, loops = -1, key = "busted-finish-replayed"}))
    waitForCount("sysMediaStarted", started, 2)
    waitForEvent("sysMediaStarted", quietMilliseconds)
    assert.equals(2, #started, "the loop started another pass beside the replayed track")
    assert.equals(1, #getPlayingMusic({key = "busted-finish-replayed"}))
  end)

  it("a finish-ended loop stays stoppable when a handler crowds the player list between passes", function()
    if mediaPlaybackUnavailable() then
      return
    end
    local started = {}
    collect("sysMediaStarted", started)
    local handler
    handler = registerAnonymousEventHandler("sysMediaFinished", function(_, _, _, _, key)
      if key == "busted-finish-crowded" then
        killAnonymousEventHandler(handler)
        for i = 1, 30 do
          playSoundFile({name = soundFile, key = "busted-finish-crowd-" .. i})
        end
      end
    end)
    onCleanup(function() killAnonymousEventHandler(handler) end)

    writeSoundFiles()
    assert.is_true(playSoundFile({name = longSoundFile, finish = 300, loops = -1, key = "busted-finish-crowded"}))
    local loopStarts = function()
      local count = 0
      for _, event in ipairs(started) do
        if event.key == "busted-finish-crowded" then
          count = count + 1
        end
      end
      return count
    end
    for _ = 1, 10 do
      if loopStarts() >= 3 then
        break
      end
      waitForEvent("sysMediaStarted", 1000)
    end
    assert.is_true(loopStarts() >= 3, "the loop did not carry on past the crowding handler")
    stopSounds({key = "busted-finish-crowded"})
    local startedBeforeStop = loopStarts()
    waitForEvent("sysMediaStarted", quietMilliseconds)
    assert.equals(startedBeforeStop, loopStarts(), "a pass started after the loop was stopped")
  end)

  it("a finish at or before the start ends an endless loop after one pass", function()
    if mediaPlaybackUnavailable() then
      return
    end
    local finished, started = {}, {}
    collect("sysMediaFinished", finished)
    collect("sysMediaStarted", started)

    writeSoundFiles()
    assert.is_true(playSoundFile({name = longSoundFile, start = 5000, finish = 4000, loops = -1, key = "busted-finish-backwards"}))
    waitForCount("sysMediaFinished", finished, 1)
    waitForEvent("sysMediaStarted", quietMilliseconds)
    assert.equals(1, #started)
    assert.equals(1, #finished)
    assert.equals(0, #getPlayingSounds({key = "busted-finish-backwards"}))

    assert.is_true(playSoundFile({name = longSoundFile, start = 5000, finish = 5000, loops = -1, key = "busted-finish-at-start"}))
    waitForCount("sysMediaFinished", finished, 2)
    waitForEvent("sysMediaStarted", quietMilliseconds)
    assert.equals(2, #started)
    assert.equals(2, #finished)
    assert.equals(0, #getPlayingSounds({key = "busted-finish-at-start"}))
  end)

  it("a stop asked to fade away leaves the sound playing until the fade runs out", function()
    if mediaPlaybackUnavailable() then
      return
    end
    local finished = {}
    collect("sysMediaFinished", finished)

    writeSoundFiles()
    assert.is_true(playSoundFile({name = longSoundFile, key = "busted-fadeaway"}))
    assert.equals("sysMediaStarted", (waitForEvent("sysMediaStarted", 5000)))

    -- name[,key][,tag][,priority][,fadeaway][,fadeout]: a plain stop ends the
    -- track there and then, and this one may not - the player is handed an end
    -- position to fade towards and goes on playing until it reaches it
    assert.is_true(stopSounds(nil, "busted-fadeaway", nil, nil, true, 300))
    assert.equals(0, #finished, "the stop ended the sound outright instead of fading it out")
    assert.equals(1, #getPlayingSounds())

    waitForCount("sysMediaFinished", finished, 1)
    assert.equals(1, #finished)
    assert.equals("busted-fadeaway", finished[1].key)
  end)

  it("pauseSounds takes a name or a tag filter in the table form", function()
    if mediaPlaybackUnavailable() then
      return
    end
    local started = {}
    collect("sysMediaStarted", started)

    writeSoundFiles()
    assert.is_true(playSoundFile({name = longSoundFile, key = "busted-pause-a", tag = "busted-pause-tag-a"}))
    waitForCount("sysMediaStarted", started, 1)
    assert.is_true(playSoundFile({name = otherLongSoundFile, key = "busted-pause-b", tag = "busted-pause-tag-b"}))
    waitForCount("sysMediaStarted", started, 2)
    assert.equals(2, #getPlayingSounds())

    assert.is_true(pauseSounds({tag = "busted-pause-tag-b"}))
    local paused = getPausedSounds()
    assert.equals(1, #paused)
    assert.equals(otherLongSoundFile, paused[1].name)
    assert.equals(1, #getPlayingSounds())

    -- a filter that matches nothing pauses nothing, rather than everything
    assert.is_true(pauseSounds({name = "busted-media-absent.wav"}))
    assert.equals(1, #getPausedSounds())

    assert.is_true(pauseSounds({name = longSoundFile}))
    assert.equals(2, #getPausedSounds())
    assert.equals(0, #getPlayingSounds())
  end)

  it("pauseMusic takes a name or a tag filter in the table form", function()
    if mediaPlaybackUnavailable() then
      return
    end
    writeSoundFiles()
    assert.is_true(playMusicFile({name = longSoundFile, key = "busted-music-filter", tag = "busted-music-tag"}))
    assert.equals("sysMediaStarted", (waitForEvent("sysMediaStarted", 5000)))

    -- a filter that names something else leaves the track playing
    assert.is_true(pauseMusic({name = otherLongSoundFile}))
    assert.equals(0, #getPausedMusic())
    assert.is_true(pauseMusic({tag = "busted-music-other-tag"}))
    assert.equals(0, #getPausedMusic())

    assert.is_true(pauseMusic({tag = "busted-music-tag"}))
    local paused = getPausedMusic()
    assert.equals(1, #paused)
    assert.equals(longSoundFile, paused[1].name)
    assert.equals(0, #getPlayingMusic())
  end)

  it("a caption in the request is printed in place of the type and file name", function()
    if mediaPlaybackUnavailable() then
      return
    end
    local wasCaptioned = getConfig("enableClosedCaption")
    onCleanup(function() setConfig("enableClosedCaption", wasCaptioned) end)
    assert.is_true(setConfig("enableClosedCaption", true))

    local caption = "Busted media caption"
    local mark = getLastLineNumber("main")
    writeSoundFiles()
    assert.is_true(playSoundFile({name = longSoundFile, key = "busted-caption-given", caption = caption}))
    assert.equals("sysMediaStarted", (waitForEvent("sysMediaStarted", 5000)))
    -- the caption is printed by the same handler that raised the event waited
    -- for above, so let that turn run out before reading the buffer
    pumpEvents(250)

    local line
    for _, candidate in ipairs(getLines("main", mark, getLastLineNumber("main") + 1)) do
      if candidate:find(caption, 1, true) then
        line = candidate
        break
      end
    end
    assert.is_not_nil(line, "the caption the request gave never reached the console")
    -- it replaces what would otherwise be printed rather than being added to it
    assert.is_nil(line:find(longSoundFile, 1, true), line)
    assert.is_nil(line:find("busted-caption-given", 1, true), line)
  end)

  it("the generated closed caption names the request's key only when it has one", function()
    if mediaPlaybackUnavailable() then
      return
    end
    local wasCaptioned = getConfig("enableClosedCaption")
    onCleanup(function() setConfig("enableClosedCaption", wasCaptioned) end)
    assert.is_true(setConfig("enableClosedCaption", true))

    -- A caption completes whatever line is still open rather than starting one
    -- of its own, so it is cut out from its own opening bracket to the closing
    -- one instead of being matched from the start of the line.
    local mark
    local function captionFor(fileName)
      local last = getLastLineNumber("main")
      if last < mark then
        return nil
      end
      for _, candidate in ipairs(getLines("main", mark, last + 1)) do
        local at = candidate:find('"' .. fileName .. '"', 1, true)
        local open = at and select(2, candidate:sub(1, at):find(".*%["))
        local close = at and candidate:find("]", at, true)
        if open and close then
          return candidate:sub(open, close)
        end
      end
      return nil
    end

    writeSoundFiles()
    mark = getLastLineNumber("main")
    assert.is_true(playSoundFile({name = longSoundFile}))
    assert.equals("sysMediaStarted", (waitForEvent("sysMediaStarted", 5000)))
    pumpEvents(250)
    local keyless = captionFor(longSoundFile)
    assert.is_not_nil(keyless, "a request without a key printed no caption")

    assert.is_true(stopSounds())
    pumpEvents(250)

    local key = "busted-caption-keyed"
    mark = getLastLineNumber("main")
    assert.is_true(playSoundFile({name = longSoundFile, key = key}))
    assert.equals("sysMediaStarted", (waitForEvent("sysMediaStarted", 5000)))
    pumpEvents(250)
    local keyed = captionFor(longSoundFile)
    assert.is_not_nil(keyed, "a request with a key printed no caption")

    -- the key, and the space in front of it, is the whole of the difference
    assert.is_not_nil(keyed:find(key .. ' "' .. longSoundFile .. '"', 1, true), keyed)
    assert.is_nil(keyless:find(key, 1, true), keyless)
    assert.equals(#keyless + #key + 1, #keyed)
  end)

  -- The server's half of the media API. A Client.Media.* GMCP message reaches
  -- TMedia through a different door from the play*File() calls above: the
  -- telnet parser hands the subnegotiation to TMedia::parseGMCP(), which picks
  -- one of the parseJSONForMedia*() readers. Those readers had nothing holding
  -- them, and they are what decides the media type, the file and the key a
  -- server-driven playback runs under.
  --
  -- Two things shape every spec below. The subnegotiation handler dispatches on
  -- the option byte alone, so no GMCP negotiation is needed to reach it - which
  -- is just as well, because these run offline. And GMCP media is tracked in
  -- player lists of its own, apart from the API's: getPlayingSounds() cannot
  -- see it and stopSounds() cannot stop it, so each spec has to send its own
  -- Client.Media.Stop to clean up after itself.
  local function feedGmcp(message)
    local ok, err = feedTelnet("<T_IAC><T_SB><O_GMCP>" .. message .. "<T_IAC><T_SE>")
    assert.is_true(ok, "start the suite with --offline, see the tests README - feedTelnet said: " .. tostring(err))
  end

  -- Deliberately not feedGmcp(): after_each drains the cleanup list without a
  -- pcall, so an undo that raised would skip every cleanup registered before it
  -- and the stops that follow the drain. A refused injection is the spec body's
  -- problem, not the undo's.
  local function stopGmcpMediaAfterwards()
    onCleanup(function() feedTelnet("<T_IAC><T_SB><O_GMCP>Client.Media.Stop {}<T_IAC><T_SE>") end)
  end

  -- The profile's "accept media from the game" preference gates parseGMCP() and
  -- has no getConfig key to read it back with, so a profile that has it turned
  -- off would fail the specs below with nothing but a bare timeout to go on.
  local gmcpRefused = "no sysMediaStarted for a Client.Media message - is the profile set to accept media from the game?"

  it("a Client.Media.Play message plays the file it names and reports it", function()
    if mediaPlaybackUnavailable() then
      return
    end
    writeSoundFiles()
    stopGmcpMediaAfterwards()

    feedGmcp('Client.Media.Play {"name": "' .. longSoundFile .. '", "key": "busted-gmcp-play", "tag": "busted-gmcp-tag"}')

    local event, file, _, mediaType, key, tag = waitForEvent("sysMediaStarted", 5000)
    assert.equals("sysMediaStarted", event, gmcpRefused)
    assert.equals(longSoundFile, file)
    -- a message that names no type is played as a sound
    assert.equals("sound", mediaType)
    assert.equals("busted-gmcp-play", key)
    assert.equals("busted-gmcp-tag", tag)

    -- Pinning today's behaviour, not asserting it is right: the API queries
    -- filter on the API protocol, so a script cannot see server-driven media at
    -- all. Unifying the lists one day would fail this deliberately.
    assert.equals(0, #getPlayingSounds())
    assert.equals(0, #getPlayingMusic())
  end)

  it("a Client.Media.Play message cannot name a file in a folder kept for scripts' copies", function()
    if mediaPlaybackUnavailable() then
      return
    end
    -- a game's file there would be played in place of a script's own file
    local reserved = mediaDirectory .. "/_profile/busted-gmcp-reserved.wav"
    lfs.mkdir(mediaDirectory)
    lfs.mkdir(mediaDirectory .. "/_profile")
    onCleanup(function() lfs.rmdir(mediaDirectory .. "/_profile") end)
    local handle = io.open(reserved, "wb")
    assert.is_not_nil(handle, "could not write the media fixture " .. reserved)
    handle:write(silentWav(10000))
    handle:close()
    onCleanup(function() os.remove(reserved) end)
    stopGmcpMediaAfterwards()
    local started = {}
    collect("sysMediaStarted", started)

    feedGmcp('Client.Media.Play {"name": "_profile/busted-gmcp-reserved.wav", "key": "busted-gmcp-reserved"}')
    feedGmcp('Client.Media.Play {"name": "_PROFILE/busted-gmcp-reserved.wav", "key": "busted-gmcp-reserved-case"}')
    pumpEvents(500)
    assert.equals(0, #started, "a game played a file from the folder kept for scripts' copies")
  end)

  -- A Load goes straight to the download, so only its own check keeps a game out of this folder. An ftp
  -- url raises sysDownloadError only after that check, so the error count shows which Loads reached it.
  it("a Client.Media.Load message cannot download into a folder kept for scripts' copies", function()
    local errors = {}
    collect("sysDownloadError", errors)
    local reserved = mediaDirectory .. "/_profile/busted-gmcp-reserved-load.wav"
    onCleanup(function() os.remove(reserved) end)

    feedGmcp('Client.Media.Load {"name": "busted-gmcp-unreserved-load.wav", "url": "ftp://example.invalid/"}')
    pumpEvents(250)
    assert.equals(1, #errors, "a Load naming an ordinary file never reached the download, so this proves nothing")

    feedGmcp('Client.Media.Load {"name": "_profile/busted-gmcp-reserved-load.wav", "url": "ftp://example.invalid/"}')
    feedGmcp('Client.Media.Load {"name": "_PROFILE/busted-gmcp-reserved-load.wav", "url": "ftp://example.invalid/"}')
    pumpEvents(250)
    assert.equals(1, #errors, "a Load naming the folder kept for scripts' copies reached the download")
    assert.is_nil(io.open(reserved, "rb"))
  end)

  it("an MSP sound cannot name a file in a folder kept for scripts' copies", function()
    local errors = {}
    collect("sysDownloadError", errors)
    feedTelnet("<T_IAC><T_DO><O_MSP>")
    onCleanup(function() feedTelnet("<T_IAC><T_DONT><O_MSP>") end)

    assert.is_true(receiveMSP("!!SOUND(busted-msp-unreserved.wav U=ftp://example.invalid/)"))
    pumpEvents(250)
    assert.equals(1, #errors, "an MSP sound naming an ordinary file never reached the download, so this proves nothing")

    assert.is_true(receiveMSP("!!SOUND(_profile/busted-msp-reserved.wav U=ftp://example.invalid/)"))
    pumpEvents(250)
    assert.equals(1, #errors, "an MSP sound naming the folder kept for scripts' copies reached the download")
  end)

  -- The MSP spec separates parameters by "one or more spaces" and lets the url be quoted. An ftp
  -- url raises sysDownloadError carrying the url it was asked for, so each message that is parsed
  -- rather than dropped shows up as one error naming that url.
  it("an MSP sound is played whatever the spacing, and with a quoted url or one that has a query", function()
    local errors = {}
    collect("sysDownloadError", errors)
    feedTelnet("<T_IAC><T_DO><O_MSP>")
    onCleanup(function()
      receiveMSP("!!SOUND(Off U=ftp://example.invalid/)")
      feedTelnet("<T_IAC><T_DONT><O_MSP>")
    end)

    local messages = {
      {"!!SOUND(busted-msp-spaced.wav  V=50   U=ftp://example.invalid/spaced/)", "ftp://example.invalid/spaced/busted-msp-spaced.wav"},
      {'!!SOUND(busted-msp-quoted.wav U="ftp://example.invalid/quoted/")', "ftp://example.invalid/quoted/busted-msp-quoted.wav"},
      {"!!SOUND(busted-msp-query.wav U=ftp://example.invalid/query?set=1&v=2/)", "ftp://example.invalid/query?set=1&v=2/busted-msp-query.wav"},
    }
    for _, message in ipairs(messages) do
      local before = #errors
      assert.is_true(receiveMSP(message[1]))
      pumpEvents(250)
      assert.equals(before + 1, #errors, "this MSP message was dropped rather than played: " .. message[1])
      assert.is_truthy(tostring(errors[#errors].file):find('"' .. message[2] .. '"', 1, true), tostring(errors[#errors].file))
    end
  end)

  it("a Client.Media.Play message that names a type is played as that type", function()
    if mediaPlaybackUnavailable() then
      return
    end
    writeSoundFiles()
    stopGmcpMediaAfterwards()

    feedGmcp('Client.Media.Play {"name": "' .. longSoundFile .. '", "type": "music", "key": "busted-gmcp-music"}')

    local finished = {}
    collect("sysMediaFinished", finished)

    local event, _, _, mediaType, key = waitForEvent("sysMediaStarted", 5000)
    assert.equals("sysMediaStarted", event, gmcpRefused)
    assert.equals("music", mediaType)
    assert.equals("busted-gmcp-music", key)

    -- The event's type is stamped on the request before the list to track it in
    -- is chosen, so it alone cannot tell a mislabelled track from a misfiled
    -- one. A typed stop can: it only reaches the list of the type it names.
    feedGmcp('Client.Media.Stop {"type": "sound"}')
    pumpEvents(250)
    assert.equals(0, #finished, "a sound-typed stop reached the music list")

    feedGmcp('Client.Media.Stop {"type": "music"}')
    waitForCount("sysMediaFinished", finished, 1)
    assert.equals(1, #finished)
    assert.equals("busted-gmcp-music", finished[1].key)
  end)

  it("a Client.Media.Play message begins playback at the start position it names", function()
    if mediaPlaybackUnavailable() then
      return
    end
    local finished = {}
    collect("sysMediaFinished", finished)

    writeSoundFiles()
    stopGmcpMediaAfterwards()

    -- Once as a number and once as the string the protocol also allows, since
    -- the two are read by different branches of the same field parser. Both
    -- leave 300ms of the ten second file to play, so a finish inside
    -- waitForCount's five seconds is the seek having taken effect.
    feedGmcp('Client.Media.Play {"name": "' .. longSoundFile .. '", "start": 9700, "key": "busted-gmcp-start-number"}')
    assert.equals("sysMediaStarted", (waitForEvent("sysMediaStarted", 5000)), gmcpRefused)
    waitForCount("sysMediaFinished", finished, 1)
    assert.equals(1, #finished)
    assert.equals("busted-gmcp-start-number", finished[1].key)

    feedGmcp('Client.Media.Play {"name": "' .. longSoundFile .. '", "start": "9700", "key": "busted-gmcp-start-string"}')
    assert.equals("sysMediaStarted", (waitForEvent("sysMediaStarted", 5000)), gmcpRefused)
    waitForCount("sysMediaFinished", finished, 2)
    assert.equals(2, #finished)
    assert.equals("busted-gmcp-start-string", finished[2].key)
  end)

  it("a Client.Media.Play message with no usable name is refused without an event", function()
    -- #10767. name is the one required field of Client.Media.Play. A request
    -- carrying none of it - absent, empty, or not a string - used to reach
    -- playMedia() with an empty file name, where the profile's own media
    -- directory stood in for the file: the load then failed, and since the
    -- failed-load event was added a failure announces sysMediaFinished. A
    -- script keying off that event was woken for media that never played, with
    -- an empty file name, key and tag to attribute it by. Client.Media.Play {}
    -- is already refused in silence by parseGMCP()'s empty-object guard, and
    -- these are that same request with one unusable field added.
    if mediaPlaybackUnavailable() then
      return
    end
    writeSoundFiles()
    stopGmcpMediaAfterwards()

    local started, finished = {}, {}
    collect("sysMediaStarted", started)
    collect("sysMediaFinished", finished)

    feedGmcp('Client.Media.Play {"type": "sound"}')
    feedGmcp('Client.Media.Play {"name": "", "type": "sound"}')
    feedGmcp('Client.Media.Play {"name": 42, "type": "sound"}')
    feedGmcp("Client.Media.Play {}")
    -- The bogus event arrives when the backend gives up on what it was handed,
    -- which is asynchronous, so its absence only means something after a wait
    -- long enough to have seen it.
    waitForEvent("sysMediaFinished", 2 * quietMilliseconds)
    assert.equals(0, #finished, "a request with no usable name raised sysMediaFinished for media that never played")
    assert.equals(0, #started, "a request with no usable name started a playback")

    -- and the reader is not wedged by the refusals: the next well-formed
    -- request still plays
    feedGmcp('Client.Media.Play {"name": "' .. longSoundFile .. '", "key": "busted-gmcp-nameless-control"}')
    waitForCount("sysMediaStarted", started, 1)
    assert.equals(1, #started, gmcpRefused)
  end)

  it("a Client.Media.Play message naming an unknown type is refused instead of played as a sound", function()
    -- #10768. An unrecognised type used to fall back to sound, so a game that
    -- mistyped "music" had its music started in the sound pool - where its own
    -- Client.Media.Stop {"type": "music"} could not reach it. The protocol's
    -- sound default belongs to a request that names no type at all, so that
    -- case is left alone and only a type naming something Mudlet does not know
    -- is refused.
    if mediaPlaybackUnavailable() then
      return
    end
    writeSoundFiles()
    stopGmcpMediaAfterwards()

    local started = {}
    collect("sysMediaStarted", started)

    feedGmcp('Client.Media.Play {"name": "' .. longSoundFile .. '", "type": "musci", "key": "busted-gmcp-unknown-type"}')
    -- a type that is not a string names nothing Mudlet knows either
    feedGmcp('Client.Media.Play {"name": "' .. longSoundFile .. '", "type": 42, "key": "busted-gmcp-numeric-type"}')
    waitForEvent("sysMediaStarted", quietMilliseconds)
    assert.equals(0, #started, "a request naming an unknown media type was played anyway")

    -- Neither of the two ways of naming no type at all is an unknown one: both
    -- still mean sound. A JSON null reads the same as leaving the field out.
    feedGmcp('Client.Media.Play {"name": "' .. longSoundFile .. '", "type": "", "key": "busted-gmcp-empty-type"}')
    waitForCount("sysMediaStarted", started, 1)
    assert.equals(1, #started, gmcpRefused)
    assert.equals("sound", started[1].mediaType)

    feedGmcp('Client.Media.Play {"name": "' .. longSoundFile .. '", "type": null, "key": "busted-gmcp-null-type"}')
    waitForCount("sysMediaStarted", started, 2)
    assert.equals(2, #started, gmcpRefused)
    assert.equals("sound", started[2].mediaType)

    -- The match is case-insensitive, and refusing an unknown type is what makes
    -- that load-bearing: a supported type in the wrong case used to land in the
    -- wrong pool, where now it would be dropped outright.
    feedGmcp('Client.Media.Play {"name": "' .. otherLongSoundFile .. '", "type": "MUSIC", "key": "busted-gmcp-upper-type"}')
    waitForCount("sysMediaStarted", started, 3)
    assert.equals(3, #started, gmcpRefused)
    assert.equals("music", started[3].mediaType)
  end)

  it("a Client.Media.Play message naming the media directory itself is refused without an event", function()
    -- #10767 again, through the other door. The empty name was only the
    -- simplest way to reach it: "." and "./" resolve to the profile's media
    -- directory and "sub/." to one below it, all of which QFile::exists()
    -- answers true for, so the request used to reach a player, fail to load and
    -- announce a sysMediaFinished for media that never played. What decides is
    -- whether there is a file there, not whether the name resolves to
    -- something.
    if mediaPlaybackUnavailable() then
      return
    end
    writeSoundFiles()
    stopGmcpMediaAfterwards()

    lfs.mkdir(mediaDirectory .. "/busted-media-sub")
    onCleanup(function() lfs.rmdir(mediaDirectory .. "/busted-media-sub") end)

    local started, finished = {}, {}
    collect("sysMediaStarted", started)
    collect("sysMediaFinished", finished)

    feedGmcp('Client.Media.Play {"name": ".", "key": "busted-gmcp-dot"}')
    feedGmcp('Client.Media.Play {"name": "./", "key": "busted-gmcp-dot-slash"}')
    feedGmcp('Client.Media.Play {"name": "busted-media-sub/.", "key": "busted-gmcp-sub-dot"}')
    waitForEvent("sysMediaFinished", 2 * quietMilliseconds)
    assert.equals(0, #finished, "a name resolving to a directory raised sysMediaFinished for media that never played")
    assert.equals(0, #started, "a name resolving to a directory started a playback")

    feedGmcp('Client.Media.Play {"name": "' .. longSoundFile .. '", "key": "busted-gmcp-dot-control"}')
    waitForCount("sysMediaStarted", started, 1)
    assert.equals(1, #started, gmcpRefused)
  end)

  it("a Client.Media.Stop message ends what a Client.Media.Play started", function()
    if mediaPlaybackUnavailable() then
      return
    end
    local finished = {}
    collect("sysMediaFinished", finished)

    writeSoundFiles()
    stopGmcpMediaAfterwards()

    feedGmcp('Client.Media.Play {"name": "' .. longSoundFile .. '", "key": "busted-gmcp-stopped"}')
    assert.equals("sysMediaStarted", (waitForEvent("sysMediaStarted", 5000)), gmcpRefused)
    assert.equals(0, #finished)

    feedGmcp("Client.Media.Stop {}")
    waitForCount("sysMediaFinished", finished, 1)
    -- the file runs for ten seconds, so a finish this soon is the stop taking
    -- effect rather than the file running out
    assert.equals(1, #finished)
    assert.equals("busted-gmcp-stopped", finished[1].key)
  end)

  it("a Client.Media.Pause message parks the playback the server started", function()
    if mediaPlaybackUnavailable() then
      return
    end
    local paused = {}
    collect("sysMediaPaused", paused)

    writeSoundFiles()
    stopGmcpMediaAfterwards()

    feedGmcp('Client.Media.Play {"name": "' .. longSoundFile .. '", "key": "busted-gmcp-paused"}')
    assert.equals("sysMediaStarted", (waitForEvent("sysMediaStarted", 5000)), gmcpRefused)

    -- a key that matches nothing leaves it playing
    feedGmcp('Client.Media.Pause {"key": "busted-gmcp-pause-absent"}')
    pumpEvents(250)
    assert.equals(0, #paused)

    feedGmcp('Client.Media.Pause {"key": "busted-gmcp-paused"}')
    waitForCount("sysMediaPaused", paused, 1)
    assert.equals(1, #paused)
    assert.equals("busted-gmcp-paused", paused[1].key)
  end)

  -- The one Client.Media.Play that carries no name and still has something to
  -- do: playMedia() looks for a paused player matching what it was given before
  -- it looks at the file at all, so a server can resume by key or tag alone
  -- without repeating the file name. Refusing every name-less request for
  -- #10767 would have taken this with it.
  --
  -- What proves the resume is the playback running out. A second pause landing
  -- would be the shorter test, but it only means anything while pauseMedia()
  -- passes over a player that is not playing - so it would keep passing if that
  -- ever changed, without a resume happening at all. A file held past the point
  -- it would have ended by itself can only finish if something restarted it.
  local resumeSoundFile = "busted-media-resume.wav"

  local function resumesWhatItPaused(playFields, matchFields)
    writeMediaFile(resumeSoundFile, 1000)
    onCleanup(function() os.remove(mediaDirectory .. "/" .. resumeSoundFile) end)
    stopGmcpMediaAfterwards()

    local started, paused, finished = {}, {}, {}
    collect("sysMediaStarted", started)
    collect("sysMediaPaused", paused)
    collect("sysMediaFinished", finished)

    feedGmcp('Client.Media.Play {"name": "' .. resumeSoundFile .. '", ' .. playFields .. '}')
    waitForCount("sysMediaStarted", started, 1)
    assert.equals(1, #started, gmcpRefused)

    feedGmcp('Client.Media.Pause {' .. matchFields .. '}')
    waitForCount("sysMediaPaused", paused, 1)
    assert.equals(1, #paused, "the server's own pause did not reach the playback it named")

    pumpEvents(2000)
    assert.equals(0, #finished, "the paused playback ran on and ended by itself, so finishing proves nothing")

    feedGmcp('Client.Media.Play {' .. matchFields .. '}')
    waitForCount("sysMediaFinished", finished, 1)
    assert.equals(1, #finished, "a name-less Client.Media.Play did not resume the paused playback")
    assert.equals(resumeSoundFile, finished[1].file)
  end

  it("a Client.Media.Play message carrying only a key resumes what the server paused", function()
    if mediaPlaybackUnavailable() then
      return
    end
    resumesWhatItPaused('"key": "busted-gmcp-resumed"', '"key": "busted-gmcp-resumed"')
  end)

  it("a Client.Media.Play message carrying a key and a type resumes the paused music", function()
    -- The realistic server pattern, and the one that reaches the music list
    -- rather than the sound list the name-less default picks.
    if mediaPlaybackUnavailable() then
      return
    end
    resumesWhatItPaused('"type": "music", "key": "busted-gmcp-resumed-music"', '"type": "music", "key": "busted-gmcp-resumed-music"')
  end)

  it("a Client.Media.Play message carrying only a tag resumes what the server paused", function()
    -- isMediaMatch() matches on the tag as readily as on the key, so the
    -- name-less request the guard lets through is not only the keyed one.
    if mediaPlaybackUnavailable() then
      return
    end
    resumesWhatItPaused('"tag": "busted-gmcp-resumed-tag"', '"tag": "busted-gmcp-resumed-tag"')
  end)

  it("a Client.Media.Pause message with no fields pauses everything the server started", function()
    -- #10043. Every field parseJSONForMediaPause() reads is optional, and a
    -- request with none of them set pauses all of the server's media - which is
    -- what Client.Media.Stop with no fields does for stopping.
    if mediaPlaybackUnavailable() then
      return
    end
    writeSoundFiles()
    stopGmcpMediaAfterwards()

    local started, paused = {}, {}
    collect("sysMediaStarted", started)
    collect("sysMediaPaused", paused)

    feedGmcp('Client.Media.Play {"name": "' .. longSoundFile .. '", "key": "busted-gmcp-pause-all-sound"}')
    feedGmcp('Client.Media.Play {"name": "' .. otherLongSoundFile .. '", "type": "music", "key": "busted-gmcp-pause-all-music"}')
    waitForCount("sysMediaStarted", started, 2)
    assert.equals(2, #started, gmcpRefused)

    feedGmcp("Client.Media.Pause {}")
    waitForCount("sysMediaPaused", paused, 2)
    assert.equals(2, #paused, "an empty Client.Media.Pause did not pause every playback the server started")
  end)

  -- #10808. An absent type is the wildcard; a type that names nothing Mudlet
  -- knows is a server mistake, and taking it as the wildcard would let a typo
  -- stop or pause every kind of media at once.
  local function unknownTypeActsOnNothing(command, eventName)
    writeSoundFiles()
    stopGmcpMediaAfterwards()

    local started, acted = {}, {}
    collect("sysMediaStarted", started)
    collect(eventName, acted)

    feedGmcp('Client.Media.Play {"name": "' .. longSoundFile .. '", "key": "busted-gmcp-typo-sound"}')
    feedGmcp('Client.Media.Play {"name": "' .. otherLongSoundFile .. '", "type": "music", "key": "busted-gmcp-typo-music"}')
    waitForCount("sysMediaStarted", started, 2)
    assert.equals(2, #started, gmcpRefused)

    feedGmcp('Client.Media.' .. command .. ' {"type": "musci"}')
    pumpEvents(500)
    assert.equals(0, #acted, "a Client.Media." .. command .. " naming an unknown type acted on the media anyway")

    -- the same message naming the type properly reaches only the music
    feedGmcp('Client.Media.' .. command .. ' {"type": "music"}')
    waitForCount(eventName, acted, 1)
    pumpEvents(250)
    assert.equals(1, #acted)
    assert.equals("busted-gmcp-typo-music", acted[1].key)
  end

  it("a Client.Media.Stop message naming an unknown type stops nothing", function()
    if mediaPlaybackUnavailable() then
      return
    end
    unknownTypeActsOnNothing("Stop", "sysMediaFinished")
  end)

  it("a Client.Media.Pause message naming an unknown type pauses nothing", function()
    if mediaPlaybackUnavailable() then
      return
    end
    unknownTypeActsOnNothing("Pause", "sysMediaPaused")
  end)

  it("a Client.Media.Load message fetches the file without playing it", function()
    if noFixtureServer() then
      return
    end
    if mediaPlaybackUnavailable() then
      return
    end
    -- the load reader stamps the preload volume, which is what keeps the
    -- download from being played the moment it lands
    local downloadName = "busted-gmcp-download.wav"
    local downloaded = mediaDirectory .. "/" .. downloadName
    lfs.mkdir(mediaDirectory)
    os.remove(downloaded)
    onCleanup(function() os.remove(downloaded) end)
    stopGmcpMediaAfterwards()

    -- the profile's other downloads raise sysDownloadDone too, so count only this one's, and
    -- name everything that finished should the count still be off
    local done, everyDownload, started = {}, {}, {}
    collect("sysDownloadDone", done, downloadName)
    collect("sysDownloadDone", everyDownload)
    collect("sysMediaStarted", started)

    feedGmcp('Client.Media.Load {"name": "' .. downloadName .. '", "url": "' .. fixtureUrl() .. '/media"}')
    waitForCount("sysDownloadDone", done, 1)
    local finished = {}
    for _, event in ipairs(everyDownload) do
      finished[#finished + 1] = tostring(event.file)
    end
    assert.equals(1, #done, "downloads finished: " .. table.concat(finished, ", "))
    assert.is_not_nil(lfs.attributes(downloaded, "mode"), "the load did not keep the file it downloaded")

    -- a playback would begin after the download event, and a preload raises no
    -- sysMediaStarted to wait for, so give the player the turns it would need
    pumpEvents(quietMilliseconds)
    assert.equals(0, #started, "a Client.Media.Load played the file it had just fetched")
  end)

  it("a Client.Media.Stop message keeps a file still downloading from starting once it lands", function()
    if noFixtureServer() then
      return
    end
    if mediaPlaybackUnavailable() then
      return
    end
    local downloadName = "busted-gmcp-stop-download.wav"
    local downloaded = mediaDirectory .. "/" .. downloadName
    lfs.mkdir(mediaDirectory)
    os.remove(downloaded)
    onCleanup(function() os.remove(downloaded) end)
    stopGmcpMediaAfterwards()

    local done, started = {}, {}
    collect("sysDownloadDone", done)
    collect("sysMediaStarted", started)

    feedGmcp('Client.Media.Play {"name": "' .. downloadName .. '", "url": "' .. fixtureUrl() .. '/media", "key": "busted-gmcp-stop-download"}')
    feedGmcp('Client.Media.Stop {}')
    waitForCount("sysDownloadDone", done, 1)
    pumpEvents(quietMilliseconds)

    assert.equals(1, #done)
    assert.equals(0, #started, "a Client.Media.Stop did not reach the file still downloading")
  end)

  it("a Client.Media.Stop message leaves a file a script is still downloading to play once it lands", function()
    if noFixtureServer() then
      return
    end
    if mediaPlaybackUnavailable() then
      return
    end
    local downloadName = "busted-gmcp-stop-api-download.wav"
    local downloaded = mediaDirectory .. "/" .. downloadName
    lfs.mkdir(mediaDirectory)
    os.remove(downloaded)
    onCleanup(function() os.remove(downloaded) end)
    onCleanup(function() stopSounds() end)

    assert.is_true(playSoundFile({name = downloadName, url = fixtureUrl() .. "/media", volume = 60, key = "busted-gmcp-stop-api-download"}))
    feedGmcp('Client.Media.Stop {}')
    waitForPlaying("busted-gmcp-stop-api-download")
    assert.equals(1, #getPlayingSounds({key = "busted-gmcp-stop-api-download"}))
  end)

  it("a Client.Media.Play message that names the video type is played as a video", function()
    if videoWidgetUnavailable() or mediaPlaybackUnavailable() then
      return
    end
    withVideoLabel()
    writeSoundFiles()
    stopGmcpMediaAfterwards()

    -- video is the one media type the JSON reader has that no other spec asks
    -- it for, and the label the key names is what it draws into
    feedGmcp('Client.Media.Play {"name": "' .. longSoundFile .. '", "type": "video", "key": "' .. videoLabel .. '"}')

    local event, file, _, mediaType, key = waitForEvent("sysMediaStarted", 5000)
    assert.equals("sysMediaStarted", event, gmcpRefused)
    assert.equals(longSoundFile, file)
    assert.equals("video", mediaType)
    assert.equals(videoLabel, key)
    -- Pinning today's behaviour, not asserting it is right: like every other
    -- server-driven playback this is tracked apart from what the API started,
    -- so unifying the lists one day would fail this deliberately.
    assert.equals(0, #getPlayingVideos())
  end)

  it("a Client.Media.Play message reads its numeric fields given as strings", function()
    if mediaPlaybackUnavailable() then
      return
    end
    writeSoundFiles()
    stopGmcpMediaAfterwards()

    local finished, started = {}, {}
    collect("sysMediaFinished", finished)
    collect("sysMediaStarted", started)

    -- The media protocol allows every numeric field as a JSON string and
    -- servers do send them that way, so a string has to be read as the number
    -- it spells rather than leave the field on its default. A full message of
    -- them is read here for the loop count, which is what the two playbacks
    -- below are; start, finish, priority and fade-out are each taken on their
    -- own after this, and volume by the preload spec below them. Only fadein is
    -- left to this: it ramps the player's own volume and nothing a Lua call or
    -- event can see, so a message that is read without complaint is as far as a
    -- spec can follow it.
    feedGmcp('Client.Media.Play {"name": "' .. soundFile .. '", "key": "busted-gmcp-strings", "volume": "70", "priority": "50", "loops": "2", "fadein": "0", "fadeout": "0", "start": "0", "finish": "0"}')

    waitForCount("sysMediaFinished", finished, 2)
    assert.equals(2, #started, gmcpRefused)
    assert.equals(2, #finished)
  end)

  it("a Client.Media.Play message reads a start position given as a string", function()
    -- A start position has no effect in either form or on either path: the ten
    -- second file asked to begin 9700ms in plays all ten seconds, whether the
    -- position arrives as "9700", as 9700, or as playSoundFile{start = 9700}.
    -- Until it does anything at all there is nothing for the string form of it
    -- to show.
    pending("Client.Media.Play and playSoundFile both ignore a start position (#10459)")
  end)

  it("a Client.Media.Play message reads a finish position given as a string", function()
    if mediaPlaybackUnavailable() then
      return
    end
    writeSoundFiles()
    stopGmcpMediaAfterwards()

    local finished, started = {}, {}
    collect("sysMediaFinished", finished)
    collect("sysMediaStarted", started)

    -- the same ten second file cut off after 300ms, which a finish left on its
    -- default would not be
    feedGmcp('Client.Media.Play {"name": "' .. longSoundFile .. '", "key": "busted-gmcp-finish", "finish": "300"}')

    waitForCount("sysMediaFinished", finished, 1)
    assert.equals(1, #started, gmcpRefused)
    assert.equals(1, #finished, "a finish of 300 did not end the ten second file early")
  end)

  it("a Client.Media.Play message reads a priority given as a string", function()
    if mediaPlaybackUnavailable() then
      return
    end
    writeSoundFiles()
    stopGmcpMediaAfterwards()

    local finished, started = {}, {}
    collect("sysMediaFinished", finished)
    collect("sysMediaStarted", started)

    feedGmcp('Client.Media.Play {"name": "' .. longSoundFile .. '", "key": "busted-gmcp-priority", "priority": "50"}')
    waitForCount("sysMediaStarted", started, 1)
    assert.equals(1, #started, gmcpRefused)

    -- a stop reaches what is playing at or below the priority it names, so this
    -- one leaves the playback alone - a priority that was not read is no
    -- priority at all, and would be stopped here
    feedGmcp('Client.Media.Stop {"priority": 40}')
    pumpEvents(500)
    assert.equals(0, #finished, "a stop of a lower priority than the playback stopped it anyway")

    -- and a stop at its own priority does end the playback, so it is the priority
    -- the string spelled that decided both
    feedGmcp('Client.Media.Stop {"priority": 50}')
    waitForCount("sysMediaFinished", finished, 1)
    assert.equals(1, #finished)
  end)

  it("a Client.Media.Play message reads a fade-out given as a string", function()
    if mediaPlaybackUnavailable() then
      return
    end
    writeSoundFiles()
    stopGmcpMediaAfterwards()

    local finished, started = {}, {}
    collect("sysMediaFinished", finished)
    collect("sysMediaStarted", started)

    feedGmcp('Client.Media.Play {"name": "' .. longSoundFile .. '", "key": "busted-gmcp-fadeout", "fadeout": "300"}')
    waitForCount("sysMediaStarted", started, 1)
    assert.equals(1, #started, gmcpRefused)

    -- a fading stop plays on for the fade the playback named, and for a flat
    -- five seconds when it named none - so an unread fade-out is what the wait
    -- below runs out on
    feedGmcp('Client.Media.Stop {"fadeaway": true}')
    local waitedMs = 0
    while #finished == 0 and waitedMs < 2500 do
      pumpEvents(50)
      waitedMs = waitedMs + 50
    end
    assert.equals(1, #finished, "a fading stop did not use the 300ms fade-out the playback named")
  end)

  it("a Client.Media.Play message with a volume of zero preloads the file instead of playing it", function()
    if mediaPlaybackUnavailable() then
      return
    end
    writeSoundFiles()
    stopGmcpMediaAfterwards()

    local started = {}
    collect("sysMediaStarted", started)

    -- volume 0 is the media protocol's way of asking for a file to be readied
    -- without being heard
    feedGmcp('Client.Media.Play {"name": "' .. longSoundFile .. '", "key": "busted-gmcp-preload", "volume": "0"}')
    pumpEvents(quietMilliseconds)
    assert.equals(0, #started, "a request made at volume 0 was played")

    -- the same message with any other volume does play, so it is the volume and
    -- nothing else about the request that held the first one back
    feedGmcp('Client.Media.Play {"name": "' .. longSoundFile .. '", "key": "busted-gmcp-preload", "volume": "60"}')
    waitForCount("sysMediaStarted", started, 1)
    assert.equals(1, #started, gmcpRefused)
  end)

  it("a Client.Media.Play message with a numeric volume of zero preloads the file too", function()
    -- #10404. The media protocol allows a field either way round, and the
    -- string form above preloads, so a number 0 must not read as an absent
    -- volume and be played at the default one.
    if mediaPlaybackUnavailable() then
      return
    end
    writeSoundFiles()
    stopGmcpMediaAfterwards()

    local started = {}
    collect("sysMediaStarted", started)

    feedGmcp('Client.Media.Play {"name": "' .. longSoundFile .. '", "key": "busted-gmcp-preload-number", "volume": 0}')
    pumpEvents(quietMilliseconds)
    assert.equals(0, #started, "a request made at a numeric volume of 0 was played")

    feedGmcp('Client.Media.Play {"name": "' .. longSoundFile .. '", "key": "busted-gmcp-preload-number", "volume": 60}')
    waitForCount("sysMediaStarted", started, 1)
    assert.equals(1, #started, gmcpRefused)
  end)

  it("a Client.Media.Play message with a fractional numeric volume plays the file", function()
    -- only a volume of 0 asks for a preload, so one that is not a whole number
    -- must not be read as 0
    if mediaPlaybackUnavailable() then
      return
    end
    writeSoundFiles()
    stopGmcpMediaAfterwards()

    local started = {}
    collect("sysMediaStarted", started)

    feedGmcp('Client.Media.Play {"name": "' .. longSoundFile .. '", "key": "busted-gmcp-fractional-volume", "volume": 50.6}')
    waitForCount("sysMediaStarted", started, 1)
    assert.equals(1, #started, "a request made at a numeric volume of 50.6 was not played")
  end)

  it("a Client.Media.Play message with a volume given as a string reads it as the number it names", function()
    -- the same rule as for a number: a fractional one is rounded, and one that
    -- is no number at all is absent - neither is the 0 that asks for a preload
    if mediaPlaybackUnavailable() then
      return
    end
    writeSoundFiles()
    stopGmcpMediaAfterwards()

    local started = {}
    collect("sysMediaStarted", started)

    feedGmcp('Client.Media.Play {"name": "' .. longSoundFile .. '", "key": "busted-gmcp-string-fractional-volume", "volume": "50.6"}')
    waitForCount("sysMediaStarted", started, 1)
    assert.equals(1, #started, "a request made at a volume of \"50.6\" was not played")

    feedGmcp('Client.Media.Play {"name": "' .. otherLongSoundFile .. '", "key": "busted-gmcp-string-unreadable-volume", "volume": "loud"}')
    waitForCount("sysMediaStarted", started, 2)
    assert.equals(2, #started, "a request made at a volume of \"loud\" was not played")
  end)

  it("a Client.Media.Play message with a fractional loop count plays the rounded number of times", function()
    if mediaPlaybackUnavailable() then
      return
    end
    writeSoundFiles()
    stopGmcpMediaAfterwards()

    for _, loops in ipairs({"2.6", '"2.6"'}) do
      local started = {}
      collect("sysMediaStarted", started)
      feedGmcp('Client.Media.Play {"name": "' .. soundFile .. '", "key": "busted-gmcp-fractional-loops", "loops": ' .. loops .. '}')
      waitForCount("sysMediaStarted", started, 3)
      pumpEvents(500)
      assert.equals(3, #started, "a request made with " .. loops .. " loops was not played three times")
      feedGmcp("Client.Media.Stop {}")
    end
  end)

  it("a Client.Media.Play message with a negative fractional loop count plays once rather than forever", function()
    if mediaPlaybackUnavailable() then
      return
    end
    writeSoundFiles()
    stopGmcpMediaAfterwards()

    for _, loops in ipairs({"-0.6", "-1.4", '"-0.6"'}) do
      local started = {}
      collect("sysMediaStarted", started)
      feedGmcp('Client.Media.Play {"name": "' .. soundFile .. '", "key": "busted-gmcp-negative-fractional-loops", "loops": ' .. loops .. '}')
      waitForCount("sysMediaStarted", started, 1)
      pumpEvents(quietMilliseconds)
      assert.equals(1, #started, "a request made with " .. loops .. " loops was not played exactly once")
      feedGmcp("Client.Media.Stop {}")
    end
  end)

  it("a Client.Media.Play message with the largest loop count there is keeps playing", function()
    if mediaPlaybackUnavailable() then
      return
    end
    writeSoundFiles()
    stopGmcpMediaAfterwards()

    for _, loops in ipairs({"2147483647", '"2147483647"', "1e10"}) do
      local started = {}
      collect("sysMediaStarted", started)
      feedGmcp('Client.Media.Play {"name": "' .. soundFile .. '", "key": "busted-gmcp-huge-loops", "loops": ' .. loops .. '}')
      waitForCount("sysMediaStarted", started, 3)
      assert.is_true(#started >= 3, "a request made with " .. loops .. " loops was played only " .. #started .. " times")
      feedGmcp("Client.Media.Stop {}")
    end
  end)

  it("a Client.Media.Default message sets the url the messages after it fetch from", function()
    if noFixtureServer() then
      return
    end
    if mediaPlaybackUnavailable() then
      return
    end
    local downloaded = mediaDirectory .. "/" .. fixtureFile
    lfs.mkdir(mediaDirectory)
    os.remove(downloaded)
    onCleanup(function() os.remove(downloaded) end)
    stopGmcpMediaAfterwards()
    -- The location is kept on the profile and no Lua call reads or clears it,
    -- so the starting one is set here rather than inherited from whichever
    -- url-carrying message ran last, and that known value is what the undo puts
    -- back - as an undo, so a spec that fails part way through does not take the
    -- rest of the suite's media location with it. Not feedGmcp() there, for the
    -- reason given with it.
    local startingLocation = fixtureUrl() .. "/media"
    feedGmcp('Client.Media.Default {"url": "' .. startingLocation .. '"}')
    onCleanup(function()
      feedTelnet('<T_IAC><T_SB><O_GMCP>Client.Media.Default {"url": "' .. startingLocation .. '"}<T_IAC><T_SE>')
    end)

    local done, errors = {}, {}
    collect("sysDownloadDone", done)
    collect("sysDownloadError", errors)

    -- The location just set is the fixture server's /media, which answers only
    -- for a .wav: nothing there serves the text fixture, and that is what makes
    -- the fetch below evidence of the default this sets rather than of the one
    -- already in force.
    feedGmcp('Client.Media.Load {"name": "' .. fixtureFile .. '"}')
    waitForCount("sysDownloadError", errors, 1)
    assert.equals(1, #errors, "the fetch from the location in force never finished")
    assert.equals(0, #done, "the location in force already served the file, so the default below proves nothing")

    -- the default is set to the fixture server's root, where the text fixture
    -- does live, and its contents are what say the fetch went there
    feedGmcp('Client.Media.Default {"url": "' .. fixtureUrl() .. '"}')
    -- naming no url of its own, the load has only the default to go on
    feedGmcp('Client.Media.Load {"name": "' .. fixtureFile .. '"}')

    waitForCount("sysDownloadDone", done, 1)
    assert.equals(1, #done)
    assert.equals(fixtureBody, readFile(downloaded))
  end)

  it("a Client.Media.Stop message with no body stops all of the game's media", function()
    if mediaPlaybackUnavailable() then
      return
    end
    writeSoundFiles()
    stopGmcpMediaAfterwards()
    local finished = {}
    collect("sysMediaFinished", finished)

    feedGmcp('Client.Media.Play {"name": "' .. longSoundFile .. '", "key": "busted-gmcp-bare-stop"}')
    local event = waitForEvent("sysMediaStarted", 5000)
    assert.equals("sysMediaStarted", event, gmcpRefused)

    -- the standard's "an empty body will stop all media": no {} after the name
    feedGmcp("Client.Media.Stop")
    waitForCount("sysMediaFinished", finished, 1)
    assert.equals(1, #finished, "a Client.Media.Stop with no body stopped nothing")
    assert.equals("busted-gmcp-bare-stop", finished[1].key)
  end)

  it("a Client.Media.Pause message with no body pauses all of the game's media", function()
    if mediaPlaybackUnavailable() then
      return
    end
    writeSoundFiles()
    stopGmcpMediaAfterwards()
    local paused = {}
    collect("sysMediaPaused", paused)

    feedGmcp('Client.Media.Play {"name": "' .. longSoundFile .. '", "key": "busted-gmcp-bare-pause"}')
    assert.equals("sysMediaStarted", (waitForEvent("sysMediaStarted", 5000)), gmcpRefused)

    feedGmcp("Client.Media.Pause")
    waitForCount("sysMediaPaused", paused, 1)
    assert.equals(1, #paused, "a Client.Media.Pause with no body paused nothing")
    assert.equals("busted-gmcp-bare-pause", paused[1].key)
  end)

  it("a Client.Media.Play message streams from the url only when stream is true", function()
    if noFixtureServer() then
      return
    end
    if mediaPlaybackUnavailable() then
      return
    end
    stopGmcpMediaAfterwards()
    -- Both forms the standard allows for a boolean, and the default url when the message names none.
    -- Set and undone as in the Default spec above: the string form streams from it.
    local startingLocation = fixtureUrl() .. "/media"
    feedGmcp('Client.Media.Default {"url": "' .. startingLocation .. '"}')
    onCleanup(function()
      feedTelnet('<T_IAC><T_SB><O_GMCP>Client.Media.Default {"url": "' .. startingLocation .. '"}<T_IAC><T_SE>')
    end)

    local function exists(path)
      local handle = io.open(path, "rb")
      if handle then
        handle:close()
      end
      return handle ~= nil
    end

    local finished = {}
    collect("sysMediaFinished", finished)

    for index, form in ipairs({{name = "busted-gmcp-stream-bool.wav", fields = '"url": "' .. startingLocation .. '/", "stream": true', streamed = true},
                           {name = "busted-gmcp-stream-string.wav", fields = '"stream": "true"', streamed = true},
                           {name = "busted-gmcp-stream-false.wav", fields = '"url": "' .. startingLocation .. '/", "stream": false', streamed = false},
                           {name = "busted-gmcp-stream-false-string.wav", fields = '"stream": "false"', streamed = false}}) do
      local copy = mediaDirectory .. "/" .. form.name
      os.remove(copy)
      onCleanup(function() os.remove(copy) end)

      local key = "busted-gmcp-stream-" .. index
      feedGmcp('Client.Media.Play {"name": "' .. form.name .. '", "key": "' .. key .. '", ' .. form.fields .. '}')
      local event = waitForEvent("sysMediaStarted", 5000)
      assert.equals("sysMediaStarted", event, "a Client.Media.Play with " .. form.fields .. " did not play: " .. gmcpRefused)
      if form.streamed then
        assert.is_false(exists(copy), "a streamed file was downloaded into the profile's media folder")
      else
        assert.is_true(exists(copy), "a file not asked to stream was not downloaded")
      end
      -- Ended before the next form, so its events cannot be mistaken for this one's
      feedGmcp('Client.Media.Stop {"key": "' .. key .. '"}')
      waitForCount("sysMediaFinished", finished, index)
      assert.equals(key, finished[index].key)
    end
  end)

  it("a Client.Media.Play message asking to preload a stream plays nothing", function()
    if noFixtureServer() then
      return
    end
    if mediaPlaybackUnavailable() then
      return
    end
    stopGmcpMediaAfterwards()
    local finished = {}
    collect("sysMediaFinished", finished)

    -- A preload raises no sysMediaStarted, so the stop is what would show a silent stream had begun
    feedGmcp('Client.Media.Play {"name": "busted-gmcp-stream-preload.wav", "url": "' .. fixtureUrl() .. '/media/", "stream": true, "volume": 0, "key": "busted-gmcp-stream-preload"}')
    pumpEvents(1000)
    feedGmcp('Client.Media.Stop {"key": "busted-gmcp-stream-preload"}')
    pumpEvents(500)
    assert.equals(0, #finished, "a preload of a stream started a silent stream")
  end)

  it("a Client.Media.Play message will not stream from anything but http or https", function()
    if mediaPlaybackUnavailable() then
      return
    end
    writeSoundFiles()
    stopGmcpMediaAfterwards()
    local started = {}
    collect("sysMediaStarted", started)

    -- a file this profile does have, so only the refusal can keep it from playing
    feedGmcp('Client.Media.Play {"name": "' .. longSoundFile .. '", "url": "file://' .. mediaDirectory .. '/", "stream": true, "key": "busted-gmcp-local-stream"}')
    pumpEvents(500)
    -- the same file, asked for without the stream, does play: so nothing else kept the first from it
    feedGmcp('Client.Media.Play {"name": "' .. longSoundFile .. '", "key": "busted-gmcp-local-control"}')
    waitForCount("sysMediaStarted", started, 1)
    assert.equals(1, #started)
    assert.equals("busted-gmcp-local-control", started[1].key, "a game had Mudlet stream a local file")
  end)

  it("both play calls clamp a volume outside 1 to 100 in both argument forms", function()
    if mediaPlaybackUnavailable() then
      return
    end
    writeSoundFiles()
    -- the four parsers clamp on their own, so each is asked for a volume
    -- outside the range on both sides; the query reports what the player got
    local cases = {
      {play = playSoundFile, query = getPlayingSounds, stop = stopSounds, form = "table", volume = -20, expected = 1},
      {play = playSoundFile, query = getPlayingSounds, stop = stopSounds, form = "table", volume = 150, expected = 100},
      {play = playSoundFile, query = getPlayingSounds, stop = stopSounds, form = "ordered", volume = -20, expected = 1},
      {play = playSoundFile, query = getPlayingSounds, stop = stopSounds, form = "ordered", volume = 150, expected = 100},
      {play = playMusicFile, query = getPlayingMusic, stop = stopMusic, form = "table", volume = 150, expected = 100},
      {play = playMusicFile, query = getPlayingMusic, stop = stopMusic, form = "table", volume = -20, expected = 1},
      {play = playMusicFile, query = getPlayingMusic, stop = stopMusic, form = "ordered", volume = 150, expected = 100},
      {play = playMusicFile, query = getPlayingMusic, stop = stopMusic, form = "ordered", volume = -20, expected = 1},
    }
    for index, case in ipairs(cases) do
      local key = "busted-clamp-" .. index
      if case.form == "table" then
        assert.is_true(case.play({name = longSoundFile, key = key, volume = case.volume}))
      else
        assert.is_true(case.play(longSoundFile, case.volume, nil, nil, nil, nil, key))
      end
      assert.equals("sysMediaStarted", (waitForEvent("sysMediaStarted", 5000)))
      local playing = case.query({key = key})
      assert.equals(1, #playing, key)
      assert.equals(case.expected, playing[1].volume, key)
      assert.is_true(case.stop())
      assert.equals(0, #case.query())
    end
  end)

  it("playMusicFile plays every pass of a loop count in the table form", function()
    if mediaPlaybackUnavailable() then
      return
    end
    local finished, started = {}, {}
    collect("sysMediaFinished", finished)
    collect("sysMediaStarted", started)

    writeSoundFiles()
    assert.is_true(playMusicFile({name = soundFile, key = "busted-music-loops", loops = 3}))
    waitForCount("sysMediaFinished", finished, 3)
    -- time for a fourth pass to begin, were the count not honoured
    pumpEvents(300)
    assert.equals(3, #started)
    assert.equals(3, #finished)
  end)

  it("playMusicFile ends the track at a finish position in both argument forms", function()
    if mediaPlaybackUnavailable() then
      return
    end
    local wasCaptioned = getConfig("enableClosedCaption")
    onCleanup(function() setConfig("enableClosedCaption", wasCaptioned) end)
    assert.is_true(setConfig("enableClosedCaption", true))
    local finished = {}
    collect("sysMediaFinished", finished)

    writeSoundFiles()
    -- the ten second file cut off after 400ms. The fades, the start and the
    -- caption ride along so the table parser reads each of them; a fade ramps
    -- the player's own volume, which nothing a spec can see reports, so what is
    -- pinned of them is that they leave the finish working. The caption is
    -- printed as the track starts.
    local caption = "Busted music caption"
    local mark = getLastLineNumber("main")
    -- The natural end is ten seconds away, so anything under half that is the
    -- finish at work; the rest is slack for a loaded runner.
    local began = getEpoch()
    assert.is_true(playMusicFile({name = longSoundFile, key = "busted-music-finish-table", fadein = 200, fadeout = 100, start = 0,
      finish = 400, caption = caption}))
    assert.equals("sysMediaStarted", (waitForEvent("sysMediaStarted", 5000)))
    waitForCount("sysMediaFinished", finished, 1)
    assert.equals(1, #finished, "a finish of 400 did not end the ten second track early")
    assert.is_true(getEpoch() - began < 5, "the ten second track ran on well past a finish of 400")
    assert.equals("busted-music-finish-table", finished[1].key)
    local captioned = false
    for _, line in ipairs(getLines("main", mark, getLastLineNumber("main") + 1)) do
      captioned = captioned or line:find(caption, 1, true) ~= nil
    end
    assert.is_true(captioned, "the caption the table form gave never reached the console")

    -- name[,volume][,fadein][,fadeout][,start][,loops][,key][,tag][,continue][,url][,finish]
    -- the url is never fetched from, as the file is already there, and it names
    -- a closed local port so nothing could leave the machine if it were
    began = getEpoch()
    assert.is_true(playMusicFile(longSoundFile, 50, nil, nil, nil, nil, "busted-music-finish-ordered", "busted-tag", true, "http://127.0.0.1:1/media", 300))
    assert.equals("sysMediaStarted", (waitForEvent("sysMediaStarted", 5000)))
    waitForCount("sysMediaFinished", finished, 2)
    assert.equals(2, #finished, "a finish of 300 did not end the ten second track early")
    assert.is_true(getEpoch() - began < 5, "the ten second track ran on well past a finish of 300")
    assert.equals("busted-music-finish-ordered", finished[2].key)
    assert.equals(0, #getPlayingMusic())
  end)

  it("a loop count of -1 repeats the sound until it is stopped", function()
    if mediaPlaybackUnavailable() then
      return
    end
    local finished, started = {}, {}
    collect("sysMediaFinished", finished)
    collect("sysMediaStarted", started)

    writeSoundFiles()
    -- a finite count is a playlist with that many entries; an endless one is a
    -- single entry the player goes back to each time it runs out
    assert.is_true(playSoundFile({name = soundFile, key = "busted-loops-forever", loops = -1}))
    waitForCount("sysMediaStarted", started, 3)
    assert.is_true(#started >= 3, "an endless loop stopped after " .. #started .. " passes")
    assert.equals(1, #getPlayingSounds({key = "busted-loops-forever"}))

    assert.is_true(stopSounds({key = "busted-loops-forever"}))
    pumpEvents(500)
    local passes = #started
    pumpEvents(500)
    assert.equals(passes, #started, "the endless loop went on playing after it was stopped")
    assert.equals(0, #getPlayingSounds())
  end)

  it("a Client.Media.Play message reads a loop count and a finish given as JSON numbers", function()
    if mediaPlaybackUnavailable() then
      return
    end
    writeSoundFiles()
    stopGmcpMediaAfterwards()

    local finished, started = {}, {}
    collect("sysMediaFinished", finished)
    collect("sysMediaStarted", started)

    -- the loop count and finish the string spec above reads, as the numbers
    -- most servers send. Volume and the fades ride along so a number there does
    -- not trip the parse, but no query reports what a GMCP playback got of
    -- them. The loop count is what makes two playbacks of the short file.
    feedGmcp('Client.Media.Play {"name": "' .. soundFile .. '", "key": "busted-gmcp-numbers", "volume": 70, "loops": 2, "fadein": 50, "fadeout": 50}')
    waitForCount("sysMediaFinished", finished, 2)
    assert.equals(2, #started, gmcpRefused)
    assert.equals(2, #finished)

    -- and the finish, which cuts the ten second file off after 300ms
    local began = getEpoch()
    feedGmcp('Client.Media.Play {"name": "' .. longSoundFile .. '", "key": "busted-gmcp-number-finish", "finish": 300}')
    waitForCount("sysMediaFinished", finished, 3)
    assert.equals(3, #started)
    assert.equals(3, #finished, "a finish of 300 did not end the ten second file early")
    assert.is_true(getEpoch() - began < 5, "the ten second file ran on well past a finish of 300")
    assert.equals("busted-gmcp-number-finish", finished[3].key)
  end)

  it("a Client.Media.Play message restarts music already playing only when continue is false", function()
    if mediaPlaybackUnavailable() then
      return
    end
    writeSoundFiles()
    stopGmcpMediaAfterwards()

    local finished, started = {}, {}
    collect("sysMediaFinished", finished)
    collect("sysMediaStarted", started)

    local play = 'Client.Media.Play {"name": "' .. longSoundFile .. '", "type": "music", "key": "busted-gmcp-continue"%s}'
    feedGmcp(play:format(""))
    waitForCount("sysMediaStarted", started, 1)
    assert.equals(1, #started, gmcpRefused)

    -- continue defaults to true, as the string "true" asks for too: the track
    -- goes on as it was
    feedGmcp(play:format(', "continue": "true"'))
    waitForEvent("sysMediaStarted", quietMilliseconds)
    assert.equals(1, #started)
    assert.equals(0, #finished)

    -- false, as a JSON boolean and as the string a server may send instead,
    -- ends the track and starts it again
    local expected = 1
    for _, continueField in ipairs({', "continue": false', ', "continue": "false"'}) do
      feedGmcp(play:format(continueField))
      expected = expected + 1
      waitForCount("sysMediaStarted", started, expected)
      assert.equals(expected, #started, "continue" .. continueField .. " did not restart the track")
      assert.equals(expected - 1, #finished)
      assert.equals(longSoundFile, finished[expected - 1].file)
    end
  end)

  it("a Client.Media.Stop message reads fadeaway given as a string", function()
    if mediaPlaybackUnavailable() then
      return
    end
    writeSoundFiles()
    stopGmcpMediaAfterwards()

    local finished = {}
    collect("sysMediaFinished", finished)

    -- No fadeout rides along, as one would start a fade by itself. "false"
    -- asks for the plain stop, which ends the playback there and then...
    feedGmcp('Client.Media.Play {"name": "' .. longSoundFile .. '", "key": "busted-gmcp-fadeaway"}')
    assert.equals("sysMediaStarted", (waitForEvent("sysMediaStarted", 5000)), gmcpRefused)
    feedGmcp('Client.Media.Stop {"key": "busted-gmcp-fadeaway", "fadeaway": "false"}')
    waitForCount("sysMediaFinished", finished, 1)
    assert.equals(1, #finished, "a stop with fadeaway \"false\" did not end the playback")

    -- ...and "true" fades it out over the default five seconds instead
    feedGmcp('Client.Media.Play {"name": "' .. longSoundFile .. '", "key": "busted-gmcp-fadeaway"}')
    assert.equals("sysMediaStarted", (waitForEvent("sysMediaStarted", 5000)))
    feedGmcp('Client.Media.Stop {"key": "busted-gmcp-fadeaway", "fadeaway": "true"}')
    pumpEvents(quietMilliseconds)
    assert.equals(1, #finished, "a stop with fadeaway \"true\" ended the playback outright instead of fading it out")
  end)

  it("a Client.Media.Pause message with a priority pauses only what plays below it", function()
    if mediaPlaybackUnavailable() then
      return
    end
    writeSoundFiles()
    stopGmcpMediaAfterwards()

    local paused = {}
    collect("sysMediaPaused", paused)

    feedGmcp('Client.Media.Play {"name": "' .. longSoundFile .. '", "key": "busted-gmcp-pause-priority", "priority": 60}')
    assert.equals("sysMediaStarted", (waitForEvent("sysMediaStarted", 5000)), gmcpRefused)

    -- a playback of the same or a higher priority than the pause is left alone
    feedGmcp('Client.Media.Pause {"key": "busted-gmcp-pause-priority", "priority": 60}')
    pumpEvents(250)
    assert.equals(0, #paused, "a pause of priority 60 paused a playback of priority 60")

    feedGmcp('Client.Media.Pause {"key": "busted-gmcp-pause-priority", "priority": 61}')
    waitForCount("sysMediaPaused", paused, 1)
    assert.equals(1, #paused)
    assert.equals("busted-gmcp-pause-priority", paused[1].key)
  end)

  it("a Client.Media message that is not a JSON object is ignored", function()
    if mediaPlaybackUnavailable() then
      return
    end
    writeSoundFiles()
    stopGmcpMediaAfterwards()

    local started = {}
    collect("sysMediaStarted", started)

    feedGmcp('Client.Media.Play ["' .. longSoundFile .. '"]')
    pumpEvents(500)
    assert.equals(0, #started, "a JSON array was read as a request")

    -- the same file in an object does play, so it was the shape that was refused
    feedGmcp('Client.Media.Play {"name": "' .. longSoundFile .. '", "key": "busted-gmcp-object"}')
    waitForCount("sysMediaStarted", started, 1)
    assert.equals(1, #started, gmcpRefused)

    -- a stop is read before the check for an empty message, so the shape check
    -- is all that keeps an array naming the file from stopping everything
    local finished = {}
    collect("sysMediaFinished", finished)
    feedGmcp('Client.Media.Stop ["' .. longSoundFile .. '"]')
    pumpEvents(500)
    assert.equals(0, #finished, "a JSON array was read as a stop")

    feedGmcp('Client.Media.Stop {}')
    waitForCount("sysMediaFinished", finished, 1)
    assert.equals(1, #finished)
  end)

  it("a sound played with a pan and a direction reports both, and updateSounds moves it", function()
    if mediaPlaybackUnavailable() then
      return
    end
    writeSoundFiles()
    assert.is_true(playSoundFile({name = longSoundFile, key = "busted-placed", pan = -140, direction = "NE"}))
    assert.equals("sysMediaStarted", (waitForEvent("sysMediaStarted", 5000)))

    local playing = getPlayingSounds({key = "busted-placed"})
    assert.equals(1, #playing)
    -- held to the -100 to 100 a pan can be, as a volume is to 1 to 100
    assert.equals(-100, playing[1].pan)
    assert.equals("northeast", playing[1].direction)

    assert.is_true(updateSounds({key = "busted-placed", direction = 450, volume = 20, duration = 0}))
    playing = getPlayingSounds({key = "busted-placed"})
    assert.equals(1, #playing, "moving a sound stopped it")
    -- a new direction takes over from the pan given earlier, or it would never be heard
    assert.is_nil(playing[1].pan)
    -- degrees come back as a number, a named way as its word
    assert.equals(90, playing[1].direction)
    assert.equals(20, playing[1].volume)

    assert.is_true(updateSounds({key = "busted-placed", pan = 35}))
    assert.equals(35, getPlayingSounds({key = "busted-placed"})[1].pan)
    assert.is_true(updateSounds({key = "busted-placed", pan = 140}))
    assert.equals(100, getPlayingSounds({key = "busted-placed"})[1].pan)
    assert.is_true(stopSounds())
  end)

  it("updateSounds moves only the sound it names, not one played without a key", function()
    if mediaPlaybackUnavailable() then
      return
    end
    writeSoundFiles()
    local started = {}
    collect("sysMediaStarted", started)
    assert.is_true(playSoundFile({name = longSoundFile}))
    assert.is_true(playSoundFile({name = longSoundFile, key = "busted-named"}))
    waitForCount("sysMediaStarted", started, 2)
    assert.equals(2, #started)
    assert.is_true(updateSounds({key = "busted-named", pan = 50}))

    local keyless, named
    for _, sound in ipairs(getPlayingSounds()) do
      if sound.key == "busted-named" then
        named = sound
      else
        keyless = sound
      end
    end
    assert.is_not_nil(named)
    assert.is_not_nil(keyless)
    assert.equals(50, named.pan)
    assert.is_nil(keyless.pan, "a sound played without a key moved with the one named")

    -- naming no sound is refused, as a game's Client.Media.Update is, rather than moving every one
    local ok, err = updateSounds({pan = -20})
    assert.is_nil(ok)
    assert.equals("no key, name or tag to choose the sounds to update by", err)
    for _, sound in ipairs(getPlayingSounds()) do
      assert.equals(sound.key == "busted-named" and 50 or nil, sound.pan)
    end
    assert.is_true(stopSounds())
  end)

  it("updateMusic changes the volume of the music it names, and updateSounds leaves that music alone", function()
    if mediaPlaybackUnavailable() then
      return
    end
    writeSoundFiles()
    local started = {}
    collect("sysMediaStarted", started)
    assert.is_true(playMusicFile({name = longSoundFile, key = "busted-update-music", volume = 60}))
    assert.is_true(playSoundFile({name = longSoundFile, key = "busted-update-music", volume = 60}))
    waitForCount("sysMediaStarted", started, 2)
    assert.equals(2, #started)

    assert.is_true(updateMusic({key = "busted-update-music", volume = 20}))
    local music = getPlayingMusic({key = "busted-update-music"})
    assert.equals(1, #music)
    assert.equals(20, music[1].volume)
    assert.equals(60, getPlayingSounds({key = "busted-update-music"})[1].volume, "updating the music by key changed a sound")

    assert.is_true(updateMusic({name = longSoundFile, volume = 30}))
    assert.equals(30, getPlayingMusic({key = "busted-update-music"})[1].volume, "updating the music by name left it where it was")
    assert.equals(60, getPlayingSounds({key = "busted-update-music"})[1].volume, "updating the music by name changed a sound")

    assert.is_true(updateSounds({key = "busted-update-music", volume = 40}))
    assert.equals(40, getPlayingSounds({key = "busted-update-music"})[1].volume)
    assert.equals(30, getPlayingMusic({key = "busted-update-music"})[1].volume, "updating the sound changed the music")
    assert.is_true(stopMusic())
    assert.is_true(stopSounds())
  end)

  it("getPausedSounds takes the priority filter that getPlayingSounds takes", function()
    if mediaPlaybackUnavailable() then
      return
    end
    writeSoundFiles()
    local started = {}
    collect("sysMediaStarted", started)
    -- Starting a sound ends any paused one, and a prioritised sound stops the lower ones playing,
    -- so a sound with a priority and one with none are the most that can be paused together
    assert.is_true(playSoundFile({name = longSoundFile, key = "busted-paused-prioritised", priority = 30}))
    assert.is_true(playSoundFile({name = otherLongSoundFile, key = "busted-paused-unset"}))
    waitForCount("sysMediaStarted", started, 2)
    assert.equals(2, #started)
    assert.is_true(pauseSounds())
    pumpEvents(250)
    assert.equals(2, #getPausedSounds())

    local function pausedKeys(filter)
      local keys = {}
      for _, sound in ipairs(getPausedSounds(filter)) do
        keys[sound.key] = true
      end
      return keys
    end
    -- a ceiling, as for the playing sounds: a sound played with no priority is under any
    local belowIt = pausedKeys({priority = 20})
    assert.is_nil(belowIt["busted-paused-prioritised"])
    assert.is_true(belowIt["busted-paused-unset"])
    -- the ceiling itself is under it, as for the playing sounds
    assert.is_true(pausedKeys({priority = 30})["busted-paused-prioritised"])
    local aboveIt = pausedKeys({priority = 50})
    assert.is_true(aboveIt["busted-paused-prioritised"])
    assert.is_true(aboveIt["busted-paused-unset"])
    assert.is_true(stopSounds())
  end)

  it("a paused placed sound reports where it was placed, and can still be moved", function()
    if mediaPlaybackUnavailable() then
      return
    end
    writeSoundFiles()
    assert.is_true(playSoundFile({name = longSoundFile, key = "busted-paused-placed", direction = "east"}))
    assert.equals("sysMediaStarted", (waitForEvent("sysMediaStarted", 5000)))
    assert.is_true(pauseSounds({key = "busted-paused-placed"}))
    pumpEvents(250)

    local paused = getPausedSounds({key = "busted-paused-placed"})
    assert.equals(1, #paused)
    assert.equals("east", paused[1].direction)
    assert.is_true(updateSounds({key = "busted-paused-placed", direction = "s"}))
    assert.equals("south", getPausedSounds({key = "busted-paused-placed"})[1].direction)
    assert.is_true(updateSounds({key = "busted-paused-placed", direction = 200}))
    assert.equals(200, getPausedSounds({key = "busted-paused-placed"})[1].direction)
    assert.is_true(stopSounds())
  end)

  it("a sound played with neither a pan nor a direction reports neither", function()
    if mediaPlaybackUnavailable() then
      return
    end
    writeSoundFiles()
    assert.is_true(playSoundFile({name = longSoundFile, key = "busted-unplaced"}))
    assert.equals("sysMediaStarted", (waitForEvent("sysMediaStarted", 5000)))
    local playing = getPlayingSounds({key = "busted-unplaced"})
    assert.equals(1, #playing)
    assert.is_nil(playing[1].pan)
    assert.is_nil(playing[1].direction)
    assert.is_true(stopSounds())
  end)

  it("the closed caption says which way a sound comes from", function()
    if mediaPlaybackUnavailable() then
      return
    end
    local wasCaptioned = getConfig("enableClosedCaption")
    onCleanup(function() setConfig("enableClosedCaption", wasCaptioned) end)
    assert.is_true(setConfig("enableClosedCaption", true))

    local caption = "Busted placed caption"
    local mark = getLastLineNumber("main")
    writeSoundFiles()
    assert.is_true(playSoundFile({name = longSoundFile, key = "busted-placed-caption", caption = caption, direction = "w"}))
    assert.equals("sysMediaStarted", (waitForEvent("sysMediaStarted", 5000)))
    pumpEvents(250)

    local captioned = false
    for _, line in ipairs(getLines("main", mark, getLastLineNumber("main") + 1)) do
      captioned = captioned or line:find(caption .. " (west)", 1, true) ~= nil
    end
    assert.is_true(captioned, "the caption did not say the sound came from the west")
    assert.is_true(stopSounds())
  end)

  it("a Client.Media.Play direction reaches the caption, and a Client.Media.Listener turns the player", function()
    if mediaPlaybackUnavailable() then
      return
    end
    local wasCaptioned = getConfig("enableClosedCaption")
    onCleanup(function() setConfig("enableClosedCaption", wasCaptioned) end)
    onCleanup(function() setMediaListener({facing = "north"}) end)
    assert.is_true(setConfig("enableClosedCaption", true))
    writeSoundFiles()
    stopGmcpMediaAfterwards()

    local caption = "Busted gmcp placed"
    local mark = getLastLineNumber("main")
    feedGmcp('Client.Media.Play {"name": "' .. longSoundFile .. '", "key": "busted-gmcp-placed", "direction": "S", "pan": "-20", "caption": "' .. caption .. '"}')
    assert.equals("sysMediaStarted", (waitForEvent("sysMediaStarted", 5000)), gmcpRefused)
    pumpEvents(250)

    local captioned = false
    for _, line in ipairs(getLines("main", mark, getLastLineNumber("main") + 1)) do
      captioned = captioned or line:find(caption .. " (south)", 1, true) ~= nil
    end
    assert.is_true(captioned, "the caption did not say the sound came from the south")

    feedGmcp('Client.Media.Listener {"facing": "w"}')
    assert.equals("west", getMediaListener().facing)
    -- up is no way to face, so the player stays turned west
    feedGmcp('Client.Media.Listener {"facing": "up"}')
    assert.equals("west", getMediaListener().facing)
  end)
end)

describe("Client.Media 2 functions validate their parameters", function()
  it("playSoundFile refuses a pan that is no number and a direction it does not know", function()
    assertArgError(function() playSoundFile({name = "x.wav", pan = "left"}) end, "value for pan as number expected")
    assertArgError(function() playSoundFile({name = "x.wav", direction = "sideways"}) end, "playSoundFile: bad argument value for direction")
    assertArgError(function() playSoundFile({name = "x.wav", direction = true}) end, "playSoundFile: bad argument type for direction")
  end)

  it("updateSounds needs a table and refuses a negative duration or an unknown direction", function()
    assertArgError(function() updateSounds() end, "updateSounds: needs to be a table")
    assertArgError(function() updateSounds({duration = -1}) end, "updateSounds: bad argument range for duration")
    assertArgError(function() updateSounds({direction = "sideways"}) end, "updateSounds: bad argument value for direction")
    assertArgError(function() updateSounds({pan = {}}) end, "value for pan as number expected")
    assertArgError(function() updateSounds({pan = 0/0}) end, "updateSounds: bad argument value for pan")
    assertArgError(function() playSoundFile({name = "x.wav", pan = 0/0}) end, "playSoundFile: bad argument value for pan")
    -- nothing to update is not an error, as stopping nothing is not
    assert.is_true(updateSounds({key = "busted-nothing-playing", pan = 20}))
  end)

  it("updateMusic needs a table and a name, key or tag, and refuses a negative duration", function()
    assertArgError(function() updateMusic() end, "updateMusic: needs to be a table")
    assertArgError(function() updateMusic({key = "busted-nothing-playing", duration = -1}) end, "updateMusic: bad argument range for duration")
    local ok, err = updateMusic({volume = 10})
    assert.is_nil(ok)
    assert.equals("no key, name or tag to choose the music to update by", err)
    -- nothing to update is not an error, as stopping nothing is not
    assert.is_true(updateMusic({key = "busted-nothing-playing", volume = 20}))
    -- music is never placed, so a pan or direction is a key it does not take and is not checked; given
    -- alone, as a call copied from updateSounds would be, there is nothing to change and it says so
    assert.is_true(updateMusic({key = "busted-nothing-playing", volume = 20, pan = "left", direction = "sideways"}))
    ok, err = updateMusic({key = "busted-nothing-playing", pan = 40})
    assert.is_nil(ok)
    assert.equals("nothing to change (give a volume)", err)
    -- updateSounds shipped returning true for a call that changes nothing
    assert.is_true(updateSounds({key = "busted-nothing-playing", duration = 500}))
  end)

  it("setMediaListener turns to a compass direction or degrees and refuses anything else", function()
    finally(function() setMediaListener({facing = "north"}) end)
    assert.equals("north", getMediaListener().facing)

    assert.is_true(setMediaListener({facing = "NE"}))
    assert.equals("northeast", getMediaListener().facing)
    -- keys match in any case, as every other media function's do
    assert.is_true(setMediaListener({Facing = "South"}))
    assert.equals("south", getMediaListener().facing)
    assert.is_true(setMediaListener({facing = 450}))
    assert.equals(90, getMediaListener().facing)

    assertArgError(function() setMediaListener() end, "setMediaListener: needs to be a table")
    assertArgError(function() setMediaListener({}) end, "setMediaListener: missing facing")
    -- a player turns to face a way on the compass, not upwards or to their own left
    assertArgError(function() setMediaListener({facing = "up"}) end, "setMediaListener: bad argument value for facing")
    assertArgError(function() setMediaListener({facing = "left"}) end, "setMediaListener: bad argument value for facing")
    assertArgError(function() setMediaListener({facing = "sideways"}) end, "setMediaListener: bad argument value for facing")
    assertArgError(function() setMediaListener({facing = true}) end, "setMediaListener: bad argument type for facing")
    assert.equals(90, getMediaListener().facing)
  end)
end)

describe("receiveMSP reports MSP is not enabled while offline", function()
  it("returns nil and a message when MSP has not been negotiated", function()
    local ok, err = receiveMSP("!!SOUND(x.wav)")
    assert.is_nil(ok)
    assert.is_true(contains(err, "MSP is not currently enabled"))
  end)
end)

describe("Tests the text-to-speech Lua API", function()
    describe("Tests the text-to-speech family", function()
      -- Mudlet can be compiled without TTS at all, in which case Other.lua
      -- installs no-op shims that return nil instead of the real functions.
      -- ttsGetQueue() returning a table is the cheapest proof that the real
      -- ones are in place.
      local function ttsSupported()
        return type(ttsGetQueue()) == "table"
      end

      -- Returns true when the caller should stop because this build has no TTS
      -- functions to test.
      local function ttsUnsupported()
        if ttsSupported() then
          return false
        end
        pending("Mudlet was compiled without TTS support")
        return true
      end

      -- ttsBuild() selects Qt's deterministic mock engine under
      -- MUDLET_TEST_MODE, so the effect specs below never drive a developer's
      -- real speech engine and nothing is ever spoken out loud. Where the mock
      -- plugin is absent Qt leaves the engine with no voices, and those specs
      -- skip so a local run still passes; CI sets MUDLET_TEST_REQUIRE_TTS_MOCK
      -- to turn that skip into a failure, so a broken mock selection cannot
      -- hide behind a green skip.
      local testMode = os.getenv("MUDLET_TEST_MODE")
      local requireMock = os.getenv("MUDLET_TEST_REQUIRE_TTS_MOCK")

      local function mockEngineReady()
        return testMode and ttsSupported() and #ttsGetVoices() > 0
      end

      local function noMockEngine()
        if mockEngineReady() then
          return false
        end
        if requireMock then
          assert.is_true(false, "MUDLET_TEST_REQUIRE_TTS_MOCK is set but the mock TTS engine has no voices - it was not selected")
        end
        pending("mock TTS engine unavailable (run with MUDLET_TEST_MODE and Qt's mock plugin)")
        return true
      end

      -- Switching voice needs a second voice to switch to. Gated like
      -- noMockEngine() so a mock engine that stopped offering two voices cannot
      -- quietly turn the voice-switching specs green by pending them.
      local function tooFewVoices()
        if #ttsGetVoices() >= 2 then
          return false
        end
        if requireMock then
          assert.is_true(false, "MUDLET_TEST_REQUIRE_TTS_MOCK is set but the mock TTS engine offers fewer than two voices")
        end
        pending("the mock engine offers only one voice in this environment")
        return true
      end

      -- Undone at the end of the current spec, for the same reason the media
      -- specs above keep a list: busted's finally() holds one function, not a
      -- list, and these specs have several things to put back.
      local cleanups = {}

      local function onCleanup(undo)
        cleanups[#cleanups + 1] = undo
      end

      -- Collects every occurrence of an event for the duration of one spec.
      -- The mock engine changes state inside the ttsSpeak()/ttsSkip() call
      -- itself, so the matching event is raised before a waitForEvent() could
      -- be armed; a handler sees those as well as the asynchronous ones.
      local function collect(eventName, into)
        local handler = registerAnonymousEventHandler(eventName, function(_, first)
          into[#into + 1] = first == nil and true or first
        end)
        onCleanup(function() killAnonymousEventHandler(handler) end)
      end

      -- The mock engine speaks in real time at roughly a tenth of a second per
      -- word, so every utterance in these specs is deliberately short.
      after_each(function()
        if ttsSupported() then
          -- clear first: skipping while the queue still holds a line starts
          -- speaking that line, which would run on into the next spec
          ttsClearQueue()
          ttsSkip()
        end
        for index = #cleanups, 1, -1 do
          cleanups[index]()
        end
        cleanups = {}
      end)

      -- Checked from a build with TTS, the only place the real functions can be
      -- listed: a script calling one that Other.lua has no shim for errors on a
      -- build without TTS instead of carrying on.
      it("Other.lua has a shim for every tts function, for builds without TTS", function()
        if ttsUnsupported() then
          return
        end
        local path = debug.getinfo(packageUrlDrop, "S").source:gsub("^@", "")
        local file = assert(io.open(path, "r"))
        local source = file:read("*a")
        file:close()
        local list = assert(source:match("if not ttsSpeak then.-local funcs = (%b{})"))
        local shimmed = {}
        for name in list:gmatch('"(tts%w+)"') do
          shimmed[name] = true
        end
        for name, value in pairs(_G) do
          if type(value) == "function" and name:match("^tts%u") then
            assert.is_true(shimmed[name] == true, name .. " has no shim")
          end
        end
      end)

      it("ttsSpeak rejects whitespace-only text", function()
        if ttsUnsupported() then
          return
        end
        local ok, err = ttsSpeak("   ")
        assert.is_nil(ok)
        assert.is_true(err:find("skipped empty text to speak (TTS)", 1, true) ~= nil)
      end)

      it("ttsQueue rejects whitespace-only text", function()
        if ttsUnsupported() then
          return
        end
        local ok, err = ttsQueue("\t \n")
        assert.is_nil(ok)
        assert.is_true(err:find("skipped empty text to speak (TTS)", 1, true) ~= nil)
      end)

      -- Only the brackets are dropped, so these would otherwise reach the
      -- engine as nothing at all, which stalls the queue (#4688).
      it("ttsSpeak and ttsQueue reject text that is nothing but angle brackets", function()
        if ttsUnsupported() then
          return
        end
        ttsClearQueue()
        for _, markup in ipairs({"<>", "< >", "&lt;&gt;", " <<>> "}) do
          local ok, err = ttsSpeak(markup)
          assert.is_nil(ok, markup)
          assert.is_true(err:find("skipped empty text to speak (TTS)", 1, true) ~= nil, markup)
          ok, err = ttsQueue(markup)
          assert.is_nil(ok, markup)
          assert.is_true(err:find("skipped empty text to speak (TTS)", 1, true) ~= nil, markup)
        end
        assert.equals(0, #ttsGetQueue())
      end)

      it("ttsSpeak and ttsQueue raise a Lua error for a non-string argument", function()
        if ttsUnsupported() then
          return
        end
        assert.has_error(function() ttsSpeak({}) end)
        assert.has_error(function() ttsQueue({}) end)
      end)

      it("the rate, pitch and volume setters raise a Lua error for a non-number", function()
        if ttsUnsupported() then
          return
        end
        assert.has_error(function() ttsSetRate("fast") end)
        assert.has_error(function() ttsSetPitch({}) end)
        assert.has_error(function() ttsSetVolume(false) end)
      end)

      -- NaN compares false against both clamp bounds. Not gated on the mock
      -- engine, as the refusal never asks the engine to change anything
      it("the rate, pitch and volume setters refuse NaN and keep the current setting", function()
        if ttsUnsupported() then
          return
        end
        local changes = {}
        collect("ttsRateChanged", changes)
        collect("ttsPitchChanged", changes)
        collect("ttsVolumeChanged", changes)
        local setters = {
          {name = "rate", set = ttsSetRate, get = ttsGetRate},
          {name = "pitch", set = ttsSetPitch, get = ttsGetPitch},
          {name = "volume", set = ttsSetVolume, get = ttsGetVolume},
        }
        for _, setter in ipairs(setters) do
          local before = setter.get()
          local ok, err = setter.set(0/0)
          assert.is_nil(ok, setter.name .. " accepted NaN")
          assert.is_truthy(tostring(err):find(setter.name .. " as a number from", 1, true), tostring(err))
          assert.equals(before, setter.get())
        end
        assert.same({}, changes)
        -- success has to be told apart from that refusal by its first value
        for _, setter in ipairs(setters) do
          assert.is_true(setter.set(setter.get()), setter.name)
        end
      end)

      it("ttsGetQueue returns a table and false for out-of-range indexes", function()
        if ttsUnsupported() then
          return
        end
        ttsClearQueue()
        assert.is_table(ttsGetQueue())
        -- Regression #9471: on an empty queue index 1 is exactly one past the
        -- end (index == size), which used to pass the bounds check and read
        -- out of range.
        assert.is_false(ttsGetQueue(1))
        assert.is_false(ttsGetQueue(0))
      end)

      it("ttsClearQueue reports an out-of-range index instead of removing anything", function()
        if ttsUnsupported() then
          return
        end
        ttsClearQueue()
        local ok, err = ttsClearQueue(3)
        assert.is_nil(ok)
        assert.equals("index 3 out of bounds for queue size 0", err)
      end)

      it("ttsGetState reports one of the documented states", function()
        if ttsUnsupported() then
          return
        end
        -- ttsUnknownState is deliberately not accepted: it is the fallback the
        -- state switch prints for a state it does not know about, so allowing
        -- it here would make this assertion impossible to fail.
        local states = {
          ttsSpeechReady = true, ttsSpeechPaused = true,
          ttsSpeechStarted = true, ttsSpeechError = true,
        }
        assert.is_true(states[ttsGetState()] == true, ttsGetState())
      end)

      it("ttsGetRate, ttsGetPitch and ttsGetVolume return numbers", function()
        if ttsUnsupported() then
          return
        end
        assert.is_number(ttsGetRate())
        assert.is_number(ttsGetPitch())
        assert.is_number(ttsGetVolume())
      end)

      it("the voice setters return false for a voice that does not exist", function()
        if ttsUnsupported() then
          return
        end
        assert.is_false(ttsSetVoiceByIndex(0))
        assert.is_false(ttsSetVoiceByIndex(9999))
        assert.is_false(ttsSetVoiceByName("no such voice is installed"))
      end)

      it("the voice setters raise a Lua error for a wrongly typed argument", function()
        if ttsUnsupported() then
          return
        end
        assert.has_error(function() ttsSetVoiceByIndex("first") end)
        assert.has_error(function() ttsSetVoiceByName({}) end)
      end)

      it("ttsGetVoices lists the mock engine's voices and ttsGetCurrentVoice names one of them", function()
        if noMockEngine() then
          return
        end
        local voices = ttsGetVoices()
        assert.is_true(#voices > 0)
        local current = ttsGetCurrentVoice()
        assert.is_string(current)
        assert.is_true(table.contains(voices, current), current)
        for _, name in ipairs(voices) do
          assert.is_string(name)
        end
      end)

      it("ttsSpeak speaks the text and reports it until the engine goes ready again", function()
        if noMockEngine() then
          return
        end
        local started, ready = {}, {}
        collect("ttsSpeechStarted", started)
        collect("ttsSpeechReady", ready)

        ttsSpeak("Mudlet spec one")
        assert.equals("ttsSpeechStarted", ttsGetState())
        assert.equals("Mudlet spec one", ttsGetCurrentLine())
        -- the first utterance of a session used to report an empty text here,
        -- see the ttsSpeechStarted spec below
        assert.same({"Mudlet spec one"}, started)

        assert.equals("ttsSpeechReady", (waitForEvent("ttsSpeechReady", 5000)))
        assert.equals("ttsSpeechReady", ttsGetState())
        assert.equals(1, #ready)
        -- with nothing being spoken the line is no longer reported
        local line, err = ttsGetCurrentLine()
        assert.is_nil(line)
        assert.is_true(err:find("not speaking any text", 1, true) ~= nil)
      end)

      it("ttsSpeak drops angle brackets from the text it speaks", function()
        if noMockEngine() then
          return
        end
        -- discussion: https://github.com/Mudlet/Mudlet/issues/4689
        ttsSpeak("<b>bold</b>")
        assert.equals("bbold/b", ttsGetCurrentLine())
      end)

      it("ttsPause holds the utterance and ttsResume runs it to the end", function()
        if noMockEngine() then
          return
        end
        local paused = {}
        collect("ttsSpeechPaused", paused)

        ttsSpeak("pause this line")
        assert.equals("ttsSpeechStarted", ttsGetState())
        ttsPause()
        -- the engine reports the pause asynchronously
        assert.equals("ttsSpeechPaused", (waitForEvent("ttsSpeechPaused", 5000)))
        assert.equals("ttsSpeechPaused", ttsGetState())
        assert.equals(1, #paused)
        -- the paused utterance is still the current one
        assert.equals("pause this line", ttsGetCurrentLine())

        ttsResume()
        assert.equals("ttsSpeechStarted", ttsGetState())
        assert.equals("ttsSpeechReady", (waitForEvent("ttsSpeechReady", 5000)))
        assert.equals("ttsSpeechReady", ttsGetState())
      end)

      it("ttsSkip ends the current utterance immediately", function()
        if noMockEngine() then
          return
        end
        local ready = {}
        collect("ttsSpeechReady", ready)

        ttsSpeak("a long enough sentence that it cannot possibly finish on its own by now")
        assert.equals("ttsSpeechStarted", ttsGetState())
        ttsSkip()
        -- the utterance would take over a second to speak, so a ready state
        -- straight after the call can only be the skip taking effect
        assert.equals("ttsSpeechReady", ttsGetState())
        assert.equals(1, #ready)
      end)

      it("ttsQueue holds lines while the engine is busy and ttsGetQueue reads them back", function()
        if noMockEngine() then
          return
        end
        local queued = {}
        collect("ttsSpeechQueued", queued)

        ttsClearQueue()
        ttsSpeak("occupying the engine with a line that takes a while to speak")
        ttsQueue("queued one")
        ttsQueue("queued two")
        assert.equals(2, #ttsGetQueue())
        assert.equals("queued one", ttsGetQueue(1))
        assert.equals("queued two", ttsGetQueue(2))
        assert.equals(2, #queued)
        assert.equals("queued one", queued[1])
        assert.equals("queued two", queued[2])

        -- an explicit index inserts rather than appends
        ttsQueue("queued zero", 1)
        assert.same({"queued zero", "queued one", "queued two"}, ttsGetQueue())

        ttsClearQueue(1)
        assert.same({"queued one", "queued two"}, ttsGetQueue())
        ttsClearQueue()
        assert.equals(0, #ttsGetQueue())
      end)

      it("ttsQueue speaks straight away when the engine is idle", function()
        if noMockEngine() then
          return
        end
        ttsClearQueue()
        assert.equals("ttsSpeechReady", ttsGetState())

        ttsQueue("queued while idle")
        -- nothing is waiting, so the line is taken back off the queue and
        -- spoken instead of being held
        assert.equals(0, #ttsGetQueue())
        assert.equals("ttsSpeechStarted", ttsGetState())
        assert.equals("queued while idle", ttsGetCurrentLine())
      end)

      it("ttsQueue drops angle brackets like ttsSpeak does", function()
        if noMockEngine() then
          return
        end
        ttsClearQueue()
        ttsSpeak("occupying the engine with a line that takes a while to speak")
        ttsQueue("<i>queued</i>")
        assert.same({"iqueued/i"}, ttsGetQueue())
      end)

      it("ttsQueue clamps an index outside the queue instead of failing", function()
        if noMockEngine() then
          return
        end
        ttsClearQueue()
        ttsSpeak("occupying the engine with a line that takes a while to speak")
        ttsQueue("middle")
        ttsQueue("beyond the end", 99)
        ttsQueue("before the start", -5)
        assert.same({"before the start", "middle", "beyond the end"}, ttsGetQueue())
      end)

      it("ttsSpeechQueued reports the position the rest of the queue API uses", function()
        if noMockEngine() then
          return
        end
        -- The event is raised while the line is still on the queue, so the
        -- index it carries has to name that line the same way ttsGetQueue()
        -- and ttsClearQueue() do - counting from one.
        local queued = {}
        local handler = registerAnonymousEventHandler("ttsSpeechQueued", function(_, text, index)
          queued[#queued + 1] = {text = text, index = index, atIndex = ttsGetQueue(index)}
        end)
        onCleanup(function() killAnonymousEventHandler(handler) end)

        ttsClearQueue()
        ttsSpeak("occupying the engine with a line that takes a while to speak")
        ttsQueue("appended first")
        ttsQueue("appended second")
        ttsQueue("inserted at the head", 1)
        ttsQueue("clamped past the end", 99)

        assert.same({"inserted at the head", "appended first", "appended second", "clamped past the end"}, ttsGetQueue())
        assert.equals(4, #queued)
        assert.same({text = "appended first", index = 1, atIndex = "appended first"}, queued[1])
        assert.same({text = "appended second", index = 2, atIndex = "appended second"}, queued[2])
        assert.same({text = "inserted at the head", index = 1, atIndex = "inserted at the head"}, queued[3])
        assert.same({text = "clamped past the end", index = 4, atIndex = "clamped past the end"}, queued[4])
      end)

      it("ttsSkip moves on to the next queued line", function()
        if noMockEngine() then
          return
        end
        ttsClearQueue()
        ttsSpeak("occupying the engine with a line that takes a while to speak")
        ttsQueue("the line after the skip")
        assert.equals(1, #ttsGetQueue())

        ttsSkip()
        assert.equals(0, #ttsGetQueue())
        assert.equals("the line after the skip", ttsGetCurrentLine())
      end)

      it("a queued line starts speaking when the current one ends", function()
        if noMockEngine() then
          return
        end
        ttsClearQueue()
        ttsSpeak("first line")
        ttsQueue("second line")
        assert.equals(1, #ttsGetQueue())

        assert.equals("ttsSpeechReady", (waitForEvent("ttsSpeechReady", 5000)))
        -- the queue is drained by the state change that ended the first line
        assert.equals(0, #ttsGetQueue())
        assert.equals("second line", ttsGetCurrentLine())
      end)

      it("ttsSetRate, ttsSetPitch and ttsSetVolume are read back and clamped", function()
        if noMockEngine() then
          return
        end
        local rates, pitches, volumes = {}, {}, {}
        collect("ttsRateChanged", rates)
        collect("ttsPitchChanged", pitches)
        collect("ttsVolumeChanged", volumes)
        local rate, pitch, volume = ttsGetRate(), ttsGetPitch(), ttsGetVolume()
        onCleanup(function()
          ttsSetRate(rate)
          ttsSetPitch(pitch)
          ttsSetVolume(volume)
        end)

        ttsSetRate(0.5)
        assert.equals(0.5, ttsGetRate())
        ttsSetRate(5)
        assert.equals(1, ttsGetRate())
        ttsSetRate(-5)
        assert.equals(-1, ttsGetRate())
        assert.same({0.5, 1, -1}, rates)

        ttsSetPitch(0.25)
        assert.equals(0.25, ttsGetPitch())
        ttsSetPitch(9)
        assert.equals(1, ttsGetPitch())
        ttsSetPitch(-9)
        assert.equals(-1, ttsGetPitch())
        assert.same({0.25, 1, -1}, pitches)

        ttsSetVolume(0.3)
        assert.equals(0.3, ttsGetVolume())
        ttsSetVolume(9)
        assert.equals(1, ttsGetVolume())
        -- volume clamps to zero rather than to -1
        ttsSetVolume(-9)
        assert.equals(0, ttsGetVolume())
        assert.same({0.3, 1, 0}, volumes)
      end)

      it("the voice setters switch voice and report it back", function()
        if noMockEngine() or tooFewVoices() then
          return
        end
        local voices = ttsGetVoices()
        local changes = {}
        local originalVoice = ttsGetCurrentVoice()
        collect("ttsVoiceChanged", changes)
        onCleanup(function() ttsSetVoiceByName(originalVoice) end)

        assert.is_true(ttsSetVoiceByName(voices[2]))
        assert.equals(voices[2], ttsGetCurrentVoice())
        assert.is_true(ttsSetVoiceByIndex(1))
        assert.equals(voices[1], ttsGetCurrentVoice())
        assert.same({voices[2], voices[1]}, changes)
      end)

      it("ttsGetVoices lists the voices of every locale, the current locale's first", function()
        if noMockEngine() then
          return
        end
        -- Bob and Anne are the mock engine's voices for the locale it starts in,
        -- whatever the system locale; it has more in other locales.
        local voices = ttsGetVoices()
        assert.same({"Bob", "Anne"}, {voices[1], voices[2]})
        assert.is_true(#voices > 2, table.concat(voices, ", "))
        -- the current locale's voices are not listed again among the rest
        local seen = {}
        for _, name in ipairs(voices) do
          assert.is_nil(seen[name], name)
          seen[name] = true
        end
      end)

      it("the voice setters switch to a voice from another locale", function()
        if noMockEngine() then
          return
        end
        local voices = ttsGetVoices()
        assert.is_true(#voices > 2, table.concat(voices, ", "))
        local originalVoice = ttsGetCurrentVoice()
        onCleanup(function() ttsSetVoiceByName(originalVoice) end)

        local foreign = voices[#voices]
        assert.is_true(ttsSetVoiceByName(foreign))
        assert.equals(foreign, ttsGetCurrentVoice())
        -- the engine's locale follows the voice, which must not renumber the list
        assert.same(voices, ttsGetVoices())
        assert.is_true(ttsSetVoiceByIndex(1))
        assert.equals(voices[1], ttsGetCurrentVoice())
        assert.is_true(ttsSetVoiceByIndex(#voices))
        assert.equals(foreign, ttsGetCurrentVoice())
      end)

      it("ttsSpeechStarted carries the text that just started being spoken", function()
        if noMockEngine() then
          return
        end
        -- Regression #9591: the text used to be recorded after say() returned,
        -- and the engine changes state inside say(), so the event carried the
        -- previous utterance. The handler has to be armed up front because the
        -- event is raised before ttsSpeak() returns.
        local started = {}
        collect("ttsSpeechStarted", started)

        ttsClearQueue()
        ttsSpeak("first spoken line")
        assert.same({"first spoken line"}, started)

        ttsSkip()
        ttsSpeak("second spoken line")
        assert.same({"first spoken line", "second spoken line"}, started)
      end)

      it("announces an utterance spoken over one that is still running", function()
        if noMockEngine() then
          return
        end
        -- #9659: the events are raised off the engine's state edges, and an
        -- engine that is already speaking has no edge to report when it is
        -- handed something else - so a script tracking what is being spoken was
        -- never told the text had changed, while ttsGetCurrentLine() moved on
        -- underneath it. No ttsSkip() here: the interruption is the point.
        local started = {}
        collect("ttsSpeechStarted", started)

        ttsClearQueue()
        ttsSpeak("the utterance being spoken over")
        ttsSpeak("the utterance spoken over it")
        assert.same({"the utterance being spoken over", "the utterance spoken over it"}, started)
        assert.equals("the utterance spoken over it", ttsGetCurrentLine())
      end)

      it("ttsSpeechStarted carries the queued line the drain started speaking", function()
        if noMockEngine() then
          return
        end
        -- Regression #9591 again: the queue drain in ttsStateChanged() had the
        -- same say()-before-record ordering as ttsSpeak(), so the event named
        -- the utterance the skip had just ended rather than the queued one that
        -- replaced it. ttsGetCurrentLine() reads correctly either way, so only
        -- the event's own argument can catch this.
        local started = {}
        collect("ttsSpeechStarted", started)

        ttsClearQueue()
        ttsSpeak("the line that gets skipped")
        ttsQueue("line taken off the queue")
        ttsSkip()
        assert.same({"the line that gets skipped", "line taken off the queue"}, started)
      end)

      it("speaking over a busy engine leaves the direct utterance current", function()
        if noMockEngine() then
          return
        end
        -- The utterance a script asks for outright has to survive the queue:
        -- an engine reporting Ready for the utterance say() interrupted used to
        -- be read as an idle engine, which drained the queued line straight
        -- over the requested one (#9659). The mock engine reports no such Ready,
        -- so what this spec can hold onto is the state ttsSpeak() leaves behind
        -- - the guard itself is exercised by TtsInterruptingSpeakTest, which
        -- delivers that Ready the way a real engine does.
        local started = {}
        collect("ttsSpeechStarted", started)

        ttsClearQueue()
        ttsSpeak("the busy utterance")
        ttsQueue("still queued")
        ttsSpeak("the direct utterance")
        assert.equals(1, #ttsGetQueue())
        assert.equals("the direct utterance", ttsGetCurrentLine())
        -- ...and the queued line was not what got announced:
        assert.same({"the busy utterance", "the direct utterance"}, started)
      end)

      it("ttsSetVoiceByName reports success for a voice it switched to", function()
        if noMockEngine() then
          return
        end
        local voices = ttsGetVoices()
        if #voices < 2 then
          pending("the mock engine offers only one voice in this environment")
          return
        end
        -- Regression #9590: dispatching ttsVoiceChanged used to wipe this
        -- lua_State's whole stack, taking the already-pushed result with it and
        -- handing the caller stack garbage. A handler must be listening for the
        -- event to reach Lua at all, which is what collect() arranges here.
        local changes = {}
        collect("ttsVoiceChanged", changes)
        local originalVoice = ttsGetCurrentVoice()
        onCleanup(function() ttsSetVoiceByName(originalVoice) end)

        assert.is_true(ttsSetVoiceByName(voices[2]))
        assert.equals(voices[2], ttsGetCurrentVoice())
        assert.same({voices[2]}, changes)
      end)

      -- Its proof comes at the end of the run rather than here: the engine
      -- outlives the main window, so it can report a line ending after the
      -- profiles are gone. Leaving a stream of one-word lines to be spoken
      -- quickly while the profile closes keeps the engine changing state all
      -- the way through shutdown; a crash shows as a sanitizer report at exit.
      it("speech still queued when Mudlet quits does not crash it", function()
        if noMockEngine() then
          return
        end
        local handler = registerAnonymousEventHandler("sysExitEvent", function()
          ttsSetRate(1)
          for line = 1, 200 do
            ttsQueue("line" .. line)
          end
        end, true)
        assert.is_number(handler)
      end)
    end)
  end)

describe("FFmpeg's hardware device types", function()
  local variables = {"QT_FFMPEG_DECODING_HW_DEVICE_TYPES", "QT_FFMPEG_ENCODING_HW_DEVICE_TYPES"}

  it("are named on Linux and Windows, unless already set, so Qt does not try each one when the first sound plays", function()
    local named = "vaapi,vdpau,qsv,drm"
    if getOS() == "windows" then
      for _, variable in ipairs(variables) do
        assert.equals("d3d11va,dxva2", os.getenv(variable))
      end
      return
    end
    if getOS() ~= "linux" then
      -- Qt's own list there holds the platform's decoders, such as VideoToolbox
      for _, variable in ipairs(variables) do
        assert.are_not.equals(named, os.getenv(variable))
        assert.are_not.equals("cuda," .. named, os.getenv(variable))
      end
      return
    end
    local nvidiaDriver = io.open("/proc/driver/nvidia/version")
    if nvidiaDriver then
      nvidiaDriver:close()
      -- "init": the library loaded, and only the made-up symbol was missing
      local _, _, failedAt = package.loadlib("libnvcuvid.so", "noSuchSymbol")
      if failedAt == "init" then
        named = "cuda," .. named
      end
    end
    -- The environment Mudlet was started with, which setenv() leaves alone
    local environ = io.open("/proc/self/environ", "rb")
    local inherited = "\0" .. environ:read("*a")
    environ:close()
    for _, variable in ipairs(variables) do
      local key = "\0" .. variable .. "="
      local at = inherited:find(key, 1, true)
      local expected = named
      if at then
        local valueStart = at + #key
        expected = inherited:sub(valueStart, (inherited:find("\0", valueStart, true) or #inherited + 1) - 1)
      end
      assert.equals(expected, os.getenv(variable))
    end
  end)
end)

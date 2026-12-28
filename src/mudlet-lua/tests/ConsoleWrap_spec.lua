-- How a console breaks the lines it is handed into the lines a player sees.
--
-- Every line Mudlet shows has been through this, but the only thing asserted
-- about it so far is that a long line becomes more than one. These specs pin
-- down where the break falls, what the two indents do to it, and when the
-- wrapping is applied - all read back out of the buffer, which is what the
-- console draws from.
--
-- A miniconsole is used wherever one will do: it wraps with the same code as
-- the main console but its width is ours to set, while the main console's
-- belongs to the profile and is recomputed whenever the window is resized.
-- Text from the game only ever reaches the main console, so the specs for
-- that route set its width and put it back.

local win = "consoleWrapSpecWindow"

-- getLineCount() gives the index of the last line, which is the empty one the
-- buffer is left sitting on, so it doubles as the count of the finished lines
-- above it.
local function lines()
  return getLines(win, 0, getLineCount(win))
end

local function wrapAt(width, indent, hangingIndent)
  clearWindow(win)
  setWindowWrap(win, width)
  setWindowWrapIndent(win, indent or 0)
  setWindowWrapHangingIndent(win, hangingIndent or 0)
end

local function wrapped(width, text, indent, hangingIndent)
  wrapAt(width, indent, hangingIndent)
  echo(win, text .. "\n")
  return lines()
end

describe("Tests how a console wraps the lines it is given", function()
  setup(function()
    createMiniConsole(win, 0, 0, 400, 300)
  end)

  teardown(function()
    deleteMiniConsole(win)
  end)

  describe("Tests where a wrapped line breaks", function()
    it("breaks a long line at the last space that fits the width", function()
      assert.are.same({"the quick brown fox ", "jumps over the lazy ", "dog"},
                      wrapped(20, "the quick brown fox jumps over the lazy dog"))
    end)

    it("ends a broken line with the space it broke after", function()
      local out = wrapped(10, "abcde fghij")
      assert.are.same({"abcde ", "fghij"}, out)
    end)

    it("leaves a line that exactly fills the width alone", function()
      assert.are.same({"abcdefghij"}, wrapped(10, "abcdefghij"))
    end)

    it("breaks a line that is one column too wide", function()
      assert.are.same({"abcdefghij", "k"}, wrapped(10, "abcdefghijk"))
    end)

    it("breaks a word longer than the whole width at the width", function()
      assert.are.same({"abcdefghij", "klmnopqrst"}, wrapped(10, "abcdefghijklmnopqrst"))
    end)

    it("breaks after a hyphen whether or not the line is plain ASCII", function()
      assert.are.same({"abcd-", "efghijkl"}, wrapped(10, "abcd-efghijkl"))
      assert.are.same({"abcé-", "efghijkl"}, wrapped(10, "abcé-efghijkl"))
    end)

    it("counts an east asian character as two columns", function()
      -- ten columns of a script drawn double width is five characters
      assert.are.same({"日本語のテ", "キストです"}, wrapped(10, "日本語のテキストです"))
    end)

    it("counts a symbol drawn as an emoji as two columns", function()
      -- U+2620 and U+1F56F are one column on their own; VS16 (U+FE0F) makes each a colour emoji
      assert.are.same({"☠️☠️", "☠️"}, wrapped(4, "☠️☠️☠️"))
      assert.are.same({"🕯️🕯️", "🕯️"}, wrapped(4, "🕯️🕯️🕯️"))
      assert.are.same({"#️⃣#️⃣", "#️⃣"}, wrapped(4, "#️⃣#️⃣#️⃣"))
    end)

    it("keeps a one column symbol without VS16 at one column", function()
      assert.are.same({"☠☠☠☠"}, wrapped(4, "☠☠☠☠"))
      assert.are.same({"#️#️#️#️"}, wrapped(4, "#️#️#️#️"))
      -- U+00E9 has no emoji form, so VS16 leaves it a one column letter
      assert.are.same({"é️é️é️é️"}, wrapped(4, "é️é️é️é️"))
    end)

    it("drops the spaces a break lands inside", function()
      -- the break falls in the middle of the run of six spaces: the four that
      -- fit finish the line and the two that would have started the next are
      -- dropped rather than indenting it
      assert.are.same({"aaaa    ", "bbbb"}, wrapped(8, "aaaa      bbbb"))
    end)

    it("puts a single character on each line when the width is one", function()
      assert.are.same({"a", "b", "c"}, wrapped(1, "abc"))
    end)

    it("wraps each half of a line that has a newline in the middle", function()
      assert.are.same({"one", "two three four five ", "six seven"},
                      wrapped(20, "one\ntwo three four five six seven"))
    end)
  end)

  -- More than half the width in characters, so only counting the columns of
  -- each one can tell whether the line fits
  describe("Tests where a line that is not plain ASCII breaks", function()
    it("leaves an accented line that exactly fills the width alone", function()
      assert.are.same({"éaaaaaaaaa"}, wrapped(10, "éaaaaaaaaa"))
    end)

    it("breaks an accented line that is one column too wide", function()
      assert.are.same({"éaaaaaaaaa", "a"}, wrapped(10, "éaaaaaaaaaa"))
    end)

    it("counts a letter and the accents combined with it as one column", function()
      local accented = "e\204\129"
      assert.are.same({string.rep(accented, 10)}, wrapped(10, string.rep(accented, 10)))
      assert.are.same({string.rep(accented, 10), accented}, wrapped(10, string.rep(accented, 11)))
    end)

    it("counts east asian characters among narrow ones as two columns each", function()
      assert.are.same({"日本語abcd"}, wrapped(10, "日本語abcd"))
      -- a line may break where the east asian text ends, so the word goes down whole
      assert.are.same({"日本語", "abcde"}, wrapped(10, "日本語abcde"))
    end)

    it("counts a character outside the BMP by its width rather than its two halves", function()
      assert.are.same({"😀😀😀😀😀"}, wrapped(10, "😀😀😀😀😀"))
      assert.are.same({"😀😀😀😀😀", "😀"}, wrapped(10, "😀😀😀😀😀😀"))
    end)

    -- echo() splits its text at line feeds before wrapping, insertText() does not
    it("breaks an accented line that fits the width at the newline inserted into it", function()
      wrapAt(10)
      echo(win, "abcdefgh\n")
      moveCursor(win, 2, 0)
      insertText(win, "é\n")
      assert.are.same({"abé", "cdefgh"}, lines())
    end)

    describe("with the width of east asian ambiguous characters set", function()
      local savedSetting

      before_each(function()
        savedSetting = getConfig("ambiguousEAsianWidthCharacters")
      end)

      after_each(function()
        setConfig("ambiguousEAsianWidthCharacters", savedSetting)
      end)

      it("counts them as one column each when they are narrow", function()
        setConfig("ambiguousEAsianWidthCharacters", "narrow")
        assert.are.same({"±±±±±±±±±a"}, wrapped(10, "±±±±±±±±±a"))
      end)

      it("counts them as two columns each when they are wide", function()
        setConfig("ambiguousEAsianWidthCharacters", "wide")
        assert.are.same({"±±±±±", "±±±±a"}, wrapped(10, "±±±±±±±±±a"))
      end)

      it("counts those outside the BMP as two columns each when they are wide", function()
        setConfig("ambiguousEAsianWidthCharacters", "wide")
        assert.are.same({"🄰🄰🄰🄰🄰", "🄰"}, wrapped(10, "🄰🄰🄰🄰🄰🄰"))
      end)
    end)
  end)

  describe("Tests the indents a wrapped line is given", function()
    it("indents the first line of a wrapped line by the wrap indent", function()
      local out = wrapped(20, "the quick brown fox jumps over the lazy dog", 2, 0)
      assert.are.equal("  the quick brown ", out[1])
      assert.are.equal("fox jumps over the ", out[2])
    end)

    it("indents the lines after the first by the hanging indent", function()
      assert.are.same({"the quick brown fox ", "    jumps over the ", "    lazy dog"},
                      wrapped(20, "the quick brown fox jumps over the lazy dog", 0, 4))
    end)

    it("applies both indents when the two differ", function()
      assert.are.same({"  the quick brown ", "    fox jumps over ", "    the lazy dog"},
                      wrapped(20, "the quick brown fox jumps over the lazy dog", 2, 4))
    end)

    it("takes the indent out of the room the text is given", function()
      -- three columns of indent leave seven for text, not the full ten
      local out = wrapped(10, "aaaa bbbb cccc dddd", 3, 0)
      assert.are.equal("   aaaa ", out[1])
      assert.are.equal("bbbb cccc ", out[2])
    end)

    -- what getLines() reads back already carries the indents, and fits
    it("echoes the lines of a wrapped line back unchanged", function()
      for _, text in ipairs({"the quick brown fox jumps over the lazy dog", "thé quick brown fox jumps over the lazy dog"}) do
        local first = wrapped(20, text, 4, 2)
        clearWindow(win)
        for _, line in ipairs(first) do
          echo(win, line .. "\n")
        end
        assert.are.same(first, lines())
      end
    end)

    it("breaks a line whose spaces run on past the room left beside the indent", function()
      assert.are.same({"    aaaaaaaaaaaaaaaa", "b"}, wrapped(20, "aaaaaaaaaaaaaaaa     b", 4, 0))
    end)

    it("leaves a line that fits the width but for its trailing spaces alone", function()
      assert.are.same({"aaaaaaaaaaaaaaaaaaaa   "}, wrapped(20, "aaaaaaaaaaaaaaaaaaaa   ", 4, 0))
    end)

    it("ignores a wrap indent as wide as the window", function()
      -- an indent with no room left for text would wrap a line into single
      -- characters, so it is dropped instead
      assert.are.same(wrapped(10, "aaaa bbbb cccc dddd", 0, 0),
                      wrapped(10, "aaaa bbbb cccc dddd", 10, 0))
    end)

    it("ignores a hanging indent as wide as the window", function()
      assert.are.same(wrapped(10, "aaaa bbbb cccc dddd", 0, 0),
                      wrapped(10, "aaaa bbbb cccc dddd", 0, 10))
    end)

    it("keeps an indent of half the window", function()
      assert.are.same({"     aaaa ", "     bbbb ", "     cccc ", "     dddd"},
                      wrapped(10, "aaaa bbbb cccc dddd", 5, 5))
    end)

    it("holds indents wider than half the window to half of it", function()
      assert.are.same(wrapped(10, "aaaa bbbb cccc dddd", 5, 5),
                      wrapped(10, "aaaa bbbb cccc dddd", 6, 6))
    end)

    -- an indent one short of the width would pad every character of a long
    -- line onto a line of its own, enough to run out of memory
    it("does not split a long line into a line per character for an indent near the width", function()
      local out = wrapped(100, string.rep("x", 20000), 99, 99)
      assert.are.equal(400, #out)
      assert.are.equal(string.rep(" ", 50) .. string.rep("x", 50), out[2])
      assert.are.equal(20000, #table.concat(out):gsub(" ", ""))
    end)
  end)

  describe("Tests when a line is wrapped", function()
    it("wraps text as it arrives and leaves what is already there alone", function()
      wrapAt(20)
      echo(win, "aaaa bbbb cccc dddd eeee\n")
      setWindowWrap(win, 40)
      echo(win, "the second line is quite long as well\n")
      assert.are.same({"aaaa bbbb cccc dddd ", "eeee", "the second line is quite long as well"},
                      lines())
    end)

    it("rewraps the line wrapLine() names to the width now set", function()
      wrapAt(20)
      echo(win, "aaaa bbbb cccc dddd eeee\n")
      setWindowWrap(win, 10)
      wrapLine(win, 0)
      assert.are.same({"aaaa bbbb ", "cccc dddd ", "eeee"}, lines())
    end)

    -- the first line exactly fills the width, indent included, so measuring it
    -- as though the indent were still to come would break it again
    local alphabetWrapped = {"  abcdefghij", "    klmnopqr", "    stuvwxyz"}

    it("leaves an indented line alone when wrapLine() rewraps it at the same width", function()
      assert.are.same(alphabetWrapped, wrapped(12, "abcdefghijklmnopqrstuvwxyz", 2, 4))
      wrapLine(win, 0)
      assert.are.same(alphabetWrapped, lines())
      wrapLine(win, 0)
      assert.are.same(alphabetWrapped, lines())
    end)

    it("leaves an indented line that is not plain ASCII alone when wrapLine() rewraps it at the same width", function()
      local accented = {"  abcdéfghij", "    klmnopqr", "    stuvwxyz"}
      assert.are.same(accented, wrapped(12, "abcdéfghijklmnopqrstuvwxyz", 2, 4))
      wrapLine(win, 0)
      assert.are.same(accented, lines())
    end)

    it("indents an already indented line once when wrapLine() rewraps it narrower", function()
      wrapped(12, "abcdefghijklmnopqrstuvwxyz", 2, 4)
      setWindowWrap(win, 8)
      wrapLine(win, 0)
      assert.are.same({"  abcdef", "    ghij", "    klmn", "    opqr", "    stuv", "    wxyz"}, lines())
    end)

    it("indents an already indented line once when a newline is inserted into it", function()
      wrapped(12, "abcdefghijklmnopqrstuvwxyz", 2, 4)
      moveCursor(win, 5, 0)
      insertText(win, "\n")
      assert.are.same({"  abc", "defghij", "    klmnopqr", "    stuvwxyz"}, lines())
    end)

    it("indents the line a newline inserted into a wrapped line starts when wrapLine() breaks it", function()
      wrapped(12, "abcdefghijklmnopqrstuvwxyz", 2, 4)
      moveCursor(win, 5, 0)
      insertText(win, "\n")
      setWindowWrap(win, 5)
      wrapLine(win, 1)
      assert.are.equal("  def", lines()[2])
    end)

    it("indents the line a newline inserted into a wrapped line starts when that line begins with spaces", function()
      wrapped(12, "abcdefghijklmnopqrstuvwxyz", 2, 4)
      moveCursor(win, 5, 0)
      insertText(win, "\n  ")
      setWindowWrap(win, 8)
      wrapLine(win, 1)
      local result = lines()
      -- the spaces are text, so it wraps as that text echoed as a paragraph of its own does
      local fresh = wrapped(8, "  defghij", 2, 4)
      assert.are.same(fresh, {select(2, unpack(result, 1, #fresh + 1))})
    end)

    it("indents an already indented line once when wrapLine() rewraps it narrower after its continuation lines were deleted", function()
      wrapped(12, "abcdefghijklmnopqrstuvwxyz", 2, 4)
      moveCursor(win, 0, 1)
      deleteLine(win)
      moveCursor(win, 0, 1)
      deleteLine(win)
      setWindowWrap(win, 8)
      wrapLine(win, 0)
      assert.are.same({"  abcdef", "    ghij"}, lines())
    end)

    it("starts what is left of a wrapped line at the left edge when deleteLine() removes its first row", function()
      wrapped(30, "gone: alpha bravo charlie delta echo foxtrot golf hotel", 0, 4)
      moveCursor(win, 0, 0)
      deleteLine(win)
      assert.are.same({"delta echo foxtrot golf ", "    hotel"}, lines())
    end)

    it("keeps the hanging indent on a continuation row when deleteLine() removes the row above it that also continued the line", function()
      wrapped(12, "abcdefghijklmnopqrstuvwxyz", 0, 4)
      moveCursor(win, 0, 1)
      deleteLine(win)
      assert.are.same({"abcdefghijkl", "    uvwxyz"}, lines())
    end)

    it("leaves the indented lines below alone when a newline is inserted above them", function()
      wrapAt(12, 2, 4)
      echo(win, "one\n")
      echo(win, "abcdefghijklmnopqrstuvwxyz\n")
      moveCursor(win, 3, 0)
      insertText(win, "\ntwo")
      local result = lines()
      assert.are.same(alphabetWrapped, {select(3, unpack(result))})
    end)

    -- Wider than the main console's own width, so a rewrap at that width shows
    local longRun = string.rep("y", 300)

    it("rewraps text insertText() puts into a line with a newline to this console's width", function()
      wrapAt(10)
      echo(win, "abc\n")
      moveCursor(win, 0, 0)
      insertText(win, "x\n" .. longRun)
      local result = lines()
      for index, line in ipairs(result) do
        assert.is_true(#line <= 10, "line " .. index .. " is " .. #line .. " characters wide")
      end
      assert.are.equal("x" .. longRun .. "abc", table.concat(result))
    end)

    it("rewraps a link insertLink() puts into a line with a newline to this console's width", function()
      wrapAt(10)
      echo(win, "abc\n")
      moveCursor(win, 0, 0)
      insertLink(win, "x\n" .. longRun, "", "")
      local result = lines()
      for index, line in ipairs(result) do
        assert.is_true(#line <= 10, "line " .. index .. " is " .. #line .. " characters wide")
      end
      assert.are.equal("x" .. longRun .. "abc", table.concat(result))
    end)

    it("rewraps inserted text the way echo() wraps it in a console whose wrap was never set", function()
      local unset = "consoleWrapSpecUnsetWindow"
      createMiniConsole(unset, 0, 0, 400, 300)
      echo(unset, "x" .. longRun .. "\n")
      local echoed = getLines(unset, 0, getLineCount(unset))
      clearWindow(unset)
      echo(unset, "abc\n")
      moveCursor(unset, 0, 0)
      insertText(unset, "x" .. longRun .. "\n")
      local inserted = getLines(unset, 0, getLineCount(unset))
      deleteMiniConsole(unset)
      assert.are.same(echoed, {inserted[1]})
    end)

    it("wraps a line that was added to before its newline arrived", function()
      wrapAt(20)
      echo(win, "keeps going")
      assert.are.equal(0, getLineCount(win))
      echo(win, " and going and going and going\n")
      assert.are.same({"keeps going and ", "going and going and ", "going"}, lines())
    end)

    it("carries the colour of the text over the break", function()
      wrapAt(20)
      cecho(win, "<red>aaaaaaaaaa bbbbbbbbbb ccccc\n")
      moveCursor(win, 0, 1)
      assert.is_true(selectSection(win, 0, 5))
      local format = getTextFormat(win)
      deselect(win)
      assert.are.same({255, 0, 0}, format.foreground)
    end)

    it("gives a continued line no timestamp of its own", function()
      wrapAt(20)
      echo(win, "aaaaaaaaaa bbbbbbbbbb cccc\n")
      assert.matches("^%d%d:%d%d:%d%d%.%d%d%d $", getTimestamp(win, 0))
      assert.matches("^%-+%s*$", getTimestamp(win, 1))
      assert.are.equal(#getTimestamp(win, 0), #getTimestamp(win, 1))
    end)
  end)

  -- A line from the game reaches the buffer by a different route from echo(),
  -- one that decides for itself whether the line needs wrapping at all.
  describe("Tests how a line arriving from the game is wrapped", function()
    local savedWrap, triggerId

    before_each(function()
      savedWrap = getWindowWrap("main")
    end)

    after_each(function()
      if triggerId then
        killTrigger(triggerId)
        triggerId = nil
      end
      setWindowWrap("main", savedWrap)
      setWindowWrapIndent("main", 0)
    end)

    -- the lines one game line became, read back after the line before it is closed
    local function fed(text)
      feedTriggers("\n")
      local from = getLineCount("main")
      feedTriggers(text .. "\n")
      return getLines("main", from, getLineCount("main"))
    end

    local function lastLines(count)
      local all = getLines("main", 0, getLineCount("main"))
      local out = {}
      for index = #all - count + 1, #all do
        out[#out + 1] = all[index]
      end
      return out
    end

    it("leaves a line that fits the width but not the width less the indent alone", function()
      setWindowWrap("main", 20)
      setWindowWrapIndent("main", 4)
      feedTriggers("\naaaaaaaaaaaaaa bbbbb\n")
      assert.are.same({"aaaaaaaaaaaaaa bbbbb"}, lastLines(1))
    end)

    it("indents a line one column wider than the width", function()
      setWindowWrap("main", 20)
      setWindowWrapIndent("main", 4)
      feedTriggers("\naaaaaaaaaaaaaa bbbbbb\n")
      assert.are.same({"    aaaaaaaaaaaaaa ", "bbbbbb"}, lastLines(2))
    end)

    it("leaves a line that fits the width less the indent alone", function()
      setWindowWrap("main", 20)
      setWindowWrapIndent("main", 4)
      feedTriggers("\naaaaaaaaaa bbbbb\n")
      assert.are.same({"aaaaaaaaaa bbbbb"}, lastLines(1))
    end)

    it("wraps a line one column wider than the width", function()
      setWindowWrap("main", 20)
      feedTriggers("\naaaaaaaaaaaaaa bbbbbb\n")
      assert.are.same({"aaaaaaaaaaaaaa ", "bbbbbb"}, lastLines(2))
    end)

    it("leaves an accented line that fits the width but not the width less the indent alone", function()
      setWindowWrap("main", 20)
      setWindowWrapIndent("main", 4)
      feedTriggers("\néééééééééééééé bbbbb\n")
      assert.are.same({"éééééééééééééé bbbbb"}, lastLines(1))
    end)

    it("leaves an accented line that fits the width less the indent alone", function()
      setWindowWrap("main", 20)
      setWindowWrapIndent("main", 4)
      feedTriggers("\néééééééééé bbbbb\n")
      assert.are.same({"éééééééééé bbbbb"}, lastLines(1))
    end)

    it("wraps an accented line one column wider than the width", function()
      setWindowWrap("main", 20)
      feedTriggers("\néééééééééééééé bbbbbb\n")
      assert.are.same({"éééééééééééééé ", "bbbbbb"}, lastLines(2))
    end)

    -- in a trigger echo() adds to the line without wrapping it, so the wrap
    -- that follows the triggers has to take in what they added
    it("wraps a line a trigger's echo() made too long", function()
      setWindowWrap("main", 20)
      triggerId = tempExactMatchTrigger("GLGROW", function() echo(" " .. string.rep("x", 30)) end)
      assert.are.same({"GLGROW ", string.rep("x", 20), string.rep("x", 10)}, fed("GLGROW"))
    end)

    it("leaves no blank line after a line a trigger fed in", function()
      setWindowWrap("main", 80)
      triggerId = tempExactMatchTrigger("GLOUTER", function() feedTriggers("GLINNER\n") end)
      assert.are.same({"GLOUTER", "GLINNER"}, fed("GLOUTER"))
    end)
  end)

  describe("Tests that a buffer keeps the wrap it is given", function()
    local buffer = ("specWrapBuffer-%d-%d"):format(os.time(), math.random(100000))
    local long = string.rep("a", 80)

    local function firstLine()
      clearWindow(buffer)
      echo(buffer, long .. "\n")
      return getLines(buffer, 0, 1)[1]
    end

    it("keeps its wrap width and indents when its colours are refreshed", function()
      createBuffer(buffer)
      setWindowWrap(buffer, 40)
      setWindowWrapIndent(buffer, 6)
      setWindowWrapHangingIndent(buffer, 2)
      local wrapped = string.rep(" ", 6) .. string.rep("a", 34)
      assert.are.equal(wrapped, firstLine())

      -- like a theme change, this recolours the buffer from the profile
      resetBackgroundImage(buffer)
      assert.are.equal(wrapped, firstLine())
      assert.are.equal(40, getWindowWrap(buffer))
      assert.are.same({"  " .. string.rep("a", 38), "  " .. string.rep("a", 8)}, getLines(buffer, 1, 3))
    end)
  end)
end)

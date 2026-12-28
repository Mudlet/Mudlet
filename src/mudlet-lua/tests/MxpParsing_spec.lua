-- How MXP reads a tag: its attributes, the elements and entities a game
-- defines with <!ELEMENT> and <!ENTITY>, and the ESC[#z line modes that decide
-- which tags are read at all. MXPTags_spec.lua covers what each built-in tag
-- does once it has been read, and Telnet_spec.lua's "Tests MXP line modes" the
-- open, secure, temp secure and locked-secure switches.

describe("Tests how MXP reads the tags a game sends", function()
  local function feed(data)
    feedTriggers(data .. "\n")
  end

  local function shown(data)
    local mark = getLastLineNumber("main")
    feed(data)
    return table.concat(getLines("main", mark, getLastLineNumber("main")), "|")
  end

  -- the format of the first character of the word, read off the main window
  local function formatOf(word)
    local lastLine = getLastLineNumber("main")
    for lineNumber = lastLine, math.max(0, lastLine - 5), -1 do
      local at = getLines("main", lineNumber, lineNumber + 1)[1]:find(word, 1, true)
      if at then
        moveCursor("main", 0, lineNumber)
        selectSection("main", at - 1, 1)
        local format = getTextFormat("main")
        deselect("main")
        return format
      end
    end
    error(("no recent line holds %q"):format(word))
  end

  local function sendEvent(data)
    if type(mxp) == "table" then
      mxp.send = nil
    end
    feed(data)
    return mxp and mxp.send
  end

  local function replyTo(data)
    local sent = {}
    local handler = registerAnonymousEventHandler("sysDataSendRequest", function(_, payload)
      sent[#sent + 1] = payload
    end)
    feed(data)
    killAnonymousEventHandler(handler)
    return sent
  end

  setup(function()
    -- feedTriggers data is not from a server, so the ESC[#z switches are inert
    -- and the forced processor's secure mode is what lets every tag through
    setConfig("specialForceMXPProcessorOn", true)
  end)

  teardown(function()
    setConfig("specialForceMXPProcessorOn", false)
  end)

  describe("Tests reading a tag's attributes", function()
    it("reads tag and attribute names in any case", function()
      local event = sendEvent([[<send HrEf="look">mxpParseCase</SeNd>]])
      assert.is_table(event)
      assert.are.same({"send([[\nlook]])"}, event.actions)
      assert.are.equal("look", event.href)
    end)

    it("keeps the spaces inside a single-quoted value", function()
      local event = sendEvent([[<SEND href='say hello there'>mxpParseSingle</SEND>]])
      assert.is_table(event)
      assert.are.same({"send([[\nsay hello there]])"}, event.actions)
    end)

    it("does not end the tag at a > inside a quoted value", function()
      local event = sendEvent([[<SEND href="say a>b">mxpParseAngle</SEND>]])
      assert.is_table(event)
      assert.are.same({"send([[\nsay a>b]])"}, event.actions)
      assert.are.equal("mxpParseAngle", event.text)
    end)

    it("takes the text as the command when the only word is PROMPT", function()
      local event = sendEvent([[<SEND PROMPT>mxpParsePrompt</SEND>]])
      assert.is_table(event)
      assert.are.same({"printCmdLine([[\nmxpParsePrompt]])"}, event.actions)
    end)

    it("fills a game's entity into an attribute value", function()
      finally(function() feed("<!ENTITY mxpParseTarget DELETE>") end)
      feed([[<!ENTITY mxpParseTarget "orc">]])
      local event = sendEvent([[<SEND href="kill &mxpParseTarget;">mxpParseEntityAttr</SEND>]])
      assert.is_table(event)
      assert.are.same({"send([[\nkill orc]])"}, event.actions)
    end)
  end)

  describe("Tests the elements a game defines", function()
    it("forgets an element that is defined again with DELETE", function()
      finally(function() feed("<!ELEMENT mxpParseGone DELETE>") end)
      feed([[<!ELEMENT mxpParseGone "<B>">]])
      assert.are.equal("mxpParseGoneBefore", shown("<mxpParseGone>mxpParseGoneBefore</mxpParseGone>"))

      feed([[<!ELEMENT mxpParseGone DELETE>]])
      assert.are.equal("<mxpParseGone>mxpParseGoneAfter</mxpParseGone>", shown("<mxpParseGone>mxpParseGoneAfter</mxpParseGone>"))
    end)

    it("ignores a closing tag inside an element's definition", function()
      finally(function() feed("<!ELEMENT mxpParseClosing DELETE>") end)
      feed([[<!ELEMENT mxpParseClosing '<B>mxpParseClosingDefinition</B>'>]])
      feed("<mxpParseClosing>mxpParseClosingIn</mxpParseClosing>mxpParseClosingOut")
      assert.is_true(formatOf("mxpParseClosingIn").bold)
      assert.is_false(formatOf("mxpParseClosingOut").bold)
    end)

    it("ignores a closing tag inside the definition of an element being closed", function()
      finally(function() feed("<!ELEMENT mxpParseOnlyClosing DELETE>") end)
      feed([[<!ELEMENT mxpParseOnlyClosing '</B>'>]])
      assert.are.equal("mxpParseOnlyClosingText", shown("mxpParseOnlyClosingText</mxpParseOnlyClosing>"))
      feed("<B>mxpParseOnlyClosingBefore<mxpParseOnlyClosing>mxpParseOnlyClosingIn</mxpParseOnlyClosing>mxpParseOnlyClosingAfter</B>")
      assert.is_true(formatOf("mxpParseOnlyClosingAfter").bold)
    end)

    it("does not expand an element defined as itself", function()
      finally(function() feed("<!ELEMENT mxpParseSelf DELETE>") end)
      feed([[<!ELEMENT mxpParseSelf '<B><mxpParseSelf>'>]])
      feed("<mxpParseSelf>mxpParseSelfIn</mxpParseSelf>mxpParseSelfOut")
      assert.is_true(formatOf("mxpParseSelfIn").bold)
      assert.is_false(formatOf("mxpParseSelfOut").bold)
    end)

    it("does not expand elements defined as each other", function()
      finally(function()
        feed("<!ELEMENT mxpParseLoopA DELETE>")
        feed("<!ELEMENT mxpParseLoopB DELETE>")
      end)
      feed([[<!ELEMENT mxpParseLoopA '<B><mxpParseLoopB>'>]])
      feed([[<!ELEMENT mxpParseLoopB '<mxpParseLoopA>'>]])
      feed("<mxpParseLoopA>mxpParseLoopIn</mxpParseLoopA>mxpParseLoopOut")
      assert.is_true(formatOf("mxpParseLoopIn").bold)
      assert.is_false(formatOf("mxpParseLoopOut").bold)
    end)

    local function defineChain(name, length)
      local definitions = {}
      for i = 1, length do
        definitions[i] = ("<!ELEMENT %s%d '<%s%d>'>"):format(name, i, name, i + 1)
      end
      definitions[length + 1] = ("<!ELEMENT %s%d '<B>'>"):format(name, length + 1)
      feed(table.concat(definitions))
    end

    local function deleteChain(name, length)
      local deletions = {}
      for i = 1, length + 1 do
        deletions[i] = ("<!ELEMENT %s%d DELETE>"):format(name, i)
      end
      feed(table.concat(deletions))
    end

    it("expands an element through a short chain of others", function()
      finally(function() deleteChain("mxpParseShortChain", 3) end)
      defineChain("mxpParseShortChain", 3)
      feed("<mxpParseShortChain1>mxpParseShortChainIn</mxpParseShortChain1>mxpParseShortChainOut")
      assert.is_true(formatOf("mxpParseShortChainIn").bold)
      assert.is_false(formatOf("mxpParseShortChainOut").bold)
    end)

    -- long enough to overflow an AddressSanitizer build's 8MB stack were every link expanded
    it("stops expanding a chain of elements nested deeper than any game would", function()
      local length = 10000
      finally(function() deleteChain("mxpParseLongChain", length) end)
      defineChain("mxpParseLongChain", length)
      feed(("<mxpParseLongChain%d>mxpParseLongChainTail</mxpParseLongChain%d>"):format(length - 2, length - 2))
      assert.is_true(formatOf("mxpParseLongChainTail").bold, "the chain was not defined through to its last link")
      feed("<mxpParseLongChain1>mxpParseLongChainText</mxpParseLongChain1>")
      assert.is_false(formatOf("mxpParseLongChainText").bold)
    end)

    it("shows a definition that names only the element as text", function()
      assert.are.equal("<!ELEMENT mxpParseBare>mxpParseBareAfter", shown("<!ELEMENT mxpParseBare>mxpParseBareAfter"))
    end)

    it("fills a declared attribute from its default when the tag leaves it out", function()
      finally(function()
        feed("<!ELEMENT mxpParseDefault DELETE>")
        if type(mxp) == "table" then
          mxp.mxpparsedefault = nil
        end
      end)
      feed([[<!ELEMENT mxpParseDefault FLAG="mxpParseDefault" ATT="where=north what">]])
      if type(mxp) == "table" then
        mxp.mxpparsedefault = nil
      end
      feed([[<mxpParseDefault>mxpParseDefaultText</mxpParseDefault>]])
      assert.is_table(mxp.mxpparsedefault)
      assert.are.equal("north", mxp.mxpparsedefault.where)
      assert.is_nil(mxp.mxpparsedefault.what)
    end)
  end)

  describe("Tests the entities a game defines", function()
    it("shows an entity definition that names nothing as text", function()
      assert.are.equal("<!ENTITY>mxpParseNoEntity", shown("<!ENTITY>mxpParseNoEntity"))
    end)

    it("resolves an entity published without a value to nothing", function()
      finally(function() feed("<!ENTITY mxpParseEmpty DELETE>") end)
      assert.are.equal("mxpParseEmpty[]", shown("<!ENTITY mxpParseEmpty PUBLISH>mxpParseEmpty[&mxpParseEmpty;]"))
    end)

    it("forgets an entity that is defined again with DELETE", function()
      finally(function() feed("<!ENTITY mxpParseDel DELETE>") end)
      assert.are.equal("mxpParseDel[kept]", shown('<!ENTITY mxpParseDel "kept">mxpParseDel[&mxpParseDel;]'))
      assert.are.equal("mxpParseDel[&mxpParseDel;]", shown("<!ENTITY mxpParseDel DELETE>mxpParseDel[&mxpParseDel;]"))
    end)
  end)

  describe("Tests SUPPORT for an attribute of an element Mudlet lacks", function()
    it("answers with a minus for the element and attribute together", function()
      assert.are.equal("\27[1z<SUPPORTS -mxpnosuch.color>", table.concat(replyTo("<SUPPORT mxpnosuch.color>")))
    end)
  end)
end)

describe("Tests the MXP line modes a game switches between", function()
  -- the ESC[#z switches only act on data from a server, so these negotiate MXP
  -- and feed through the telnet parser

  local function feed(data)
    local ok, msg = feedTelnet(data)
    assert.is_true(ok, "start the suite with --offline, see the tests README - feedTelnet said: " .. tostring(msg))
  end

  local function displayed(data)
    local mark = getLastLineNumber("main")
    feed(data)
    return table.concat(getLines("main", mark, getLastLineNumber("main")), "|")
  end

  local function repliesTo(data)
    local sent = {}
    local handler = registerAnonymousEventHandler("sysDataSendRequest", function(_, payload)
      sent[#sent + 1] = payload
    end)
    feed(data)
    killAnonymousEventHandler(handler)
    return sent
  end

  local function formatAt(word)
    local lineNumber = getLastLineNumber("main")
    for n = lineNumber, math.max(0, lineNumber - 10), -1 do
      local line = getLines("main", n, n + 1)[1]
      local at = line and line:find(word, 1, true)
      if at then
        moveCursor("main", 0, n)
        selectSection("main", at - 1, 1)
        local format = getTextFormat("main")
        deselect("main")
        return format
      end
    end
    error("no line holds " .. word)
  end

  local function boldAt(word)
    return formatAt(word).bold
  end

  setup(function()
    feed("<T_IAC><T_DO><O_MXP>")
    -- forcing the processor on, as the block above does, locks the default
    -- mode to secure, and turning it off again leaves that default behind
    feed("\27[5z\r\n")
  end)

  teardown(function()
    feed("\27[5z\r\n")
    feed("<T_IAC><T_DONT><O_MXP>")
  end)

  it("joins the line a NOBR tag ends to the next one", function()
    assert.equals("MXPNOBRFIRSTMXPNOBRSECOND", displayed("MXPNOBRFIRST<NOBR>\r\nMXPNOBRSECOND\r\n"))
  end)

  it("ignores only the one newline after a NOBR tag", function()
    assert.equals("MXPNOBRONCE MXPNOBRJOINED|MXPNOBROWNLINE",
      displayed("MXPNOBRONCE<NOBR>\r\n MXPNOBRJOINED\r\nMXPNOBROWNLINE\r\n"))
  end)

  it("ignores the newline of a NOBR tag that comes in the next packet", function()
    local mark = getLastLineNumber("main")
    feed("MXPNOBRSPLITFIRST<NOBR>")
    feed("\r\nMXPNOBRSPLITSECOND\r\n")
    assert.equals("MXPNOBRSPLITFIRSTMXPNOBRSPLITSECOND", table.concat(getLines("main", mark, getLastLineNumber("main")), "|"))
  end)

  -- a BR is not a newline from the game, so the NOBR still waits for one
  it("keeps the line a BR tag breaks after a NOBR tag", function()
    assert.equals("MXPNOBRBEFORE|MXPNOBRAFTERBREAKMXPNOBRJOINEDTOO",
      displayed("MXPNOBRBEFORE<NOBR><BR>MXPNOBRAFTERBREAK\r\nMXPNOBRJOINEDTOO\r\n"))
  end)

  it("lets a prompt the game ends with GA use up a NOBR tag", function()
    feed("MXPNOBRPROMPT<NOBR><T_IAC><T_GA>")
    assert.equals("MXPNOBRREPLY|MXPNOBRREPLYNEXT", displayed("MXPNOBRREPLY\r\nMXPNOBRREPLYNEXT\r\n"))
  end)

  it("does not let a NOBR tag carry a secure line on into the next one", function()
    finally(function() feed("</B>\r\n") end)
    assert.equals([[MXPNOBRSECURE<SEND href="x">MXPNOBROPEN</SEND>]],
      displayed("\27[1z<B>MXPNOBRSECURE</B><NOBR>\r\n<SEND href=\"x\">MXPNOBROPEN</SEND>\r\n"))
  end)

  it("does not let locally fed text use up the game's NOBR tag", function()
    local mark = getLastLineNumber("main")
    feed("MXPNOBRGAME<NOBR>")
    feedTriggers("MXPNOBRLOCAL<NOBR>\n")
    feed("\r\nMXPNOBRGAMENEXT\r\n")
    -- the local text ends the game's unfinished line, as it does without a NOBR, and the game's
    -- newline is still ignored rather than left to commit an empty line
    assert.equals("MXPNOBRGAMEMXPNOBRLOCAL|MXPNOBRGAMENEXT", table.concat(getLines("main", mark, getLastLineNumber("main")), "|"))
  end)

  it("keeps the tags of an open line open across the newline a NOBR tag ignores", function()
    finally(function() feed("</B>\r\n") end)
    feed("<B>MXPNOBRBOLD<NOBR>\r\nMXPNOBRSTILLBOLD</B>\r\n")
    assert.is_true(boldAt("MXPNOBRSTILLBOLD"))
  end)

  it("leaves the newline a NOBR tag ignores out of the text a SEND wraps", function()
    finally(function() feed("\27[5z\r\n") end)
    feed("\27[6z\r\n")
    if type(mxp) == "table" then
      mxp.send = nil
    end
    feed("<SEND>MXPNOBRNORTH<NOBR>\r\nWEST</SEND>\r\n")
    assert.is_table(mxp.send)
    assert.are.equal("MXPNOBRNORTHWEST", mxp.send.text)
    assert.are.same({"send([[\nMXPNOBRNORTHWEST]])"}, mxp.send.actions)
  end)

  it("ignores the newline after a NOBR tag that follows an unfinished entity", function()
    assert.equals("MXPNOBRAT&TMXPNOBRNEXT|MXPNOBRTHIRD", displayed("MXPNOBRAT&T<NOBR>\r\nMXPNOBRNEXT\r\nMXPNOBRTHIRD\r\n"))
  end)

  it("ignores the newline after a NOBR tag that an unfinished entity runs up to", function()
    assert.equals("MXPNOBRENT&unfinishedMXPNOBRENTNEXT|MXPNOBRENTTHIRD",
      displayed("MXPNOBRENT<NOBR>&unfinished\r\nMXPNOBRENTNEXT\r\nMXPNOBRENTTHIRD\r\n"))
  end)

  it("leaves the newline a NOBR tag ignores out of a SEND on a line the game locks", function()
    finally(function() feed("\27[5z\r\n") end)
    feed("\27[6z\r\n")
    if type(mxp) == "table" then
      mxp.send = nil
    end
    feed("<SEND>MXPNOBRLOCKNORTH<NOBR>\27[2z\r\nWEST</SEND>\r\n")
    assert.is_table(mxp.send)
    assert.are.equal("MXPNOBRLOCKNORTHWEST", mxp.send.text)
    assert.are.same({"send([[\nMXPNOBRLOCKNORTHWEST]])"}, mxp.send.actions)
  end)

  it("drops a NOBR tag when the game resets", function()
    assert.equals("MXPNOBRRESET|MXPNOBRAFTERRESET", displayed("MXPNOBRRESET<NOBR>\27[3z\r\nMXPNOBRAFTERRESET\r\n"))
  end)

  it("takes P tags out of an open line, in either case", function()
    assert.equals("MXPPARAOPEN x", displayed("<P>MXPPARAOPEN</P> x\r\n"))
    assert.equals("MXPPARALOWER x", displayed("<p>MXPPARALOWER</p> x\r\n"))
  end)

  it("shows P tags as text on a locked line", function()
    assert.equals("<P>MXPPARALOCKED</P>", displayed("\27[2z<P>MXPPARALOCKED</P>\r\n"))
  end)

  it("shows every tag as text on a locked line and parses the next one", function()
    assert.equals("<B>MXPPARSELOCKED</B>", displayed("\27[2z<B>MXPPARSELOCKED</B>\r\n"))
    assert.equals("MXPPARSEAFTERLOCKED", displayed("<B>MXPPARSEAFTERLOCKED</B>\r\n"))
  end)

  it("keeps a locked mode the game locked in until it unlocks it", function()
    finally(function() feed("\27[5z\r\n") end)
    feed("\27[7z\r\n")
    assert.equals("<B>MXPPARSELOCKIN1</B>", displayed("<B>MXPPARSELOCKIN1</B>\r\n"))
    assert.equals("<B>MXPPARSELOCKIN2</B>", displayed("<B>MXPPARSELOCKIN2</B>\r\n"))

    feed("\27[5z\r\n")
    assert.equals("MXPPARSEUNLOCKED", displayed("<B>MXPPARSEUNLOCKED</B>\r\n"))
  end)

  it("closes the tags left open when the game resets", function()
    finally(function() feed("\27[5z</B>\r\n") end)
    feed("\27[6z<B>MXPPARSERESETBOLD\r\n")
    assert.is_true(boldAt("MXPPARSERESETBOLD"))

    feed("\27[3zMXPPARSERESETPLAIN\r\n")
    assert.is_false(boldAt("MXPPARSERESETPLAIN"))
  end)

  it("switches MXP on in open mode from the MXP subnegotiation", function()
    finally(function()
      feed("<T_IAC><T_DO><O_MXP>")
      feed("\27[5z\r\n")
    end)
    feed("<T_IAC><T_DONT><O_MXP>")
    feed("<T_IAC><T_SB><O_MXP><T_IAC><T_SE>")
    assert.equals("MXPSUBNEGOPEN <lt>", displayed("<B>MXPSUBNEGOPEN</B> &lt;lt&gt;\r\n"))
    assert.is_true(boldAt("MXPSUBNEGOPEN"))
  end)

  it("keeps a mode the game locked in when it repeats the MXP subnegotiation", function()
    finally(function()
      feed("<T_IAC><T_DO><O_MXP>")
      feed("\27[5z\r\n")
    end)
    feed("<T_IAC><T_DONT><O_MXP>")
    feed("<T_IAC><T_SB><O_MXP><T_IAC><T_SE>")
    feed("\27[6z\r\n")
    feed("<T_IAC><T_SB><O_MXP><T_IAC><T_SE>")
    assert.equals("MXPSUBNEGSECURE", displayed("<SEND href=\"x\">MXPSUBNEGSECURE</SEND>\r\n"))

    feed("\27[7z\r\n")
    feed("<T_IAC><T_SB><O_MXP><T_IAC><T_SE>")
    assert.equals("<B>MXPSUBNEGLOCKED</B>", displayed("<B>MXPSUBNEGLOCKED</B>\r\n"))
  end)

  it("starts MXP in open mode again after it was turned off, whatever mode was locked in", function()
    finally(function()
      feed("<T_IAC><T_DO><O_MXP>")
      feed("\27[5z\r\n")
    end)
    feed("\27[7z\r\n")
    feed("<T_IAC><T_DONT><O_MXP>")
    feed("<T_IAC><T_DO><O_MXP>")
    assert.equals("MXPRENEGOTIATED", displayed("<B>MXPRENEGOTIATED</B>\r\n"))

    feed("\27[7z\r\n")
    feed("<T_IAC><T_DONT><O_MXP>")
    feed("<T_IAC><T_SB><O_MXP><T_IAC><T_SE>")
    assert.equals("MXPRESUBNEGOTIATED", displayed("<B>MXPRESUBNEGOTIATED</B>\r\n"))
  end)

  it("keeps the secure default of Force MXP through the MXP negotiation", function()
    finally(function()
      setConfig("specialForceMXPProcessorOn", false)
      feed("<T_IAC><T_DO><O_MXP>")
      feed("\27[5z\r\n")
    end)
    feed("<T_IAC><T_DONT><O_MXP>")
    setConfig("specialForceMXPProcessorOn", true)
    feed("<T_IAC><T_DO><O_MXP>")
    feed("<T_IAC><T_SB><O_MXP><T_IAC><T_SE>")
    assert.equals("MXPFORCEDSECURE", displayed("<SEND href=\"x\">MXPFORCEDSECURE</SEND>\r\n"))
  end)

  it("starts MXP in open mode when the game switches it on after Mudlet auto-enabled it", function()
    local prompted = getConfig("promptForMXPProcessorOn")
    finally(function()
      setConfig("specialForceMXPProcessorOn", false)
      setConfig("promptForMXPProcessorOn", prompted)
      feed("<T_IAC><T_DO><O_MXP>")
      feed("\27[5z\r\n")
    end)
    feed("<T_IAC><T_DONT><O_MXP>")
    setConfig("promptForMXPProcessorOn", false)
    feed("\27[1z<B>MXPAUTOENABLE</B>\r\n")
    assert.is_true(getConfig("specialForceMXPProcessorOn"))
    -- the auto-enable's secure default outlives unticking Force MXP
    setConfig("specialForceMXPProcessorOn", false)
    assert.equals("MXPAUTOSECURE", displayed("<SEND href=\"x\">MXPAUTOSECURE</SEND>\r\n"))

    feed("<T_IAC><T_SB><O_MXP><T_IAC><T_SE>")
    assert.equals("<SEND href=\"x\">MXPAUTOTHENSUBNEG</SEND>", displayed("<SEND href=\"x\">MXPAUTOTHENSUBNEG</SEND>\r\n"))
  end)

  it("makes a link from a temp secure tag on a line the game keeps locked", function()
    finally(function() feed("\27[5z\r\n") end)
    assert.equals("Type MXPTEMPLINK to start", displayed("Type \27[4z<SEND HREF=\"x\">\27[7zMXPTEMPLINK\27[4z</SEND>\27[7z to start\r\n"))
    -- a link is underlined, and the text either side of it is not
    assert.is_true(formatAt("MXPTEMPLINK").underline)
    assert.is_false(formatAt("Type").underline)
    assert.is_false(formatAt("to start").underline)
  end)

  it("opens the line on a reset rather than keeping a locked or secure default", function()
    finally(function() feed("\27[5z\r\n") end)
    feed("\27[7z\r\n")
    assert.equals("MXPRESETFROMLOCKED", displayed("\27[3z<B>MXPRESETFROMLOCKED</B>\r\n"))
    assert.equals("<B>MXPLOCKEDAGAIN</B>", displayed("<B>MXPLOCKEDAGAIN</B>\r\n"))
    feed("\27[6z\r\n")
    assert.equals("<SEND href=\"x\">MXPRESETFROMSECURE</SEND>", displayed("\27[3z<SEND href=\"x\">MXPRESETFROMSECURE</SEND>\r\n"))
    -- and only the line: the default it came from applies again on the next one
    assert.equals("MXPAFTERRESET", displayed("<SEND href=\"x\">MXPAFTERRESET</SEND>\r\n"))
  end)

  it("closes the tags a reset line opened at its newline under a secure default", function()
    finally(function() feed("\27[5z</B>\r\n") end)
    feed("\27[6z\r\n")
    feed("\27[3z<B>MXPRESETHEAD\r\nMXPRESETBODY\r\n")
    assert.is_true(boldAt("MXPRESETHEAD"))
    assert.is_false(boldAt("MXPRESETBODY"))
  end)

  it("does not answer VERSION on a reset line under a secure default", function()
    finally(function() feed("\27[5z\r\n") end)
    feed("\27[6z\r\n")
    assert.are.same({}, repliesTo("\27[3z<VERSION>\r\n"))
    assert.equals(1, #repliesTo("<VERSION>\r\n"))
  end)

  -- Force MXP locks the default to secure, but like ESC[0z a reset only opens the line
  it("opens a reset line with Force MXP on, as an open line switch does", function()
    finally(function()
      setConfig("specialForceMXPProcessorOn", false)
      feed("\27[5z\r\n")
    end)
    setConfig("specialForceMXPProcessorOn", true)
    -- the first mode switch after forcing it on also prints a notice
    feed("\27[6z\r\n")
    assert.equals('<SEND href="x">MXPFORCEDOPEN</SEND>', displayed('\27[0z<SEND href="x">MXPFORCEDOPEN</SEND>\r\n'))
    assert.equals('<SEND href="x">MXPFORCEDRESET</SEND>', displayed('\27[3z<SEND href="x">MXPFORCEDRESET</SEND>\r\n'))
    assert.equals("MXPFORCEDAFTER", displayed('<SEND href="x">MXPFORCEDAFTER</SEND>\r\n'))
  end)

  it("goes back to the line's own mode after a temp secure tag", function()
    finally(function() feed("\27[5z\r\n") end)
    feed("\27[6z\r\n")
    assert.equals('MXPTEMPRESET <SEND href="y">MXPTEMPRESETSEND</SEND>',
      displayed('\27[3z\27[4z<B>MXPTEMPRESET</B> <SEND href="y">MXPTEMPRESETSEND</SEND>\r\n'))
    assert.equals('MXPTEMPOPEN <SEND href="y">MXPTEMPOPENSEND</SEND>',
      displayed('\27[0z\27[4z<B>MXPTEMPOPEN</B> <SEND href="y">MXPTEMPOPENSEND</SEND>\r\n'))
    feed("\27[5z\r\n")
    assert.equals("MXPTEMPSECURE MXPTEMPSECURESEND",
      displayed('\27[1z\27[4z<B>MXPTEMPSECURE</B> <SEND href="y">MXPTEMPSECURESEND</SEND>\r\n'))
  end)

  it("ignores a mode switch that carries no number", function()
    -- the line stays open: B is taken out and SEND is not, which neither a
    -- secure nor a locked reading of the switch would do
    assert.equals("MXPPARSENONUMBER<SEND href=\"x\">N</SEND>", displayed("\27[z<B>MXPPARSENONUMBER</B><SEND href=\"x\">N</SEND>\r\n"))
    assert.equals("MXPPARSESTILLOPEN<SEND href=\"x\">N</SEND>", displayed("\27[1;2z<B>MXPPARSESTILLOPEN</B><SEND href=\"x\">N</SEND>\r\n"))
  end)
end)

-- A forced processor is switched off and on again with the connection, which
-- must drop a NOBR the last game left
describe("Tests a NOBR the game left when the connection ends", function()
  local function feed(data)
    local ok, msg = feedTelnet(data)
    assert.is_true(ok, "start the suite with --offline, see the tests README - feedTelnet said: " .. tostring(msg))
  end

  it("does not join the next connection's first line to it", function()
    if not os.getenv("MUDLET_TEST_MODE") then
      pending("waiting for the connection to come and go needs MUDLET_TEST_MODE (pumpEvents() does nothing without it)")
      return
    end
    local telnetDirectory = os.getenv("MUDLET_TEST_TELNET_DIR")
    local handle = telnetDirectory and io.open(telnetDirectory .. "/port", "r")
    local port = handle and tonumber((handle:read("*a") or ""):match("%d+") or "")
    if handle then
      handle:close()
    end
    if not port then
      local reason = "needs the telnet fixture (run CI/telnet-fixture-server.py with MUDLET_TEST_TELNET_DIR set)"
      assert.is_nil(os.getenv("MUDLET_TEST_REQUIRE_TELNET_FIXTURE"), "MUDLET_TEST_REQUIRE_TELNET_FIXTURE is set but this " .. reason)
      pending(reason)
      return
    end
    local function connected()
      local _, _, isConnected = getConnectionInfo()
      return isConnected
    end
    local function waitFor(predicate)
      for _ = 1, 100 do
        if predicate() then
          return true
        end
        pumpEvents(50)
      end
      return predicate()
    end

    setConfig("specialForceMXPProcessorOn", true)
    finally(function() setConfig("specialForceMXPProcessorOn", false) end)
    feed("MXPNOBRLASTGAME<NOBR>")
    connectToServer("127.0.0.1", port)
    assert.is_true(waitFor(connected), "never connected to the telnet fixture on port " .. port)
    disconnect()
    assert.is_true(waitFor(function() return not connected() end), "the telnet fixture connection outlived the disconnect")

    local mark = getLastLineNumber("main")
    feed("MXPNOBRNEXTGAME\r\nMXPNOBRNEXTGAMETOO\r\n")
    local shown = table.concat(getLines("main", mark, getLastLineNumber("main")), "|")
    assert.is_true(shown:find("MXPNOBRNEXTGAME|MXPNOBRNEXTGAMETOO", 1, true) ~= nil, shown)
  end)
end)

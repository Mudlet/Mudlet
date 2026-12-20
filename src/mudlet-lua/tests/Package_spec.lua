-- Specs for the package and module lifecycle Lua APIs.
--
-- The specs drive the real API against the fixture kit committed in
-- fixtures/packages/; only the blocks for packages Mudlet bundles stand in for
-- what those packages call out to. Alongside each contract (what a call
-- returns, and what it returns when it is misused) the effect is checked too:
-- the package's files actually land under getMudletHomeDir(), its aliases and
-- scripts actually exist, its script body actually ran, and getPackages() /
-- getModules() actually list it.
--
-- Installing or uninstalling anything costs a full profile save, so the specs
-- that only read share one installed fixture through setup()/teardown() rather
-- than each installing their own - a file that saved the profile fifty times
-- took longer than the whole rest of the suite.
--
-- Everything these specs install is uninstalled again when the spec (or its
-- block) ends, and the last spec in the file asserts that nothing was left
-- behind: the self-test profile is reused between runs, so a leak here would
-- break the next run.

-- pumpEvents() is inert outside test mode, and without it the profile save
-- never finishes: the uninstalls fail and strand fixture packages in the
-- profile, so say so rather than make that mess.
if not os.getenv("MUDLET_TEST_MODE") then
  describe("Tests the package and module lifecycle", function()
    it("needs test mode", function()
      pending("the package specs need MUDLET_TEST_MODE (pumpEvents() does nothing without it)")
    end)
  end)
  return
end

local specDirectory = debug.getinfo(1, "S").source:match("^@(.*)[/\\]")
assert(specDirectory, "Package_spec.lua has to be run from a file so that it can find its fixtures")
local fixtureDirectory = specDirectory .. "/fixtures/packages"

-- Where the module fixtures are copied to before being installed - see
-- installFixtureModule() for why they cannot be installed from the repository.
local scratchDirectory = getMudletHomeDir() .. "/busted-package-fixtures"

local minimalPackage = "mudlet-spec-minimal"
local resourcesPackage = "mudlet-spec-resources"
local moduleName = "mudlet-spec-module"

-- busted keeps only the last function handed to finally(), so everything that
-- has to be undone at the end of a spec goes through one registration here -
-- otherwise a spec that cleans up both a fixture and an event handler silently
-- loses one of them.
local cleanups
local function defer(cleanup)
  if not cleanups then
    cleanups = {}
    finally(function()
      local queued = cleanups
      cleanups = nil
      -- one clean-up giving up (an uninstall that never took, say) must not
      -- strand the rest, so run them all and report the first failure after
      local firstFailure
      for index = #queued, 1, -1 do
        local ok, err = pcall(queued[index])
        if not ok and not firstFailure then
          firstFailure = err
        end
      end
      if firstFailure then
        error(firstFailure, 0)
      end
    end)
  end
  cleanups[#cleanups + 1] = cleanup
end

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

-- The install events, and the profile save uninstallPackage() schedules, are
-- all raised from a zero-timer, so none of them happen unless a spec pumps.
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

local function listContains(list, name)
  for _, entry in ipairs(list) do
    if entry == name then
      return true
    end
  end
  return false
end

local function packageInstalled(name)
  return listContains(getPackages(), name)
end

local function moduleInstalled(name)
  return listContains(getModules(), name)
end

local function fileExists(path)
  return lfs.attributes(path, "mode") ~= nil
end

-- Everything the main console gained since it was at line `mark`, joined up.
-- The console wraps long lines and a wrap swallows the space it broke at, so
-- the announcements below are matched with all whitespace removed.
local function textFrom(mark)
  return table.concat(getLines("main", mark, getLastLineNumber("main") + 1), "")
end

local function containsWrapped(haystack, needle)
  return contains((tostring(haystack):gsub("%s+", "")), (needle:gsub("%s+", "")))
end

-- An archive whose name a folder in the profile already has unpacks into a "mudlet-installing-" folder beside it.
-- One that was there before these specs ran is no spec's leavings, so only the rest are counted.
local foldersBeforeTheInstallSpecs = {}
local function aStagingFolderIsLeft()
  local prefix = "mudlet-installing-"
  for entry in lfs.dir(getMudletHomeDir()) do
    if entry:sub(1, #prefix) == prefix and not foldersBeforeTheInstallSpecs[entry] then
      return true
    end
  end
  return false
end

-- A file: URL for a local path, in the three-slash form that keeps a Windows
-- drive letter from being read as the host name. The checkout these fixtures
-- live in can sit anywhere, so the characters that would otherwise end the path
-- early - a space, a fragment, a query, a half-written escape - are encoded.
local function fileUrl(path)
  local normalised = path:gsub("\\", "/"):gsub("[%%#%?%s]", function(character) return string.format("%%%02X", character:byte()) end)
  if normalised:sub(1, 1) ~= "/" then
    normalised = "/" .. normalised
  end
  return "file://" .. normalised
end

local function copyFile(from, to)
  local source = io.open(from, "rb")
  assert.is_not_nil(source, "could not read the fixture " .. from)
  local contents = source:read("*a")
  source:close()
  local destination = io.open(to, "wb")
  assert.is_not_nil(destination, "could not write to " .. to)
  assert.is_not_nil(destination:write(contents), "could not write to " .. to)
  destination:close()
end

local function readFile(path)
  local file = io.open(path, "rb")
  assert.is_not_nil(file, "could not read " .. path)
  local contents = file:read("*a")
  file:close()
  return contents
end

-- The declaration and the doctype are what a package really carries, and the
-- version attribute decides whether this Mudlet will read the file at all, so
-- both are written out rather than assumed.
local function writePackageXml(path, body, version)
  local file = io.open(path, "wb")
  assert.is_not_nil(file, "could not write " .. path)
  assert.is_not_nil(file:write(table.concat({
    '<?xml version="1.0" encoding="UTF-8"?>',
    '<!DOCTYPE MudletPackage>',
    '<MudletPackage version="' .. (version or "1.001") .. '">',
    body,
    '</MudletPackage>',
    '',
  }, "\n")), "could not write " .. path)
  file:close()
end

-- Writes a zip archive of empty, stored files under the given names, each exactly as given -
-- one that climbs out of the folder it is unpacked into, say. Empty entries all have a CRC-32
-- of 0, so this can be done here.
local function writeArchiveOfEmptyFiles(path, entries)
  local function le(value, bytes)
    local out = {}
    for i = 1, bytes do
      out[i] = string.char(value % 256)
      value = math.floor(value / 256)
    end
    return table.concat(out)
  end
  local localHeaders, centralDirectory, offset = {}, {}, 0
  for i, entry in ipairs(entries) do
    local common = le(20, 2) .. le(0, 2) .. le(0, 2) .. le(0, 2) .. le(0x21, 2) .. le(0, 4) .. le(0, 4) .. le(0, 4) .. le(#entry, 2) .. le(0, 2)
    local header = le(0x04034b50, 4) .. common .. entry
    localHeaders[i] = header
    centralDirectory[i] = le(0x02014b50, 4) .. le(20, 2) .. common .. le(0, 2) .. le(0, 2) .. le(0, 2) .. le(0, 4) .. le(offset, 4) .. entry
    offset = offset + #header
  end
  local directory = table.concat(centralDirectory)
  local file = io.open(path, "wb")
  assert.is_not_nil(file, "could not write " .. path)
  file:write(table.concat(localHeaders) .. directory .. le(0x06054b50, 4) .. le(0, 2) .. le(0, 2) .. le(#entries, 2) .. le(#entries, 2) .. le(#directory, 4) .. le(offset, 4) .. le(0, 2))
  file:close()
end

-- Every install and uninstall here owes an asynchronous profile save, and
-- while one is running the package API stops doing what it is told: an
-- uninstall is refused and a module reload is dropped. Lua cannot ask whether a
-- save is running, so the helpers below that need one to be over ask again
-- until what they wanted has actually happened.
-- installPackage() from a script waits for a running save to finish before it
-- answers, however long its writes take, and only gives up on one that still
-- says it is running once they are done, so asking it for an empty path is a way
-- to wait one out.
local function waitForProfileSaveToPass()
  local _, err = installPackage("")
  return not contains(err, "still in progress")
end

-- The save an uninstall queues starts from a zero-timer, so a moment's pumping
-- starts it and waitForProfileSaveToPass() then sees it through.
local function runTheQueuedProfileSave()
  pumpEvents(10)
  return waitForProfileSaveToPass()
end

-- Hands back what the install answered, for the specs that are about the
-- answer itself: true, and - when the package has something to own up to - the
-- reason with it. An install that was already there has no answer of its own to
-- give and comes back with nothing.
local function installAndConfirm(install, path, isInstalled, what)
  if isInstalled() then
    return
  end
  assert.is_true(waitForProfileSaveToPass(), "a profile save never finished")
  local ok, err = install(path)
  assert.is_true(ok, "could not install " .. what .. ": " .. tostring(err))
  assert.is_true(isInstalled(), "the install of " .. what .. " answered true and installed nothing")
  return ok, err
end

-- Hands back the reason a refused install gave.
local function installExpectingRefusal(install, path)
  assert.is_true(waitForProfileSaveToPass(), "a profile save never finished")
  local ok, err = install(path)
  assert.is_nil(ok, "the install was carried out rather than refused")
  return err
end

-- reloadModule() during a profile save is postponed and then quietly dropped, so ask
-- until the reload is observable.
local function reloadModuleUntil(name, reloaded)
  for attempt = 1, 3 do
    reloadModule(name)
    if waitUntil(reloaded, 300) then
      return
    end
    pumpEvents(400 * attempt)
  end
  assert.is_true(false, "the module was never reloaded")
end

local function removeFixturePackage(name)
  if packageInstalled(name) then
    assert.is_true(waitForProfileSaveToPass(), "a profile save never finished, so this uninstall would be refused")
    -- uninstallPackage() still refuses while a profile save outlasts its wait,
    -- so keep asking until it takes
    assert.is_true(waitUntil(function() return uninstallPackage(name) == true end, 5000),
                   "could not uninstall the fixture package " .. name)
    -- let the profile save that uninstallPackage() queues run now, rather than
    -- during Mudlet's shutdown
    runTheQueuedProfileSave()
  end
  assert.is_false(packageInstalled(name), "the fixture package " .. name .. " reinstalled itself")
end

local function installFixturePackage(name)
  installAndConfirm(installPackage, fixtureDirectory .. "/" .. name .. ".mpackage",
                    function() return packageInstalled(name) end, "the fixture package " .. name)
end

local function withFixturePackage(name)
  defer(function() removeFixturePackage(name) end)
  installFixturePackage(name)
end

-- archiveName is given only for a fixture whose config.lua installs it under a
-- different name than the file it came in: the archive names the file on disk,
-- name is what the profile knows the module as.
local function removeFixtureModule(name, archiveName)
  if moduleInstalled(name) then
    assert.is_true(waitForProfileSaveToPass(), "a profile save never finished, so this uninstall would be refused")
    assert.is_true(waitUntil(function() return uninstallModule(name) == true end, 5000),
                   "could not uninstall the fixture module " .. name)
    runTheQueuedProfileSave()
  end
  assert.is_false(moduleInstalled(name), "the fixture module " .. name .. " reinstalled itself")
  os.remove(scratchDirectory .. "/" .. (archiveName or name) .. ".mpackage")
  lfs.rmdir(scratchDirectory)
end

-- A module is installed from a copy inside the profile, never from the
-- repository: with sync enabled a profile save rewrites the module's own
-- .mpackage in place, which would corrupt the committed fixture.
local function installFixtureModule(name, archiveName)
  lfs.mkdir(scratchDirectory)
  local path = scratchDirectory .. "/" .. (archiveName or name) .. ".mpackage"
  copyFile(fixtureDirectory .. "/" .. (archiveName or name) .. ".mpackage", path)
  local ok, reason = installAndConfirm(installModule, path, function() return moduleInstalled(name) end, "the fixture module " .. name)
  return path, ok, reason
end

-- The clean-up is registered before the install so a fixture that only got
-- half-way in still leaves nothing behind.
local function withFixtureModule(name, archiveName)
  defer(function() removeFixtureModule(name, archiveName) end)
  return installFixtureModule(name, archiveName)
end

-- Collects every occurrence of an event until stopCollecting() is called. The
-- uninstall events are raised inside uninstallPackage() itself, before a
-- waitForEvent() could be armed, so a pre-armed handler is what sees them.
-- Returns the list the events land in and the handler id to kill.
local function collectEvents(eventName)
  local events = {}
  local handler = registerAnonymousEventHandler(eventName, function(_, ...)
    events[#events + 1] = {...}
  end)
  return events, handler
end

-- The same, for a spec that can register its own clean-up.
local function collectEventsForSpec(eventName)
  local events, handler = collectEvents(eventName)
  defer(function() killAnonymousEventHandler(handler) end)
  return events
end

describe("Tests the functionality of installPackage", function()
  setup(function()
    for entry in lfs.dir(getMudletHomeDir()) do
      foldersBeforeTheInstallSpecs[entry] = true
    end
  end)

  it("raises a Lua error when called with no arguments", function()
    assertArgError(function() installPackage() end, "installPackage: bad argument #1 type")
    assertArgError(function() installPackage() end, "got nil!")
  end)

  it("raises the same argument error for a table or boolean as its siblings do", function()
    -- the Lua wrapper that lets installPackage() take a URL must not try to
    -- read a URL out of something that is not a string, and must pass on
    -- what it was given so the error names the right type
    assertArgError(function() installPackage({}) end, "installPackage: bad argument #1 type")
    assertArgError(function() installPackage({}) end, "got table!")
    assertArgError(function() installPackage(true) end, "installPackage: bad argument #1 type")
    assertArgError(function() installPackage(true) end, "got boolean!")
  end)

  it("returns nil+msg when given an empty path", function()
    local err = installExpectingRefusal(installPackage, "")
    assert.is_true(contains(err, "no package file was actually given"), tostring(err))
  end)

  it("returns nil+msg for a file that is not there", function()
    local err = installExpectingRefusal(installPackage, fixtureDirectory .. "/mudlet-spec-there-is-no-such-package.mpackage")
    assert.is_true(contains(err, "could not open file"), tostring(err))
    -- the quoting has to close, or the reason runs into whatever follows it
    assert.is_true(contains(err, "mudlet-spec-there-is-no-such-package.mpackage'"),
                   "the reason did not name the file it could not open, in closed quotes: " .. tostring(err))
  end)

  it("returns nil+msg for a file that is not a zip archive", function()
    local err = installExpectingRefusal(installPackage, fixtureDirectory .. "/mudlet-spec-notazip.mpackage")
    assert.is_true(contains(err, "could not unzip package"), tostring(err))
    assert.is_false(packageInstalled("mudlet-spec-notazip"))
    -- the destination folder is made before the unpacking discovers the file is
    -- not an archive, so a failure that walks away from it strands a folder in
    -- the profile under the archive's name (#9654)
    assert.is_false(fileExists(getMudletHomeDir() .. "/mudlet-spec-notazip"),
                    "the failed unpacking stranded the folder it had made in the profile")
  end)

  it("leaves nothing of a refused archive in a folder that was already in the profile", function()
    local name = "mudlet-spec-occupied"
    local standIn = getMudletHomeDir() .. "/" .. name
    local occupant = standIn .. "/please-do-not-delete-me.txt"
    local stray = standIn .. "/mudlet-spec-stray.txt"
    local archive = getMudletHomeDir() .. "/" .. name .. ".mpackage"
    lfs.mkdir(standIn)
    local file = io.open(occupant, "w")
    assert.is_not_nil(file, "could not write to " .. occupant)
    file:write("the install did not make this folder, so it may not write into it")
    file:close()
    defer(function()
      os.remove(stray)
      os.remove(occupant)
      lfs.rmdir(standIn)
      os.remove(archive)
    end)
    -- no package XML in it, so the install is refused once it has been unpacked
    writeArchiveOfEmptyFiles(archive, {"mudlet-spec-stray.txt"})

    local reason = installExpectingRefusal(installPackage, archive)

    assert.is_true(contains(reason, "no package found"), tostring(reason))
    assert.is_false(packageInstalled(name))
    assert.is_true(fileExists(occupant), "the refused install deleted a folder that was in the profile before it ran")
    assert.is_false(fileExists(stray), "the refused install left its files in a folder that was in the profile before it ran")
    assert.is_false(aStagingFolderIsLeft(), "the refused install left the folder it unpacked into")
  end)

  it("installs a package over a folder of its name that was left in the profile", function()
    -- left by a crash before the profile was saved, or an uninstall that could not remove every file
    local leftover = getMudletHomeDir() .. "/" .. minimalPackage
    local oldFile = leftover .. "/mudlet-spec-left-over.txt"
    lfs.mkdir(leftover)
    local file = io.open(oldFile, "w")
    assert.is_not_nil(file, "could not write to " .. oldFile)
    file:write("left behind by an earlier install")
    file:close()
    local staleXml = leftover .. "/" .. minimalPackage .. ".xml"
    file = io.open(staleXml, "w")
    assert.is_not_nil(file, "could not write to " .. staleXml)
    file:write("not the package's XML, which the archive's own copy replaces")
    file:close()
    defer(function()
      removeFixturePackage(minimalPackage)
      os.remove(staleXml)
      os.remove(oldFile)
      lfs.rmdir(leftover)
    end)

    local ok, err = installAndConfirm(installPackage, fixtureDirectory .. "/" .. minimalPackage .. ".mpackage",
                                          function() return packageInstalled(minimalPackage) end, "the fixture package over its leftover folder")

    assert.is_true(ok, tostring(err))
    assert.is_true(packageInstalled(minimalPackage))
    assert.equals(1, exists(minimalPackage .. " alias", "alias"))
    assert.are_not.equal("not the package's XML, which the archive's own copy replaces", readFile(staleXml), "the archive's XML did not replace the stale one")
    assert.is_true(fileExists(oldFile), "the install took away a file of the folder it installed over")
    assert.is_false(aStagingFolderIsLeft(), "the install left the folder it unpacked into")
  end)

  it("keeps the links, empty folders and permissions of a folder it installs over, and uninstalls without following the links", function()
    local leftover = getMudletHomeDir() .. "/" .. minimalPackage
    local outside = getMudletHomeDir() .. "/mudlet-spec-outside"
    local keptOutside = outside .. "/please-do-not-delete-me.txt"
    lfs.mkdir(outside)
    local file = io.open(keptOutside, "w")
    assert.is_not_nil(file, "could not write to " .. keptOutside)
    file:write("only linked to from the folder the package installs over")
    file:close()
    lfs.mkdir(leftover)
    lfs.mkdir(leftover .. "/saves")
    defer(function()
      removeFixturePackage(minimalPackage)
      lfs.rmdir(leftover .. "/saves")
      lfs.rmdir(leftover)
      os.remove(keptOutside)
      lfs.rmdir(outside)
    end)
    local permissions = lfs.attributes(leftover, "permissions")
    if not lfs.link(outside, leftover .. "/sounds", true) or not lfs.link(outside .. "/nothing-here", leftover .. "/dangling", true) then
      pending("this system will not let the profile make symbolic links")
      return
    end

    local ok, err = installAndConfirm(installPackage, fixtureDirectory .. "/" .. minimalPackage .. ".mpackage",
                                          function() return packageInstalled(minimalPackage) end, "the fixture package over its leftover folder")

    assert.is_true(ok, tostring(err))
    assert.is_true(fileExists(keptOutside), "the install deleted a file outside the profile that the folder only linked to")
    assert.equals("link", lfs.symlinkattributes(leftover .. "/sounds", "mode"), "the install took away a link of the folder it installed over")
    assert.equals("link", lfs.symlinkattributes(leftover .. "/dangling", "mode"), "the install took away a link to nothing of the folder it installed over")
    assert.equals("directory", lfs.attributes(leftover .. "/saves", "mode"), "the install took away an empty folder of the folder it installed over")
    assert.equals(permissions, lfs.attributes(leftover, "permissions"), "the install changed who may read the folder it installed over")
    assert.is_false(aStagingFolderIsLeft(), "the install left the folder it unpacked into")

    removeFixturePackage(minimalPackage)
    assert.is_true(fileExists(keptOutside), "the uninstall deleted a file outside the profile that the package's folder only linked to")
    assert.is_nil(lfs.symlinkattributes(leftover .. "/sounds"), "the uninstall left a link of the package's folder behind")
  end)

  local strangersPackage = [[
	<TriggerPackage />
	<TimerPackage />
	<AliasPackage>
		<Alias isActive="yes" isFolder="no">
			<name>mudlet-spec-stranger alias</name>
			<script></script>
			<command></command>
			<packageName></packageName>
			<regex>^mudlet-spec-stranger$</regex>
		</Alias>
	</AliasPackage>
	<ActionPackage />
	<ScriptPackage />
	<KeyPackage />
	<VariablePackage>
		<HiddenVariables />
	</VariablePackage>]]

  it("does not read in another package's file left in the folder it installs over", function()
    local leftover = getMudletHomeDir() .. "/" .. minimalPackage
    local strangersXml = leftover .. "/mudlet-spec-stranger.xml"
    lfs.mkdir(leftover)
    writePackageXml(strangersXml, strangersPackage)
    defer(function()
      removeFixturePackage(minimalPackage)
      os.remove(strangersXml)
      lfs.rmdir(leftover)
    end)

    installAndConfirm(installPackage, fixtureDirectory .. "/" .. minimalPackage .. ".mpackage",
                          function() return packageInstalled(minimalPackage) end, "the fixture package over its leftover folder")

    assert.equals(1, exists(minimalPackage .. " alias", "alias"))
    assert.equals(0, exists("mudlet-spec-stranger alias", "alias"), "a package file that was in the folder before was read in as part of this package")
  end)

  it("does not read in another package's file left in a module's folder when the module is reloaded", function()
    local leftover = getMudletHomeDir() .. "/" .. minimalPackage
    local strangersXml = leftover .. "/mudlet-spec-stranger.xml"
    lfs.mkdir(leftover)
    writePackageXml(strangersXml, strangersPackage)
    defer(function()
      os.remove(strangersXml)
      lfs.rmdir(leftover)
    end)
    withFixtureModule(minimalPackage)
    assert.equals(0, exists("mudlet-spec-stranger alias", "alias"), "a package file that was in the folder before was read in as part of this module")

    -- unzipped into the module's own folder again, as every profile load does too
    local runsBefore = mudletSpecMinimalRuns or 0
    reloadModuleUntil(minimalPackage, function() return (mudletSpecMinimalRuns or 0) > runsBefore end)

    assert.equals(1, exists(minimalPackage .. " alias", "alias"))
    assert.equals(0, exists("mudlet-spec-stranger alias", "alias"), "a package file that was in the module's folder before was read in when the module was reloaded")
  end)

  it("refuses an archive with a file where the folder it installs over has a folder", function()
    local name = "mudlet-spec-fileorfolder"
    local leftover = getMudletHomeDir() .. "/" .. name
    local kept = leftover .. "/notes/please-do-not-delete-me.txt"
    lfs.mkdir(leftover)
    lfs.mkdir(leftover .. "/notes")
    local file = io.open(kept, "w")
    assert.is_not_nil(file, "could not write to " .. kept)
    file:write("unzipping over this folder could not have replaced it with a file")
    file:close()
    lfs.mkdir(scratchDirectory)
    local archive = scratchDirectory .. "/" .. name .. ".mpackage"
    defer(function()
      os.remove(archive)
      lfs.rmdir(scratchDirectory)
      os.remove(kept)
      os.remove(leftover .. "/notes")
      lfs.rmdir(leftover .. "/notes")
      os.remove(leftover .. "/" .. name .. ".xml")
      lfs.rmdir(leftover)
    end)
    defer(function() removeFixturePackage(name) end)
    -- an empty package XML is still read in, so only the clash refuses this
    writeArchiveOfEmptyFiles(archive, {name .. ".xml", "notes"})

    local reason = installExpectingRefusal(installPackage, archive)

    assert.is_true(contains(reason, "could not move the files"), tostring(reason))
    assert.is_true(fileExists(kept), "the install took away a folder of the folder it installed over")
    assert.is_false(fileExists(leftover .. "/" .. name .. ".xml"), "the refused install left its file in the folder that was already there")
    assert.is_false(aStagingFolderIsLeft(), "the refused install left the folder it unpacked into")
  end)

  it("installs a folder of the archive through a folder in the way that links to another filesystem", function()
    -- named after this run's profile, which concurrent runs do not share
    local elsewhere = "/dev/shm/mudlet-spec-elsewhere-" .. getMudletHomeDir():gsub("[^%w]", "")
    if lfs.attributes("/dev/shm", "mode") ~= "directory" or lfs.attributes("/dev/shm", "dev") == lfs.attributes(getMudletHomeDir(), "dev") then
      pending("needs a /dev/shm on another filesystem than the profile")
      return
    end
    local leftover = getMudletHomeDir() .. "/" .. resourcesPackage
    local kept = elsewhere .. "/please-do-not-delete-me.txt"
    local function removeBelow(folder)
      if lfs.symlinkattributes(folder, "mode") ~= "directory" then
        return
      end
      for entry in lfs.dir(folder) do
        if entry ~= "." and entry ~= ".." then
          local path = folder .. "/" .. entry
          if lfs.symlinkattributes(path, "mode") == "directory" then
            removeBelow(path)
            lfs.rmdir(path)
          else
            os.remove(path)
          end
        end
      end
    end
    lfs.mkdir(elsewhere)
    defer(function()
      removeBelow(elsewhere)
      lfs.rmdir(elsewhere)
    end)
    local file = io.open(kept, "w")
    assert.is_not_nil(file, "could not write to " .. kept)
    file:write("in the folder the package's folder in the profile links to")
    file:close()
    defer(function() removeFixturePackage(resourcesPackage) end)
    -- taken away before the uninstall, which would empty the folder it links to
    defer(function() os.remove(leftover) end)
    if not lfs.link(elsewhere, leftover, true) then
      pending("this system will not let the profile make symbolic links")
      return
    end

    installAndConfirm(installPackage, fixtureDirectory .. "/" .. resourcesPackage .. ".mpackage",
                          function() return packageInstalled(resourcesPackage) end, "the resources fixture through a link to another filesystem")

    assert.is_true(fileExists(elsewhere .. "/resources/spec-note.txt"), "the archive's folder did not reach the folder the link points to")
    assert.is_true(fileExists(elsewhere .. "/resources/nested/spec-nested.txt"), "the archive's nested folder did not reach the folder the link points to")
    assert.is_true(fileExists(kept), "the install took away a file of the folder it installed over")
    assert.is_false(aStagingFolderIsLeft(), "the install left the folder it unpacked into")
  end)

  it("clears away a folder a crashed install was unpacking into, and only that", function()
    local crashedInto = getMudletHomeDir() .. "/mudlet-installing-0badf00d"
    local notMudlets = getMudletHomeDir() .. "/mudlet-installing-cafebabe"
    -- holds what an archive replaced in a folder it was moved into, all that is left of those files after a crash
    local holding = getMudletHomeDir() .. "/mudlet-installing-feedface"
    lfs.mkdir(crashedInto)
    lfs.mkdir(notMudlets)
    lfs.mkdir(holding)
    for _, path in ipairs({crashedInto .. "/.mudlet-unpacking", crashedInto .. "/half-an-archive.xml", notMudlets .. "/please-do-not-delete-me.txt",
                           holding .. "/.mudlet-replaced", holding .. "/replaced.xml"}) do
      local file = io.open(path, "w")
      assert.is_not_nil(file, "could not write to " .. path)
      file:close()
    end
    defer(function()
      os.remove(holding .. "/replaced.xml")
      os.remove(holding .. "/.mudlet-replaced")
      lfs.rmdir(holding)
      os.remove(notMudlets .. "/please-do-not-delete-me.txt")
      lfs.rmdir(notMudlets)
      os.remove(crashedInto .. "/half-an-archive.xml")
      os.remove(crashedInto .. "/.mudlet-unpacking")
      lfs.rmdir(crashedInto)
    end)
    local mark = getLastLineNumber("main")
    withFixturePackage(minimalPackage)

    assert.is_false(fileExists(crashedInto), "the folder a crashed install was unpacking into was left in the profile")
    assert.is_true(fileExists(notMudlets .. "/please-do-not-delete-me.txt"), "the install deleted a folder that only looked like one it unpacks into")
    assert.is_true(fileExists(holding .. "/replaced.xml"), "the install deleted the files a crashed install had moved out of the way")
    assert.is_true(containsWrapped(textFrom(mark), "mudlet-installing-feedface"), "the install did not say where the files a crashed install had moved out of the way are")
  end)

  it("leaves a package's folder alone when the package is named like a folder an install unpacks into", function()
    local name = "mudlet-installing-spec"
    lfs.mkdir(scratchDirectory)
    local archive = scratchDirectory .. "/" .. name .. ".mpackage"
    local source = scratchDirectory .. "/" .. name
    lfs.mkdir(source)
    defer(function()
      os.remove(archive)
      os.remove(source .. "/" .. name .. ".xml")
      os.remove(source .. "/.mudlet-unpacking")
      lfs.rmdir(source)
      lfs.rmdir(scratchDirectory)
    end)
    -- a package with no items is still read in, and the marker an install leaves in a folder it is unpacking into
    -- comes with the archive
    writePackageXml(source .. "/" .. name .. ".xml", "")
    local marker = io.open(source .. "/.mudlet-unpacking", "wb")
    assert.is_not_nil(marker, "could not write the archive's marker")
    marker:close()
    local zipped = os.execute("cd '" .. source .. "' && zip -q '" .. archive .. "' " .. name .. ".xml .mudlet-unpacking")
    if zipped ~= 0 and zipped ~= true then
      pending("the zip command is not available")
      return
    end
    defer(function() removeFixturePackage(name) end)
    installAndConfirm(installPackage, archive, function() return packageInstalled(name) end, "a package named like an unpacking folder")

    withFixturePackage(minimalPackage)

    assert.is_true(packageInstalled(name))
    assert.is_true(fileExists(getMudletHomeDir() .. "/" .. name .. "/" .. name .. ".xml"), "an install cleared away the folder of an installed package")
  end)

  it("refuses an archive named after a folder the profile keeps its own data in", function()
    -- every profile has a map folder from the start, which removing would take the map with it
    local mapFolder = getMudletHomeDir() .. "/map"
    local madeTheMapFolder = lfs.attributes(mapFolder, "mode") == nil
    lfs.mkdir(mapFolder)
    local mapFile = mapFolder .. "/mudlet-spec-map.dat"
    local file = io.open(mapFile, "w")
    assert.is_not_nil(file, "could not write to " .. mapFile)
    file:write("the profile's own map")
    file:close()
    lfs.mkdir(scratchDirectory)
    local notAPackage = scratchDirectory .. "/map.mpackage"
    local noFolder = scratchDirectory .. "/no-package"
    lfs.mkdir(noFolder)
    local aPackage = noFolder .. "/map.mpackage"
    defer(function()
      os.remove(aPackage)
      lfs.rmdir(noFolder)
      os.remove(notAPackage)
      lfs.rmdir(scratchDirectory)
      os.remove(mapFolder .. "/mudlet-spec-stray.txt")
      os.remove(mapFile)
      if madeTheMapFolder then
        lfs.rmdir(mapFolder)
      end
    end)
    writeArchiveOfEmptyFiles(notAPackage, {"mudlet-spec-stray.txt"})
    copyFile(fixtureDirectory .. "/mudlet-spec-noconfig.mpackage", aPackage)

    -- turned away for its name before anything is read out of it
    local reason = installExpectingRefusal(installPackage, notAPackage)
    assert.is_true(contains(reason, "keeps its own files"), tostring(reason))
    assert.is_false(fileExists(mapFolder .. "/mudlet-spec-stray.txt"), "the refused archive left its file in the profile's map folder")

    reason = installExpectingRefusal(installPackage, aPackage)
    assert.is_true(contains(reason, "keeps its own files"), tostring(reason))
    assert.is_false(packageInstalled("map"))
    assert.is_true(fileExists(mapFile), "the refused install took the profile's map")
    assert.is_false(aStagingFolderIsLeft(), "the refused install left the folder it unpacked into")
  end)

  it("leaves a folder named after the archive alone when config.lua installs it under another name", function()
    local renamedTo = "mudlet-spec-renamed"
    local standIn = getMudletHomeDir() .. "/mudlet-spec-renamer"
    local occupant = standIn .. "/please-do-not-delete-me.txt"
    lfs.mkdir(standIn)
    local file = io.open(occupant, "w")
    assert.is_not_nil(file, "could not write to " .. occupant)
    file:write("the install did not make this folder, so it may not carry it off")
    file:close()
    defer(function()
      removeFixturePackage(renamedTo)
      os.remove(occupant)
      lfs.rmdir(standIn)
    end)

    installAndConfirm(installPackage, fixtureDirectory .. "/mudlet-spec-renamer.mpackage",
                          function() return packageInstalled(renamedTo) end, "the renaming fixture past a folder of its file's name")

    assert.is_true(fileExists(occupant), "the install carried off a folder that was in the profile before it ran")
    assert.is_false(fileExists(getMudletHomeDir() .. "/" .. renamedTo .. "/please-do-not-delete-me.txt"), "the install moved a folder that was in the profile under its own name")
    -- unpacked beside the folder in the way, in one the install made, and that is the one moved into place
    assert.equals(lfs.attributes(standIn, "permissions"), lfs.attributes(getMudletHomeDir() .. "/" .. renamedTo, "permissions"),
                  "the package's folder was not made with the permissions any other new folder gets")
    assert.is_false(aStagingFolderIsLeft(), "the install left the folder it unpacked into")
  end)

  it("leaves alone a folder called after the package with .mudlet-installing on the end", function()
    -- a name a package can have, so an install made to clash with the other kind's folder below may not take it
    -- for a folder of its own to unpack into
    local lookalike = getMudletHomeDir() .. "/" .. minimalPackage .. ".mudlet-installing"
    local kept = lookalike .. "/please-do-not-delete-me.txt"
    lfs.mkdir(lookalike)
    local file = io.open(kept, "w")
    assert.is_not_nil(file, "could not write to " .. kept)
    file:write("this folder is not the install's to delete")
    file:close()
    defer(function()
      os.remove(kept)
      lfs.rmdir(lookalike)
    end)
    withFixtureModule(minimalPackage)

    local reason = installExpectingRefusal(installPackage, fixtureDirectory .. "/" .. minimalPackage .. ".mpackage")

    assert.is_true(contains(reason, "already installed"), tostring(reason))
    assert.is_true(fileExists(kept), "the install deleted a folder it did not make")
  end)

  it("leaves a folder that was already in the profile alone when the unpacking fails", function()
    -- the archive's own file name decides where it unpacks, so it can be named
    -- after a folder the profile already has - "map", "log", or anything else
    -- the user put there. A failure that then cleans up after itself must only
    -- take away a folder it made itself.
    local standIn = getMudletHomeDir() .. "/mudlet-spec-notazip"
    local occupant = standIn .. "/please-do-not-delete-me.txt"
    lfs.mkdir(standIn)
    local file = io.open(occupant, "w")
    assert.is_not_nil(file, "could not write to " .. occupant)
    file:write("the install did not make this folder, so it may not remove it")
    file:close()
    defer(function()
      os.remove(occupant)
      lfs.rmdir(standIn)
    end)

    local err = installExpectingRefusal(installPackage, fixtureDirectory .. "/mudlet-spec-notazip.mpackage")
    assert.is_true(contains(err, "could not unzip package"), tostring(err))
    assert.is_true(fileExists(occupant), "the failed install deleted a folder that was in the profile before it ran")
  end)

  it("refuses an archive whose entries would be written outside its own folder", function()
    local name = "mudlet-spec-zipslip"
    local archive = getMudletHomeDir() .. "/" .. name .. ".mpackage"
    local outside = {
      getMudletHomeDir() .. "/mudlet-spec-escaped.txt",
      getMudletHomeDir() .. "/mudlet-spec-escaped-too.txt",
    }
    defer(function()
      for _, path in ipairs(outside) do
        os.remove(path)
      end
      os.remove(archive)
    end)
    writeArchiveOfEmptyFiles(archive, {"readme.txt", "../mudlet-spec-escaped.txt", "sub/../../mudlet-spec-escaped-too.txt"})

    local err = installExpectingRefusal(installPackage, archive)

    assert.is_true(contains(err, "could not unzip package"), tostring(err))
    assert.is_false(packageInstalled(name))
    for _, path in ipairs(outside) do
      assert.is_false(fileExists(path), path .. " was written outside the package's folder")
    end
    assert.is_false(fileExists(getMudletHomeDir() .. "/" .. name), "the refused install stranded the folder it had made in the profile")
  end)

  it("hands a script the reason instead of announcing it on the main console", function()
    -- installPackage() posts the reason to the profile for an install asked for
    -- through the interface, because most of those callers drop it. A script's
    -- install passes quiet and is handed the reason back instead, so nothing must
    -- appear in the message area for it to talk over.
    assert.is_true(waitForProfileSaveToPass(), "a profile save was still running")
    local mark = getLastLineNumber("main")

    local err = installExpectingRefusal(installPackage, fixtureDirectory .. "/mudlet-spec-notazip.mpackage")
    assert.is_true(contains(err, "could not unzip package"), tostring(err))

    local text = textFrom(mark)
    assert.is_false(containsWrapped(text, "Package install failed"), text)
  end)

  it("waits out a profile save and hands a script the real answer", function()
    assert.is_true(waitForProfileSaveToPass(), "a profile save was still running")
    local mark = getLastLineNumber("main")
    assert.is_true(saveProfile())

    local ok, err = installPackage(fixtureDirectory .. "/mudlet-spec-notazip.mpackage")

    assert.is_nil(ok, "a failing install asked for during a profile save answered " .. tostring(ok))
    assert.is_true(contains(err, "could not unzip package"), tostring(err))
    pumpEvents(200)
    assert.is_false(containsWrapped(textFrom(mark), "Package install failed"), textFrom(mark))
  end)

  it("does not announce an install asked for during a profile save as a success", function()
    assert.is_true(waitForProfileSaveToPass(), "a profile save was still running")
    local mark = getLastLineNumber("main")
    assert.is_true(saveProfile())

    verbosePackageInstall(fixtureDirectory .. "/mudlet-spec-notazip.mpackage")

    local text = textFrom(mark)
    assert.is_false(containsWrapped(text, "installed successfully"), text)
    assert.is_true(containsWrapped(text, "could not unzip package"), text)
    -- nor is the same install carried out a second time once the save is over
    pumpEvents(200)
    assert.is_false(containsWrapped(textFrom(mark), "Package install failed"), textFrom(mark))
  end)

  it("reports a failed install in English when Mudlet's translations cannot be found, looking for them once", function()
    assert.is_true(waitForProfileSaveToPass(), "a profile save was still running")
    local realLocale, realLoadTranslations = mudlet.Locale, _G.loadTranslations
    defer(function() mudlet.Locale, _G.loadTranslations = realLocale, realLoadTranslations end)
    local english = realLoadTranslations("Mudlet", nil, "en_US")
    local loads = 0
    mudlet.Locale = nil
    _G.loadTranslations = function()
      loads = loads + 1
      return nil, "unable to find 'mudlet-lua.json'"
    end
    local package = fixtureDirectory .. "/mudlet-spec-notazip.mpackage"
    local module = fixtureDirectory .. "/mudlet-spec-there-is-no-such-module.mpackage"
    local mark = getLastLineNumber("main")

    verbosePackageInstall(package)
    verboseModuleInstall(module)

    assert.equals(1, loads)
    local text = textFrom(mark)
    local packageFailed = english.prefixWarn.message .. string.format(english.packageInstallFail.message, package, "could not unzip package")
    local moduleFailed = english.prefixWarn.message .. string.format(english.moduleInstallFail.message, module, "could not open file")
    assert.is_true(containsWrapped(text, packageFailed), text)
    assert.is_true(containsWrapped(text, moduleFailed), text)
    for key, entry in pairs(english) do
      assert.equals(entry.message, mudlet.Locale[key] and mudlet.Locale[key].message, key)
    end
  end)

  it("runs nothing else in the middle of the script that is waiting out a profile save", function()
    assert.is_true(waitForProfileSaveToPass(), "a profile save was still running")
    local seen = {}
    local triggerId = tempRegexTrigger("^mudlet-spec-waiting-install (\\w+)$", function()
      local line = matches[2]
      seen[#seen + 1] = "start " .. line
      if line == "first" then
        assert(saveProfile())
        -- stands in for the next line from the game arriving while the install waits
        tempTimer(0, function() feedTriggers("mudlet-spec-waiting-install second\n") end)
        installPackage(fixtureDirectory .. "/mudlet-spec-notazip.mpackage")
        seen[#seen + 1] = "matches[2] after the install " .. tostring(matches[2])
      end
      seen[#seen + 1] = "end " .. line
    end)
    defer(function() killTrigger(triggerId) end)

    feedTriggers("mudlet-spec-waiting-install first\n")
    assert.is_true(waitUntil(function() return #seen == 5 end, 2000), table.concat(seen, ", "))

    assert.are.same({"start first", "matches[2] after the install first", "end first", "start second", "end second"}, seen)
  end)

  it("hands the script that is waiting out a profile save no other background task's completion", function()
    assert.is_true(waitForProfileSaveToPass(), "a profile save was still running")
    local extractDirectory = getMudletHomeDir() .. "/mudlet-spec-unzip-during-save"
    local seen = {}
    local handler = registerAnonymousEventHandler("sysUnzipError", function() seen[#seen + 1] = "unzip finished" end)
    defer(function()
      killAnonymousEventHandler(handler)
      lfs.rmdir(extractDirectory)
    end)
    assert.is_true(saveProfile())
    assert.is_true(unzipAsync(fixtureDirectory .. "/mudlet-spec-notazip.mpackage", extractDirectory))
    -- long enough for the unzip to fail, so its completion is already queued when the install starts to wait
    local started = os.clock()
    while os.clock() - started < 0.5 do end
    seen[#seen + 1] = "install asked for"
    installPackage(fixtureDirectory .. "/mudlet-spec-notazip.mpackage")
    seen[#seen + 1] = "install answered"
    assert.is_true(waitUntil(function() return #seen == 3 end, 2000), table.concat(seen, ", "))

    assert.are.same({"install asked for", "install answered", "unzip finished"}, seen)
  end)

  describe("with the fixture package installed", function()
    local runsBefore, installEvents, packageEvents, handlers

    setup(function()
      runsBefore = mudletSpecMinimalRuns or 0
      local genericHandler, detailedHandler
      installEvents, genericHandler = collectEvents("sysInstall")
      packageEvents, detailedHandler = collectEvents("sysInstallPackage")
      handlers = {genericHandler, detailedHandler}
      installFixturePackage(minimalPackage)
      -- the install events are raised from a zero-timer once the install is done
      waitUntil(function() return #packageEvents > 0 end, 2000)
    end)

    teardown(function()
      for _, handler in ipairs(handlers) do
        killAnonymousEventHandler(handler)
      end
      removeFixturePackage(minimalPackage)
    end)

    it("unpacks the package into the profile and runs its contents", function()
      local packageDirectory = getMudletHomeDir() .. "/" .. minimalPackage
      assert.is_true(fileExists(packageDirectory), "the package folder was not created")
      assert.is_true(fileExists(packageDirectory .. "/config.lua"))
      assert.is_true(fileExists(packageDirectory .. "/" .. minimalPackage .. ".xml"))
      assert.equals(1, exists(minimalPackage .. " alias", "alias"))
      assert.equals(1, exists("mudletSpecMinimalScript", "script"))
      assert.is_true(mudletSpecMinimalRuns > runsBefore, "the package's script did not run")
    end)

    it("raises sysInstall and sysInstallPackage once the install is complete", function()
      assert.equals(1, #installEvents)
      assert.equals(minimalPackage, installEvents[1][1])
      assert.equals(1, #packageEvents)
      assert.equals(minimalPackage, packageEvents[1][1])
      assert.is_true(contains(packageEvents[1][2], minimalPackage .. ".mpackage"), tostring(packageEvents[1][2]))
      -- only an install with something to own up to adds an argument, so a
      -- package whose Lua all works raises exactly the events it always did
      assert.is_nil(installEvents[1][2], tostring(installEvents[1][2]))
      assert.is_nil(packageEvents[1][3], tostring(packageEvents[1][3]))
    end)

    it("refuses to install a package that is already installed", function()
      local err = installExpectingRefusal(installPackage, fixtureDirectory .. "/" .. minimalPackage .. ".mpackage")
      assert.is_true(contains(err, "package " .. minimalPackage .. " is already installed"), tostring(err))
    end)
  end)

  it("answers a package whose Lua all works with a bare true", function()
    defer(function() removeFixturePackage(minimalPackage) end)
    assert.is_true(waitForProfileSaveToPass(), "a profile save was still running")
    local answer = {installPackage(fixtureDirectory .. "/" .. minimalPackage .. ".mpackage")}
    assert.is_true(packageInstalled(minimalPackage), "the install answered before the package was in place")
    assert.is_true(answer[1])
    assert.equals(1, #answer, "a healthy install handed back " .. tostring(answer[2]))
  end)

  it("unpacks a folder of resources that ships with a package", function()
    withFixturePackage(resourcesPackage)

    local packageDirectory = getMudletHomeDir() .. "/" .. resourcesPackage
    assert.is_true(fileExists(packageDirectory .. "/resources/spec-note.txt"))
    assert.is_true(fileExists(packageDirectory .. "/resources/nested/spec-nested.txt"))
    local handle = io.open(packageDirectory .. "/resources/spec-note.txt", "rb")
    assert.is_not_nil(handle)
    local contents = handle:read("*a")
    handle:close()
    assert.is_true(contains(contents, "mudlet-spec-resources fixture resource"))
    -- the resources package declares its own version, unlike the minimal one
    assert.equals("2.5", getPackageInfo(resourcesPackage, "version"))
  end)

  it("names a package after its file when the archive has no config.lua", function()
    withFixturePackage("mudlet-spec-noconfig")

    assert.equals(1, exists("mudlet-spec-noconfig alias", "alias"))
    assert.same({}, getPackageInfo("mudlet-spec-noconfig"))
  end)

  it("installs a package from a plain XML file", function()
    local path = fixtureDirectory .. "/sources/mudlet-spec-xmlonly/mudlet-spec-xmlonly.xml"
    defer(function() removeFixturePackage("mudlet-spec-xmlonly") end)
    installAndConfirm(installPackage, path, function() return packageInstalled("mudlet-spec-xmlonly") end,
                      "the XML fixture package")

    assert.equals(1, exists("mudlet-spec-xmlonly alias", "alias"))
    -- nothing is unpacked for a bare XML: the file stays where it is
    assert.is_false(fileExists(getMudletHomeDir() .. "/mudlet-spec-xmlonly"))
    assert.is_true(fileExists(path), "the package XML must not be moved out of the fixtures")
  end)
end)

describe("Tests the functionality of uninstallPackage", function()
  it("raises a Lua error when called with no arguments", function()
    assertArgError(function() uninstallPackage() end, "uninstallPackage: bad argument #1 type")
  end)

  -- uninstallPackage() answers nil where uninstallModule() answers false: two
  -- conventions for the same case, pinned as they are because packages
  -- published today read one or the other.
  it("returns nil and says so for a package that is not installed", function()
    local ok, err = uninstallPackage("mudlet-spec-never-installed")
    assert.is_nil(ok)
    assert.is_true(contains(err, "package 'mudlet-spec-never-installed' is not installed"), tostring(err))
  end)

  it("removes the package, its items and its folder, and raises the uninstall events", function()
    withFixturePackage(minimalPackage)
    local packageDirectory = getMudletHomeDir() .. "/" .. minimalPackage
    assert.is_true(fileExists(packageDirectory))
    assert.is_true(packageInstalled(minimalPackage))
    local generic = collectEventsForSpec("sysUninstall")
    local detailed = collectEventsForSpec("sysUninstallPackage")

    removeFixturePackage(minimalPackage)

    assert.is_false(packageInstalled(minimalPackage))
    assert.equals(0, exists(minimalPackage .. " alias", "alias"))
    assert.equals(0, exists("mudletSpecMinimalScript", "script"))
    assert.is_false(fileExists(packageDirectory), "the package folder was left behind")
    assert.same({}, getPackageInfo(minimalPackage))
    assert.equals(1, #generic)
    assert.equals(minimalPackage, generic[1][1])
    assert.equals(1, #detailed)
    assert.equals(minimalPackage, detailed[1][1])
  end)

  it("still describes the package while its uninstall is being announced", function()
    withFixturePackage(minimalPackage)
    assert.is_true(waitForProfileSaveToPass(), "a profile save was still running")

    -- what a handler hears this event to do is tidy up after the package, and
    -- what it has to go on is the package's own details: its version decides
    -- which of its settings to migrate or throw away, its title is what it names
    -- in whatever it says to the user. Dropping those first leaves the handler
    -- asking about a package that no longer describes itself, with the uninstall
    -- already past the point of being called off.
    local versionSeen, titleSeen
    local handler = registerAnonymousEventHandler("sysUninstall", function(_, which)
      if which == minimalPackage then
        versionSeen = getPackageInfo(minimalPackage, "version")
        titleSeen = getPackageInfo(minimalPackage, "title")
      end
    end)
    defer(function() killAnonymousEventHandler(handler) end)

    removeFixturePackage(minimalPackage)

    assert.equals("1.0", versionSeen, "the package's details were dropped before its uninstall was announced")
    assert.equals("Minimal fixture package for Package_spec.lua", titleSeen)
    assert.same({}, getPackageInfo(minimalPackage), "the details outlived the uninstall")
  end)

  -- Each item's script is compiled into a global named after its ID, and IDs are
  -- never reused, so one left behind stays in memory for the rest of the session
  -- and every reinstall of the package adds another set. No timer: the specs run
  -- inside a timer, so an uninstalled one is only freed once the whole run returns.
  it("frees the compiled scripts of the package's trigger, alias, key and button", function()
    local name = "mudlet-spec-compiled-scripts"
    local xml = getMudletHomeDir() .. "/" .. name .. ".xml"
    writePackageXml(xml, table.concat({
      '<TriggerPackage>',
      '<Trigger isActive="yes" isFolder="no" isTempTrigger="no" isMultiline="no" isPerlSlashGOption="no"',
      '         isColorizerTrigger="no" isFilterTrigger="no" isSoundTrigger="no" isColorTrigger="no">',
      '<name>' .. name .. ' trigger</name><script>local _ = 1</script>',
      '<triggerType>0</triggerType><conditonLineDelta>0</conditonLineDelta><mStayOpen>0</mStayOpen>',
      '<mCommand></mCommand><packageName></packageName>',
      '<regexCodeList><string>mudlet spec compiled scripts</string></regexCodeList>',
      '<regexCodePropertyList><integer>0</integer></regexCodePropertyList>',
      '</Trigger>',
      '</TriggerPackage>',
      '<AliasPackage>',
      '<Alias isActive="yes" isFolder="no">',
      '<name>' .. name .. ' alias</name><packageName></packageName><script>local _ = 1</script>',
      '<command></command><regex>^' .. name .. '$</regex>',
      '</Alias>',
      '</AliasPackage>',
      '<ActionPackage>',
      '<Action isActive="no" isFolder="no" isPushButton="no" isFlatButton="no" useCustomLayout="no">',
      '<name>' .. name .. ' button</name><packageName></packageName><script>local _ = 1</script><css></css>',
      '<commandButtonUp></commandButtonUp><commandButtonDown></commandButtonDown><icon></icon>',
      '<orientation>0</orientation><location>0</location><posX>0</posX><posY>0</posY>',
      '<mButtonState>1</mButtonState><sizeX>0</sizeX><sizeY>0</sizeY><buttonColumn>1</buttonColumn>',
      '<buttonFillerOffset>0</buttonFillerOffset><buttonRotation>0</buttonRotation>',
      '</Action>',
      '</ActionPackage>',
      '<KeyPackage>',
      '<Key isActive="yes" isFolder="no">',
      '<name>' .. name .. ' keybind</name><packageName></packageName><script>local _ = 1</script>',
      '<command></command><keyCode>16777268</keyCode><keyModifier>67108864</keyModifier>',
      '</Key>',
      '</KeyPackage>',
    }, "\n"))
    defer(function()
      removeFixturePackage(name)
      os.remove(xml)
    end)
    installAndConfirm(installPackage, xml, function() return packageInstalled(name) end, "the package " .. name)

    local functionNames = {}
    for itemType, prefix in pairs({trigger = "Trigger", alias = "Alias", keybind = "Key", button = "Action"}) do
      local ids = findItems(name .. " " .. itemType, itemType)
      assert.equals(1, #ids, "the package's " .. itemType .. " was not installed")
      local functionName = prefix .. ids[1]
      assert.equals("function", type(_G[functionName]), "the " .. itemType .. "'s script is not compiled under " .. functionName)
      functionNames[#functionNames + 1] = functionName
    end

    removeFixturePackage(name)

    for _, functionName in ipairs(functionNames) do
      assert.is_nil(_G[functionName], functionName .. " outlived the item it was compiled for")
    end
  end)
end)

describe("Tests the functionality of getPackages", function()
  it("returns a table of the installed packages", function()
    local packages = getPackages()
    assert.is_table(packages)
    -- run-tests is the package running these specs, so it is always installed
    assert.is_true(listContains(packages, "run-tests"))
    assert.is_false(listContains(packages, "mudlet-spec-never-installed"))
  end)

  -- Mudlet skips mpkg for a profile built under MUDLET_TEST_MODE, because mpkg
  -- downloads the package listing on load and, whenever the repository is ahead of
  -- the bundled copy, removes and reinstalls itself - which clears the editor's tree
  -- widgets and writes to the main console partway through whatever is running. The
  -- C++ side proves the package is left off the install list; this proves a profile
  -- really does come up without it.
  it("has no mpkg in a test profile, which would upgrade itself mid-run", function()
    assert.is_false(packageInstalled("mpkg"),
      "mpkg is installed in this profile. A profile created before this check existed keeps it - " ..
      "remove it, or let a fresh self-test profile be made.")
  end)
end)

describe("Tests the package info accessors", function()
  setup(function()
    installFixturePackage(minimalPackage)
  end)
  teardown(function()
    removeFixturePackage(minimalPackage)
  end)

  describe("Tests the functionality of getPackageInfo", function()
    it("raises a Lua error when the package name is not a string", function()
      assertArgError(function() getPackageInfo({}) end, "getPackageInfo: bad argument #1 type")
    end)

    it("raises a Lua error when the requested field is not a string", function()
      assertArgError(function() getPackageInfo(minimalPackage, {}) end, "getPackageInfo: bad argument #2 type")
    end)

    it("returns everything the package's config.lua declared", function()
      assert.same({
        mpackage = minimalPackage,
        author = "Mudlet test suite",
        title = "Minimal fixture package for Package_spec.lua",
        version = "1.0",
        description = "One alias and one script, just enough to prove a package installed.",
      }, getPackageInfo(minimalPackage))
    end)

    it("returns a single field when one is named", function()
      assert.equals("1.0", getPackageInfo(minimalPackage, "version"))
      assert.equals("Mudlet test suite", getPackageInfo(minimalPackage, "author"))
    end)

    it("returns an empty string for a field the package does not have", function()
      assert.equals("", getPackageInfo(minimalPackage, "no-such-field"))
    end)

    it("returns an empty table for a package that is not installed", function()
      assert.same({}, getPackageInfo("mudlet-spec-never-installed"))
    end)
  end)

  describe("Tests the functionality of setPackageInfo", function()
    it("raises a Lua error when called with no arguments", function()
      assertArgError(function() setPackageInfo() end, "setPackageInfo: bad argument #1 type")
    end)

    it("raises a Lua error when the value is missing", function()
      assertArgError(function() setPackageInfo(minimalPackage, "version") end, "setPackageInfo: bad argument #3 type")
    end)

    it("round-trips a value through getPackageInfo", function()
      defer(function() setPackageInfo(minimalPackage, "version", "1.0") end)

      assert.is_true(setPackageInfo(minimalPackage, "version", "9.9"))
      assert.equals("9.9", getPackageInfo(minimalPackage, "version"))
      assert.equals("9.9", getPackageInfo(minimalPackage).version)
    end)

    it("adds a field the package did not declare", function()
      assert.is_true(setPackageInfo(minimalPackage, "spec-added", "yes"))
      assert.equals("yes", getPackageInfo(minimalPackage, "spec-added"))
    end)

    -- A profile reads a package's details from its config.lua as it loads, so that is what has to hold them
    local function savedPackageInfo(name)
      local file = io.open(getMudletHomeDir() .. "/" .. name .. "/config.lua", "r")
      if not file then
        return nil
      end
      local chunk = assert(loadstring(file:read("*a")))
      file:close()
      local globals = {}
      globals._G = globals
      setfenv(chunk, globals)
      chunk()
      local details = {}
      for key, value in pairs(globals) do
        if type(value) == "string" then
          details[key] = value
        end
      end
      return details
    end

    it("saves what it sets for a package from an archive to be there after a restart", function()
      local name = "mudlet-spec-dotted"
      withFixturePackage(name)

      assert.is_true(setPackageInfo(name, "version", "2.0"))
      assert.is_true(setPackageInfo(name, "spec-hash", 'a]]b"c\\d\ne\r\1f]'))
      assert.is_true(setPackageInfo(name, "end", "a Lua keyword"))
      -- "_G" names the table a config.lua sets details in, and "globals" once named it too
      assert.is_true(setPackageInfo(name, "globals", "not a table"))
      assert.is_true(setPackageInfo(name, "_G", "not a table either"))
      assert.is_true(setPackageInfo(name, "end\n", "a Lua keyword and a newline"))

      assert.same(getPackageInfo(name), savedPackageInfo(name))
    end)

    it("saves what it sets for a package from an XML file, which has no config.lua of its own", function()
      local name = "mudlet-spec-plainxml"
      local xml = getMudletHomeDir() .. "/" .. name .. ".xml"
      defer(function()
        removeFixturePackage(name)
        os.remove(xml)
      end)
      writePackageXml(xml, '<ScriptPackage />')
      installAndConfirm(installPackage, xml, function() return packageInstalled(name) end, "the package " .. name)
      assert.is_nil(savedPackageInfo(name), "SETUP: a package from an XML file now comes with a config.lua")

      assert.is_true(setPackageInfo(name, "version", "1.2"))

      assert.same({mpackage = name, version = "1.2"}, savedPackageInfo(name))
      assert.same(savedPackageInfo(name), getPackageInfo(name), "the details differ from what a restart reads back")
    end)

    it("returns nil+msg and changes nothing when the details cannot be saved, however often it is asked", function()
      local name = "mudlet-spec-noconfig"
      withFixturePackage(name)
      local blocker = getMudletHomeDir() .. "/" .. name .. "/config.lua"
      assert.is_true(lfs.mkdir(blocker), "SETUP: could not put a folder where config.lua goes")
      defer(function() lfs.rmdir(blocker) end)

      for attempt = 1, 2 do
        local ok, err = setPackageInfo(name, "version", "2.0")
        assert.is_nil(ok, "attempt " .. attempt .. " reported a save that did not happen")
        assert.is_true(contains(err, "could not save the details of package '" .. name .. "'"), tostring(err))
        assert.equals("", getPackageInfo(name, "version"), "attempt " .. attempt .. " changed a detail it could not save")
      end
    end)

    it("returns nil+msg for a package that is not installed", function()
      local ghost = "mudlet-spec-not-installed"
      local ok, err = setPackageInfo(ghost, "title", "I am not here")
      assert.is_nil(ok)
      assert.is_true(contains(err, "'" .. ghost .. "' not found"), tostring(err))
      assert.same({}, getPackageInfo(ghost), "the details were filed for a package that is not installed")
    end)

    it("returns nil+msg for the name the package is installed under", function()
      local ok, err = setPackageInfo(minimalPackage, "mpackage", "mudlet-spec-renamed")
      assert.is_nil(ok)
      assert.is_true(contains(err, "cannot be changed"), tostring(err))
      assert.equals(minimalPackage, getPackageInfo(minimalPackage, "mpackage"))
      assert.is_true(packageInstalled(minimalPackage))
    end)

    it("accepts the name the package is installed under for a package with no config.lua", function()
      local name = "mudlet-spec-noconfig"
      withFixturePackage(name)
      assert.is_true(setPackageInfo(name, "mpackage", name))
      assert.equals(name, getPackageInfo(name, "mpackage"))
    end)

    it("accepts the name the package is installed under in place of the one its config.lua wrote", function()
      local name = "mudlet-spec-dotted"
      withFixturePackage(name)
      assert.equals(name .. ".xml", getPackageInfo(name, "mpackage"), "SETUP: the fixture's config.lua no longer writes a name the install trims")
      assert.is_true(setPackageInfo(name, "mpackage", name))
      assert.equals(name, getPackageInfo(name, "mpackage"))
    end)

    it("lets a package's own script describe it while the package is being read in", function()
      local name = "mudlet-spec-describesitself"
      local xml = getMudletHomeDir() .. "/" .. name .. ".xml"
      defer(function()
        removeFixturePackage(name)
        os.remove(xml)
      end)
      writePackageXml(xml, '<ScriptPackage><Script isActive="yes" isFolder="no"><name>' .. name .. ' script</name><packageName></packageName>'
                           .. '<script>setPackageInfo("' .. name .. '", "spec-set-by-itself", "yes")</script><eventHandlerList /></Script></ScriptPackage>')

      installAndConfirm(installPackage, xml, function() return packageInstalled(name) end, "the package " .. name)

      assert.equals("yes", getPackageInfo(name, "spec-set-by-itself"))
    end)
  end)
end)

describe("Tests the functionality of installModule", function()
  it("raises a Lua error when called with no arguments", function()
    assertArgError(function() installModule() end, "installModule: bad argument #1 type")
  end)

  it("returns nil+msg for a file that is not there", function()
    local err = installExpectingRefusal(installModule, fixtureDirectory .. "/mudlet-spec-there-is-no-such-module.mpackage")
    assert.is_true(contains(err, "could not open file"), tostring(err))
  end)

  it("waits out a profile save and hands a script the real answer", function()
    assert.is_true(waitForProfileSaveToPass(), "a profile save was still running")
    assert.is_true(saveProfile())

    local ok, err = installModule(fixtureDirectory .. "/mudlet-spec-notazip.mpackage")

    assert.is_nil(ok, "a failing install asked for during a profile save answered " .. tostring(ok))
    assert.is_true(contains(err, "could not unzip package"), tostring(err))
  end)

  describe("with the fixture module installed", function()
    local runsBefore, installEvents, moduleEvents, handlers, modulePath

    setup(function()
      runsBefore = mudletSpecModuleRuns or 0
      local genericHandler, detailedHandler
      installEvents, genericHandler = collectEvents("sysInstall")
      moduleEvents, detailedHandler = collectEvents("sysLuaInstallModule")
      handlers = {genericHandler, detailedHandler}
      modulePath = installFixtureModule(moduleName)
      waitUntil(function() return #moduleEvents > 0 end, 2000)
    end)

    teardown(function()
      for _, handler in ipairs(handlers) do
        killAnonymousEventHandler(handler)
      end
      removeFixtureModule(moduleName)
    end)

    it("installs the module, unpacks it and runs its contents", function()
      assert.is_true(moduleInstalled(moduleName))
      -- a module is not a package: it must not turn up in getPackages()
      assert.is_false(packageInstalled(moduleName))
      assert.is_true(fileExists(getMudletHomeDir() .. "/" .. moduleName))
      assert.equals(1, exists(moduleName .. " alias", "alias"))
      assert.is_true(mudletSpecModuleRuns > runsBefore, "the module's script did not run")
    end)

    it("raises sysInstall and sysLuaInstallModule", function()
      assert.equals(1, #installEvents)
      assert.equals(moduleName, installEvents[1][1])
      assert.equals(1, #moduleEvents)
      assert.equals(moduleName, moduleEvents[1][1])
      assert.is_true(contains(moduleEvents[1][2], moduleName .. ".mpackage"), tostring(moduleEvents[1][2]))
    end)

    it("refuses to install a module that is already installed", function()
      local err = installExpectingRefusal(installModule, modulePath)
      assert.is_true(contains(err, "module " .. moduleName .. " is already installed"), tostring(err))
    end)
  end)
end)

describe("Tests the functionality of uninstallModule", function()
  it("raises a Lua error when called with no arguments", function()
    assertArgError(function() uninstallModule() end, "uninstallModule: bad argument #1 type")
  end)

  it("returns false for a module that is not installed", function()
    assert.is_false(uninstallModule("mudlet-spec-never-installed"))
  end)

  it("removes the module, its items and its folder, and raises the uninstall events", function()
    withFixtureModule(moduleName)
    local moduleDirectory = getMudletHomeDir() .. "/" .. moduleName
    assert.is_true(fileExists(moduleDirectory))
    local generic = collectEventsForSpec("sysUninstall")
    local detailed = collectEventsForSpec("sysLuaUninstallModule")

    removeFixtureModule(moduleName)

    assert.is_false(moduleInstalled(moduleName))
    assert.equals(0, exists(moduleName .. " alias", "alias"))
    assert.is_false(fileExists(moduleDirectory), "the module folder was left behind")
    assert.same({}, getModuleInfo(moduleName))
    assert.equals(1, #generic)
    assert.equals(moduleName, generic[1][1])
    assert.equals(1, #detailed)
    assert.equals(moduleName, detailed[1][1])
  end)
end)

describe("Tests the functionality of getModules", function()
  it("returns a table of the installed modules", function()
    local modules = getModules()
    assert.is_table(modules)
    assert.is_false(listContains(modules, "mudlet-spec-never-installed"))
  end)
end)

describe("Tests the module accessors", function()
  local modulePath

  setup(function()
    modulePath = installFixtureModule(moduleName)
  end)
  teardown(function()
    removeFixtureModule(moduleName)
  end)

  describe("Tests the functionality of getModuleInfo", function()
    it("raises a Lua error when the module name is not a string", function()
      assertArgError(function() getModuleInfo({}) end, "getModuleInfo: bad argument #1 type")
    end)

    it("returns everything the module's config.lua declared", function()
      assert.same({
        mpackage = moduleName,
        author = "Mudlet test suite",
        title = "Module fixture for Package_spec.lua",
        version = "3.1",
        description = "Counts how often its script has been compiled, so a reload is observable.",
      }, getModuleInfo(moduleName))
    end)

    it("returns a single field when one is named", function()
      assert.equals("3.1", getModuleInfo(moduleName, "version"))
      assert.equals("", getModuleInfo(moduleName, "no-such-field"))
    end)

    it("returns an empty table for a module that is not installed", function()
      assert.same({}, getModuleInfo("mudlet-spec-never-installed"))
    end)
  end)

  describe("Tests the functionality of setModuleInfo", function()
    it("raises a Lua error when the value is missing", function()
      assertArgError(function() setModuleInfo(moduleName, "version") end, "setModuleInfo: bad argument #3 type")
    end)

    it("round-trips a value through getModuleInfo", function()
      defer(function() setModuleInfo(moduleName, "version", "3.1") end)

      assert.is_true(setModuleInfo(moduleName, "version", "8.8"))
      assert.equals("8.8", getModuleInfo(moduleName, "version"))
      assert.equals("8.8", getModuleInfo(moduleName).version)
    end)

    it("returns nil+msg for a module that is not installed", function()
      local ghost = "mudlet-spec-not-installed"
      local ok, err = setModuleInfo(ghost, "title", "I am not here")
      assert.is_nil(ok)
      assert.is_true(contains(err, "'" .. ghost .. "' not found"), tostring(err))
      assert.same({}, getModuleInfo(ghost), "the details were filed for a module that is not installed")
    end)

    it("returns nil+msg for the name the module is installed under", function()
      local ok, err = setModuleInfo(moduleName, "mpackage", "mudlet-spec-renamed")
      assert.is_nil(ok)
      assert.is_true(contains(err, "cannot be changed"), tostring(err))
      assert.equals(moduleName, getModuleInfo(moduleName, "mpackage"))
      assert.is_true(moduleInstalled(moduleName))
    end)

    it("accepts the name the module is installed under for a module with no config.lua", function()
      local name = "mudlet-spec-noconfig"
      withFixtureModule(name)
      assert.is_true(setModuleInfo(name, "mpackage", name))
      assert.equals(name, getModuleInfo(name, "mpackage"))
    end)

    it("accepts the name the module is installed under in place of the one its config.lua wrote", function()
      local name = "mudlet-spec-dotted"
      withFixtureModule(name)
      assert.equals(name .. ".xml", getModuleInfo(name, "mpackage"), "SETUP: the fixture's config.lua no longer writes a name the install trims")
      assert.is_true(setModuleInfo(name, "mpackage", name))
      assert.equals(name, getModuleInfo(name, "mpackage"))
    end)

    it("lets a module's own script describe it while the module is being read in", function()
      local name = "mudlet-spec-describesitselfmodule"
      local xml = scratchDirectory .. "/" .. name .. ".xml"
      defer(function()
        removeFixtureModule(name)
        os.remove(xml)
        lfs.rmdir(scratchDirectory)
      end)
      lfs.mkdir(scratchDirectory)
      writePackageXml(xml, '<ScriptPackage><Script isActive="yes" isFolder="no"><name>' .. name .. ' script</name><packageName></packageName>'
                           .. '<script>setModuleInfo("' .. name .. '", "spec-set-by-itself", "yes")</script><eventHandlerList /></Script></ScriptPackage>')

      installAndConfirm(installModule, xml, function() return moduleInstalled(name) end, "the module " .. name)

      assert.equals("yes", getModuleInfo(name, "spec-set-by-itself"))
    end)
  end)

  describe("Tests the functionality of getModulePath", function()
    it("returns the file the module was installed from", function()
      assert.equals(modulePath, getModulePath(moduleName))
    end)
  end)

  describe("Tests the functionality of getModulePriority", function()
    -- Runs before setModulePriority's specs on purpose: a priority outlives the
    -- module it was set on (Host::uninstallPackage() leaves mModulePriorities
    -- alone), so once one has been set for this module the default this spec is
    -- about can never be observed again.
    it("reports the default priority of a freshly installed module", function()
      -- Installing a module seeds no priority for it, so this is the default the
      -- module manager displays and the profile exporter writes out, rather than
      -- the "module doesn't exist" that reading the priority map as an existence
      -- check used to answer here.
      assert.equals(0, getModulePriority(moduleName))
    end)

    it("returns nil+msg for a module that is not installed", function()
      local ok, err = getModulePriority("mudlet-spec-never-installed")
      assert.is_nil(ok)
      assert.is_true(contains(err, "module doesn't exist"), tostring(err))
    end)
  end)

  describe("Tests the functionality of setModulePriority", function()
    it("raises a Lua error when the priority is missing", function()
      assertArgError(function() setModulePriority(moduleName) end, "setModulePriority: bad argument #2 type")
    end)

    it("returns nil+msg for a module that is not installed", function()
      local ok, err = setModulePriority("mudlet-spec-never-installed", 3)
      assert.is_nil(ok)
      assert.is_true(contains(err, "module doesn't exist"), tostring(err))
    end)

    it("returns no values and is read back by getModulePriority", function()
      assert.equals(0, select('#', setModulePriority(moduleName, 7)))
      assert.equals(7, getModulePriority(moduleName))
      setModulePriority(moduleName, -2)
      assert.equals(-2, getModulePriority(moduleName))
    end)
  end)

  describe("Tests the functionality of enableModuleSync", function()
    it("raises a Lua error when called with no arguments", function()
      assertArgError(function() enableModuleSync() end, "enableModuleSync: bad argument #1 type")
    end)

    it("returns nil+msg for an empty module name", function()
      local ok, err = enableModuleSync("")
      assert.is_nil(ok)
      assert.is_true(contains(err, "module name cannot be an empty string"), tostring(err))
    end)

    it("returns nil+msg for a module that is not installed", function()
      local ok, err = enableModuleSync("mudlet-spec-never-installed")
      assert.is_nil(ok)
      assert.is_true(contains(err, "not found"), tostring(err))
    end)

    it("turns syncing on for an installed module", function()
      -- leave the module unsynced: a profile save rewrites a synced module's
      -- own .mpackage, and the fixture copy is thrown away when this block ends
      defer(function() disableModuleSync(moduleName) end)
      assert.is_false(getModuleSync(moduleName))

      assert.is_true(enableModuleSync(moduleName))
      assert.is_true(getModuleSync(moduleName))
    end)
  end)

  describe("Tests the functionality of disableModuleSync", function()
    it("returns nil+msg for a module that is not installed", function()
      local ok, err = disableModuleSync("mudlet-spec-never-installed")
      assert.is_nil(ok)
      assert.is_true(contains(err, "not found"), tostring(err))
    end)

    it("turns syncing back off", function()
      defer(function() disableModuleSync(moduleName) end)
      assert.is_true(enableModuleSync(moduleName))

      assert.is_true(disableModuleSync(moduleName))
      assert.is_false(getModuleSync(moduleName))
    end)
  end)

  describe("Tests the functionality of getModuleSync", function()
    it("raises a Lua error when called with no arguments", function()
      assertArgError(function() getModuleSync() end, "getModuleSync: bad argument #1 type")
    end)

    it("returns nil+msg for a module that is not installed", function()
      local ok, err = getModuleSync("mudlet-spec-never-installed")
      assert.is_nil(ok)
      assert.is_true(contains(err, "not found"), tostring(err))
    end)

    it("is false for a module that nobody has turned syncing on for", function()
      assert.is_false(getModuleSync(moduleName))
    end)
  end)

  -- A synced module is the only thing that makes a profile save do any module
  -- work at all: with none installed the save's module list comes out empty and
  -- the background write returns at its first line. The write itself and
  -- everything it touches - the module documents, the backup, the archive
  -- rewrite - therefore go unseen by the sanitizers this suite runs under
  -- unless a spec puts a synced module in the profile first.
  describe("Tests saving a profile that has a module to write", function()
    it("writes the synced module out again", function()
      -- rewriting this module's own .mpackage is only safe because
      -- installFixtureModule() installed a scratch copy, not the committed one
      defer(function() disableModuleSync(moduleName) end)
      assert.is_true(enableModuleSync(moduleName))
      assert.is_true(waitForProfileSaveToPass(), "a profile save was still running")

      -- taking the unpacked XML away is what makes "the save wrote the module
      -- out" a plain yes or no rather than a guess about file timestamps
      local moduleXml = getMudletHomeDir() .. "/" .. moduleName .. "/" .. moduleName .. ".xml"
      os.remove(moduleXml)
      assert.is_nil(lfs.attributes(moduleXml), "the module's unpacked XML could not be cleared")

      assert.is_true(saveProfile())
      assert.is_true(waitUntil(function() return lfs.attributes(moduleXml) ~= nil end, 10000), "the profile save never wrote the synced module out")
      assert.is_true(waitForProfileSaveToPass(), "a profile save was still running")

      -- a file that merely exists could be an empty or half-written one
      local written = io.open(moduleXml, "rb")
      assert.is_not_nil(written, "the module's XML could not be read back")
      local contents = written:read("*a")
      written:close()
      assert.is_true(contains(contents, "<MudletPackage"), "the module's XML was written without a package in it")
    end)

    -- A module whose XML stopped part-way through is running the items that got
    -- in before the break but never reached the mark that says it loaded, so the
    -- profile holds only part of it - saving that over the module's own file
    -- would destroy the rest.
    it("skips a module whose XML never loaded, while writing one that did (#8696)", function()
      local partial = "mudlet-spec-partialxml"
      withFixtureModule(partial)
      assert.equals(1, exists(partial .. " alias", "alias"), "the fixture no longer imports items before its XML breaks")
      defer(function() disableModuleSync(moduleName) end)
      defer(function() disableModuleSync(partial) end)
      assert.is_true(enableModuleSync(moduleName))
      assert.is_true(enableModuleSync(partial))
      assert.is_true(waitForProfileSaveToPass(), "a profile save was still running")

      local loadedXml = getMudletHomeDir() .. "/" .. moduleName .. "/" .. moduleName .. ".xml"
      local brokenXml = getMudletHomeDir() .. "/" .. partial .. "/" .. partial .. ".xml"
      assert.is_not_nil(lfs.attributes(brokenXml), "the broken module's XML was not where the save would have written it")
      os.remove(loadedXml)
      os.remove(brokenXml)
      assert.is_nil(lfs.attributes(loadedXml), "the loaded module's unpacked XML could not be cleared")
      assert.is_nil(lfs.attributes(brokenXml), "the broken module's unpacked XML could not be cleared")

      assert.is_true(saveProfile())
      assert.is_true(waitUntil(function() return lfs.attributes(loadedXml) ~= nil end, 10000),
                     "the profile save never wrote out the module that did load")
      assert.is_true(waitForProfileSaveToPass(), "a profile save was still running")

      assert.is_nil(lfs.attributes(brokenXml), "the profile save wrote over a module whose XML had never loaded")
    end)
  end)
end)

-- From format 1.001 on a control character in a script is stored as U+FFFC
-- followed by the matching control picture, and XMLimport only runs its
-- decoding scans over a script that holds a U+FFFC at all.
describe("Tests installing a package whose scripts hold encoded control characters", function()
  local name = "mudlet-spec-control-chars"
  local xml = getMudletHomeDir() .. "/" .. name .. ".xml"
  local encoded = "\239\191\188\226\144\129" -- U+FFFC U+2401: how \1 is stored
  local bare = "\226\144\129" -- U+2401 on its own

  setup(function()
    local file = io.open(xml, "wb")
    assert.is_not_nil(file, "could not write " .. xml)
    file:write(table.concat({
      '<?xml version="1.0" encoding="UTF-8"?>',
      '<!DOCTYPE MudletPackage>',
      '<MudletPackage version="1.001">',
      '<ScriptPackage>',
      '<Script isActive="yes" isFolder="no"><name>mudletSpecEncodedControl</name><packageName></packageName>',
      '<script>mudletSpecEncodedControl = "' .. encoded .. '"</script><eventHandlerList/></Script>',
      '<Script isActive="yes" isFolder="no"><name>mudletSpecBareControlPicture</name><packageName></packageName>',
      '<script>mudletSpecBareControlPicture = "' .. bare .. '"</script><eventHandlerList/></Script>',
      '</ScriptPackage>',
      '</MudletPackage>',
    }, "\n"))
    file:close()
    installAndConfirm(installPackage, xml, function() return packageInstalled(name) end, "the package " .. name)
  end)

  teardown(function()
    removeFixturePackage(name)
    os.remove(xml)
  end)

  it("decodes a U+FFFC followed by a control picture back into the control character", function()
    assert.equals('mudletSpecEncodedControl = "\1"', getScript("mudletSpecEncodedControl"))
  end)

  it("leaves a control picture with no U+FFFC before it as it is", function()
    assert.equals('mudletSpecBareControlPicture = "' .. bare .. '"', getScript("mudletSpecBareControlPicture"))
  end)
end)

describe("Tests the functionality of reloadModule", function()
  it("raises a Lua error when called with no arguments", function()
    assertArgError(function() reloadModule() end, "reloadModule: bad argument #1 type")
  end)

  it("returns nil and a message, and does nothing, for a module that is not installed", function()
    local ok, err = reloadModule("mudlet-spec-never-installed")
    assert.is_nil(ok)
    assert.equals("module doesn't exist", err)
    assert.is_false(moduleInstalled("mudlet-spec-never-installed"))
  end)

  describe("with the fixture module installed", function()
    local modulePath
    setup(function()
      modulePath = installFixtureModule(moduleName)
    end)
    teardown(function()
      removeFixtureModule(moduleName)
    end)

    it("runs the module's scripts again", function()
      local runsBefore = mudletSpecModuleRuns

      reloadModuleUntil(moduleName, function() return mudletSpecModuleRuns > runsBefore end)

      assert.is_true(moduleInstalled(moduleName))
      assert.equals(1, exists(moduleName .. " alias", "alias"))
    end)

    it("returns true for a reload it carries out", function()
      assert.is_true(waitForProfileSaveToPass(), "a profile save was still running, so the reload would be postponed")
      local runsBefore = mudletSpecModuleRuns
      assert.is_true(reloadModule(moduleName))
      assert.is_true(mudletSpecModuleRuns > runsBefore, "the reload answered true without being carried out")
    end)

    -- The reload takes the module apart before reading its file back in, so a
    -- file that has gone would leave the module listed with nothing in it. The
    -- reason goes back to the script rather than onto the console.
    it("keeps the module's items and returns why when its file cannot be read", function()
      local awayPath = modulePath .. ".away"
      assert.is_true(os.rename(modulePath, awayPath))
      defer(function() os.rename(awayPath, modulePath) end)
      assert.is_true(waitForProfileSaveToPass(), "a profile save was still running, so the reload would be postponed")
      local mark = getLastLineNumber("main")

      local ok, err = reloadModule(moduleName)

      assert.is_nil(ok)
      assert.is_true(contains(err, "cannot be read"), tostring(err))
      assert.is_true(moduleInstalled(moduleName))
      assert.equals(1, exists(moduleName .. " alias", "alias"), "the module was emptied by a reload that could not read its file")
      assert.is_false(containsWrapped(textFrom(mark), moduleName), textFrom(mark))
    end)

    -- A reload asked for during a save is put off until it has finished, and the
    -- answer given now is all the script will ever hear.
    it("returns why straight away when its file cannot be read while a save is running", function()
      local awayPath = modulePath .. ".away"
      assert.is_true(os.rename(modulePath, awayPath))
      defer(function() os.rename(awayPath, modulePath) end)
      assert.is_true(waitForProfileSaveToPass(), "a profile save was still running")
      assert.is_true(saveProfile())

      local ok, err = reloadModule(moduleName)

      assert.is_nil(ok)
      assert.is_true(contains(err, "cannot be read"), tostring(err))
      assert.is_true(waitForProfileSaveToPass(), "the profile save never finished")
      assert.equals(1, exists(moduleName .. " alias", "alias"), "the module was emptied by a reload that could not read its file")
    end)

    -- Puts the module's own archive back and reloads it, for the specs that
    -- follow, which share it.
    local function restoreTheModule(backupPath)
      copyFile(backupPath, modulePath)
      os.remove(backupPath)
      reloadModuleUntil(moduleName, function() return exists(moduleName .. " alias", "alias") == 1 and getModuleInfo(moduleName, "title") == "Module fixture for Package_spec.lua" end)
    end

    it("returns why when the module could not be read back in after it was taken apart", function()
      local backupPath = modulePath .. ".backup"
      copyFile(modulePath, backupPath)
      defer(function() restoreTheModule(backupPath) end)
      copyFile(fixtureDirectory .. "/mudlet-spec-notazip.mpackage", modulePath)
      assert.is_true(waitForProfileSaveToPass(), "a profile save was still running, so the reload would be postponed")

      local ok, err = reloadModule(moduleName)

      assert.is_nil(ok)
      assert.is_true(contains(err, "could not unzip package"), tostring(err))
      assert.is_true(contains(err, "now empty"), "the reason did not say the module lost its items: " .. tostring(err))
    end)

    -- A reload asked for during a save is carried out once the save is done, and
    -- by then the script has its answer, so a failure is only reported on the
    -- console. A module whose XML stopped part-way is not counted as loaded but
    -- still has the items read before that, which the failed reload takes away.
    it("says so on the console when a reload put off by a save fails afterwards", function()
      local backupPath = modulePath .. ".backup"
      copyFile(modulePath, backupPath)
      defer(function() restoreTheModule(backupPath) end)
      copyFile(fixtureDirectory .. "/mudlet-spec-badmodule.mpackage", modulePath)
      assert.is_true(waitForProfileSaveToPass(), "a profile save was still running, so the reload would be postponed")
      assert.is_nil(reloadModule(moduleName), "SETUP: the module's XML was read in after all")
      assert.equals(1, exists(moduleName .. " alias", "alias"), "SETUP: the module did not load part-way")
      copyFile(fixtureDirectory .. "/mudlet-spec-notazip.mpackage", modulePath)
      assert.is_true(waitForProfileSaveToPass(), "a profile save was still running")
      local mark = getLastLineNumber("main")
      assert.is_true(saveProfile())

      assert.is_true(reloadModule(moduleName), "the reload was not put off until the save had finished")

      assert.is_true(waitForProfileSaveToPass(), "the profile save never finished")
      pumpEvents(200)
      assert.is_true(containsWrapped(textFrom(mark), 'Module "' .. moduleName .. '" could not be reloaded: could not unzip package, so the module is now empty'), textFrom(mark))
    end)

    it("returns why when the module's XML could not be imported", function()
      local backupPath = modulePath .. ".backup"
      copyFile(modulePath, backupPath)
      defer(function() restoreTheModule(backupPath) end)
      copyFile(fixtureDirectory .. "/mudlet-spec-badmodule.mpackage", modulePath)
      assert.is_true(waitForProfileSaveToPass(), "a profile save was still running, so the reload would be postponed")

      local ok, err = reloadModule(moduleName)

      assert.is_nil(ok)
      assert.is_true(contains(err, "could not be loaded"), tostring(err))
    end)

    it("re-reads the module's info from its config.lua", function()
      setModuleInfo(moduleName, "title", "changed by the spec")
      assert.equals("changed by the spec", getModuleInfo(moduleName, "title"))

      reloadModuleUntil(moduleName, function()
        return getModuleInfo(moduleName, "title") == "Module fixture for Package_spec.lua"
      end)
    end)

    it("keeps the module's priority and sync setting", function()
      defer(function() disableModuleSync(moduleName) end)
      setModulePriority(moduleName, 4)
      assert.is_true(enableModuleSync(moduleName))
      local runsBefore = mudletSpecModuleRuns

      reloadModuleUntil(moduleName, function() return mudletSpecModuleRuns > runsBefore end)

      assert.equals(4, getModulePriority(moduleName))
      assert.is_true(getModuleSync(moduleName))
    end)
  end)

  -- installModule() hands back what the module's scripts got wrong alongside its
  -- true, and a reload of the same archive has the same to tell.
  it("returns true and what went wrong for a module whose scripts do not work", function()
    local brokenModule = "mudlet-spec-brokenscripts"
    withFixtureModule(brokenModule)
    assert.is_true(waitForProfileSaveToPass(), "a profile save was still running, so the reload would be postponed")

    local ok, err = reloadModule(brokenModule)

    assert.is_true(ok)
    assert.is_true(contains(err, "mudlet-spec-brokenscripts first"), tostring(err))
  end)

  -- The script was answered before a reload put off by a save is carried out, so
  -- what its scripts got wrong can only go on the console.
  it("says on the console what went wrong in a module whose reload was put off by a save", function()
    local brokenModule = "mudlet-spec-brokenscripts"
    withFixtureModule(brokenModule)
    assert.is_true(waitForProfileSaveToPass(), "a profile save was still running")
    local mark = getLastLineNumber("main")
    assert.is_true(saveProfile())

    assert.is_true(reloadModule(brokenModule), "the reload was not put off until the save had finished")

    assert.is_true(waitForProfileSaveToPass(), "the profile save never finished")
    pumpEvents(200)
    assert.is_true(containsWrapped(textFrom(mark), 'Module "' .. brokenModule .. '" was reloaded, but parts of it are not working'), textFrom(mark))
    assert.is_true(containsWrapped(textFrom(mark), "mudlet-spec-brokenscripts first"), textFrom(mark))
  end)
end)

-- Runs once the block above has uninstalled the module it shares, which is what
-- this is about - it installs nothing of its own.
describe("Tests reading the priority of a module that has been uninstalled", function()
  it("stops answering for it, even though the priority it was given is remembered", function()
    assert.is_false(moduleInstalled(moduleName), "the module accessor specs left their module installed")
    -- Uninstalling leaves the module's entry in the priority map behind, so
    -- reading that map is not a way to tell whether the module is there.
    local ok, err = getModulePriority(moduleName)
    assert.is_nil(ok)
    assert.is_true(contains(err, "module doesn't exist"), tostring(err))
  end)
end)

describe("Tests a package that uninstalls itself", function()
  -- Regression #9557: a package whose event handler uninstalls its own package
  -- used to free the TScript objects that Host::raiseEvent() was still
  -- iterating over. Package auto-updaters do exactly this.
  it("survives a package uninstalling itself from its own event handler", function()
    defer(function()
      removeFixturePackage("mudlet-spec-selfuninstall")
      mudletSpecSelfUninstallHandler = nil
      mudletSpecSelfUninstallSecondHandler = nil
      mudletSpecSelfUninstallRan = nil
      mudletSpecSelfUninstallSecondRan = nil
    end)
    installFixturePackage("mudlet-spec-selfuninstall")
    assert.equals(1, exists("mudletSpecSelfUninstallHandler", "script"))

    -- the handler's uninstallPackage() can be refused by a save that outlasts
    -- its wait, so raise until the package is really gone
    assert.is_true(waitUntil(function()
      mudletSpecSelfUninstallRan = nil
      mudletSpecSelfUninstallSecondRan = nil
      raiseEvent("mudletSpecSelfUninstall")
      return not packageInstalled("mudlet-spec-selfuninstall")
    end, 5000), "the package did not uninstall itself")

    assert.is_true(mudletSpecSelfUninstallRan, "the package's own handler did not run")
    -- the package's second handler for this event is the one the pre-fix code
    -- would have called through a freed script; whether it is reached at all
    -- depends on where in the dispatch the uninstall landed, so what is checked
    -- here is that both scripts are gone afterwards and nothing crashed
    assert.equals(0, exists("mudletSpecSelfUninstallHandler", "script"))
    assert.equals(0, exists("mudletSpecSelfUninstallSecondHandler", "script"))
    -- raising the event again must not reach the removed scripts
    raiseEvent("mudletSpecSelfUninstall")
    pumpEvents(100)
    assert.is_false(packageInstalled("mudlet-spec-selfuninstall"))
  end)
end)

-- Regression #10739: what a package uninstalls mid-pass is only queued, and
-- exists()/findItems() must not count it - nor must that hide which package the
-- code still running belongs to.
describe("Tests what a package that uninstalls itself mid-pass can still see", function()
  local function triggerXml(name, pattern, code)
    return table.concat({
      '<Trigger isActive="yes" isFolder="no" isTempTrigger="no" isMultiline="no" isPerlSlashGOption="no"',
      '         isColorizerTrigger="no" isFilterTrigger="no" isSoundTrigger="no" isColorTrigger="no">',
      "<name>" .. name .. "</name>",
      "<script>" .. code .. "</script>",
      "<triggerType>0</triggerType><conditonLineDelta>0</conditonLineDelta><mStayOpen>0</mStayOpen>",
      "<mCommand></mCommand><packageName></packageName>",
      "<regexCodeList><string>" .. pattern .. "</string></regexCodeList>",
      "<regexCodePropertyList><integer>0</integer></regexCodePropertyList>",
      "</Trigger>"}, "\n")
  end

  local function scriptXml(name, code, eventName)
    return '<Script isActive="yes" isFolder="no"><name>' .. name .. '</name><packageName></packageName>'
      .. "<script>" .. code .. "</script><eventHandlerList>"
      .. (eventName and ("<string>" .. eventName .. "</string>") or "") .. "</eventHandlerList></Script>"
  end

  local function withScratchPackage(name, body)
    lfs.mkdir(scratchDirectory)
    local path = scratchDirectory .. "/" .. name .. ".xml"
    writePackageXml(path, body)
    defer(function()
      removeFixturePackage(name)
      os.remove(path)
      lfs.rmdir(scratchDirectory)
    end)
    installAndConfirm(installPackage, path, function() return packageInstalled(name) end, "the package " .. name)
    return path
  end

  it("stops counting its own trigger once its trigger has asked for the uninstall", function()
    local name = "mudlet-spec-midpass-trigger"
    local trigger = name .. " trigger"
    local path = withScratchPackage(name, table.concat({
      "<TriggerPackage>",
      triggerXml(trigger, "mudlet_spec_midpass_fire", table.concat({
        -- not the trigger's main chunk, so addCommand() has to look the chunk's owner up
        'local function late() return addCommand{name = "mudlet-spec midpass command", menuPath = "MudletSpec"} end',
        'mudletSpecMidpassRemoved = uninstallPackage("' .. name .. '")',
        'if mudletSpecMidpassRemoved then',
        '  mudletSpecMidpassSeen = {exists("' .. trigger .. '", "trigger"), #findItems("' .. trigger .. '", "trigger"), isActive("' .. trigger .. '", "trigger")}',
        '  mudletSpecMidpassCommand = late()',
        'end'}, "\n")),
      "</TriggerPackage>",
    }, "\n"))
    defer(function()
      if type(_G.mudletSpecMidpassCommand) == "number" then
        removeCommand(_G.mudletSpecMidpassCommand)
      end
      _G.mudletSpecMidpassRemoved, _G.mudletSpecMidpassSeen, _G.mudletSpecMidpassCommand = nil, nil, nil
    end)

    -- the uninstall can be refused by a profile save that outlasts its wait, so fire until it takes
    assert.is_true(waitUntil(function()
      assert.is_true(waitForProfileSaveToPass(), "a profile save was still running after 5s")
      feedTriggers("\nmudlet_spec_midpass_fire\n")
      return _G.mudletSpecMidpassRemoved == true
    end, 8000), "the package's trigger could not uninstall it")
    assert.are.same({0, 0, 0}, _G.mudletSpecMidpassSeen, "exists, findItems and isActive for the trigger queued for removal")
    assert.is_number(_G.mudletSpecMidpassCommand, "the package's code could not place its command")

    -- the command still belongs to the package, so the package's next uninstall takes it
    installAndConfirm(installPackage, path, function() return packageInstalled(name) end, "the package " .. name .. ", again")
    removeFixturePackage(name)
    assert.is_false(removeCommand(_G.mudletSpecMidpassCommand), "the command was not filed under the package whose code placed it")
  end)

  it("stops counting its own script once its event handler has asked for the uninstall", function()
    local name = "mudlet-spec-midpass-script"
    local handler = "mudletSpecMidpassHandler"
    withScratchPackage(name, table.concat({
      "<ScriptPackage>",
      scriptXml(handler, table.concat({
        "function " .. handler .. "()",
        '  mudletSpecMidpassRemoved = uninstallPackage("' .. name .. '")',
        '  if mudletSpecMidpassRemoved then',
        '    mudletSpecMidpassSeen = {exists("' .. handler .. '", "script"), #findItems("' .. handler .. '", "script"), isActive("' .. handler .. '", "script")}',
        '  end',
        "end"}, "\n"), "mudletSpecMidpassEvent"),
      "</ScriptPackage>",
    }, "\n"))
    defer(function()
      _G.mudletSpecMidpassRemoved, _G.mudletSpecMidpassSeen = nil, nil
      _G[handler] = nil
    end)

    assert.is_true(waitUntil(function()
      assert.is_true(waitForProfileSaveToPass(), "a profile save was still running after 5s")
      raiseEvent("mudletSpecMidpassEvent")
      return _G.mudletSpecMidpassRemoved == true
    end, 8000), "the package's handler could not uninstall it")
    assert.are.same({0, 0, 0}, _G.mudletSpecMidpassSeen, "exists, findItems and isActive for the script queued for removal")
  end)

  it("stops counting its own alias and timer once its alias has asked for the uninstall", function()
    local name = "mudlet-spec-midpass-alias"
    local alias, timer = "mudlet-spec midpass alias", "mudlet-spec midpass timer"
    local function seen(item, itemType)
      return ('exists("%s", "%s"), #findItems("%s", "%s"), isActive("%s", "%s")'):format(item, itemType, item, itemType, item, itemType)
    end
    -- only an uninstall from within the unit's own pass is deferred, so the alias asks for it
    withScratchPackage(name, table.concat({
      '<AliasPackage><Alias isActive="yes" isFolder="no"><name>' .. alias .. '</name><packageName></packageName>',
      "<script>" .. table.concat({
        'mudletSpecMidpassRemoved = uninstallPackage("' .. name .. '")',
        'if mudletSpecMidpassRemoved then',
        '  mudletSpecMidpassSeen = {' .. seen(alias, "alias") .. ', ' .. seen(timer, "timer") .. '}',
        'end'}, "\n") .. "</script>",
      "<command></command><regex>^mudlet_spec_midpass_alias$</regex></Alias></AliasPackage>",
      '<TimerPackage><Timer isActive="yes" isFolder="no" isTempTimer="no" isOffsetTimer="no"><name>' .. timer .. '</name>',
      "<packageName></packageName><script></script><command></command><time>00:10:00.000</time></Timer></TimerPackage>",
    }, "\n"))
    defer(function()
      _G.mudletSpecMidpassRemoved, _G.mudletSpecMidpassSeen = nil, nil
    end)
    assert.are.same({1, 1, 1, 1}, {exists(alias, "alias"), #findItems(alias, "alias"), exists(timer, "timer"), #findItems(timer, "timer")},
      "the package's alias and timer before the uninstall")

    assert.is_true(waitUntil(function()
      assert.is_true(waitForProfileSaveToPass(), "a profile save was still running after 5s")
      expandAlias("mudlet_spec_midpass_alias", false)
      return _G.mudletSpecMidpassRemoved == true
    end, 8000), "the package's alias could not uninstall it")
    assert.are.same({0, 0, 0, 0, 0, 0}, _G.mudletSpecMidpassSeen, "exists, findItems and isActive for the alias and timer queued for removal")
  end)

  it("does not kill a temporary trigger group its package has just queued for removal", function()
    local name = "mudlet-spec-midpass-tempgroup"
    local group = "mudlet-spec midpass temporary group"
    local child = triggerXml("mudlet-spec midpass child", "^mudlet_spec_midpass_never$", "")
    withScratchPackage(name, table.concat({
      "<TriggerPackage>",
      -- a package may carry a temporary trigger, and this one has a child for doCleanup() to free with it
      (triggerXml(group, "", ""):gsub('isTempTrigger="no"', 'isTempTrigger="yes"'):gsub('isFolder="no"', 'isFolder="yes"')
        :gsub("</Trigger>$", child .. "\n</Trigger>")),
      triggerXml("mudlet-spec midpass killer", "mudlet_spec_midpass_kill", table.concat({
        'mudletSpecMidpassRemoved = uninstallPackage("' .. name .. '")',
        'if mudletSpecMidpassRemoved then mudletSpecMidpassSeen = killTrigger("' .. group .. '") end'}, "\n")),
      "</TriggerPackage>",
    }, "\n"))
    defer(function()
      _G.mudletSpecMidpassRemoved, _G.mudletSpecMidpassSeen = nil, nil
    end)
    assert.are.equal(1, exists("mudlet-spec midpass child", "trigger"), "the group's child before the uninstall")

    assert.is_true(waitUntil(function()
      assert.is_true(waitForProfileSaveToPass(), "a profile save was still running after 5s")
      feedTriggers("\nmudlet_spec_midpass_kill\n")
      return _G.mudletSpecMidpassRemoved == true
    end, 8000), "the package's trigger could not uninstall it")
    assert.is_false(_G.mudletSpecMidpassSeen, "the uninstall has already taken the group, so killing it achieves nothing")
    -- the line runs the cleanup that frees the group and its child
    feedTriggers("\nmudlet_spec_midpass_after\n")
    assert.are.equal(0, exists(group, "trigger"))
    assert.are.equal(0, exists("mudlet-spec midpass child", "trigger"))
  end)
end)

describe("Tests a package that uninstalls itself while it is being installed", function()
  -- Regression #10867: a package's own scripts run while the install is still
  -- reading the package in, so an uninstallPackage() from one of them took away
  -- the folder items the importer was still holding and Mudlet died with a
  -- segmentation fault before installPackage() ever returned. One-shot
  -- installer packages - the ones that do their job once and then take
  -- themselves away again - do exactly this.
  local selfRemovePackage = "mudlet-spec-selfremove"
  local selfRemoveModule = "mudlet-spec-selfremovemodule"
  local removeOtherPackage = "mudlet-spec-removeother"

  -- One list for all of a name's events rather than the file's own
  -- collectEventsForSpec(), which keeps a list per event name: what is being
  -- pinned here is the order they arrive in relative to each other.
  local function recordEventsInto(seen, forName, eventNames)
    for _, eventName in ipairs(eventNames) do
      local handler = registerAnonymousEventHandler(eventName, function(_, name)
        if name == forName then
          seen[#seen + 1] = eventName
        end
      end)
      defer(function() killAnonymousEventHandler(handler) end)
    end
  end

  it("stays up, finishes the install, and is gone again afterwards", function()
    defer(function()
      removeFixturePackage(selfRemovePackage)
      mudletSpecSelfRemoveRan = nil
      mudletSpecSelfRemoveResult = nil
    end)

    -- twice over: the second round begins with the removal the first one asked
    -- for already carried out, so a request left behind by round one - which
    -- would swallow round two's identical one, the same request never being
    -- queued twice - shows up as a package that stays installed for good
    for _ = 1, 2 do
      local eventsSeen = {}
      recordEventsInto(eventsSeen, selfRemovePackage,
                       {"sysInstall", "sysInstallPackage", "sysUninstall", "sysUninstallPackage", "sysUninstallModule"})

      -- installAndConfirm() does nothing at all if the package is already
      -- listed, which would leave the assertions below reading globals some
      -- earlier install set
      assert.is_false(packageInstalled(selfRemovePackage), "the fixture package was already installed")
      mudletSpecSelfRemoveRan = nil
      mudletSpecSelfRemoveResult = nil

      installFixturePackage(selfRemovePackage)

      -- it is still installed the moment the install returns: the removal it
      -- asked for is held over, not carried out part-way through the import
      assert.is_true(packageInstalled(selfRemovePackage), "the package was taken away while it was still being read in")
      assert.is_true(mudletSpecSelfRemoveRan, "the package's install-time script did not run")
      assert.is_true(mudletSpecSelfRemoveResult, "uninstallPackage() refused the package its own removal")
      -- the key is read in after the script that asks for the removal, so it is
      -- the item that a removal carried out mid-import would orphan: it belongs
      -- to a package that is still installed
      assert.equals(1, exists(selfRemovePackage .. " key", "keybind"), "the item read in after the removal was asked for is missing")
      assert.equals(1, exists(selfRemovePackage .. " alias", "alias"))
      -- and the master folders the importer is still holding - the objects the
      -- crash was about - are all there
      for _, kind in ipairs({"alias", "keybind", "script"}) do
        assert.equals(1, exists(selfRemovePackage, kind), "the package's " .. kind .. " master folder went away mid-import")
      end

      -- the removal waits for the install that was running it to finish, and
      -- then for the profile save that install started, so it lands an event
      -- loop pass or more later rather than part-way through the import
      assert.is_true(waitUntil(function() return not packageInstalled(selfRemovePackage) end, 5000),
                     "the package that uninstalled itself is still installed")
      -- the install did happen, so it is announced - and the removal that came
      -- of it is announced after that, not before. The detailed events are here
      -- too: the kind of removal that was asked for has to travel with it, and
      -- it is what decides which of them is raised
      assert.same({"sysInstall", "sysInstallPackage", "sysUninstall", "sysUninstallPackage"}, eventsSeen)
      -- and it is gone completely rather than half installed: its own items, the
      -- one read in after the removal was asked for, every master folder, and
      -- its folder in the profile
      assert.equals(0, exists(selfRemovePackage .. " alias", "alias"))
      assert.equals(0, exists(selfRemovePackage .. " key", "keybind"))
      assert.equals(0, exists("mudletSpecSelfRemoveScript", "script"))
      for _, kind in ipairs({"trigger", "timer", "alias", "button", "keybind", "script"}) do
        assert.equals(0, exists(selfRemovePackage, kind), "the package's " .. kind .. " master folder was left behind")
      end
      assert.is_false(fileExists(getMudletHomeDir() .. "/" .. selfRemovePackage), "the package's folder was left in the profile")
    end
  end)

  it("still takes a different package away there and then", function()
    -- only the package being read in is held over. An install script that
    -- removes some *other* package - what an updater does - must have it gone by
    -- the time the call returns, so nothing is answered "yes" for a removal that
    -- has not happened.
    withFixturePackage(minimalPackage)
    assert.is_true(packageInstalled(minimalPackage))
    defer(function()
      removeFixturePackage(removeOtherPackage)
      mudletSpecRemoveOtherResult = nil
    end)
    mudletSpecRemoveOtherResult = nil

    installFixturePackage(removeOtherPackage)

    -- nothing is pumped in between, which is what makes "there and then" the
    -- thing being tested
    assert.is_true(mudletSpecRemoveOtherResult, "uninstallPackage() would not take the other package away")
    assert.is_false(packageInstalled(minimalPackage), "the removal of a different package was held over too")
    assert.equals(0, exists(minimalPackage .. " alias", "alias"))
  end)

  it("does the same for a module that removes itself as it installs", function()
    -- a module takes a different path through the same code: it is listed
    -- before its XML is read rather than after, the install saves the profile
    -- only for a package so the removal has no save to wait out, and
    -- uninstallModule() asks for a kind of removal of its own, with its own
    -- detailed event.
    local eventsSeen = {}
    recordEventsInto(eventsSeen, selfRemoveModule,
                     {"sysInstall", "sysUninstall", "sysUninstallPackage", "sysUninstallModule", "sysLuaUninstallModule"})
    defer(function()
      removeFixtureModule(selfRemoveModule)
      mudletSpecSelfRemoveModuleRan = nil
      mudletSpecSelfRemoveModuleResult = nil
    end)
    mudletSpecSelfRemoveModuleRan = nil
    mudletSpecSelfRemoveModuleResult = nil

    installFixtureModule(selfRemoveModule)

    assert.is_true(moduleInstalled(selfRemoveModule), "the module was taken away while it was still being read in")
    assert.is_true(mudletSpecSelfRemoveModuleRan, "the module's install-time script did not run")
    assert.is_true(mudletSpecSelfRemoveModuleResult, "uninstallModule() refused the module its own removal")

    assert.is_true(waitUntil(function() return not moduleInstalled(selfRemoveModule) end, 5000),
                   "the module that uninstalled itself is still installed")
    assert.same({"sysInstall", "sysUninstall", "sysLuaUninstallModule"}, eventsSeen)
    assert.equals(0, exists(selfRemoveModule .. " alias", "alias"))
    assert.equals(0, exists("mudletSpecSelfRemoveModuleScript", "script"))
  end)

  it("refuses a module that renamed itself its way back into its own install", function()
    -- The refusal that stops an install-time script installing the package
    -- being read in all over again is asked of the archive's own file name,
    -- which is all there is to go on until config.lua has been read. A module
    -- that renames itself and then asks for *that* name to be reloaded comes
    -- back to the install under a name the first ask never saw: reloadModule()
    -- reinstalls the module from its file, and the file is still called what it
    -- always was. Unless the refusal is asked again once the manifest has
    -- settled the name, the file is imported on top of the copy being read in,
    -- once per round, with a second set of every item each time.
    local reloadArchive = "mudlet-spec-reloadrenamer"
    local reloadModuleName = "mudlet-spec-reloadrenamed"
    defer(function() mudletSpecReloadRenamerRuns = nil end)
    mudletSpecReloadRenamerRuns = nil

    withFixtureModule(reloadModuleName, reloadArchive)

    assert.equals(1, mudletSpecReloadRenamerRuns, "the module's install-time script was run again by its own reload")
    assert.is_true(moduleInstalled(reloadModuleName), "the module that asked to reload itself is not installed")
    -- one round of the recursion is one extra copy of everything in the file
    assert.equals(1, exists(reloadModuleName .. " alias", "alias"), "the module's alias was imported more than once")
    assert.equals(1, exists("mudletSpecReloadRenamerScript", "script"), "the module's script was imported more than once")
    for _, kind in ipairs({"alias", "script"}) do
      assert.equals(1, exists(reloadModuleName, kind), "the module was given a second " .. kind .. " master folder")
    end

    -- and the refusal took nothing away with it: an event loop pass on, the
    -- module is still there, whole
    pumpEvents(300)
    assert.equals(1, mudletSpecReloadRenamerRuns)
    assert.is_true(moduleInstalled(reloadModuleName), "the module was taken away once its install had finished")
    assert.equals(1, exists(reloadModuleName .. " alias", "alias"))
  end)
end)

describe("Tests installing one name as both a package and a module", function()
  -- A package is a copy the profile owns, a module is a link to a file other
  -- profiles may share, and one name could be installed both ways at once. The
  -- item units uninstall by name alone, so removing either half destroyed both
  -- halves' items - which is why the second install of a name is refused rather
  -- than the other half being put back afterwards, something that cannot be done
  -- at all once the file it would be restored from has changed or gone.

  it("refuses to install a module over a package of the same name", function()
    withFixturePackage(moduleName)
    lfs.mkdir(scratchDirectory)
    local path = scratchDirectory .. "/" .. moduleName .. ".mpackage"
    defer(function()
      os.remove(path)
      lfs.rmdir(scratchDirectory)
    end)
    copyFile(fixtureDirectory .. "/" .. moduleName .. ".mpackage", path)

    local reason = installExpectingRefusal(installModule, path)
    assert.is_true(contains(reason, "already installed"), tostring(reason))
    assert.is_false(moduleInstalled(moduleName))
    -- the package standing in the way has to be left exactly as it was
    assert.is_true(packageInstalled(moduleName), "the package that refused the module was removed by the refusal")
    assert.equals(1, exists(moduleName .. " alias", "alias"), "the installed package lost its alias to the refusal")
  end)

  it("refuses to install a package over a module of the same name", function()
    withFixtureModule(moduleName)

    local reason = installExpectingRefusal(installPackage, fixtureDirectory .. "/" .. moduleName .. ".mpackage")
    assert.is_true(contains(reason, "already installed"), tostring(reason))
    assert.is_false(packageInstalled(moduleName))
    assert.is_true(moduleInstalled(moduleName), "the module that refused the package was removed by the refusal")
    assert.equals(1, exists(moduleName .. " alias", "alias"), "the installed module lost its alias to the refusal")
  end)

  -- A module is a link to a file, and that file lives wherever the user keeps
  -- it: a network share, an external disk, a folder something else is syncing.
  -- Whether the path resolves this second says nothing about the module, which
  -- is loaded, listed and running all of its items either way - so the refusal
  -- above has to hold when the file cannot be reached. Answering the question
  -- with the filesystem unlists a live module instead, and its items stay
  -- behind under the name the package then takes, so uninstalling that package
  -- later takes the module's items with it.
  it("refuses a package over a module whose own file has gone missing", function()
    local vanishing = "mudlet-spec-vanished"
    lfs.mkdir(scratchDirectory)
    local moduleFile = scratchDirectory .. "/" .. vanishing .. ".xml"
    local archive = scratchDirectory .. "/" .. vanishing .. ".mpackage"
    defer(function()
      removeFixturePackage(vanishing)
      removeFixtureModule(vanishing)
      os.remove(moduleFile)
      os.remove(archive)
      lfs.rmdir(scratchDirectory)
    end)

    local file = io.open(moduleFile, "w")
    assert.is_not_nil(file, "could not write to " .. moduleFile)
    file:write([[<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE MudletPackage>
<MudletPackage version="1.001">
	<TriggerPackage />
	<TimerPackage />
	<AliasPackage>
		<Alias isActive="yes" isFolder="no">
			<name>mudlet-spec-vanished alias</name>
			<script>echo("mudlet-spec-vanished alias fired\n")</script>
			<command></command>
			<packageName></packageName>
			<regex>^mudlet-spec-vanished$</regex>
		</Alias>
	</AliasPackage>
	<ActionPackage />
	<ScriptPackage />
	<KeyPackage />
	<VariablePackage>
		<HiddenVariables />
	</VariablePackage>
</MudletPackage>
]])
    file:close()

    installAndConfirm(installModule, moduleFile, function() return moduleInstalled(vanishing) end,
                      "the module whose file is about to go")
    assert.equals(1, exists(vanishing .. " alias", "alias"), "the module's alias was never installed")
    -- a module loaded from an XML unpacks no folder of its own, so the file is
    -- the only thing on disk there is to look for
    assert.is_false(fileExists(getMudletHomeDir() .. "/" .. vanishing))
    assert.is_true(os.remove(moduleFile) ~= nil, "could not take the module's file away")

    -- no config.lua in this one, so it installs under the name of the copy
    copyFile(fixtureDirectory .. "/mudlet-spec-noconfig.mpackage", archive)
    local reason = installExpectingRefusal(installPackage, archive)

    assert.is_true(contains(reason, "already installed"), tostring(reason))
    assert.is_false(packageInstalled(vanishing), "the package was installed over a module that is still running")
    assert.is_true(moduleInstalled(vanishing), "the live module was unlisted because its file could not be reached")
    assert.equals(1, exists(vanishing .. " alias", "alias"), "the module lost its alias to an install that was refused")
    assert.equals(0, exists("mudlet-spec-noconfig alias", "alias"), "the refused archive's own contents were installed anyway")
  end)

  -- The other way a live module goes unlisted. A module whose XML stops part-way
  -- through has imported everything up to the break and is running it, but the
  -- import reports failure, so the module never reaches the mark that says it
  -- loaded. Reading that mark rather than the items themselves unlists it just
  -- the same, and the package that then takes the name takes those items with it
  -- when it goes.
  it("refuses a package over a module whose XML stopped part-way through", function()
    local partial = "mudlet-spec-partialxml"
    local archive = withFixtureModule(partial)

    assert.is_true(moduleInstalled(partial), "the module whose XML broke was not listed")
    assert.equals(1, exists(partial .. " alias", "alias"), "the items imported before the break did not survive")

    local reason = installExpectingRefusal(installPackage, archive)

    assert.is_true(contains(reason, "already installed"), tostring(reason))
    assert.is_false(packageInstalled(partial), "the package was installed over a module that is still running")
    assert.is_true(moduleInstalled(partial), "the live module was unlisted because its XML had not loaded in full")
    assert.equals(1, exists(partial .. " alias", "alias"), "the module lost its alias to an install that was refused")
  end)

  -- The other way round: a module of nothing but variables, fonts, images or a
  -- map loads completely and still leaves every one of the six units empty,
  -- because XMLimport deletes the master folder of each unit its file did not
  -- mention. Asking the units alone answers that such a name is free, and that
  -- answer is acted on - so merely offering a package under the name strikes a
  -- module that is installed and running off the listing.
  it("refuses a package over a module that installed no items at all", function()
    local varsOnly = "mudlet-spec-varsonly"
    local archive = withFixtureModule(varsOnly)
    defer(function() mudletSpecVarsOnly = nil end)

    assert.is_true(moduleInstalled(varsOnly), "the module that owns no items was not listed")
    assert.equals("installed", mudletSpecVarsOnly,
                  "SETUP: the module never finished loading, so this is the part-way case above rather than the no-items one")

    local reason = installExpectingRefusal(installPackage, archive)

    assert.is_true(contains(reason, "already installed"), tostring(reason))
    assert.is_false(packageInstalled(varsOnly), "the package was installed over a module that is still installed")
    assert.is_true(moduleInstalled(varsOnly), "the module was struck off the listing by an install that was refused")
  end)

  -- The two refusals above run on the name the archive's file has. An archive
  -- carrying a config.lua is renamed to whatever that file says straight after,
  -- so an archive under any other name reached the registration with a name the
  -- refusals never saw - and installed the combination they exist to prevent.
  local renamerArchive = fixtureDirectory .. "/mudlet-spec-renamer.mpackage"
  local otherRenamerArchive = fixtureDirectory .. "/mudlet-spec-renamer2.mpackage"
  local renamedTo = "mudlet-spec-renamed"

  local function installRenamerAsPackage()
    defer(function() removeFixturePackage(renamedTo) end)
    installAndConfirm(installPackage, renamerArchive, function() return packageInstalled(renamedTo) end,
                      "the renaming fixture as a package")
  end

  local function copyOfRenamerInTheProfile()
    lfs.mkdir(scratchDirectory)
    local path = scratchDirectory .. "/mudlet-spec-renamer.mpackage"
    defer(function()
      os.remove(path)
      lfs.rmdir(scratchDirectory)
    end)
    copyFile(renamerArchive, path)
    return path
  end

  it("refuses a module whose config.lua renames it onto an installed package", function()
    installRenamerAsPackage()

    local reason = installExpectingRefusal(installModule, copyOfRenamerInTheProfile())
    assert.is_true(contains(reason, "already installed"), tostring(reason))
    assert.is_true(contains(reason, renamedTo), "the refusal named the file rather than the name it would have taken: " .. tostring(reason))
    assert.is_false(moduleInstalled(renamedTo), "the module was registered under the name its config.lua asked for")
    assert.is_true(packageInstalled(renamedTo), "the package that refused the module was removed by the refusal")
    assert.equals(1, exists(renamedTo .. " alias", "alias"), "the installed package lost its alias to the refusal")
  end)

  it("refuses a package whose config.lua renames it onto an installed module", function()
    local path = copyOfRenamerInTheProfile()
    defer(function() removeFixtureModule(renamedTo) end)
    installAndConfirm(installModule, path, function() return moduleInstalled(renamedTo) end,
                      "the renaming fixture as a module")

    local reason = installExpectingRefusal(installPackage, otherRenamerArchive)
    assert.is_true(contains(reason, "already installed"), tostring(reason))
    assert.is_false(packageInstalled(renamedTo), "the package was registered under the name its config.lua asked for")
    assert.is_true(moduleInstalled(renamedTo), "the module that refused the package was removed by the refusal")
    assert.equals(1, exists(renamedTo .. " alias", "alias"), "the installed module lost its alias to the refusal")
  end)

  -- Both refusals above are about an archive that really does end up on the
  -- name it is turned away over. Asking them of the archive's own file name
  -- turns away one that never lands on that name at all: this one renames
  -- itself out of the way, so the only thing the file name settles is which
  -- folder it is unpacked into - which is the package's own.
  it("lets a module whose config.lua renames it past a package under its file name", function()
    lfs.mkdir(scratchDirectory)
    local squatterDirectory = scratchDirectory .. "/under-the-file-name"
    lfs.mkdir(squatterDirectory)
    local squatter = squatterDirectory .. "/mudlet-spec-renamer.mpackage"
    defer(function()
      os.remove(squatter)
      lfs.rmdir(squatterDirectory)
      lfs.rmdir(scratchDirectory)
    end)
    -- an archive with no config.lua is installed under the name of the file it
    -- came in, so a copy of one under this name is how a package comes to hold
    -- the renaming archive's file name
    copyFile(fixtureDirectory .. "/mudlet-spec-noconfig.mpackage", squatter)
    defer(function() removeFixturePackage("mudlet-spec-renamer") end)
    installAndConfirm(installPackage, squatter, function() return packageInstalled("mudlet-spec-renamer") end,
                      "a package under the renaming archive's file name")

    defer(function() removeFixtureModule(renamedTo) end)
    installAndConfirm(installModule, copyOfRenamerInTheProfile(), function() return moduleInstalled(renamedTo) end,
                      "the renaming fixture as a module past a package holding its file name")

    assert.is_true(packageInstalled("mudlet-spec-renamer"), "the package under the file name was taken away by an install that did not collide with it")
    assert.equals(1, exists("mudlet-spec-noconfig alias", "alias"), "the package under the file name lost its alias to the module install")
    assert.is_true(fileExists(getMudletHomeDir() .. "/mudlet-spec-renamer/mudlet-spec-noconfig.xml"),
                   "the module was unpacked into the folder of the package holding its file name")
  end)

  -- and the same the other way about, which is a separate refusal
  it("lets a package whose config.lua renames it past a module under its file name", function()
    lfs.mkdir(scratchDirectory)
    local squatter = scratchDirectory .. "/mudlet-spec-renamer.mpackage"
    defer(function()
      os.remove(squatter)
      lfs.rmdir(scratchDirectory)
    end)
    copyFile(fixtureDirectory .. "/mudlet-spec-noconfig.mpackage", squatter)
    defer(function() removeFixtureModule("mudlet-spec-renamer") end)
    installAndConfirm(installModule, squatter, function() return moduleInstalled("mudlet-spec-renamer") end,
                      "a module under the renaming archive's file name")

    defer(function() removeFixturePackage(renamedTo) end)
    installAndConfirm(installPackage, renamerArchive, function() return packageInstalled(renamedTo) end,
                      "the renaming fixture as a package past a module holding its file name")

    assert.is_true(moduleInstalled("mudlet-spec-renamer"), "the module under the file name was taken away by an install that did not collide with it")
    assert.equals(1, exists("mudlet-spec-noconfig alias", "alias"), "the module under the file name lost its alias to the package install")
  end)

  -- A module whose config.lua renames it is unpacked under its archive's own file
  -- name by every sync, so its rename always lands on the folder the module
  -- already has - and a sync's uninstall leaves that folder alone on purpose, for
  -- the reinstall to write over.
  it("takes an updated archive up when it reloads a module whose config.lua renames it", function()
    local path = copyOfRenamerInTheProfile()
    defer(function() removeFixtureModule(renamedTo) end)
    installAndConfirm(installModule, path, function() return moduleInstalled(renamedTo) end,
                      "the renaming fixture as a module")
    assert.equals(1, exists(renamedTo .. " alias", "alias"), "SETUP: the module's alias was not there before the reload")

    -- a module is reloaded from the archive it was installed from, so writing a
    -- different archive over that file is what the user updating a module looks
    -- like from here. This one installs under the same name and different items.
    copyFile(otherRenamerArchive, path)

    -- a postponed reload is only carried out once the save has finished, which
    -- could be after the checks below
    assert.is_true(waitForProfileSaveToPass(), "SETUP: a save was still running, so the reload would have been put off")
    reloadModule(renamedTo)
    pumpEvents(1000)

    assert.is_true(moduleInstalled(renamedTo), "the reload took the module away")
    assert.equals(1, exists("mudlet-spec-renamer2 alias", "alias"), "the reload put back what the module held before rather than what its archive holds now")
    assert.equals(0, exists(renamedTo .. " alias", "alias"), "the items of the archive that was replaced are still installed")
    assert.is_false(fileExists(getMudletHomeDir() .. "/mudlet-spec-renamer"),
                    "the reload left the folder it unpacked into in the profile, under the archive's file name")
  end)

  -- The archive a module was installed from can be replaced by one whose
  -- config.lua names it differently, and what it holds then goes in under that
  -- name: the reload worked, and the old name, which holds nothing any more, is
  -- no longer listed beside the module that now has its archive.
  it("answers true when it reloads a module from an archive that now installs under another name", function()
    lfs.mkdir(scratchDirectory)
    local path = scratchDirectory .. "/mudlet-spec-renamer.mpackage"
    defer(function()
      os.remove(path)
      lfs.rmdir(scratchDirectory)
    end)
    copyFile(fixtureDirectory .. "/mudlet-spec-noconfig.mpackage", path)
    defer(function() removeFixtureModule("mudlet-spec-renamer") end)
    installAndConfirm(installModule, path, function() return moduleInstalled("mudlet-spec-renamer") end,
                          "a module under the renaming archive's file name")
    defer(function() removeFixtureModule(renamedTo) end)
    copyFile(renamerArchive, path)
    assert.is_true(waitForProfileSaveToPass(), "a profile save was still running, so the reload would be postponed")

    local ok, err = reloadModule("mudlet-spec-renamer")

    assert.is_true(ok, tostring(err))
    assert.is_true(moduleInstalled(renamedTo), "the archive's module was not installed")
    assert.equals(1, exists(renamedTo .. " alias", "alias"), "the archive's items were not installed")
    assert.is_false(moduleInstalled("mudlet-spec-renamer"), "the old name is still listed, with nothing in it")
  end)

  -- "x.mudlet-installing" is a name a package can have, so a folder of that name
  -- beside a staged install may be somebody's. Unpacking on top of it would
  -- import whatever it holds under the name being installed, and clearing it out
  -- would delete files nobody knows the owner of.
  it("neither installs nor deletes what a folder called <name>.mudlet-installing holds", function()
    lfs.mkdir(scratchDirectory)
    local squatterDirectory = scratchDirectory .. "/under-the-file-name"
    lfs.mkdir(squatterDirectory)
    local squatter = squatterDirectory .. "/mudlet-spec-renamer.mpackage"
    defer(function()
      os.remove(squatter)
      lfs.rmdir(squatterDirectory)
      lfs.rmdir(scratchDirectory)
    end)
    copyFile(fixtureDirectory .. "/mudlet-spec-noconfig.mpackage", squatter)
    defer(function() removeFixturePackage("mudlet-spec-renamer") end)
    installAndConfirm(installPackage, squatter, function() return packageInstalled("mudlet-spec-renamer") end,
                      "a package under the renaming archive's file name")

    -- the archive's file name with .mudlet-installing on the end, which the
    -- clashing install must neither read in nor delete; the package above is
    -- what makes the module below clash and unpack beside it
    local leftOver = getMudletHomeDir() .. "/mudlet-spec-renamer.mudlet-installing"
    lfs.mkdir(leftOver)
    defer(function()
      os.remove(leftOver .. "/mudlet-spec-leftover.xml")
      lfs.rmdir(leftOver)
    end)
    local stray = io.open(leftOver .. "/mudlet-spec-leftover.xml", "w")
    assert.is_truthy(stray, "could not write the leftover staging folder's XML")
    stray:write([[<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE MudletPackage>
<MudletPackage version="1.001">
	<TriggerPackage />
	<TimerPackage />
	<AliasPackage>
		<Alias isActive="yes" isFolder="no">
			<name>mudlet-spec-leftover alias</name>
			<script></script>
			<command></command>
			<packageName></packageName>
			<regex>^mudlet-spec-leftover$</regex>
		</Alias>
	</AliasPackage>
	<ActionPackage />
	<ScriptPackage />
	<KeyPackage />
	<VariablePackage>
		<HiddenVariables />
	</VariablePackage>
</MudletPackage>
]])
    stray:close()
    assert.is_true(fileExists(leftOver), "SETUP: the leftover staging folder was not created")

    defer(function() removeFixtureModule(renamedTo) end)
    installAndConfirm(installModule, copyOfRenamerInTheProfile(), function() return moduleInstalled(renamedTo) end,
                      "the renaming fixture as a module past a leftover staging folder")

    assert.equals(0, exists("mudlet-spec-leftover alias", "alias"), "the leftover staging folder's items were installed under the module's name")
    assert.is_true(fileExists(leftOver .. "/mudlet-spec-leftover.xml"), "the install deleted a folder it did not make")
  end)

  it("refuses a module whose config.lua renames it onto an installed module", function()
    local path = copyOfRenamerInTheProfile()
    defer(function() removeFixtureModule(renamedTo) end)
    installAndConfirm(installModule, path, function() return moduleInstalled(renamedTo) end,
                      "the renaming fixture as a module")
    assert.equals("1.0", getModuleInfo(renamedTo, "version"), "the fixture did not install with the version its config.lua gives")

    -- a module already using the name is taken apart by name so that a sync can
    -- put it back, so the refusal has to come first: afterwards there is nothing
    -- left to refuse on behalf of, and the module is rebuilt from its own folder
    -- while answering to the details of the archive that was turned away
    local reason = installExpectingRefusal(installModule, otherRenamerArchive)
    assert.is_true(contains(reason, "already installed"), tostring(reason))
    assert.is_true(moduleInstalled(renamedTo), "the module that refused the install was removed by the refusal")
    assert.equals(1, exists(renamedTo .. " alias", "alias"), "the installed module lost its alias to the refusal")
    assert.equals(0, exists("mudlet-spec-renamer2 alias", "alias"), "the refused archive's own contents were installed anyway")
    assert.equals("1.0", getModuleInfo(renamedTo, "version"),
                  "the refused install left the installed module describing the one it turned away")
    assert.is_false(fileExists(getMudletHomeDir() .. "/mudlet-spec-renamer2"),
                    "the refused install stranded the folder it unpacked in the profile")
  end)

  it("takes the folder a refused install unpacked away with it", function()
    installRenamerAsPackage()
    -- the archive unpacks under its own file name and is only renamed to the
    -- name in its config.lua once the checks have passed, so a refusal leaves a
    -- folder behind under the file's name unless it is cleaned up (#9654)
    installExpectingRefusal(installModule, copyOfRenamerInTheProfile())
    assert.is_false(fileExists(getMudletHomeDir() .. "/mudlet-spec-renamer"),
                    "the refused install stranded the folder it unpacked in the profile")
  end)

  -- The archive unpacks under its own file name and is then renamed to the name
  -- its config.lua gives. A folder already sitting at that name makes the rename
  -- fail, and the two below are what that has to come to: the folder is left
  -- exactly as it was found, the one this install unpacked goes with the
  -- refusal, and nothing in the folder that was there is taken for the package.
  it("leaves a folder already using the name in a config.lua alone", function()
    local occupied = getMudletHomeDir() .. "/" .. renamedTo
    local occupant = occupied .. "/please-do-not-delete-me.txt"
    lfs.mkdir(occupied)
    local file = io.open(occupant, "w")
    assert.is_not_nil(file, "could not write to " .. occupant)
    file:write("this folder was in the profile before the install ran")
    file:close()
    defer(function()
      os.remove(occupant)
      lfs.rmdir(occupied)
    end)

    local reason = installExpectingRefusal(installPackage, renamerArchive)
    assert.is_true(contains(reason, "already in the profile"), tostring(reason))
    assert.is_true(fileExists(occupant), "the install deleted a folder it found rather than the one it unpacked")
    assert.is_false(packageInstalled(renamedTo), "the install registered the contents of a folder it did not unpack")
    assert.is_false(fileExists(getMudletHomeDir() .. "/mudlet-spec-renamer"),
                    "the install whose rename failed stranded the folder it unpacked")
  end)

  it("does not install what it finds in a folder already using the name", function()
    -- an orphaned package folder is easy to come by - #9654 leaves one behind,
    -- and so does an uninstall whose folder removal did not go through - and one
    -- holding a package XML was read in place of the archive: its contents were
    -- imported, registered under the name the archive asked for, and the install
    -- reported success. The user is then running a package nobody asked for
    -- while the manager, getPackageInfo() and the repository all describe the
    -- archive they installed.
    local occupied = getMudletHomeDir() .. "/" .. renamedTo
    local occupant = occupied .. "/whatever-was-here-before.xml"
    lfs.mkdir(occupied)
    local file = io.open(occupant, "w")
    assert.is_not_nil(file, "could not write to " .. occupant)
    file:write([[<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE MudletPackage>
<MudletPackage version="1.001">
	<TriggerPackage />
	<TimerPackage />
	<AliasPackage>
		<Alias isActive="yes" isFolder="no">
			<name>mudlet-spec-occupant alias</name>
			<script>echo("mudlet-spec-occupant alias fired\n")</script>
			<command></command>
			<packageName></packageName>
			<regex>^mudlet-spec-occupant$</regex>
		</Alias>
	</AliasPackage>
	<ActionPackage />
	<ScriptPackage />
	<KeyPackage />
	<VariablePackage>
		<HiddenVariables />
	</VariablePackage>
</MudletPackage>
]])
    file:close()
    defer(function()
      removeFixturePackage(renamedTo)
      os.remove(occupant)
      lfs.rmdir(occupied)
    end)

    local reason = installExpectingRefusal(installPackage, renamerArchive)
    assert.is_true(contains(reason, "already in the profile"), tostring(reason))
    assert.is_false(packageInstalled(renamedTo), "a folder the install found was registered as the package")
    assert.equals(0, exists("mudlet-spec-occupant alias", "alias"), "the install put the contents of a folder it found into the profile")
    assert.equals(0, exists(renamedTo .. " alias", "alias"), "the refused archive's own contents were installed anyway")
    assert.is_true(fileExists(occupant), "the install deleted a folder it found rather than the one it unpacked")
    assert.is_false(fileExists(getMudletHomeDir() .. "/mudlet-spec-renamer"),
                    "the install whose rename failed stranded the folder it unpacked")
    assert.same({}, getPackageInfo(renamedTo), "the refused archive left its details behind under the name it asked for")
  end)

  it("leaves the details of the package that refused an install alone", function()
    installRenamerAsPackage()
    assert.equals("1.0", getPackageInfo(renamedTo, "version"), "the fixture did not install with the version its config.lua gives")

    -- reading the details is what tells the install its new name, so by the time
    -- it is refused the refused archive's details have already been filed under
    -- the name it was asking for
    local reason = installExpectingRefusal(installPackage, otherRenamerArchive)
    assert.is_true(contains(reason, "already installed"), tostring(reason))
    assert.equals("1.0", getPackageInfo(renamedTo, "version"),
                  "the refused install left the installed package describing the one it turned away")
  end)
end)

describe("Tests uninstalling a package while the profile is being saved", function()
  it("finishes an uninstall whose own event handler started a profile save", function()
    withFixturePackage(minimalPackage)
    assert.is_true(waitForProfileSaveToPass(), "a profile save was still running")
    assert.equals(1, exists(minimalPackage .. " alias", "alias"), "the package's alias should be installed to begin with")

    -- by the time a handler hears this the uninstall has been announced to every
    -- package in the profile, and packages take themselves apart when they hear it
    -- - generic_mapper kills all of its event handlers - so a save started here
    -- cannot be answered by abandoning the uninstall
    local saves = 0
    local handler = registerAnonymousEventHandler("sysUninstall", function(_, which)
      if which == minimalPackage then
        saves = saves + 1
        saveProfile()
      end
    end)
    defer(function() killAnonymousEventHandler(handler) end)

    local removed = uninstallPackage(minimalPackage)
    pumpEvents(200)

    assert.equals(1, saves, "the handler that starts the save never ran")
    assert.is_true(removed, "the uninstall was abandoned after its own events had already gone out")
    assert.is_false(packageInstalled(minimalPackage), "the package stayed listed after being told it was uninstalled")
    assert.equals(0, exists(minimalPackage .. " alias", "alias"), "the package's alias outlived its uninstall")
  end)

  it("waits out a profile save and uninstalls an installed package", function()
    withFixturePackage(minimalPackage)
    assert.is_true(waitForProfileSaveToPass(), "a profile save was still running")
    -- the save stays running until the event loop next turns, which nothing below lets it do
    assert.is_true(saveProfile())

    local ok, err = uninstallPackage(minimalPackage)
    -- the cleanup skips this for a package that is already gone, and it must not start inside a later spec
    runTheQueuedProfileSave()

    assert.is_true(ok, tostring(err))
    assert.is_false(packageInstalled(minimalPackage), "the package stayed listed after the uninstall answered")
    assert.equals(0, exists(minimalPackage .. " alias", "alias"), "the package's alias outlived its uninstall")
  end)

  it("waits out a profile save and uninstalls an installed module", function()
    withFixtureModule(moduleName)
    assert.is_true(waitForProfileSaveToPass(), "a profile save was still running")
    assert.is_true(saveProfile())

    local removed = uninstallModule(moduleName)
    runTheQueuedProfileSave()

    assert.is_true(removed)
    assert.is_false(moduleInstalled(moduleName), "the module stayed listed after the uninstall answered")
    assert.equals(0, exists(moduleName .. " alias", "alias"), "the module's alias outlived its uninstall")
  end)

  -- retrying a package that is not installed never works, so a running save must not be given as the reason
  it("says a package that is not installed is not installed while a save is running", function()
    assert.is_true(waitForProfileSaveToPass(), "a profile save was still running")
    assert.is_true(saveProfile())

    local ok, err = uninstallPackage("mudlet-spec-never-installed")

    assert.is_nil(ok)
    assert.is_true(contains(err, "package 'mudlet-spec-never-installed' is not installed"), tostring(err))
    assert.is_true(waitForProfileSaveToPass(), "a profile save was still running")
  end)

  it("reports an uninstall a handler had already carried out as done", function()
    withFixturePackage(minimalPackage)
    assert.is_true(waitForProfileSaveToPass(), "a profile save was still running")

    -- a handler that removes the package itself gets there first, and what the
    -- caller asked for has happened by the time they are answered. Reporting
    -- that as a refusal is what would hurt: a caller replacing a package reads
    -- one as a reason to skip installing the replacement.
    local removedItself = false
    local handler = registerAnonymousEventHandler("sysUninstall", function(_, which)
      if which == minimalPackage and not removedItself then
        removedItself = true
        uninstallPackage(minimalPackage)
      end
    end)
    defer(function() killAnonymousEventHandler(handler) end)

    local removed = uninstallPackage(minimalPackage)
    pumpEvents(200)

    assert.is_true(removedItself, "the handler that removes the package never ran")
    assert.is_true(removed, "an uninstall a handler had already carried out was reported as refused")
    assert.is_false(packageInstalled(minimalPackage))
    assert.equals(0, exists(minimalPackage .. " alias", "alias"), "the package's alias outlived its uninstall")
  end)
end)

describe("Tests installing a package while the profile is being saved", function()
  it("installs a package that is asked for while an earlier install is still saving", function()
    defer(function()
      removeFixturePackage(minimalPackage)
      removeFixturePackage("mudlet-spec-noconfig")
    end)
    installFixturePackage(minimalPackage)
    assert.is_true(saveProfile())

    -- the install waits for the save to finish, so it is in place by the time it answers
    assert.is_true(installPackage(fixtureDirectory .. "/mudlet-spec-noconfig.mpackage"))
    assert.is_true(packageInstalled("mudlet-spec-noconfig"), "the install answered true before it had installed anything")
  end)
end)

describe("Tests installing an archive with nothing in it for Mudlet", function()
  it("refuses an archive that holds neither a config.lua nor a package XML", function()
    -- Nothing in such an archive registers the package, so answering true would
    -- leave a name that getPackages() does not list, that uninstallPackage()
    -- refuses, and a folder in the profile that only a file manager can take
    -- away. If the refusal ever regresses, this puts the folder back by hand.
    defer(function()
      if fileExists(getMudletHomeDir() .. "/mudlet-spec-emptyarchive") then
        os.remove(getMudletHomeDir() .. "/mudlet-spec-emptyarchive/readme.txt")
        lfs.rmdir(getMudletHomeDir() .. "/mudlet-spec-emptyarchive")
      end
    end)

    assert.is_true(waitForProfileSaveToPass(), "a profile save was still running")

    local ok, err = installPackage(fixtureDirectory .. "/mudlet-spec-emptyarchive.mpackage")
    assert.is_nil(ok)
    -- the message matters: "could not unzip package" here would mean the fixture
    -- has rotted and the spec is passing for the wrong reason
    assert.is_true(contains(err, "no package found in"), tostring(err))
    assert.is_false(packageInstalled("mudlet-spec-emptyarchive"))
    assert.is_false(fileExists(getMudletHomeDir() .. "/mudlet-spec-emptyarchive"))
  end)
end)

describe("Tests installing an archive whose config.lua names it with a file extension", function()
  it("files the details under the name it installs as, not the one its manifest wrote", function()
    -- the name a manifest asks for is trimmed of the things a package file is
    -- called before anything is installed under it, so a manifest that writes
    -- "mudlet-spec-dotted.xml" installs a package called "mudlet-spec-dotted"
    local dottedPackage = "mudlet-spec-dotted"
    local manifestName = dottedPackage .. ".xml"
    withFixturePackage(dottedPackage)

    assert.equals("3.3", getPackageInfo(dottedPackage, "version"), "the installed package cannot describe itself")
    assert.same({}, getPackageInfo(manifestName), "the details were filed under a name nothing is installed as")

    -- and details filed under a name nothing is installed as are never taken
    -- away: an uninstall only knows the name the package went in under, so the
    -- entry outlives the package and the profile writes it back out for good
    removeFixturePackage(dottedPackage)
    assert.same({}, getPackageInfo(manifestName), "an uninstalled package still describes itself under the name its manifest wrote")
  end)

  -- Trimming is asked for at more than one level of an install, and taking one
  -- ending off can leave another that was not there before, so a name trimmed
  -- once and the same name trimmed twice come out different: the package is
  -- installed under one of them and its details filed under the other.
  it("trims a name that hides a second ending under the first all the way down", function()
    local nestedPackage = "mudlet-spec-nested"
    local manifestName = nestedPackage .. ".x.zipml"
    local halfTrimmedName = nestedPackage .. ".xml"
    withFixturePackage(nestedPackage)

    assert.equals("1.0", getPackageInfo(nestedPackage, "version"), "the installed package cannot describe itself")
    assert.same({}, getPackageInfo(manifestName), "the details were filed under the name the manifest wrote")
    assert.same({}, getPackageInfo(halfTrimmedName), "the details were filed under a name only half of the trimming reached")
  end)
end)

describe("Tests installing an archive that is nothing but a manifest", function()
  it("takes back the details it filed before finding nothing to install", function()
    -- the name and the details are read out of config.lua before anything is
    -- installed, so an archive turned away after that has already written them
    -- in. Left there, getPackageInfo() answers for a package that was never
    -- installed, the package manager offers a row for it that nothing can
    -- remove, and the profile writes the entry back out every time it saves.
    local named = "mudlet-spec-manifestonly-named"
    defer(function() removeFixturePackage(named) end)

    local reason = installExpectingRefusal(installPackage, fixtureDirectory .. "/mudlet-spec-manifestonly.mpackage")

    assert.is_true(contains(reason, "no package found"), tostring(reason))
    assert.is_false(packageInstalled(named))
    assert.same({}, getPackageInfo(named), "the refused archive left its details behind under the name it asked for")
    assert.is_false(fileExists(getMudletHomeDir() .. "/" .. named), "the refused archive stranded the folder it unpacked")
  end)
end)

describe("Tests installing an archive whose package XML cannot be read", function()
  it("says the package's contents could not be read", function()
    local name = "mudlet-spec-badxml"
    -- the install queues a save of its own, so use the helper that sees it
    -- through before uninstalling
    defer(function() removeFixturePackage(name) end)

    assert.is_true(waitForProfileSaveToPass(), "a profile save was still running")

    local mark = getLastLineNumber("main")
    -- the archive unpacks cleanly and holds a config.lua, so the install gets as
    -- far as reading the XML - which is malformed. Only modules were ever asked
    -- whether their contents loaded, so this used to install to silence.
    local ok = installPackage(fixtureDirectory .. "/" .. name .. ".mpackage")
    local text = textFrom(mark)

    assert.is_true(containsWrapped(text, 'Failed to load package "' .. name .. '"'), text)
    -- the install still answers true and leaves the package listed, the same way a
    -- module whose XML will not load stays listed: what changes is that it is said
    assert.is_true(ok)
    assert.is_true(packageInstalled(name))
  end)

  it("says the same for a package XML installed without an archive around it", function()
    -- the report lives twice, once per branch, and a bare XML is a route of its
    -- own: the editor's import and installPackage() with an .xml path both take it
    local name = "mudlet-spec-badxml-bare"
    defer(function() removeFixturePackage(name) end)

    local mark = getLastLineNumber("main")
    installAndConfirm(installPackage, fixtureDirectory .. "/sources/" .. name .. "/" .. name .. ".xml",
                      function() return packageInstalled(name) end, "the truncated bare XML")

    assert.is_true(containsWrapped(textFrom(mark), 'Failed to load package "' .. name .. '"'), textFrom(mark))
  end)

  -- Nothing at all could be read out of these, so listing them would put an empty
  -- package in the profile - as a file saved as plain text, or one cut off before
  -- its first item, would be
  it("refuses an archive whose package file nothing could be read out of", function()
    local name = "mudlet-spec-unreadablexml"
    -- only needed should the refusal regress and leave the package installed
    defer(function() removeFixturePackage(name) end)

    local err = installExpectingRefusal(installPackage, fixtureDirectory .. "/" .. name .. ".mpackage")

    assert.is_true(contains(err, 'the contents of package "' .. name .. '" could not be read'), tostring(err))
    assert.is_false(packageInstalled(name))
    assert.same({}, getPackageInfo(name), "the refused package left the details its config.lua filed")
    assert.is_false(fileExists(getMudletHomeDir() .. "/" .. name), "the refused package stranded the folder it unpacked")
  end)

  it("refuses an empty package XML installed without an archive around it", function()
    local name = "mudlet-spec-emptyxml"
    local xml = getMudletHomeDir() .. "/" .. name .. ".xml"
    defer(function()
      removeFixturePackage(name)
      os.remove(xml)
    end)
    local file = io.open(xml, "wb")
    assert.is_not_nil(file, "could not write " .. xml)
    file:close()

    local err = installExpectingRefusal(installPackage, xml)

    assert.is_true(contains(err, 'the contents of package "' .. name .. '" could not be read'), tostring(err))
    assert.is_false(packageInstalled(name))
  end)

  it("refuses a package XML that broke before its first item", function()
    local name = "mudlet-spec-cutbeforeitems"
    local xml = getMudletHomeDir() .. "/" .. name .. ".xml"
    defer(function()
      removeFixturePackage(name)
      os.remove(xml)
    end)
    local file = io.open(xml, "wb")
    assert.is_not_nil(file, "could not write " .. xml)
    file:write('<?xml version="1.0" encoding="UTF-8"?>\n<!DOCTYPE MudletPackage>\n<MudletPackage version="1.001">\n<AliasPack')
    file:close()

    local err = installExpectingRefusal(installPackage, xml)

    assert.is_true(contains(err, "could not be read"), tostring(err))
    assert.is_false(packageInstalled(name))
  end)

  -- An archive's files are read in the order of their names, so whether a stray
  -- unreadable one turns the package away must not depend on what it is called
  it("installs an archive whose unreadable stray file is read before its package file", function()
    local name = "mudlet-spec-straynotes"
    local installEvents = collectEventsForSpec("sysInstall")
    defer(function() removeFixturePackage(name) end)
    assert.is_true(waitForProfileSaveToPass(), "a profile save was still running")

    local mark = getLastLineNumber("main")
    local ok, reason = installAndConfirm(installPackage, fixtureDirectory .. "/" .. name .. ".mpackage",
                                             function() return packageInstalled(name) end, "the package with a stray file")

    assert.equals(1, exists(name .. " alias", "alias"), "the package file beside the stray one was not read")
    assert.is_true(containsWrapped(textFrom(mark), 'Failed to load package "' .. name .. '"'), textFrom(mark))
    -- named by the file, so a script can tell the stray one from the package file
    assert.is_true(ok)
    assert.equals(name .. "/a-notes.xml: Start tag expected.", reason)
    assert.is_true(waitUntil(function() return #installEvents > 0 end, 2000), "the install events never came")
    assert.equals(reason, installEvents[1][2])
  end)

  it("tells the script and the install events that a package's XML stopped part-way", function()
    local name = "mudlet-spec-partialxml"
    local installEvents = collectEventsForSpec("sysInstall")
    local packageEvents = collectEventsForSpec("sysInstallPackage")
    defer(function() removeFixturePackage(name) end)

    local ok, reason = installAndConfirm(installPackage, fixtureDirectory .. "/" .. name .. ".mpackage",
                                             function() return packageInstalled(name) end, "the package whose XML stopped part-way")
    assert.equals(1, exists(name .. " alias", "alias"), "SETUP: the fixture no longer imports items before its XML breaks")

    assert.is_true(ok)
    assert.equals(name .. "/" .. name .. ".xml: Premature end of document.", reason)
    assert.is_true(waitUntil(function() return #installEvents > 0 and #packageEvents > 0 end, 2000),
                   "the install events never came")
    assert.equals(reason, installEvents[1][2])
    assert.equals(reason, packageEvents[1][3])
  end)

  -- A package file that was read through without a fault is the package, even an empty one
  it("installs an archive whose unreadable stray file sits beside an empty package file", function()
    local name = "mudlet-spec-emptywithstray"
    defer(function() removeFixturePackage(name) end)
    assert.is_true(waitForProfileSaveToPass(), "a profile save was still running")

    local mark = getLastLineNumber("main")
    installFixturePackage(name)

    assert.is_true(containsWrapped(textFrom(mark), 'Failed to load package "' .. name .. '"'), textFrom(mark))
  end)

  it("refuses a package XML that broke after an empty help URL", function()
    local name = "mudlet-spec-cutafteremptyhelp"
    local xml = getMudletHomeDir() .. "/" .. name .. ".xml"
    defer(function()
      removeFixturePackage(name)
      os.remove(xml)
    end)
    local file = io.open(xml, "wb")
    assert.is_not_nil(file, "could not write " .. xml)
    file:write('<?xml version="1.0" encoding="UTF-8"?>\n<!DOCTYPE MudletPackage>\n<MudletPackage version="1.001">\n<HelpPackage><helpURL></helpURL></HelpPackage>\n<TriggerPack')
    file:close()

    local err = installExpectingRefusal(installPackage, xml)

    assert.is_true(contains(err, 'the contents of package "' .. name .. '" could not be read'), tostring(err))
    assert.is_false(packageInstalled(name))
  end)

  -- A variable is set as it is read, and refusing the package would not unset it
  it("keeps a package XML that broke after setting a variable", function()
    local name = "mudlet-spec-cutaftervariable"
    local xml = getMudletHomeDir() .. "/" .. name .. ".xml"
    local installEvents = collectEventsForSpec("sysInstall")
    local packageEvents = collectEventsForSpec("sysInstallPackage")
    defer(function()
      removeFixturePackage(name)
      os.remove(xml)
      mudletSpecCutAfterVariable = nil
    end)
    local file = io.open(xml, "wb")
    assert.is_not_nil(file, "could not write " .. xml)
    file:write(table.concat({
      '<?xml version="1.0" encoding="UTF-8"?>',
      '<!DOCTYPE MudletPackage>',
      '<MudletPackage version="1.001">',
      '<VariablePackage>',
      '<Variable><name>mudletSpecCutAfterVariable</name><keyType>4</keyType><value>5</value><valueType>3</valueType></Variable>',
      '</VariablePackage>',
      '<AliasPack',
    }, "\n"))
    file:close()
    mudletSpecCutAfterVariable = nil

    local ok, reason = installAndConfirm(installPackage, xml, function() return packageInstalled(name) end, "the package XML cut off after its variable")

    assert.equals(5, mudletSpecCutAfterVariable)
    assert.is_true(ok)
    assert.equals(name .. ": Premature end of document.", reason)
    assert.is_true(waitUntil(function() return #installEvents > 0 and #packageEvents > 0 end, 2000),
                   "the install events never came")
    assert.equals(reason, installEvents[1][2])
    assert.equals(reason, packageEvents[1][3])
  end)
end)

describe("Tests installing an archive whose config.lua will not run", function()
  local function warningsSince(mark)
    local stripped = (tostring(textFrom(mark)):gsub("%s+", ""))
    local _, occurrences = stripped:gsub("couldnotberead", "")
    return occurrences
  end

  it("says the manifest was lost and installs under the archive's own name", function()
    local name = "mudlet-spec-badconfig"
    defer(function() removeFixturePackage(name) end)
    defer(function() removeFixturePackage("mudlet-spec-badconfig-renamed") end)

    -- marked before the first attempt so that the announcement is caught whichever
    -- attempt goes through
    local mark = getLastLineNumber("main")
    -- the manifest names the package, and it is read by running it: one line
    -- that raises throws away the name, author, version and description above
    -- it together, and the install carries on under the name of the file
    installAndConfirm(installPackage, fixtureDirectory .. "/" .. name .. ".mpackage",
                      function() return packageInstalled(name) end, "the fixture with the config.lua that raises")
    local text = textFrom(mark)

    assert.is_true(containsWrapped(text, 'The config.lua of "' .. name .. '" could not be read'), text)
    assert.is_false(packageInstalled("mudlet-spec-badconfig-renamed"),
                    "the package installed under the name of a manifest that never ran")
    -- what the silence costs: a name-based uninstall, a repository update and
    -- anything depending on it all stop matching, with nothing to go on
    assert.same({}, getPackageInfo(name))
    assert.equals(1, exists(name .. " alias", "alias"), "the archive's contents were not installed")
  end)

  -- error() can raise nil, a table or nothing at all, leaving no message to report
  it("says the same of a config.lua that raises an error with no message", function()
    local name = "mudlet-spec-silentconfig"
    defer(function() removeFixturePackage(name) end)
    defer(function() removeFixturePackage("mudlet-spec-silentconfig-renamed") end)

    local mark = getLastLineNumber("main")
    installAndConfirm(installPackage, fixtureDirectory .. "/" .. name .. ".mpackage",
                      function() return packageInstalled(name) end, "the fixture whose config.lua raises nothing")
    local text = textFrom(mark)

    assert.is_true(containsWrapped(text, 'The config.lua of "' .. name .. '" could not be read'), text)
    assert.is_false(packageInstalled("mudlet-spec-silentconfig-renamed"),
                    "the package installed under the name of a manifest that never ran")
    assert.same({}, getPackageInfo(name))
    assert.equals(1, exists(name .. " alias", "alias"), "the archive's contents were not installed")
  end)

  -- The manifest is run on the main thread, so one that never finishes has to
  -- be stopped rather than waited for
  it("says the same of a config.lua that never finishes", function()
    local name = "mudlet-spec-loopingconfig"
    defer(function() removeFixturePackage(name) end)
    defer(function() removeFixturePackage("mudlet-spec-loopingconfig-renamed") end)

    local mark = getLastLineNumber("main")
    installAndConfirm(installPackage, fixtureDirectory .. "/" .. name .. ".mpackage",
                      function() return packageInstalled(name) end, "the fixture whose config.lua never finishes")
    local text = textFrom(mark)

    assert.is_true(containsWrapped(text, 'The config.lua of "' .. name .. '" could not be read'), text)
    assert.is_true(containsWrapped(text, "it ran for too long and was stopped"), text)
    assert.is_false(packageInstalled("mudlet-spec-loopingconfig-renamed"),
                    "the package installed under the name of a manifest that never finished")
    assert.same({}, getPackageInfo(name))
    assert.equals(1, exists(name .. " alias", "alias"), "the archive's contents were not installed")
  end)

  -- The same archive installed as a module is reinstalled on every profile save
  -- and on every reloadModule(), so saying it there is the same sentence over
  -- and over for a manifest the user was told about once already, on the
  -- install they asked for.
  it("does not say it again on every module sync", function()
    local name = "mudlet-spec-badconfig"
    defer(function() removeFixturePackage("mudlet-spec-badconfig-renamed") end)

    local before = getLastLineNumber("main")
    withFixtureModule(name)
    assert.is_true(moduleInstalled(name), "the fixture module did not install")
    assert.is_true(warningsSince(before) >= 1, "the install the user asked for never said the manifest was lost")

    assert.is_true(waitForProfileSaveToPass())
    local mark = getLastLineNumber("main")
    reloadModule(name)
    pumpEvents(600)
    reloadModule(name)
    pumpEvents(600)

    assert.equals(0, warningsSince(mark), "the manifest warning came back on every module sync")
  end)

  -- Trimming the name a manifest asks for can leave nothing at all, and the
  -- install then falls back to the name the archive's own file has. That is the
  -- same loss as a config.lua that will not run - no details filed, nothing to
  -- match a name-based uninstall or a repository update against - so it is said
  -- rather than passed over in silence.
  it("says so when the name its config.lua asks for trims away to nothing", function()
    local name = "mudlet-spec-emptyname"
    defer(function() removeFixturePackage(name) end)

    local mark = getLastLineNumber("main")
    installAndConfirm(installPackage, fixtureDirectory .. "/" .. name .. ".mpackage",
                      function() return packageInstalled(name) end, "the fixture whose manifest name trims away")
    local text = textFrom(mark)

    assert.is_true(containsWrapped(text, 'The config.lua of "' .. name .. '" could not be read'), text)
    assert.same({}, getPackageInfo(name))
    assert.equals(1, exists(name .. " alias", "alias"), "the archive's contents were not installed")
  end)

  -- A package file's ending is taken out of the name wherever it appears rather
  -- than only off the end, so "...mpackage" gives up the ".mpackage" sitting in
  -- its middle and what is left is "..". The name becomes the folder the archive
  -- is unpacked into, and that one is the folder holding every profile.
  it("refuses a name that trims down to a step out of the profile", function()
    lfs.mkdir(scratchDirectory)
    local climber = scratchDirectory .. "/...mpackage"
    defer(function()
      os.remove(climber)
      lfs.rmdir(scratchDirectory)
    end)
    copyFile(fixtureDirectory .. "/mudlet-spec-noconfig.mpackage", climber)

    local profilesDirectory = getMudletHomeDir():match("^(.*)[/\\][^/\\]+$")
    assert.is_string(profilesDirectory, "could not work out the folder holding the profiles")
    local before = {}
    for entry in lfs.dir(profilesDirectory) do
      before[entry] = true
    end

    local reason = installExpectingRefusal(installPackage, climber)
    assert.is_truthy(reason, "a name that climbs out of the profile was installed")

    for entry in lfs.dir(profilesDirectory) do
      assert.is_true(before[entry] == true, "the archive was unpacked into the folder holding every profile: " .. entry)
    end
    assert.equals(0, exists("mudlet-spec-noconfig alias", "alias"), "the archive's items were installed anyway")
  end)
end)

describe("Tests installing an archive whose config.lua leaves its globals in an awkward state", function()
  -- The manifest is read back from the globals the script left behind, outside the protected
  -- call that ran it, where a Lua error cannot be caught
  it("installs under the name its config.lua asks for and keeps its details", function()
    local name = "mudlet-spec-trickyconfig"
    defer(function() removeFixturePackage(name) end)

    installAndConfirm(installPackage, fixtureDirectory .. "/" .. name .. ".mpackage",
                      function() return packageInstalled(name) end, "the fixture with the awkward globals")

    assert.equals("Mudlet test suite", getPackageInfo(name, "author"))
    assert.is_nil(getPackageInfo(name)["1"], "a global with a number for its name was filed as a detail")
    assert.equals(1, exists(name .. " alias", "alias"), "the archive's contents were not installed")
  end)
end)

describe("Tests the functionality of verbosePackageInstall", function()
  it("installs the package and says so on the main console", function()
    defer(function() removeFixturePackage(minimalPackage) end)
    local path = fixtureDirectory .. "/" .. minimalPackage .. ".mpackage"
    assert.is_true(waitForProfileSaveToPass(), "a profile save was still running")
    local mark = getLastLineNumber("main")

    verbosePackageInstall(path)

    assert.is_true(packageInstalled(minimalPackage), "the package was not installed")
    assert.is_true(containsWrapped(textFrom(mark), "Package '" .. path .. "' installed successfully."), textFrom(mark))
  end)

  it("says why an install failed", function()
    -- a path that is not there fails without installing anything, so this spec
    -- costs none of the profile saves an install-then-reinstall would
    local path = fixtureDirectory .. "/mudlet-spec-there-is-no-such-package.mpackage"
    assert.is_true(waitForProfileSaveToPass(), "a profile save was still running")
    local mark = getLastLineNumber("main")

    verbosePackageInstall(path)

    local text = textFrom(mark)
    assert.is_true(containsWrapped(text, "Installing '" .. path .. "' failed:"), text)
    assert.is_true(containsWrapped(text, "could not open file"), text)
    assert.is_false(packageInstalled("mudlet-spec-there-is-no-such-package"))
  end)

  it("names the file, not the whole path, when the install fails", function()
    -- the announcement is trimmed on both branches, and only the success one is
    -- reached from installPackageFromUrl's spec
    local name = "mudlet-spec-there-is-no-such-package.mpackage"
    assert.is_true(waitForProfileSaveToPass(), "a profile save was still running")
    local mark = getLastLineNumber("main")

    verbosePackageInstall(getMudletHomeDir() .. "/" .. name)

    local text = textFrom(mark)
    assert.is_true(containsWrapped(text, "Installing '" .. name .. "' failed:"), text)
    -- the reason installPackage() gives does name the whole path, so only the
    -- announcement's own name is checked for having been trimmed
    assert.is_false(containsWrapped(text, "Installing '" .. getMudletHomeDir()), text)
  end)
  -- installPackage() asks for a quiet install, so nothing but this line tells
  -- the player who dropped the file which parts of it are not working
  it("says which parts of a package are not working", function()
    local name = "mudlet-spec-brokenscripts"
    defer(function()
      removeFixturePackage(name)
      _G.mudletSpecBrokenScriptsRuns = nil
    end)
    local path = fixtureDirectory .. "/" .. name .. ".mpackage"
    assert.is_true(waitForProfileSaveToPass(), "a profile save was still running")
    local mark = getLastLineNumber("main")

    verbosePackageInstall(path)

    local text = textFrom(mark)
    assert.is_true(packageInstalled(name), "the package was not installed")
    assert.is_true(containsWrapped(text, "Package '" .. path .. "' was installed, but not everything in it is working:"), text)
    assert.is_true(containsWrapped(text, name .. " first"), text)
    assert.is_true(containsWrapped(text, name .. " second"), text)
    -- shown as the script wrote it, not taken as decho's formatting
    assert.is_true(containsWrapped(text, "markup <b>bold</b> quote"), text)
  end)
end)

describe("Tests the functionality of verboseModuleInstall", function()
  -- A module is installed from a copy inside the profile for the same reason
  -- installFixtureModule() does it: a save rewrites a synced module's own
  -- .mpackage, which must not be the committed fixture.
  local function stageModule(name)
    name = name or moduleName
    lfs.mkdir(scratchDirectory)
    local path = scratchDirectory .. "/" .. name .. ".mpackage"
    copyFile(fixtureDirectory .. "/" .. name .. ".mpackage", path)
    return path
  end

  it("installs the module and says so on the main console", function()
    defer(function() removeFixtureModule(moduleName) end)
    local path = stageModule()
    assert.is_true(waitForProfileSaveToPass(), "a profile save was still running")
    local mark = getLastLineNumber("main")

    verboseModuleInstall(path)

    assert.is_true(moduleInstalled(moduleName), "the module was not installed")
    assert.is_true(containsWrapped(textFrom(mark), "Module '" .. path .. "' installed successfully."), textFrom(mark))
  end)

  it("says why an install failed", function()
    local path = fixtureDirectory .. "/mudlet-spec-there-is-no-such-module.mpackage"
    assert.is_true(waitForProfileSaveToPass(), "a profile save was still running")
    local mark = getLastLineNumber("main")

    verboseModuleInstall(path)

    local text = textFrom(mark)
    -- the module and package failures are announced in the same words, so it is
    -- the spec above, not this one, that tells the two functions apart
    assert.is_true(containsWrapped(text, "Installing '" .. path .. "' failed:"), text)
    assert.is_true(containsWrapped(text, "could not open file"), text)
    assert.is_false(moduleInstalled("mudlet-spec-there-is-no-such-module"))
  end)
  it("says which parts of a module are not working", function()
    local name = "mudlet-spec-brokenscripts"
    defer(function()
      removeFixtureModule(name)
      _G.mudletSpecBrokenScriptsRuns = nil
    end)
    local path = stageModule(name)
    assert.is_true(waitForProfileSaveToPass(), "a profile save was still running")
    local mark = getLastLineNumber("main")

    verboseModuleInstall(path)

    local text = textFrom(mark)
    assert.is_true(moduleInstalled(name), "the module was not installed")
    assert.is_true(containsWrapped(text, "Module '" .. path .. "' was installed, but not everything in it is working:"), text)
    assert.is_true(containsWrapped(text, name .. " first"), text)
    assert.is_true(containsWrapped(text, name .. " second"), text)
    assert.is_true(containsWrapped(text, "markup <b>bold</b> quote"), text)
  end)
end)

describe("Tests the functionality of installPackageFromUrl", function()
  local downloadedName = minimalPackage .. ".mpackage"

  it("downloads the package, installs it and tidies the download away", function()
    defer(function()
      removeFixturePackage(minimalPackage)
      os.remove(getMudletHomeDir() .. "/" .. downloadedName)
    end)
    assert.is_true(waitForProfileSaveToPass(), "a profile save was still running")
    local mark = getLastLineNumber("main")
    -- a file: URL keeps this off the network while still going through
    -- downloadFile() and the sysDownloadDone handler the function registers
    local url = fileUrl(fixtureDirectory .. "/" .. downloadedName)

    installPackageFromUrl(downloadedName, url)

    local event, installedName = waitForEvent("sysInstallPackage", 10000)
    assert.equals("sysInstallPackage", event)
    assert.equals(minimalPackage, installedName)
    assert.is_true(packageInstalled(minimalPackage))
    local text = textFrom(mark)
    assert.is_true(containsWrapped(text, "Downloading package from " .. url), text)
    assert.is_true(containsWrapped(text, "installed successfully."), text)
    assert.is_false(fileExists(getMudletHomeDir() .. "/" .. downloadedName), "the downloaded copy was left in the profile")
  end)

  it("names the file, not the whole path, in the announcement", function()
    -- this only bites while the profile name holds a Lua pattern magic
    -- character ("Mudlet self-test" holds a "-"): a pattern-based strip finds
    -- nothing to match there and announces the whole path
    defer(function()
      removeFixturePackage(minimalPackage)
      os.remove(getMudletHomeDir() .. "/" .. downloadedName)
    end)
    assert.is_true(waitForProfileSaveToPass(), "a profile save was still running")
    local mark = getLastLineNumber("main")

    installPackageFromUrl(downloadedName, fileUrl(fixtureDirectory .. "/" .. downloadedName))

    waitForEvent("sysInstallPackage", 10000)
    assert.is_true(containsWrapped(textFrom(mark), "Package '" .. downloadedName .. "' installed successfully."), textFrom(mark))
  end)

  it("installs a download that finishes while the profile is being saved", function()
    local originalVerbosePackageInstall = _G.verbosePackageInstall
    defer(function()
      _G.verbosePackageInstall = originalVerbosePackageInstall
      removeFixturePackage(minimalPackage)
      os.remove(getMudletHomeDir() .. "/" .. downloadedName)
    end)
    assert.is_true(waitForProfileSaveToPass(), "a profile save was still running")
    local destination = getMudletHomeDir() .. "/" .. downloadedName
    -- The save starts inside the download handler's own call to install, so it is certainly running
    -- when the install is asked for: anonymous handlers run in no set order, so a sysDownloadDone
    -- handler of this spec's own could just as well run after the install
    local savedFirst = false
    _G.verbosePackageInstall = function(path, ...)
      if path == destination then
        -- a save already running serves as well, such as one an earlier spec's install owed the profile
        local saved, err = saveProfile()
        savedFirst = saved == true or contains(err, "a save is already in progress")
      end
      return originalVerbosePackageInstall(path, ...)
    end

    installPackageFromUrl(downloadedName, fileUrl(fixtureDirectory .. "/" .. downloadedName))

    local event = waitForEvent("sysInstallPackage", 10000)
    assert.is_true(savedFirst, "SETUP: no profile save was started before the install")
    assert.equals("sysInstallPackage", event)
    assert.is_true(packageInstalled(minimalPackage))
    assert.is_false(fileExists(destination), "the downloaded copy was left in the profile")
  end)

  it("reports a download that failed and installs nothing", function()
    local missingName = "mudlet-spec-never-downloadable.mpackage"
    defer(function() os.remove(getMudletHomeDir() .. "/" .. missingName) end)
    local mark = getLastLineNumber("main")

    installPackageFromUrl(missingName, fileUrl(fixtureDirectory .. "/" .. missingName))

    local event = waitForEvent("sysDownloadError", 10000)
    assert.equals("sysDownloadError", event)
    pumpEvents(200)
    assert.is_false(packageInstalled("mudlet-spec-never-downloadable"))
    local text = textFrom(mark)
    -- the warning only means something paired with the download it reports on
    assert.is_true(containsWrapped(text, "Downloading package from"), text)
    assert.is_true(containsWrapped(text, "[ WARN ]"), text)
  end)

  -- Stand-ins for downloadFile() and the install it leads to, so that the
  -- downloads finish in the order a spec raises them and nothing is installed.
  -- Set on _G because a spec's own globals are sandboxed from Other.lua's.
  local function fakeDownloads(fakeDownloadFile)
    local realDownloadFile, realVerboseInstall = _G.downloadFile, _G.verbosePackageInstall
    local installed = {}
    defer(function()
      _G.downloadFile, _G.verbosePackageInstall = realDownloadFile, realVerboseInstall
    end)
    -- runs first: a spec that failed before its download finished would otherwise
    -- leave that download pending, and the next spec's install of the file refused
    defer(function()
      raiseEvent("sysDownloadError", "mudlet-spec-cleanup", getMudletHomeDir() .. "/" .. downloadedName)
    end)
    _G.downloadFile = fakeDownloadFile or function() return true end
    _G.verbosePackageInstall = function(path) installed[#installed + 1] = path end
    return installed
  end

  it("still installs its own download when another one finishes first", function()
    local installed = fakeDownloads()
    local destination = getMudletHomeDir() .. "/" .. downloadedName
    local mark = getLastLineNumber("main")

    assert.is_true(installPackageFromUrl(downloadedName, "http://127.0.0.1/" .. downloadedName))
    raiseEvent("sysDownloadDone", getMudletHomeDir() .. "/mudlet-spec-some-other-download.txt")
    raiseEvent("sysDownloadDone", destination)

    assert.same({destination}, installed)
    -- and with its download done, a later one to the same file is not installed again
    raiseEvent("sysDownloadDone", destination)
    assert.same({destination}, installed)
    -- nor a late error for it reported
    raiseEvent("sysDownloadError", "mudlet-spec-late-error", destination)
    assert.is_false(containsWrapped(textFrom(mark), "mudlet-spec-late-error"), textFrom(mark))
  end)

  it("still reports its own failure when another download fails first", function()
    local installed = fakeDownloads()
    local destination = getMudletHomeDir() .. "/" .. downloadedName
    local mark = getLastLineNumber("main")

    installPackageFromUrl(downloadedName, "http://127.0.0.1/" .. downloadedName)
    raiseEvent("sysDownloadError", "mudlet-spec-other-error", getMudletHomeDir() .. "/mudlet-spec-some-other-download.txt")
    raiseEvent("sysDownloadError", "mudlet-spec-own-error", destination)

    local text = textFrom(mark)
    assert.is_false(containsWrapped(text, "mudlet-spec-other-error"), text)
    assert.is_true(containsWrapped(text, "mudlet-spec-own-error"), text)
    -- and with its download failed, a late completion is not installed
    raiseEvent("sysDownloadDone", destination)
    assert.same({}, installed)
  end)

  it("says why a download was refused, and installs nothing later", function()
    local installed = fakeDownloads(function() return nil, "mudlet-spec-refusal" end)
    local destination = getMudletHomeDir() .. "/" .. downloadedName
    local url = "http://127.0.0.1/" .. downloadedName
    local mark = getLastLineNumber("main")

    local ok, reason = installPackageFromUrl(downloadedName, url)

    assert.is_nil(ok)
    assert.equals("Could not download package from " .. url .. ": mudlet-spec-refusal", reason)
    local text = textFrom(mark)
    assert.is_true(containsWrapped(text, reason), text)
    assert.is_false(containsWrapped(text, "Downloading package from"), text)
    -- installPackage() hands a URL on, and the refusal with it
    assert.same({nil, reason}, {installPackage(url)})
    -- a download that never started leaves nothing waiting for one to the same file
    raiseEvent("sysDownloadDone", destination)
    assert.same({}, installed)
  end)

  it("says why the real downloadFile() refused a download, and installs nothing later", function()
    local realVerboseInstall = _G.verbosePackageInstall
    local installed = {}
    defer(function() _G.verbosePackageInstall = realVerboseInstall end)
    _G.verbosePackageInstall = function(path) installed[#installed + 1] = path end
    local mark = getLastLineNumber("main")

    local ok, reason = installPackageFromUrl(downloadedName, "")

    assert.is_nil(ok)
    assert.is_truthy(tostring(reason):find("Could not download package from : url is invalid", 1, true), tostring(reason))
    local text = textFrom(mark)
    assert.is_true(containsWrapped(text, "Could not download package from"), text)
    assert.is_false(containsWrapped(text, "Downloading package from"), text)
    raiseEvent("sysDownloadDone", getMudletHomeDir() .. "/" .. downloadedName)
    assert.same({}, installed)
  end)

  it("shows a refusal reason holding markup as it is", function()
    fakeDownloads(function() return nil, "mudlet-spec <b>bold</b> <255,0,0>red" end)
    local mark = getLastLineNumber("main")

    installPackageFromUrl(downloadedName, "http://127.0.0.1/" .. downloadedName)

    assert.is_true(containsWrapped(textFrom(mark), "mudlet-spec <b>bold</b> <255,0,0>red"), textFrom(mark))
  end)

  it("leaves nothing waiting for a download that raised an error", function()
    local installed = fakeDownloads(function() error("mudlet-spec-raised", 0) end)
    local destination = getMudletHomeDir() .. "/" .. downloadedName

    assert.has_error(function() installPackageFromUrl(downloadedName, "http://127.0.0.1/" .. downloadedName) end,
                     "mudlet-spec-raised")

    raiseEvent("sysDownloadDone", destination)
    assert.same({}, installed)
  end)

  it("is used up and tidies the download away even when the install raises", function()
    fakeDownloads()
    local destination = getMudletHomeDir() .. "/" .. downloadedName
    defer(function() os.remove(destination) end)
    local attempts = 0
    _G.verbosePackageInstall = function()
      attempts = attempts + 1
      error("mudlet-spec-install-raised")
    end
    local file = assert(io.open(destination, "w"))
    file:write("not a package")
    file:close()

    installPackageFromUrl(downloadedName, "http://127.0.0.1/" .. downloadedName)
    raiseEvent("sysDownloadDone", destination)
    raiseEvent("sysDownloadDone", destination)

    assert.equals(1, attempts)
    assert.is_false(fileExists(destination), "the download was left in the profile")
  end)

  it("lets a retry through once the pending download has made no progress for a while", function()
    local installed = fakeDownloads()
    local destination = getMudletHomeDir() .. "/" .. downloadedName
    local stalledUrl = "http://127.0.0.1/stalled/" .. downloadedName
    local retryUrl = "http://127.0.0.1/retry/" .. downloadedName
    local realTime = _G.os.time
    defer(function() _G.os.time = realTime end)
    local now = realTime()
    _G.os.time = function() return now end

    assert.is_true(installPackageFromUrl(downloadedName, stalledUrl))
    now = now + 25
    raiseEvent("sysDownloadFileProgress", stalledUrl, 10, 1000)
    now = now + 25
    assert.is_nil((installPackageFromUrl(downloadedName, retryUrl)), "a download making progress was taken over")
    now = now + 10
    assert.is_true(installPackageFromUrl(downloadedName, retryUrl))

    -- the stalled download no longer claims a completion of the file
    raiseEvent("sysDownloadDone", destination)
    raiseEvent("sysDownloadDone", destination)
    assert.same({destination}, installed)
  end)

  it("lets the package being installed download its own file again", function()
    local installed = fakeDownloads()
    local destination = getMudletHomeDir() .. "/" .. downloadedName
    local updateUrl = "http://127.0.0.1/update/" .. downloadedName
    local again
    _G.verbosePackageInstall = function(path)
      installed[#installed + 1] = path
      if #installed == 1 then
        again = {installPackageFromUrl(downloadedName, updateUrl)}
      end
    end

    installPackageFromUrl(downloadedName, "http://127.0.0.1/" .. downloadedName)
    raiseEvent("sysDownloadDone", destination)

    assert.same({true}, again)
    raiseEvent("sysDownloadDone", destination)
    assert.same({destination, destination}, installed)
  end)

  it("has verbosePackageInstall() of a URL announce the download, not an install", function()
    local realVerboseInstall = _G.verbosePackageInstall
    local url = "http://127.0.0.1/" .. downloadedName
    local installed = fakeDownloads()
    local mark = getLastLineNumber("main")

    realVerboseInstall(url)

    local text = textFrom(mark)
    assert.is_true(containsWrapped(text, "Downloading package from " .. url), text)
    assert.is_false(containsWrapped(text, "installed successfully"), text)
    assert.same({}, installed)
    raiseEvent("sysDownloadDone", getMudletHomeDir() .. "/" .. downloadedName)
    assert.same({getMudletHomeDir() .. "/" .. downloadedName}, installed)
  end)

  it("has verbosePackageInstall() of a refused URL report it once", function()
    local realVerboseInstall = _G.verbosePackageInstall
    local url = "http://127.0.0.1/" .. downloadedName
    fakeDownloads(function() return nil, "mudlet-spec-refusal" end)
    local mark = getLastLineNumber("main")

    realVerboseInstall(url)

    local text = textFrom(mark)
    assert.is_true(containsWrapped(text, "Could not download package from " .. url .. ": mudlet-spec-refusal"), text)
    assert.is_false(containsWrapped(text, "Installing '"), text)
  end)

  it("refuses a second download of a file that is still being downloaded", function()
    local installed = fakeDownloads()
    local destination = getMudletHomeDir() .. "/" .. downloadedName
    local mark = getLastLineNumber("main")

    assert.is_true(installPackageFromUrl(downloadedName, "http://127.0.0.1/a/" .. downloadedName))
    local ok, reason = installPackageFromUrl(downloadedName, "http://127.0.0.1/b/" .. downloadedName)

    assert.is_nil(ok)
    assert.is_true(containsWrapped(tostring(reason), "Package '" .. downloadedName .. "' is already being downloaded."), tostring(reason))
    assert.is_true(containsWrapped(textFrom(mark), "is already being downloaded"), textFrom(mark))
    raiseEvent("sysDownloadDone", destination)
    raiseEvent("sysDownloadDone", destination)
    assert.same({destination}, installed)
    -- and once that one is done, the file can be downloaded again
    assert.is_true(installPackageFromUrl(downloadedName, "http://127.0.0.1/b/" .. downloadedName))
    raiseEvent("sysDownloadDone", destination)
    assert.same({destination, destination}, installed)
  end)
end)

describe("Tests the functionality of packageDrop", function()
  it("hands a dropped package file to the installer", function()
    -- The file is one that is not there: what this is about is that dropping
    -- reaches the installer with the path that was dropped, and installing for
    -- real costs two profile saves that verbosePackageInstall's own spec has
    -- already paid for.
    local path = fixtureDirectory .. "/mudlet-spec-there-is-no-such-drop.mpackage"
    assert.is_true(waitForProfileSaveToPass(), "a profile save was still running")
    local mark = getLastLineNumber("main")

    -- raised rather than called so that the handler registration in Other.lua
    -- is what is being tested as well
    raiseEvent("sysDropEvent", path, "mpackage", 10, 10, "main")

    local text = textFrom(mark)
    assert.is_true(containsWrapped(text, "Installing '" .. path .. "' failed:"), text)
    assert.is_false(packageInstalled("mudlet-spec-there-is-no-such-drop"))
  end)

  it("hands on every kind of file Mudlet installs", function()
    -- same trick as above, so that narrowing the list of suffixes Mudlet
    -- accepts cannot go unnoticed
    assert.is_true(waitForProfileSaveToPass(), "a profile save was still running")

    for _, suffix in ipairs({"xml", "zip", "trigger"}) do
      local path = fixtureDirectory .. "/mudlet-spec-there-is-no-such-drop." .. suffix
      local mark = getLastLineNumber("main")

      packageDrop("sysDropEvent", path, suffix)

      local text = textFrom(mark)
      assert.is_true(containsWrapped(text, "Installing '" .. path .. "' failed:"), suffix .. ": " .. text)
    end
  end)

  it("hands on a file whose suffix is in capitals", function()
    assert.is_true(waitForProfileSaveToPass(), "a profile save was still running")
    local path = fixtureDirectory .. "/mudlet-spec-there-is-no-such-drop.MPACKAGE"
    local mark = getLastLineNumber("main")

    packageDrop("sysDropEvent", path, "MPACKAGE")

    local text = textFrom(mark)
    assert.is_true(containsWrapped(text, "Installing '" .. path .. "' failed:"), text)
  end)

  it("ignores a drop whose suffix is not a string, as it always did", function()
    local mark = getLastLineNumber("main")

    assert.has_no.errors(function()
      packageDrop("sysDropEvent", fixtureDirectory .. "/mudlet-spec-there-is-no-such-drop.mpackage", 5)
    end)

    assert.are.equal(mark, getLastLineNumber("main"))
  end)

  it("ignores a file whose type Mudlet does not install", function()
    assert.is_true(waitForProfileSaveToPass(), "a profile save was still running")
    local mark = getLastLineNumber("main")

    assert.equals(0, select('#', packageDrop("sysDropEvent", fixtureDirectory .. "/" .. minimalPackage .. ".mpackage", "exe")))

    assert.is_false(packageInstalled(minimalPackage))
    -- an install that was attempted says so either way round, so neither
    -- announcement having been made is what proves the drop was turned away
    local text = textFrom(mark)
    assert.is_false(containsWrapped(text, "installed successfully."), text)
    assert.is_false(containsWrapped(text, "failed:"), text)
  end)
end)

describe("Tests the functionality of packageUrlDrop", function()
  -- installPackageFromUrl() announces the download while the call is still on
  -- the stack, so that line on the console separates a drop that was passed on
  -- from one that was turned away without any waiting. Nothing listens on the
  -- port below, so the download a passed-on drop starts cannot leave the
  -- machine.
  local droppedUrl = "http://127.0.0.1:1/mudlet-spec-dropped.mpackage"

  local function announcedADownload(mark)
    return containsWrapped(textFrom(mark), "Downloading package from")
  end

  it("hands a dropped package URL to the downloader", function()
    defer(function() os.remove(getMudletHomeDir() .. "/mudlet-spec-dropped.mpackage") end)
    local mark = getLastLineNumber("main")

    packageUrlDrop("sysDropUrlEvent", droppedUrl, "http")

    assert.is_true(containsWrapped(textFrom(mark), "Downloading package from " .. droppedUrl), textFrom(mark))
    -- let the refused connection be reported here rather than in a later spec
    waitForEvent("sysDownloadError", 5000)
    assert.is_false(packageInstalled("mudlet-spec-dropped"))
  end)

  it("ignores a URL whose scheme it does not handle", function()
    -- the scheme is a separate argument from the URL, so the URL is one the
    -- spec above proved would otherwise be downloaded
    local mark = getLastLineNumber("main")

    assert.equals(0, select('#', packageUrlDrop("sysDropUrlEvent", droppedUrl, "ftp")))

    assert.is_false(announcedADownload(mark))
  end)

  -- Stands in for downloadFile() and records what it was asked for, so nothing
  -- leaves the machine. Set on _G because a spec's own globals are sandboxed
  -- from Other.lua's.
  local function recordDownloads()
    local realDownloadFile = _G.downloadFile
    local asked = {}
    defer(function()
      _G.downloadFile = realDownloadFile
      -- disarms the handlers installPackageFromUrl() left waiting for each download
      for _, request in ipairs(asked) do
        raiseEvent("sysDownloadError", "mudlet-spec-cleanup", request.destination)
      end
    end)
    _G.downloadFile = function(destination, url)
      asked[#asked + 1] = {destination = destination, url = url}
      return true
    end
    return asked
  end

  it("downloads a package URL that carries a query string or fragment", function()
    local asked = recordDownloads()
    local urls = {
      "https://127.0.0.1:1/mudlet-spec-query.mpackage?raw=true",
      "https://127.0.0.1:1/mudlet-spec-fragment.zip#readme",
      "https://127.0.0.1:1/mudlet-spec-both.xml?dl=1#top",
      "https://127.0.0.1:1/mudlet-spec-versioned.mpackage?v=1.2.3",
    }

    for _, url in ipairs(urls) do
      packageUrlDrop("sysDropUrlEvent", url, "https")
    end

    assert.same({
      {destination = getMudletHomeDir() .. "/mudlet-spec-query.mpackage", url = urls[1]},
      {destination = getMudletHomeDir() .. "/mudlet-spec-fragment.zip", url = urls[2]},
      {destination = getMudletHomeDir() .. "/mudlet-spec-both.xml", url = urls[3]},
      {destination = getMudletHomeDir() .. "/mudlet-spec-versioned.mpackage", url = urls[4]},
    }, asked)
  end)

  it("still hands a URL with no file name in it to the plain installer", function()
    local asked = recordDownloads()

    local ok, reason = installPackage("http://127.0.0.1:1/mudlet-spec-download?id=5")

    assert.is_nil(ok)
    assert.is_truthy(reason)
    assert.same({}, asked)
  end)

  it("downloads a package URL whose suffix is in capitals", function()
    local asked = recordDownloads()
    local url = "http://127.0.0.1:1/mudlet-spec-capitals.MPACKAGE"

    installPackage(url)

    assert.same({{destination = getMudletHomeDir() .. "/mudlet-spec-capitals.MPACKAGE", url = url}}, asked)
  end)

  it("still downloads a URL whose query names the package file, under the name it always had", function()
    local asked = recordDownloads()
    local urls = {
      "http://127.0.0.1:1/get.php?file=mudlet-spec-named.mpackage",
      -- the path names a package too, but scripts have had the query's name win
      "http://127.0.0.1:1/mudlet-spec-index.xml?file=mudlet-spec-named.mpackage",
      "http://127.0.0.1:1/Mudlet-Spec.Named-1.0.mpackage",
    }

    for _, url in ipairs(urls) do
      installPackage(url)
    end

    assert.same({
      {destination = getMudletHomeDir() .. "/get.php?file=mudlet-spec-named.mpackage", url = urls[1]},
      {destination = getMudletHomeDir() .. "/mudlet-spec-index.xml?file=mudlet-spec-named.mpackage", url = urls[2]},
      {destination = getMudletHomeDir() .. "/Mudlet-Spec.Named-1.0.mpackage", url = urls[3]},
    }, asked)
  end)

  it("does not download a URL that is not a package file", function()
    -- no save to wait for: a URL with the wrong suffix is handed to the plain
    -- installer, which gives up on opening it as a file before installing
    -- anything
    local mark = getLastLineNumber("main")

    packageUrlDrop("sysDropUrlEvent", "http://127.0.0.1:1/mudlet-spec-not-a-package.txt", "http")

    assert.is_false(announcedADownload(mark))
  end)

  it("does not download a URL that is not a package file once its query is cut off", function()
    local asked = recordDownloads()

    packageUrlDrop("sysDropUrlEvent", "http://127.0.0.1:1/mudlet-spec-not-a-package.txt?raw=true", "http")
    packageUrlDrop("sysDropUrlEvent", "http://127.0.0.1:1/mudlet-spec-page.html?file=x.mpackage&y=1", "http")

    assert.same({}, asked)
  end)

  it("reports a package URL with a query string as downloading, not as a failed install", function()
    local asked = recordDownloads()
    local url = "https://127.0.0.1:1/mudlet-spec-verbose.mpackage?raw=true"
    local mark = getLastLineNumber("main")

    verbosePackageInstall(url)

    assert.same({{destination = getMudletHomeDir() .. "/mudlet-spec-verbose.mpackage", url = url}}, asked)
    local text = textFrom(mark)
    assert.is_falsy(text:find("failed:", 1, true), text)
  end)
end)

-- A package written by a newer Mudlet carries elements this one has never heard
-- of, and the reader is meant to walk past each of them and go on reading. It
-- has a separate "anything else" arm inside every container it parses, so one
-- file with an intruder in each of them is what holds all of those to it at
-- once.
describe("Tests importing a package XML holding elements this Mudlet does not know", function()
  local name = "mudlet-spec-unknown-elements"
  local xml = getMudletHomeDir() .. "/" .. name .. ".xml"
  local triggerPattern = "mudlet spec walked past the unknown"

  setup(function()
    writePackageXml(xml, table.concat({
      '<FromALaterMudlet setting="1">ignored</FromALaterMudlet>',
      '<TriggerPackage>',
      '<FromALaterMudlet/>',
      '<Trigger isActive="yes" isFolder="no" isTempTrigger="no" isMultiline="no" isPerlSlashGOption="no"',
      '         isColorizerTrigger="no" isFilterTrigger="no" isSoundTrigger="no" isColorTrigger="no">',
      '<name>' .. name .. ' trigger</name>',
      '<script>mudletSpecUnknownElements.trigger = true</script>',
      '<triggerType>0</triggerType><conditonLineDelta>0</conditonLineDelta><mStayOpen>0</mStayOpen>',
      '<mCommand></mCommand><packageName></packageName>',
      '<regexCodeList><string>' .. triggerPattern .. '</string><notAString/></regexCodeList>',
      '<regexCodePropertyList><integer>0</integer><notAnInteger/></regexCodePropertyList>',
      '<fromALaterMudlet>1</fromALaterMudlet>',
      '</Trigger>',
      '</TriggerPackage>',
      '<TimerPackage>',
      '<FromALaterMudlet/>',
      '<Timer isActive="no" isFolder="no" isTempTimer="no">',
      '<name>' .. name .. ' timer</name><packageName></packageName><script></script>',
      '<command></command><time>00:00:30.000</time><fromALaterMudlet/>',
      '</Timer>',
      '</TimerPackage>',
      '<AliasPackage>',
      '<FromALaterMudlet/>',
      '<Alias isActive="yes" isFolder="no">',
      '<name>' .. name .. ' alias</name><packageName></packageName>',
      '<script>mudletSpecUnknownElements.alias = true</script>',
      '<command></command><regex>^' .. name .. '$</regex><fromALaterMudlet/>',
      '</Alias>',
      '</AliasPackage>',
      '<ActionPackage>',
      '<FromALaterMudlet/>',
      '<Action isActive="no" isFolder="no" isPushButton="no" isFlatButton="no" useCustomLayout="no">',
      '<name>' .. name .. ' button</name><packageName></packageName><script></script><css></css>',
      '<commandButtonUp></commandButtonUp><commandButtonDown></commandButtonDown><icon></icon>',
      '<orientation>0</orientation><location>0</location><posX>0</posX><posY>0</posY>',
      '<mButtonState>1</mButtonState><sizeX>0</sizeX><sizeY>0</sizeY><buttonColumn>1</buttonColumn>',
      -- dropped from the format, and still in every file saved before it was
      '<buttonColor>#ffffff</buttonColor>',
      '<buttonFillerOffset>0</buttonFillerOffset><buttonRotation>0</buttonRotation><fromALaterMudlet/>',
      '</Action>',
      '</ActionPackage>',
      '<ScriptPackage>',
      '<FromALaterMudlet/>',
      '<Script isActive="yes" isFolder="no">',
      '<name>' .. name .. ' script</name><packageName></packageName>',
      '<script>mudletSpecUnknownElements.script = true</script>',
      '<eventHandlerList><notAString/></eventHandlerList><fromALaterMudlet/>',
      '</Script>',
      '</ScriptPackage>',
      '<KeyPackage>',
      '<FromALaterMudlet/>',
      '<Key isActive="yes" isFolder="no">',
      '<name>' .. name .. ' key</name><packageName></packageName><script></script>',
      '<command></command><keyCode>16777268</keyCode><keyModifier>67108864</keyModifier>',
      '<fromALaterMudlet/>',
      '</Key>',
      '</KeyPackage>',
      '<VariablePackage>',
      '<HiddenVariables><name>mudletSpecUnknownElementsHidden</name></HiddenVariables>',
      '<FromALaterMudlet/>',
      '</VariablePackage>',
      '<HelpPackage><helpURL>https://example.invalid/' .. name .. '</helpURL></HelpPackage>',
    }, "\n"))
    _G.mudletSpecUnknownElements = {}
    installAndConfirm(installPackage, xml, function() return packageInstalled(name) end, "the package " .. name)
  end)

  teardown(function()
    removeFixturePackage(name)
    os.remove(xml)
    _G.mudletSpecUnknownElements = nil
  end)

  it("installs every item the file holds either side of an element it skipped", function()
    assert.equals(1, exists(name .. " trigger", "trigger"))
    assert.equals(1, exists(name .. " timer", "timer"))
    assert.equals(1, exists(name .. " alias", "alias"))
    assert.equals(1, exists(name .. " button", "button"))
    assert.equals(1, exists(name .. " script", "script"))
    assert.equals(1, exists(name .. " key", "keybind"))
  end)

  it("runs the script that followed an unknown element", function()
    assert.is_true(mudletSpecUnknownElements.script == true, "the script after the skipped element never ran")
  end)

  it("keeps the pattern that sat beside one that is not a string", function()
    assert.is_nil(mudletSpecUnknownElements.trigger)

    feedTriggers("\n" .. triggerPattern .. "\n")
    pumpEvents(50)

    assert.is_true(mudletSpecUnknownElements.trigger == true, "the trigger's only pattern was lost")
  end)

  it("keeps the alias that followed an unknown element", function()
    assert.is_nil(mudletSpecUnknownElements.alias)

    expandAlias(name, false)

    assert.is_true(mudletSpecUnknownElements.alias == true, "the alias after the skipped element never matched")
  end)
end)

-- A package's VariablePackage is read the way a profile load reads its saved
-- variables, so it can hand the reader the text a save holds for a number. Lua
-- writes numbers with printf, so that text is however the platform that saved
-- the profile spells NaN and infinity, this one included.
describe("Tests reading the ways a save spells NaN and infinity", function()
  local name = "mudlet-spec-saved-number"
  local xml = getMudletHomeDir() .. "/" .. name .. ".xml"
  local function variable(variableName, value)
    return '<Variable><name>' .. variableName .. '</name><keyType>4</keyType><value>' .. value .. '</value><valueType>3</valueType></Variable>'
  end
  local function stringUnderNumberKey(key, value)
    return '<Variable><name>' .. key .. '</name><keyType>3</keyType><value>' .. value .. '</value><valueType>4</valueType></Variable>'
  end
  local nanSpellings = {
    thisBuildsNan = tostring(0/0),
    glibcNan = "-nan",
    ucrtNan = "-nan(ind)",
    ucrtPositiveNan = "nan(ind)",
    ucrtSignallingNan = "nan(snan)",
    ucrtNegativeSignallingNan = "-nan(snan)",
    msvcrtNan = "-1.#IND",
    msvcrtPositiveNan = "1.#IND",
    msvcrtQuietNan = "1.#QNAN",
    msvcrtNegativeQuietNan = "-1.#QNAN",
    msvcrtSignallingNan = "1.#SNAN",
    msvcrtNegativeSignallingNan = "-1.#SNAN",
    upperCaseNan = "-NAN",
    mixedCaseNan = "1.#qnan",
    paddedNan = " -nan ",
  }

  setup(function()
    local body = {
      '<VariablePackage>',
      '<VariableGroup><name>mudletSpecSavedNumber</name><keyType>4</keyType><value></value><valueType>5</valueType>',
    }
    for variableName, spelling in pairs(nanSpellings) do
      body[#body + 1] = variable(variableName, spelling)
    end
    for _, line in ipairs({
      variable("thisBuildsInfinity", tostring(math.huge)),
      variable("thisBuildsNegativeInfinity", tostring(-math.huge)),
      variable("msvcrtInfinity", "1.#INF"),
      variable("msvcrtNegativeInfinity", "-1.#INF"),
      variable("paddedInfinity", "1.#INF "),
      variable("notANumber", "banana"),
      '</VariableGroup>',
      -- a number key goes through the same text, so msvcrt's infinities must
      -- not collapse onto key 0 and take its place
      '<VariableGroup><name>mudletSpecSavedNumberKeys</name><keyType>4</keyType><value></value><valueType>5</valueType>',
      stringUnderNumberKey("0", "zero"),
      stringUnderNumberKey("1.#INF", "top"),
      stringUnderNumberKey("-1.#INF", "bottom"),
      '</VariableGroup>',
      '<VariableGroup><name>mudletSpecSavedNumberTables</name><keyType>4</keyType><value></value><valueType>5</valueType>',
      '<VariableGroup><name>0</name><keyType>3</keyType><value></value><valueType>5</valueType>',
      '<Variable><name>inner</name><keyType>4</keyType><value>zero</value><valueType>4</valueType></Variable>',
      '</VariableGroup>',
      '<VariableGroup><name>1.#INF</name><keyType>3</keyType><value></value><valueType>5</valueType>',
      '<Variable><name>inner</name><keyType>4</keyType><value>top</value><valueType>4</valueType></Variable>',
      '</VariableGroup>',
      '</VariableGroup>',
      '</VariablePackage>',
    }) do
      body[#body + 1] = line
    end
    writePackageXml(xml, table.concat(body, "\n"))
    installAndConfirm(installPackage, xml, function() return packageInstalled(name) end, "the package " .. name)
    assert.is_table(mudletSpecSavedNumber, "the package did not create mudletSpecSavedNumber")
    assert.is_table(mudletSpecSavedNumberKeys, "the package did not create mudletSpecSavedNumberKeys")
    assert.is_table(mudletSpecSavedNumberTables, "the package did not create mudletSpecSavedNumberTables")
  end)

  teardown(function()
    _G.mudletSpecSavedNumber = nil
    _G.mudletSpecSavedNumberKeys = nil
    _G.mudletSpecSavedNumberTables = nil
    removeFixturePackage(name)
    os.remove(xml)
  end)

  it("reads each way a save spells NaN back as NaN", function()
    for variableName, spelling in pairs(nanSpellings) do
      local value = mudletSpecSavedNumber[variableName]
      assert.is_number(value, variableName .. " (" .. spelling .. ")")
      assert.are_not.equal(value, value, variableName .. " (" .. spelling .. ") did not come back as NaN")
    end
  end)

  it("reads each way a save spells infinity back as infinity", function()
    assert.equals(math.huge, mudletSpecSavedNumber.thisBuildsInfinity)
    assert.equals(-math.huge, mudletSpecSavedNumber.thisBuildsNegativeInfinity)
    assert.equals(math.huge, mudletSpecSavedNumber.msvcrtInfinity)
    assert.equals(-math.huge, mudletSpecSavedNumber.msvcrtNegativeInfinity)
    assert.equals(math.huge, mudletSpecSavedNumber.paddedInfinity)
  end)

  it("does not take other text that holds nan for a NaN", function()
    assert.equals(0, mudletSpecSavedNumber.notANumber)
  end)

  it("reads msvcrt's infinities back as number keys of their own", function()
    assert.equals("zero", mudletSpecSavedNumberKeys[0])
    assert.equals("top", mudletSpecSavedNumberKeys[math.huge])
    assert.equals("bottom", mudletSpecSavedNumberKeys[-math.huge])
  end)

  it("reads msvcrt's infinity back as the number key of a table", function()
    assert.is_table(mudletSpecSavedNumberTables[0], "the table under key 0 is missing")
    assert.equals("zero", mudletSpecSavedNumberTables[0].inner)
    assert.is_table(mudletSpecSavedNumberTables[math.huge], "the table under math.huge is missing")
    assert.equals("top", mudletSpecSavedNumberTables[math.huge].inner)
  end)
end)

-- A pattern type is stored as a bare number, so a file from a later Mudlet can
-- name a type this one has no code for. Rather than drop the pattern - which
-- would silently shift every later pattern's type by one, since the two lists
-- are matched up by position - the reader keeps it as a substring and says so.
describe("Tests importing a trigger whose pattern types this Mudlet cannot read", function()
  local name = "mudlet-spec-unknown-pattern-types"
  local xml = getMudletHomeDir() .. "/" .. name .. ".xml"
  local text

  setup(function()
    writePackageXml(xml, table.concat({
      '<TriggerPackage>',
      '<Trigger isActive="yes" isFolder="no" isTempTrigger="no" isMultiline="no" isPerlSlashGOption="no"',
      '         isColorizerTrigger="no" isFilterTrigger="no" isSoundTrigger="no" isColorTrigger="no">',
      '<name>' .. name .. ' trigger</name>',
      '<script>mudletSpecUnknownPatternType = (mudletSpecUnknownPatternType or 0) + 1</script>',
      '<triggerType>0</triggerType><conditonLineDelta>0</conditonLineDelta><mStayOpen>0</mStayOpen>',
      '<mCommand></mCommand><packageName></packageName>',
      '<regexCodeList>',
      '<string>mudlet spec pattern from the future</string>',
      '<string>mudlet spec pattern with no type</string>',
      '</regexCodeList>',
      '<regexCodePropertyList><integer>99</integer><integer>not a number</integer></regexCodePropertyList>',
      '</Trigger>',
      '</TriggerPackage>',
    }, "\n"))
    assert.is_true(waitForProfileSaveToPass(), "a profile save was still running")
    local mark = getLastLineNumber("main")
    installAndConfirm(installPackage, xml, function() return packageInstalled(name) end, "the package " .. name)
    text = textFrom(mark)
  end)

  teardown(function()
    removeFixturePackage(name)
    os.remove(xml)
    _G.mudletSpecUnknownPatternType = nil
  end)

  it("says which pattern type it could not understand", function()
    assert.is_true(containsWrapped(text, 'cannot be understood by this version of Mudlet'), text)
  end)

  it("says so again for a type that is not a number at all", function()
    assert.is_true(containsWrapped(text, 'Unable to convert: "not a number" to a number'), text)
  end)

  it("keeps both patterns, as substrings", function()
    assert.is_nil(mudletSpecUnknownPatternType)

    feedTriggers("\nholds mudlet spec pattern from the future inside\n")
    pumpEvents(50)
    assert.equals(1, mudletSpecUnknownPatternType, "the pattern with the unreadable type was dropped")

    feedTriggers("\nholds mudlet spec pattern with no type inside\n")
    pumpEvents(50)
    assert.equals(2, mudletSpecUnknownPatternType, "the pattern whose type was not a number was dropped")
  end)
end)

describe("Tests installing a package file from a later Mudlet", function()
  local name = "mudlet-spec-from-the-future"
  local xml = getMudletHomeDir() .. "/" .. name .. ".xml"

  local function writeLaterMudletXml(path, itemName, version)
    writePackageXml(path, table.concat({
      '<TriggerPackage>',
      '<Trigger isActive="yes" isFolder="no" isTempTrigger="no" isMultiline="no" isPerlSlashGOption="no"',
      '         isColorizerTrigger="no" isFilterTrigger="no" isSoundTrigger="no" isColorTrigger="no">',
      '<name>' .. itemName .. ' trigger</name><script></script>',
      '<triggerType>0</triggerType><conditonLineDelta>0</conditonLineDelta><mStayOpen>0</mStayOpen>',
      '<mCommand></mCommand><packageName></packageName>',
      '<regexCodeList><string>mudlet spec from the future</string></regexCodeList>',
      '<regexCodePropertyList><integer>0</integer></regexCodePropertyList>',
      '</Trigger>',
      '</TriggerPackage>',
    }, "\n"), version or "2.000")
  end

  -- the item folders named after the package are made before the version is read
  local function assertNoFoldersNamed(folderName)
    for _, kind in ipairs({"trigger", "timer", "alias", "script", "keybind", "button"}) do
      assert.equals(0, exists(folderName, kind), "the unreadable file left an empty " .. kind .. " folder")
    end
  end

  it("refuses to read it and says a newer Mudlet is needed", function()
    defer(function()
      removeFixturePackage(name)
      os.remove(xml)
    end)
    writeLaterMudletXml(xml, name)
    assert.is_true(waitForProfileSaveToPass(), "a profile save was still running")

    local mark = getLastLineNumber("main")
    local err = installExpectingRefusal(installPackage, xml)
    local text = textFrom(mark)

    assert.is_true(containsWrapped(text, "you need a newer Mudlet"), text)
    assert.is_true(contains(err, "you need a newer Mudlet"), tostring(err))
    -- the file is refused as a whole, so nothing in it is installed, and as
    -- nothing could be read out of it, nor is the package
    assert.equals(0, exists(name .. " trigger", "trigger"), "an unreadable file's trigger was installed anyway")
    assert.is_false(packageInstalled(name))
    assertNoFoldersNamed(name)
    -- the console has had its own alert, so the reason is one plain line
    assert.is_false(contains(err, "\n"), tostring(err))
  end)

  -- 256 wraps the byte the major version is kept in, and 4294967296, inf and nan are past the int its
  -- whole part is converted to
  it("refuses one whose version is out of range", function()
    defer(function()
      removeFixturePackage(name)
      os.remove(xml)
    end)
    for _, version in ipairs({"256", "4294967296", "inf", "nan", "-1", "-0.5"}) do
      writeLaterMudletXml(xml, name, version)
      assert.is_true(waitForProfileSaveToPass(), "a profile save was still running")

      local err = installExpectingRefusal(installPackage, xml)

      assert.is_true(contains(err, "you need a newer Mudlet"), version .. ": " .. tostring(err))
      assert.equals(0, exists(name .. " trigger", "trigger"), version .. ": an unreadable file's trigger was installed anyway")
      assert.is_false(packageInstalled(name), version)
    end
  end)

  it("leaves no empty folders behind when it is installed as a module", function()
    local moduleFromTheFuture = "mudlet-spec-module-from-the-future"
    local path = scratchDirectory .. "/" .. moduleFromTheFuture .. ".xml"
    defer(function()
      removeFixtureModule(moduleFromTheFuture)
      os.remove(path)
      lfs.rmdir(scratchDirectory)
    end)
    lfs.mkdir(scratchDirectory)
    writeLaterMudletXml(path, moduleFromTheFuture)
    assert.is_true(waitForProfileSaveToPass(), "a profile save was still running")
    local installEvents = collectEventsForSpec("sysInstall")

    installAndConfirm(installModule, path, function() return moduleInstalled(moduleFromTheFuture) end, "the module from a later Mudlet")
    pumpEvents(300)

    assert.equals(0, exists(moduleFromTheFuture .. " trigger", "trigger"), "an unreadable file's trigger was installed anyway")
    assertNoFoldersNamed(moduleFromTheFuture)
    assert.same({}, installEvents, "a module nothing could be read out of was announced as installed")
  end)
end)

-- A package XML can carry a profile's settings, read the same way a profile's
-- own save file is when it opens. A module entry there can stop short of its
-- file, sync flag and priority in a hand-edited or truncated file.
describe("Tests installing a package XML whose profile settings list an incomplete module", function()
  local name = "mudlet-spec-incomplete-module-entry"
  local moduleName = "mudlet-spec-incomplete-module"
  local xml = getMudletHomeDir() .. "/" .. name .. ".xml"

  it("installs the package and leaves the incomplete module out", function()
    defer(function()
      removeFixturePackage(name)
      os.remove(xml)
    end)
    -- Every setting a <Host> element's attributes leave out is turned off as it
    -- is read, so carry over the ones this profile has rather than change them
    -- for the specs that run after this one
    assert.is_true(waitForProfileSaveToPass(), "a profile save was still running")
    local saved, savedTo = saveProfile()
    assert.is_true(saved, tostring(savedTo))
    assert.is_true(waitForProfileSaveToPass(), "the profile save was still running")
    local settings = readFile(savedTo)
    local hostElement = settings:match("<Host%s[^>]*>")
    assert.is_string(hostElement, "the profile's save has no Host element to copy the settings of")
    local borders = {}
    for _, border in ipairs({"borderTopHeight", "borderBottomHeight", "borderLeftWidth", "borderRightWidth"}) do
      borders[#borders + 1] = settings:match("<" .. border .. ">[^<]*</" .. border .. ">") or ""
    end

    writePackageXml(xml, table.concat({
      '<HostPackage>',
      hostElement,
      table.concat(borders),
      '<mInstalledModules><key>' .. moduleName .. '</key><priority>0</priority></mInstalledModules>',
      '</Host>',
      '</HostPackage>',
      '<AliasPackage>',
      '<Alias isActive="yes" isFolder="no">',
      '<name>' .. name .. ' alias</name><packageName></packageName><script></script>',
      '<command></command><regex>^' .. name .. '$</regex>',
      '</Alias>',
      '</AliasPackage>',
    }, "\n"))

    installAndConfirm(installPackage, xml, function() return packageInstalled(name) end, "the package " .. name)

    assert.equals(1, exists(name .. " alias", "alias"), "the package's alias was not installed")
    assert.is_false(moduleInstalled(moduleName), "a module with no file to load was listed")
    assert.is_nil(getModulePath(moduleName))
  end)
end)

-- A profile or package saved by an older build can hold a border no setter
-- accepts any more, and the console takes opposite borders off its own size
describe("Tests installing a package XML whose profile settings carry an overflowing border", function()
  local name = "mudlet-spec-overflowing-border"
  local xml = getMudletHomeDir() .. "/" .. name .. ".xml"

  it("bounds each border to the range the setters accept", function()
    local bordersBefore = getBorderSizes()
    defer(function()
      setBorderSizes(bordersBefore.top, bordersBefore.right, bordersBefore.bottom, bordersBefore.left)
      removeFixturePackage(name)
      os.remove(xml)
    end)
    -- see the incomplete module spec above for why the Host element is copied
    assert.is_true(waitForProfileSaveToPass(), "a profile save was still running")
    local saved, savedTo = saveProfile()
    assert.is_true(saved, tostring(savedTo))
    assert.is_true(waitForProfileSaveToPass(), "the profile save was still running")
    local hostElement = readFile(savedTo):match("<Host%s[^>]*>")
    assert.is_string(hostElement, "the profile's save has no Host element to copy the settings of")

    writePackageXml(xml, table.concat({
      '<HostPackage>',
      hostElement,
      '<borderTopHeight>2147483640</borderTopHeight><borderBottomHeight>7</borderBottomHeight>',
      '<borderLeftWidth>-2147483640</borderLeftWidth><borderRightWidth>-1000000</borderRightWidth>',
      '</Host>',
      '</HostPackage>',
    }, "\n"))

    installAndConfirm(installPackage, xml, function() return packageInstalled(name) end, "the package " .. name)

    assert.are.same({top = 1000000, right = -1000000, bottom = 7, left = -1000000}, getBorderSizes())
  end)
end)

-- A package's Lua is compiled as the package is read in, and a script's body is
-- run there and then. Whatever does not get through that is kept all the same,
-- so that it can be opened in the editor and fixed - the rest of the package
-- installs around it. What it must not do is answer a bare "installed" and
-- leave it there: installPackage()'s return and the install events both have to
-- own up to the part of the package that is not working, so that a package
-- manager can tell a broken install from a healthy one. The console is a
-- separate question, answered by who asked for the install - see the silence
-- pinned below, and BrokenPackageNoticeTest for the other half.
describe("Tests installing a package whose Lua does not work", function()
  local name = "mudlet-spec-broken-script"
  local xml = getMudletHomeDir() .. "/" .. name .. ".xml"
  local installAnswer, installReason, consoleText
  local installEvents, packageEvents, handlers

  setup(function()
    writePackageXml(xml, table.concat({
      '<TriggerPackage>',
      '<Trigger isActive="yes" isFolder="no" isTempTrigger="no" isMultiline="no" isPerlSlashGOption="no"',
      '         isColorizerTrigger="no" isFilterTrigger="no" isSoundTrigger="no" isColorTrigger="no">',
      '<name>' .. name .. ' trigger</name><script>this is not lua(</script>',
      '<triggerType>0</triggerType><conditonLineDelta>0</conditonLineDelta><mStayOpen>0</mStayOpen>',
      '<mCommand></mCommand><packageName></packageName>',
      '<regexCodeList><string>mudlet spec broken trigger</string></regexCodeList>',
      '<regexCodePropertyList><integer>0</integer></regexCodePropertyList>',
      '</Trigger>',
      '</TriggerPackage>',
      '<ScriptPackage>',
      '<Script isActive="yes" isFolder="no">',
      '<name>' .. name .. ' script</name><packageName></packageName>',
      '<script>mudletSpecBrokenScriptMissing()</script>',
      '<eventHandlerList />',
      '</Script>',
      '<Script isActive="yes" isFolder="no">',
      '<name>' .. name .. ' sibling</name><packageName></packageName>',
      '<script>mudletSpecBrokenScriptSibling = true</script>',
      '<eventHandlerList />',
      '</Script>',
      '</ScriptPackage>',
    }, "\n"))
    local genericHandler, detailedHandler
    installEvents, genericHandler = collectEvents("sysInstall")
    packageEvents, detailedHandler = collectEvents("sysInstallPackage")
    handlers = {genericHandler, detailedHandler}
    assert.is_true(waitForProfileSaveToPass(), "a profile save was still running")
    -- the console is marked before the install because what does *not* appear
    -- there for a scripted install is part of what this block pins
    local mark = getLastLineNumber("main")
    installAnswer, installReason = installAndConfirm(installPackage, xml, function() return packageInstalled(name) end, "the package " .. name)
    consoleText = textFrom(mark)
    -- the install events are raised from a zero-timer once the install is done
    assert.is_true(waitUntil(function() return #packageEvents > 0 end, 2000), "the install events never arrived")
  end)

  teardown(function()
    for _, handler in ipairs(handlers) do
      killAnonymousEventHandler(handler)
    end
    removeFixturePackage(name)
    os.remove(xml)
    _G.mudletSpecBrokenScriptSibling = nil
  end)

  it("installs the package anyway, and everything else in it runs", function()
    assert.is_true(packageInstalled(name))
    assert.equals(1, exists(name .. " script", "script"))
    assert.equals(1, exists(name .. " trigger", "trigger"))
    assert.is_true(mudletSpecBrokenScriptSibling == true, "the other script in the package never ran")
  end)

  -- installPackage() is a script asking for the install, and a script has the
  -- answer below to report from however it likes - mpkg does. The console line
  -- is for the install a person asked for and is watching, which no Lua
  -- function can ask for; BrokenPackageNoticeTest covers that one.
  it("leaves the console alone, since a script asked for this install", function()
    assert.is_false(containsWrapped(consoleText, "are not working"), consoleText)
    assert.is_false(containsWrapped(consoleText, "mudletSpecBrokenScriptMissing"), consoleText)
  end)

  it("reports a trigger whose body does not compile as well as a script", function()
    assert.is_true(contains(installReason, name .. " trigger"), tostring(installReason))
  end)

  it("hands the reason back to whoever called installPackage()", function()
    assert.is_true(installAnswer)
    assert.is_true(contains(installReason, name .. " script"), tostring(installReason))
    assert.is_true(contains(installReason, "mudletSpecBrokenScriptMissing"), tostring(installReason))
  end)

  it("hands it back as plain text, not as the markup the editor is shown", function()
    assert.is_false(contains(installReason, "<b>"), tostring(installReason))
    assert.is_false(contains(installReason, "&quot;"), tostring(installReason))
    assert.is_true(contains(installReason, '[string "Script: ' .. name .. ' script"]'), tostring(installReason))
  end)

  -- the trigger's body does not parse, the script's parses and then raises
  it("tells a syntax error from an error raised as the body ran", function()
    local function reasonFor(item)
      local label = name .. " " .. item .. ": "
      local first = installReason:find(label, 1, true)
      assert.is_truthy(first, "no reason given for the " .. item .. ": " .. tostring(installReason))
      local start = first + #label
      local stop = installReason:find("; ", start, true)
      return installReason:sub(start, stop and stop - 1 or -1)
    end
    local triggerReason = reasonFor("trigger")
    local scriptReason = reasonFor("script")
    assert.is_truthy(triggerReason:find("Lua syntax error:", 1, true), triggerReason)
    assert.is_truthy(scriptReason:find("Lua error:", 1, true), scriptReason)
    assert.is_falsy(scriptReason:find("syntax", 1, true), "a body that parsed was reported as a syntax error: " .. scriptReason)
  end)

  it("carries the reason on sysInstall and sysInstallPackage", function()
    assert.equals(1, #installEvents)
    assert.equals(name, installEvents[1][1])
    assert.is_true(contains(installEvents[1][2], "mudletSpecBrokenScriptMissing"), tostring(installEvents[1][2]))
    assert.equals(1, #packageEvents)
    assert.equals(name, packageEvents[1][1])
    assert.is_true(contains(packageEvents[1][3], "mudletSpecBrokenScriptMissing"), tostring(packageEvents[1][3]))
  end)
end)

-- A script whose body fails as the profile opens, or is reset, is reported each
-- time, not only when its package was installed. The suite's own profile cannot be
-- reopened from inside it, so this loads a second one, which reads its own
-- console back from a script of its own.
describe("Tests opening a profile whose script fails as it loads", function()
  local name = "mudlet-spec-load-broken-script"
  local moduleName = "mudlet-spec-load-broken-module"
  local packageName = "mudlet-spec-load-broken-package"
  local directory = getMudletHomeDir():match("^(.*)[/\\]") .. "/" .. name
  -- written into the profile made here, so a profile of the same name that
  -- this spec did not make is never deleted
  local markerName = "mudlet-spec-fixture"
  local marker = directory .. "/" .. markerName
  local reportPhrase = "failed to run when the profile loaded"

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

  -- The marker goes only once everything else has, so a file that cannot be
  -- deleted yet leaves the directory still owned by this spec for the next run
  -- to finish off
  local function removeOwnedProfile()
    if not lfs.attributes(marker) then
      return
    end
    for entry in lfs.dir(directory) do
      if entry ~= "." and entry ~= ".." and entry ~= markerName then
        removeTree(directory .. "/" .. entry)
      end
    end
    for entry in lfs.dir(directory) do
      if entry ~= "." and entry ~= ".." and entry ~= markerName then
        return
      end
    end
    os.remove(marker)
    lfs.rmdir(directory)
  end

  local function loaded()
    local entry = getProfiles()[name]
    return entry ~= nil and entry.loaded
  end

  local function scriptXml(scriptName, body, attributes)
    attributes = attributes or {}
    return table.concat({
      '<Script isActive="', attributes.inactive and "no" or "yes", '" isFolder="', attributes.children and "yes" or "no", '">',
      '<name>', scriptName, '</name><packageName>', attributes.package or "", '</packageName>',
      '<script>', body, '</script>',
      '<eventHandlerList>', attributes.handler and ('<string>' .. attributes.handler .. '</string>') or "", '</eventHandlerList>',
      table.concat(attributes.children or {}),
      '</Script>',
    })
  end

  local function countReports(text)
    local count = 0
    for _ in (tostring(text):gsub("%s+", "")):gmatch((reportPhrase:gsub("%s+", ""))) do
      count = count + 1
    end
    return count
  end

  -- Opens the profile and returns a table that gains that profile's console
  -- text each time its reporter script's body runs: once as it opens, and again
  -- after every reset. A profile saved before installPackage() refused it can
  -- hold one name as both a package and a module, which sharedName sets up.
  local function openFixtureProfile(sharedName)
    local packageName = sharedName and moduleName or packageName
    assert.is_true(lfs.attributes(directory) == nil or lfs.attributes(marker) ~= nil,
      "a profile named " .. name .. " already exists and is not this spec's to delete")
    -- left behind by a run that crashed or was killed
    removeOwnedProfile()
    assert.is_nil(lfs.attributes(directory), "could not remove " .. directory .. " left behind by an earlier run")

    -- closing a profile saves the shared window layout beside the profiles
    -- directory, which the next Mudlet start reads, so put it back afterwards
    local configurationDirectory = directory:match("^(.*)[/\\][^/\\]+[/\\][^/\\]+$")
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
    defer(function()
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

    local consoleTexts = {}
    local handler = registerAnonymousEventHandler("mudletSpecLoadBrokenConsole", function(_, text, moduleRuns)
      consoleTexts[#consoleTexts + 1] = text
      consoleTexts.moduleRuns = moduleRuns
    end)
    defer(function()
      killAnonymousEventHandler(handler)
    end)
    defer(function()
      if loaded() then
        closeProfile(name)
      end
      assert.is_true(waitUntil(function() return not loaded() end, 5000), "the profile " .. name .. " did not close, so it is left on disk")
      removeOwnedProfile()
      assert.is_nil(lfs.attributes(directory), "could not remove " .. directory)
    end)

    local made, whyNot = lfs.mkdir(directory)
    assert.is_true(made, "could not make " .. directory .. ": " .. tostring(whyNot))
    local markerFile, whyNotMarked = io.open(marker, "w")
    assert.is_not_nil(markerFile, "could not write " .. marker .. ": " .. tostring(whyNotMarked))
    markerFile:close()
    made, whyNot = lfs.mkdir(directory .. "/current")
    assert.is_true(made, "could not make " .. directory .. "/current: " .. tostring(whyNot))

    -- the module's file is read again on every open, so its script fails on
    -- every open too
    local moduleFile = directory .. "/" .. moduleName .. ".xml"
    writePackageXml(moduleFile, table.concat({
      '<ScriptPackage>',
      scriptXml("mudlet-spec-load-module-script", "mudletSpecModuleRuns = (mudletSpecModuleRuns or 0) + 1 mudletSpecMissingInModule()"),
      '</ScriptPackage>',
    }))
    writePackageXml(directory .. "/current/2026-01-01#00-00-00.xml", table.concat({
      '<HostPackage><Host>',
      '<mInstalledPackages><string>', packageName, '</string></mInstalledPackages>',
      '<mInstalledModules><key>', moduleName, '</key><filepath>', moduleFile, '</filepath>',
      '<globalSave>0</globalSave><priority>-1</priority></mInstalledModules>',
      '</Host></HostPackage>',
      '<ScriptPackage>',
      scriptXml("mudlet-spec-fails-at-load", "mudletSpecMissingAtLoad()"),
      scriptXml("mudlet-spec-fixed-before-reset", "mudletSpecMissingUntilFixed()"),
      scriptXml("mudlet-spec-disabled-before-reset", "mudletSpecMissingUntilDisabled()"),
      scriptXml("mudlet-spec-inactive-fails", "mudletSpecMissingButInactive()", {inactive = true}),
      scriptXml(packageName, "", {package = packageName, children = {
        scriptXml("mudlet-spec-load-package-script", "mudletSpecMissingInPackage()"),
      }}),
      scriptXml("mudlet-spec-load-folder", "", {children = {
        scriptXml("mudlet-spec-load-folder-script", "mudletSpecMissingInFolder()"),
      }}),
      scriptXml("mudletSpecLoadResetter",
        'function mudletSpecLoadResetter() setScript("mudlet-spec-fixed-before-reset", "mudletSpecFixed = true") disableScript("mudlet-spec-disabled-before-reset") clearWindow() resetProfile() end',
        {handler = "mudletSpecLoadBrokenReset"}),
      scriptXml("mudlet-spec-load-reporter",
        'tempTimer(0, function() raiseGlobalEvent("mudletSpecLoadBrokenConsole", table.concat(getLines("main", 0, getLastLineNumber("main") + 1), "\\n"), mudletSpecModuleRuns or 0) end)'),
      '</ScriptPackage>',
    }))

    assert.is_true(loadProfile(name, true))
    assert.is_true(waitUntil(function() return #consoleTexts >= 1 end, 5000), "the other profile never reported its console")
    return consoleTexts
  end

  it("names the scripts that failed on that profile's console, once", function()
    local consoleText = openFixtureProfile()[1]

    assert.equals(1, countReports(consoleText), consoleText)
    assert.is_true(containsWrapped(consoleText, '"mudlet-spec-fails-at-load"'), consoleText)
    assert.is_true(containsWrapped(consoleText, '"mudlet-spec-fixed-before-reset"'), consoleText)
    assert.is_true(containsWrapped(consoleText, '"mudlet-spec-load-package-script"'), "a package's script was not reported: " .. consoleText)
    assert.is_true(containsWrapped(consoleText, '"mudlet-spec-load-folder-script"'), "a script inside a folder was not reported: " .. consoleText)
    assert.is_false(containsWrapped(consoleText, '"mudlet-spec-load-reporter"'), "a script that ran fine was reported too: " .. consoleText)
    assert.is_false(containsWrapped(consoleText, '"mudlet-spec-inactive-fails"'), "an inactive script was reported: " .. consoleText)
    assert.is_false(containsWrapped(consoleText, '"mudlet-spec-load-module-script"'), "a module's script was reported: " .. consoleText)
  end)

  it("runs a failing body of a module loaded before the profile's scripts only once", function()
    assert.equals(1, openFixtureProfile().moduleRuns)
  end)

  it("names them again after a reset, leaving out those fixed or disabled since", function()
    local consoleTexts = openFixtureProfile()
    assert.is_true(containsWrapped(consoleTexts[1], '"mudlet-spec-fixed-before-reset"'), consoleTexts[1])
    assert.is_true(containsWrapped(consoleTexts[1], '"mudlet-spec-disabled-before-reset"'), consoleTexts[1])
    raiseGlobalEvent("mudletSpecLoadBrokenReset")
    assert.is_true(waitUntil(function() return #consoleTexts >= 2 end, 5000), "the other profile never reported its console after the reset")
    local consoleText = consoleTexts[2]

    assert.equals(1, countReports(consoleText), consoleText)
    assert.is_true(containsWrapped(consoleText, '"mudlet-spec-fails-at-load"'), consoleText)
    assert.is_true(containsWrapped(consoleText, '"mudlet-spec-load-folder-script"'), "a body that failed again in the reset was not reported: " .. consoleText)
    assert.is_false(containsWrapped(consoleText, '"mudlet-spec-fixed-before-reset"'), "a script fixed before the reset was still reported: " .. consoleText)
    assert.is_false(containsWrapped(consoleText, '"mudlet-spec-disabled-before-reset"'), "a script disabled before the reset was still reported: " .. consoleText)
    assert.is_false(containsWrapped(consoleText, '"mudlet-spec-load-module-script"'), "a module's script was reported: " .. consoleText)
  end)

  it("names a package's script when a module has the package's name too", function()
    local consoleText = openFixtureProfile(true)[1]

    assert.is_true(containsWrapped(consoleText, '"mudlet-spec-load-package-script"'), "a package's script was not reported: " .. consoleText)
    assert.is_false(containsWrapped(consoleText, '"mudlet-spec-load-module-script"'), "a module's script was reported: " .. consoleText)
  end)
end)

-- The same failure the way a player meets it: an archive, whose XML files are
-- read one at a time, holding more than one script that stops with an error.
describe("Tests installing a package archive whose scripts stop with an error", function()
  local name = "mudlet-spec-brokenscripts"
  local installAnswer, installReason, consoleText, runsBefore

  setup(function()
    runsBefore = mudletSpecBrokenScriptsRuns or 0
    assert.is_true(waitForProfileSaveToPass(), "a profile save was still running")
    local mark = getLastLineNumber("main")
    installAnswer, installReason = installAndConfirm(installPackage, fixtureDirectory .. "/" .. name .. ".mpackage",
                                                     function() return packageInstalled(name) end, "the fixture package " .. name)
    consoleText = textFrom(mark)
  end)

  teardown(function()
    removeFixturePackage(name)
    _G.mudletSpecBrokenScriptsRuns = nil
  end)

  it("installs it, and the script with nothing wrong with it runs", function()
    assert.is_true(packageInstalled(name))
    assert.is_true(installAnswer)
    assert.is_true((mudletSpecBrokenScriptsRuns or 0) > runsBefore, "the package's healthy script did not run")
  end)

  it("names each script that stopped, in the order the package lists them", function()
    assert.is_true(contains(installReason, name .. " first"), tostring(installReason))
    assert.is_true(contains(installReason, name .. " second"), tostring(installReason))
    assert.is_true(installReason:find(name .. " first", 1, true) < installReason:find(name .. " second", 1, true), installReason)
    assert.is_true(contains(installReason, "; "), tostring(installReason))
    assert.is_false(containsWrapped(consoleText, "are not working"), consoleText)
  end)

  it("gives the error text back exactly as the script produced it", function()
    -- the editor is shown this escaped and wrapped in markup, and undoing that
    -- in the wrong order would eat the script's own angle brackets or turn its
    -- "&lt;" into one
    assert.is_true(contains(installReason, 'amp & lt &lt;b&gt; markup <b>bold</b> quote " end'), tostring(installReason))
  end)
end)

-- A module is read by the same code and answered the same way. A sync reinstalls
-- the module on every profile save and on every reloadModule(), and opening the
-- profile reinstalls it too, so a console line for either would come back for as
-- long as the module is broken - at somebody who, for a module they did not
-- write, can do nothing about it. The reason still has to reach the sync's own
-- install event.
describe("Tests installing a module whose scripts stop with an error", function()
  local name = "mudlet-spec-brokenscripts"
  local installAnswer, installReason, consoleText
  local syncEvents, syncHandler

  setup(function()
    syncEvents, syncHandler = collectEvents("sysSyncInstallModule")
    assert.is_true(waitForProfileSaveToPass(), "a profile save was still running")
    local mark = getLastLineNumber("main")
    local _
    _, installAnswer, installReason = installFixtureModule(name)
    consoleText = textFrom(mark)
  end)

  teardown(function()
    killAnonymousEventHandler(syncHandler)
    removeFixtureModule(name)
    _G.mudletSpecBrokenScriptsRuns = nil
  end)

  it("tells installModule() what is not working, and keeps it off the console", function()
    assert.is_true(installAnswer)
    assert.is_true(contains(installReason, name .. " first"), tostring(installReason))
    assert.is_false(containsWrapped(consoleText, "are not working"), consoleText)
  end)

  it("keeps quiet when a module sync reinstalls it, but still says so on the event", function()
    local runsBefore = mudletSpecBrokenScriptsRuns or 0
    local eventsBefore = #syncEvents
    local mark = getLastLineNumber("main")
    reloadModuleUntil(name, function() return (mudletSpecBrokenScriptsRuns or 0) > runsBefore end)
    assert.is_true(waitUntil(function() return #syncEvents > eventsBefore end, 2000), "the module sync raised no install event")
    assert.is_false(containsWrapped(textFrom(mark), "are not working"), textFrom(mark))
    local event = syncEvents[#syncEvents]
    assert.equals(name, event[1])
    assert.is_true(contains(event[3], name .. " first"), tostring(event[3]))
  end)
end)

-- The same reader parses a map file and a package file, and it will read a map
-- into the profile - clearing whatever map was there first. That has to be
-- reachable only when it is a map that is being opened: a map file handed to
-- the package installer, by name or by a drag and drop, must not be able to
-- replace the map the profile is using.
describe("Tests installing a map file as if it were a package", function()
  local name = "mudlet-spec-map-as-a-package"
  local xml = getMudletHomeDir() .. "/" .. name .. ".xml"

  it("leaves the profile's own map alone", function()
    defer(function()
      removeFixturePackage(name)
      os.remove(xml)
    end)
    local file = io.open(xml, "wb")
    assert.is_not_nil(file, "could not write " .. xml)
    file:write(table.concat({
      '<?xml version="1.0" encoding="UTF-8"?>',
      '<map>',
      '<areas><area id="777777" name="' .. name .. ' area"/></areas>',
      '<rooms/><environments/>',
      '</map>',
      '',
    }, "\n"))
    file:close()

    local areasBefore = getAreaTable()
    installAndConfirm(installPackage, xml, function() return packageInstalled(name) end, "the map file " .. name)

    assert.same(areasBefore, getAreaTable(), "a map file installed as a package replaced the profile's map")
  end)
end)

-- A package's folder is the profile folder of the same name, so one named after
-- a folder the profile keeps its own data in must not take that folder with it
-- when it goes. A bare XML package has no folder and is let in under any name;
-- what is pinned here is that uninstalling it never deletes the profile's data.
-- "LOG" is the profile's log folder wherever the file system ignores case.
describe("Tests uninstalling a package named after one of the profile's own folders", function()
  for _, name in ipairs({"media", "log", "map", "current", "LOG"}) do
    it("leaves the profile's " .. name:lower() .. " folder alone for a package called " .. name, function()
      -- the log folder is made with the profile
      if name ~= name:lower() and not fileExists(getMudletHomeDir() .. "/" .. name) then
        pending("this file system tells " .. name .. " from " .. name:lower() .. ", so a package of that name has a folder of its own")
        return
      end
      local folder = getMudletHomeDir() .. "/" .. name:lower()
      local precious = folder .. "/mudlet-spec-precious.txt"
      local xml = scratchDirectory .. "/" .. name .. ".xml"
      local madeTheFolder = not fileExists(folder)
      lfs.mkdir(folder)
      lfs.mkdir(scratchDirectory)
      defer(function()
        removeFixturePackage(name)
        os.remove(precious)
        if madeTheFolder then
          lfs.rmdir(folder)
        end
        os.remove(xml)
        lfs.rmdir(scratchDirectory)
      end)
      local file = io.open(precious, "wb")
      assert.is_not_nil(file, "could not write " .. precious)
      file:write("not the package's")
      file:close()
      writePackageXml(xml, table.concat({
        '<ScriptPackage>',
        '<Script isActive="yes" isFolder="no">',
        '<name>mudlet-spec ' .. name .. ' script</name><packageName></packageName>',
        '<script></script><eventHandlerList/>',
        '</Script>',
        '</ScriptPackage>',
      }, "\n"))

      installAndConfirm(installPackage, xml, function() return packageInstalled(name) end, "the package " .. name)
      removeFixturePackage(name)

      assert.is_true(fileExists(precious), "uninstalling the package " .. name .. " deleted the profile's own " .. name:lower() .. " folder")
    end)
  end
end)

-- An archive unpacks into the profile folder of its name, so one of these names
-- would put the package in among the profile's own files. map, current and media
-- are only made when first needed, and a package let in before then would share
-- the folder from then on, so each name is refused whether the folder is there
-- yet or not.
describe("Tests installing an archive named after one of the profile's own folders", function()
  local home = getMudletHomeDir()
  local media = home .. "/media"
  local claimsMedia = fixtureDirectory .. "/mudlet-spec-claimsmedia.mpackage"

  local function emptyAndRemove(folder)
    if fileExists(folder) then
      for entry in lfs.dir(folder) do
        if entry ~= "." and entry ~= ".." then
          os.remove(folder .. "/" .. entry)
        end
      end
      lfs.rmdir(folder)
    end
  end

  local function assertNoStagingFolderLeft()
    for entry in lfs.dir(home) do
      assert.is_nil(entry:find("mudlet%-installing"), "the install stranded the folder it unpacked: " .. entry)
    end
  end

  -- Media_spec.lua and MSP_spec.lua run first and leave the profile a media
  -- folder, so it is moved aside to see an install into a profile with none.
  local function withNoMediaFolder()
    local stash = home .. "/busted-package-media-stash"
    if fileExists(media) and not os.rename(media, stash) then
      return false
    end
    defer(function()
      emptyAndRemove(media)
      if fileExists(stash) then
        os.rename(stash, media)
      end
    end)
    return true
  end

  it("refuses a config.lua that asks for the media folder while the profile has none yet", function()
    if not withNoMediaFolder() then
      pending("the profile's media folder could not be moved aside")
      return
    end
    defer(function() removeFixturePackage("media") end)

    local reason = installExpectingRefusal(installPackage, claimsMedia)

    assert.is_true(contains(reason, "keeps its own files"), tostring(reason))
    assert.is_false(packageInstalled("media"), "the package took the name of the folder the profile downloads media into")
    assert.is_false(fileExists(media), "the refused install made the profile's media folder its own")
    assertNoStagingFolderLeft()
    assert.is_false(fileExists(home .. "/mudlet-spec-claimsmedia"), "the refused install stranded the folder it unpacked")
  end)

  it("refuses a config.lua that asks for the media folder once the profile has one", function()
    local precious = media .. "/mudlet-spec-precious.wav"
    local madeTheFolder = not fileExists(media)
    lfs.mkdir(media)
    defer(function()
      removeFixturePackage("media")
      os.remove(precious)
      if madeTheFolder then
        lfs.rmdir(media)
      end
    end)
    local file = io.open(precious, "wb")
    assert.is_not_nil(file, "could not write " .. precious)
    file:write("not the package's")
    file:close()

    local reason = installExpectingRefusal(installPackage, claimsMedia)

    assert.is_true(contains(reason, "keeps its own files"), tostring(reason))
    assert.is_false(packageInstalled("media"), "the package was installed into the profile's media folder")
    assert.is_true(fileExists(precious), "the refused install touched the profile's media files")
    assert.is_false(fileExists(media .. "/config.lua"), "the refused install unpacked into the profile's media folder")
    assertNoStagingFolderLeft()
    assert.is_false(fileExists(home .. "/mudlet-spec-claimsmedia"), "the refused install stranded the folder it unpacked")
  end)

  it("refuses an archive called media whose config.lua keeps that name, without unpacking into the media folder", function()
    local precious = media .. "/mudlet-spec-precious.wav"
    local archive = scratchDirectory .. "/media.mpackage"
    local madeTheFolder = not fileExists(media)
    lfs.mkdir(media)
    lfs.mkdir(scratchDirectory)
    defer(function()
      removeFixturePackage("media")
      os.remove(precious)
      os.remove(media .. "/config.lua")
      os.remove(media .. "/mudlet-spec-claimsmedia.xml")
      if madeTheFolder then
        lfs.rmdir(media)
      end
      os.remove(archive)
      lfs.rmdir(scratchDirectory)
    end)
    local file = io.open(precious, "wb")
    assert.is_not_nil(file, "could not write " .. precious)
    file:write("not the package's")
    file:close()
    copyFile(claimsMedia, archive)

    local reason = installExpectingRefusal(installPackage, archive)

    assert.is_true(contains(reason, "keeps its own files"), tostring(reason))
    -- renaming the file would not help, as the name comes from config.lua
    assert.is_true(contains(reason, "config.lua"), tostring(reason))
    assert.is_true(fileExists(precious), "the refused install touched the profile's media files")
    assert.is_false(fileExists(media .. "/config.lua"), "the archive was unpacked into the profile's media folder")
    assert.is_false(fileExists(media .. "/mudlet-spec-claimsmedia.xml"), "the archive was unpacked into the profile's media folder")
    assertNoStagingFolderLeft()
  end)

  it("unpacks an archive whose file is called media beside the profile's media folder", function()
    local precious = media .. "/mudlet-spec-precious.wav"
    local archive = scratchDirectory .. "/media.mpackage"
    local madeTheFolder = not fileExists(media)
    lfs.mkdir(media)
    lfs.mkdir(scratchDirectory)
    defer(function()
      removeFixturePackage(minimalPackage)
      os.remove(precious)
      if madeTheFolder then
        lfs.rmdir(media)
      end
      os.remove(archive)
      lfs.rmdir(scratchDirectory)
    end)
    local file = io.open(precious, "wb")
    assert.is_not_nil(file, "could not write " .. precious)
    file:write("not the package's")
    file:close()
    -- its config.lua renames it, so the name it ends up with is a package's own
    copyFile(fixtureDirectory .. "/" .. minimalPackage .. ".mpackage", archive)

    installAndConfirm(installPackage, archive, function() return packageInstalled(minimalPackage) end, "the archive called media")

    assert.is_true(fileExists(precious), "the install carried the profile's media folder off as the package's")
    assert.is_false(fileExists(home .. "/" .. minimalPackage .. "/mudlet-spec-precious.wav"),
                    "the profile's media files ended up in the package's folder")
    assert.is_false(fileExists(media .. "/config.lua"), "the archive was unpacked into the profile's media folder")
    -- the folder it was staged in became the package's, so it has to be made like any other
    assert.equals(lfs.attributes(scratchDirectory, "permissions"), lfs.attributes(home .. "/" .. minimalPackage, "permissions"),
                  "the package's folder was not made the way the profile's folders are")
    assertNoStagingFolderLeft()
  end)

  for _, name in ipairs({"log", "map", "current"}) do
    it("refuses an archive called " .. name .. " with no config.lua, leaving the profile's " .. name .. " folder as it was", function()
      local folder = home .. "/" .. name
      local precious = folder .. "/mudlet-spec-precious.txt"
      local archive = scratchDirectory .. "/" .. name .. ".mpackage"
      local madeTheFolder = not fileExists(folder)
      lfs.mkdir(folder)
      lfs.mkdir(scratchDirectory)
      defer(function()
        removeFixturePackage(name)
        os.remove(folder .. "/mudlet-spec-noconfig.xml")
        os.remove(precious)
        if madeTheFolder then
          lfs.rmdir(folder)
        end
        os.remove(archive)
        lfs.rmdir(scratchDirectory)
      end)
      local file = io.open(precious, "wb")
      assert.is_not_nil(file, "could not write " .. precious)
      file:write("not the package's")
      file:close()
      copyFile(fixtureDirectory .. "/mudlet-spec-noconfig.mpackage", archive)

      local reason = installExpectingRefusal(installPackage, archive)

      assert.is_true(contains(reason, "keeps its own files"), tostring(reason))
      assert.is_false(packageInstalled(name), "the package took the profile's " .. name .. " folder")
      assert.is_true(fileExists(precious), "the install touched the profile's " .. name .. " files")
      assert.is_false(fileExists(folder .. "/mudlet-spec-noconfig.xml"), "the archive was unpacked into the profile's " .. name .. " folder")
      assertNoStagingFolderLeft()
    end)
  end

  -- The unpacking dialog of a large archive runs the event loop, so another
  -- install can start while one is still unpacking into its staging folder.
  it("leaves the staging folder of an install still unpacking to it when another install of that name starts", function()
    if package.config:sub(1, 1) == "\\" then
      pending("builds its archive with the zip command")
      return
    end
    -- getMousePosition() has no answer only when there is no main window, which puts up no dialog;
    -- the other install would then start in whichever spec runs next
    if not getMousePosition() then
      pending("there is no main window to put up an unpacking dialog")
      return
    end
    local renamed = "mudlet-spec-reentrant"
    local big = scratchDirectory .. "/big"
    local small = scratchDirectory .. "/small"
    local bigArchive = big .. "/log.mpackage"
    local smallArchive = small .. "/log.mpackage"
    lfs.mkdir(scratchDirectory)
    lfs.mkdir(big)
    lfs.mkdir(small)
    defer(function()
      removeFixturePackage("mudlet-spec-renamed")
      removeFixtureModule(renamed, "log")
      for _, file in ipairs({big .. "/config.lua", big .. "/" .. renamed .. ".xml", big .. "/padding.bin", bigArchive, smallArchive}) do
        os.remove(file)
      end
      lfs.rmdir(big)
      lfs.rmdir(small)
      lfs.rmdir(scratchDirectory)
    end)
    local function write(path, contents)
      local file = io.open(path, "wb")
      assert.is_not_nil(file, "could not write " .. path)
      file:write(contents)
      file:close()
    end
    write(big .. "/config.lua", "mpackage = [[" .. renamed .. "]]\n")
    write(big .. "/" .. renamed .. ".xml", [[<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE MudletPackage>
<MudletPackage version="1.001">
	<AliasPackage>
		<Alias isActive="yes" isFolder="no">
			<name>mudlet-spec-reentrant alias</name>
			<script></script>
			<command></command>
			<packageName></packageName>
			<regex>^mudlet-spec-reentrant$</regex>
		</Alias>
	</AliasPackage>
</MudletPackage>
]])
    -- big enough for an unpacking dialog, which only a sync of the module puts up
    write(big .. "/padding.bin", string.rep("x", 26 * 1024 * 1024))
    local zipped = os.execute("cd '" .. big .. "' && zip -q -0 log.mpackage config.lua " .. renamed .. ".xml padding.bin")
    if zipped ~= 0 and zipped ~= true then
      pending("the zip command is not available")
      return
    end
    copyFile(fixtureDirectory .. "/mudlet-spec-renamer.mpackage", smallArchive)
    installAndConfirm(installModule, bigArchive, function() return moduleInstalled(renamed) end, "the large module from an archive called log")

    local stagingFoldersWhileUnpacking
    tempTimer(0, function()
      stagingFoldersWhileUnpacking = {}
      for entry in lfs.dir(home) do
        if entry:find("mudlet-installing", 1, true) then
          stagingFoldersWhileUnpacking[#stagingFoldersWhileUnpacking + 1] = entry
        end
      end
      installPackage(smallArchive)
    end)
    assert.is_true(waitForProfileSaveToPass(), "a profile save was still running after 5s, so the sync would be postponed")
    reloadModule(renamed)

    assert.is_not_nil(stagingFoldersWhileUnpacking, "SETUP: the other install did not start while the module was unpacking")
    assert.equals(1, #stagingFoldersWhileUnpacking, "SETUP: the module's sync did not unpack into a staging folder")
    assert.is_true(waitUntil(function() return packageInstalled("mudlet-spec-renamed") end, 5000), "the install started during the sync never landed")
    assert.is_true(moduleInstalled(renamed), "the sync lost the module")
    assert.equals(1, exists("mudlet-spec-reentrant alias", "alias"), "the sync lost the module's items to the other install")
    assertNoStagingFolderLeft()
  end)

  -- A module is reinstalled from its archive on every sync, and the sync is let
  -- through under any name, as the profile already holds what it reinstalls.
  it("keeps the profile's log folder when it syncs a module from an archive called log", function()
    local log = home .. "/log"
    local renamed = "mudlet-spec-renamed"
    local moduleFolder = home .. "/" .. renamed
    local precious = log .. "/mudlet-spec-precious.txt"
    local madeTheFolder = not fileExists(log)
    lfs.mkdir(log)
    lfs.mkdir(scratchDirectory)
    local archive = scratchDirectory .. "/log.mpackage"
    defer(function()
      removeFixtureModule(renamed, "log")
      os.remove(precious)
      if madeTheFolder then
        lfs.rmdir(log)
      end
    end)
    local file = io.open(precious, "wb")
    assert.is_not_nil(file, "could not write " .. precious)
    file:write("not the module's")
    file:close()
    copyFile(fixtureDirectory .. "/mudlet-spec-renamer.mpackage", archive)
    installAndConfirm(installModule, archive, function() return moduleInstalled(renamed) end, "the renaming fixture as a module called log")

    for round = 1, 2 do
      -- the reload unpacks a fresh config.lua, which is how this sees that it happened
      os.remove(moduleFolder .. "/config.lua")
      assert.is_true(waitForProfileSaveToPass(), "SETUP: a save was still running, so the reload would have been dropped")
      reloadModuleUntil(renamed, function() return fileExists(moduleFolder .. "/config.lua") end)

      assert.is_true(moduleInstalled(renamed), "the reload took the module away")
      assert.is_true(fileExists(precious), "reload " .. round .. " carried the profile's log folder off as the module's")
      assert.is_false(fileExists(moduleFolder .. "/mudlet-spec-precious.txt"), "reload " .. round .. " put the profile's logs in the module's folder")
      assert.is_false(fileExists(log .. "/config.lua"), "reload " .. round .. " unpacked the module into the profile's log folder")
      assertNoStagingFolderLeft()
    end
  end)
end)

-- The one place a spec can reach the XML writer is saveProfile()'s "save as"
-- form, which writes every permanent item out without the profile's settings.
-- What is worth pinning there is the half of the format that is not stored the
-- way Mudlet holds it: a colour pattern's numbers are remapped in both
-- directions, and a control character cannot go into XML 1.0 at all, so it is
-- written as a placeholder and a control picture instead.
describe("Tests exporting the profile to a file with saveProfile", function()
  local name = "mudlet-spec-export"
  local xml = getMudletHomeDir() .. "/" .. name .. ".xml"
  local exportedPath = scratchDirectory .. "/mudlet-spec-exported.xml"
  -- U+FFFC U+241B, which is how an ESC is held in a save file
  local encodedEscape = "\239\191\188\226\144\155"
  -- Every control character a save file has a control picture for, each one
  -- twice in a row, as the import hands them back to the export raw
  local controlCodes = {1, 2, 3, 4, 5, 6, 7, 8, 11, 12, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31}
  local rawControls, encodedControls = {}, {}
  for index, code in ipairs(controlCodes) do
    rawControls[index] = string.char(code):rep(2)
    encodedControls[index] = ("\239\191\188\226\144" .. string.char(128 + code)):rep(2)
  end
  rawControls, encodedControls = table.concat(rawControls), table.concat(encodedControls)
  -- The colour numbers a save file uses are not the ANSI ones Mudlet matches
  -- on, and the two tables that convert between them are meant to be each
  -- other's inverse - so a pattern that survives a trip through both unchanged
  -- has been mapped correctly twice. Pairing each foreground with the
  -- background from the far end covers every entry of both tables.
  local saveFileColours = {-2, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16}
  local colourPatterns = {}
  for index, foreground in ipairs(saveFileColours) do
    colourPatterns[index] = ("FG%dBG%d"):format(foreground, saveFileColours[#saveFileColours - index + 1])
  end
  local exported

  -- Everything below reads one export of one installed package, so both are
  -- done once: an install and a save are the two slowest things this file does.
  setup(function()
    local colourStrings, colourTypes = {}, {}
    for index, pattern in ipairs(colourPatterns) do
      colourStrings[index] = '<string>' .. pattern .. '</string>'
      colourTypes[index] = '<integer>6</integer>'
    end
    writePackageXml(xml, table.concat({
      '<TriggerPackage>',
      '<Trigger isActive="yes" isFolder="no" isTempTrigger="no" isMultiline="no" isPerlSlashGOption="no"',
      '         isColorizerTrigger="no" isFilterTrigger="no" isSoundTrigger="no" isColorTrigger="yes">',
      '<name>' .. name .. ' colour trigger</name><script></script>',
      '<triggerType>0</triggerType><conditonLineDelta>3</conditonLineDelta><mStayOpen>2</mStayOpen>',
      '<mCommand>mudlet spec command</mCommand><packageName></packageName>',
      '<regexCodeList>' .. table.concat(colourStrings) .. '</regexCodeList>',
      '<regexCodePropertyList>' .. table.concat(colourTypes) .. '</regexCodePropertyList>',
      '</Trigger>',
      '</TriggerPackage>',
      '<ScriptPackage>',
      '<Script isActive="yes" isFolder="no">',
      '<name>' .. name .. ' escape script</name><packageName></packageName>',
      '<script>mudletSpecExportedEscape = "' .. encodedEscape .. '"</script>',
      '<eventHandlerList/>',
      '</Script>',
      '<Script isActive="yes" isFolder="no">',
      '<name>' .. name .. ' control script</name><packageName></packageName>',
      '<script>-- ' .. encodedControls .. '</script>',
      '<eventHandlerList/>',
      '</Script>',
      '</ScriptPackage>',
      '<KeyPackage>',
      '<Key isActive="yes" isFolder="no">',
      '<name>' .. name .. ' key</name><packageName></packageName><script></script>',
      '<command>mudlet spec key command</command>',
      '<keyCode>16777268</keyCode><keyModifier>67108864</keyModifier>',
      '</Key>',
      '</KeyPackage>',
      '<ActionPackage>',
      '<Action isActive="no" isFolder="no" isPushButton="yes" isFlatButton="no" useCustomLayout="no">',
      '<name>' .. name .. ' button</name><packageName></packageName><script></script><css></css>',
      '<commandButtonUp>mudlet spec up</commandButtonUp><commandButtonDown>mudlet spec down</commandButtonDown>',
      '<icon></icon><orientation>0</orientation><location>0</location><posX>0</posX><posY>0</posY>',
      '<mButtonState>2</mButtonState><sizeX>0</sizeX><sizeY>0</sizeY><buttonColumn>3</buttonColumn>',
      '<buttonFillerOffset>0</buttonFillerOffset><buttonRotation>0</buttonRotation>',
      '</Action>',
      '</ActionPackage>',
    }, "\n"))
    lfs.mkdir(scratchDirectory)
    installAndConfirm(installPackage, xml, function() return packageInstalled(name) end, "the package " .. name)

    assert.is_true(waitForProfileSaveToPass(), "a profile save was still running, so the export would be refused")
    local ok, writtenTo = saveProfile(scratchDirectory, "mudlet-spec-exported")
    assert.is_true(ok, tostring(writtenTo))
    assert.equals(exportedPath, writtenTo)
    -- the write itself runs on a pool thread and lands atomically, so the file
    -- turning up is the whole document turning up
    assert.is_true(waitUntil(function() return fileExists(exportedPath) end, 10000), "the export never reached the disk")
    assert.is_true(waitForProfileSaveToPass(), "the export was still running")
    exported = readFile(exportedPath)
  end)

  teardown(function()
    removeFixturePackage(name)
    os.remove(xml)
    os.remove(exportedPath)
    lfs.rmdir(scratchDirectory)
    _G.mudletSpecExportedEscape = nil
  end)

  it("writes a package document holding every kind of item", function()
    assert.is_true(contains(exported, "<!DOCTYPE MudletPackage>"), "the export has no doctype")
    -- a section with nothing in it is written as an empty element, so match the
    -- opening tag rather than a complete one
    for _, section in ipairs({"TriggerPackage", "TimerPackage", "AliasPackage", "ActionPackage", "ScriptPackage", "KeyPackage", "VariablePackage"}) do
      assert.is_true(contains(exported, "<" .. section), "the export has no " .. section)
    end
    -- the settings are what a "save as" leaves out, and the profile's own save writes
    assert.is_false(contains(exported, "<HostPackage>"), "a save as wrote the profile's settings out too")
  end)

  it("writes a colour pattern back in the numbering a save file uses", function()
    local from = exported:find("<name>" .. name .. " colour trigger</name>", 1, true)
    assert.is_not_nil(from, "the exported document has no colour trigger in it")
    local trigger = exported:sub(from, exported:find("</Trigger>", from, true))

    for _, pattern in ipairs(colourPatterns) do
      assert.is_true(contains(trigger, "<string>" .. pattern .. "</string>"),
                     "the colour pattern " .. pattern .. " did not come back out of the export: " .. trigger)
    end
  end)

  it("writes the trigger's fire length and stay-open back", function()
    local from = exported:find("<name>" .. name .. " colour trigger</name>", 1, true)
    local trigger = exported:sub(from, exported:find("</Trigger>", from, true))

    assert.is_true(contains(trigger, "<conditonLineDelta>3</conditonLineDelta>"), trigger)
    assert.is_true(contains(trigger, "<mStayOpen>2</mStayOpen>"), trigger)
    assert.is_true(contains(trigger, "<mCommand>mudlet spec command</mCommand>"), trigger)
  end)

  it("writes a control character back as a placeholder and a control picture", function()
    -- the import turned the pair into a real ESC, which is what makes this a
    -- round trip rather than a copy of the bytes the fixture file held
    assert.equals("\27", mudletSpecExportedEscape)
    assert.is_true(contains(exported, 'mudletSpecExportedEscape = "' .. encodedEscape .. '"'),
                   "the exported script does not hold the encoded escape")
    assert.is_false(contains(exported, "\27"), "the export wrote a raw control character, which XML cannot carry")
  end)

  it("writes every control character back as a placeholder and a control picture", function()
    assert.equals("-- " .. rawControls, (getScript(name .. " control script")))
    assert.is_true(contains(exported, "<script>-- " .. encodedControls .. "</script>"),
                   "the exported script does not hold every control character encoded")
  end)

  it("writes a newline in an attribute as the reference XML reads back as one", function()
    -- A stopwatch name is held in an attribute, which is only written on a full save
    local watch = createStopWatch(name .. " stop\nwatch")
    -- Kept until the file is read: the save the setup's install still owes can
    -- run after this one and rewrite the same file within the same second
    finally(function() deleteStopWatch(watch) end)
    setStopWatchPersistence(watch, true)
    assert.is_true(waitForProfileSaveToPass(), "a profile save was still running")
    local ok, savedPath = saveProfile()
    assert.is_true(ok, savedPath)
    assert.is_true(waitForProfileSaveToPass(), "the profile save did not finish")
    assert.is_true(contains(readFile(savedPath), 'name="' .. name .. ' stop&#10;watch"'),
                   "the saved profile does not hold the stopwatch name's newline as a reference")
  end)

  it("writes a key's binding back", function()
    local from = exported:find("<name>" .. name .. " key</name>", 1, true)
    assert.is_not_nil(from, "the exported document has no key in it")
    local key = exported:sub(from, exported:find("</Key>", from, true))

    assert.is_true(contains(key, "<keyCode>16777268</keyCode>"), key)
    assert.is_true(contains(key, "<keyModifier>67108864</keyModifier>"), key)
    assert.is_true(contains(key, "<command>mudlet spec key command</command>"), key)
  end)

  it("writes a button's layout and its two commands back", function()
    local from = exported:find("<name>" .. name .. " button</name>", 1, true)
    assert.is_not_nil(from, "the exported document has no button in it")
    local button = exported:sub(from, exported:find("</Action>", from, true))

    assert.is_true(contains(button, "<buttonColumn>3</buttonColumn>"), button)
    -- held as a boolean, but written as the 1/2 the format has always used
    assert.is_true(contains(button, "<mButtonState>2</mButtonState>"), button)
    assert.is_true(contains(button, "<commandButtonUp>mudlet spec up</commandButtonUp>"), button)
    assert.is_true(contains(button, "<commandButtonDown>mudlet spec down</commandButtonDown>"), button)
  end)

  -- The export is written on a pool thread after the call has answered, so a
  -- target it cannot open has to be found out before then.
  it("returns nil and says why for an export into a folder that does not exist", function()
    assert.is_true(waitForProfileSaveToPass(), "a profile save was still running")
    local missing = scratchDirectory .. "/mudlet-spec-no-such-folder"

    local ok, reason = saveProfile(missing, "mudlet-spec-exported-nowhere")

    assert.is_nil(ok)
    assert.is_true(contains(reason, "'" .. missing .. "/mudlet-spec-exported-nowhere.xml' because: "), tostring(reason))
    assert.is_truthy(reason:match("because: %S"), reason)
    assert.is_false(fileExists(missing))
  end)

  it("returns nil and says why for a save into a folder that cannot be made", function()
    assert.is_true(waitForProfileSaveToPass(), "a profile save was still running")
    -- a file where the folder should be, which no platform can make a folder of
    local blocker = scratchDirectory .. "/mudlet-spec-not-a-folder"
    local file = io.open(blocker, "wb")
    assert.is_not_nil(file, "could not write " .. blocker)
    file:close()
    defer(function() os.remove(blocker) end)

    local ok, reason = saveProfile(blocker)

    assert.is_nil(ok)
    assert.is_true(contains(reason, "'" .. blocker .. "/"), tostring(reason))
    assert.is_truthy(reason:match("because: %S"), reason)
  end)

  it("saves the command line history even when the profile file cannot be written", function()
    assert.is_true(waitForProfileSaveToPass(), "a profile save was still running")
    local current = getMudletHomeDir() .. "/current"
    local aside = current .. "-mudlet-spec-aside"
    local history = getMudletHomeDir() .. "/command_history_main"
    local saveSize, saveHistory = getConfig("commandLineHistorySaveSize"), getSaveCommandHistory("main")
    defer(function()
      setConfig("commandLineHistorySaveSize", saveSize)
      setSaveCommandHistory("main", saveHistory)
    end)
    setConfig("commandLineHistorySaveSize", 50)
    setSaveCommandHistory("main", true)
    lfs.mkdir(current)
    assert.is_true(os.rename(current, aside))
    defer(function()
      os.remove(current)
      assert(os.rename(aside, current))
    end)
    local file = assert(io.open(current, "wb"))
    file:close()
    os.remove(history)

    local ok = saveProfile()

    assert.is_nil(ok)
    assert.is_true(fileExists(history), "the command line history was not saved")
  end)

  it("says so on the console when the save after a package install cannot be written", function()
    assert.is_true(waitForProfileSaveToPass(), "a profile save was still running")
    local current = getMudletHomeDir() .. "/current"
    local aside = current .. "-mudlet-spec-aside"
    defer(function() removeFixturePackage(minimalPackage) end)
    lfs.mkdir(current)
    assert.is_true(os.rename(current, aside))
    defer(function()
      os.remove(current)
      assert(os.rename(aside, current))
    end)
    local file = assert(io.open(current, "wb"))
    file:close()
    local mark = getLastLineNumber("main")

    installFixturePackage(minimalPackage)

    assert.is_true(waitUntil(function() return containsWrapped(textFrom(mark), "The profile could not be saved to") end, 5000), textFrom(mark))
  end)

  it("makes a save folder that does not exist yet and saves into it", function()
    assert.is_true(waitForProfileSaveToPass(), "a profile save was still running")
    local folder = scratchDirectory .. "/mudlet-spec-made-by-the-save"
    local mark = getLastLineNumber("main")
    local path
    defer(function()
      if path then
        os.remove(path)
      end
      lfs.rmdir(folder)
    end)

    local ok
    ok, path = saveProfile(folder)

    assert.is_true(ok, tostring(path))
    assert.is_true(contains(path, folder .. "/"), tostring(path))
    assert.is_true(waitUntil(function() return fileExists(path) end, 5000), "nothing was written to " .. tostring(path))
    assert.is_true(waitForProfileSaveToPass(), "the profile save never finished")
    assert.is_false(containsWrapped(textFrom(mark), "could not be saved"), textFrom(mark))
  end)

  -- The write runs on a pool thread after the call answers, and its temporary file stays in the folder
  -- until the end, so moving the folder away during a large export makes that write fail.
  it("says so on the console when the write fails after the call has answered", function()
    local bulk = "mudlet-spec-bulky"
    local bulkXml = scratchDirectory .. "/" .. bulk .. ".xml"
    local folder = scratchDirectory .. "/mudlet-spec-gone-before-the-write"
    local moved = folder .. "-moved"
    -- saves of a profile this size can take longer than the usual wait
    local function waitForTheBulkySave()
      return waitUntil(function() return installPackage("") == nil end, 30000)
    end
    lfs.mkdir(scratchDirectory)
    lfs.mkdir(folder)
    defer(function()
      removeFixturePackage(bulk)
      os.remove(bulkXml)
    end)
    -- Its own clean-up, run first, so the folders still go when the uninstall gives up. Windows will not delete
    -- a file the save still has open, so wait for it here too for a spec that failed before its own wait.
    defer(function()
      waitForTheBulkySave()
      for _, directory in ipairs({moved, folder}) do
        if fileExists(directory) then
          for entry in lfs.dir(directory) do
            if entry ~= "." and entry ~= ".." then
              os.remove(directory .. "/" .. entry)
            end
          end
          lfs.rmdir(directory)
        end
      end
    end)
    writePackageXml(bulkXml, table.concat({
      '<ScriptPackage>',
      '<Script isActive="no" isFolder="no">',
      '<name>' .. bulk .. ' script</name><packageName></packageName>',
      '<script>--[[' .. string.rep("mudlet spec ", 1024 * 1024) .. ']]</script><eventHandlerList/>',
      '</Script>',
      '</ScriptPackage>',
    }, "\n"))
    installAndConfirm(installPackage, bulkXml, function() return packageInstalled(bulk) end, "the bulky package")
    assert.is_true(waitForTheBulkySave(), "a profile save was still running")
    local mark, movedAway, whyNot
    -- The write can still finish before the move, for example when the main thread is held up
    -- after the call. That shows nothing about the console, so put the folder back and race again.
    for attempt = 1, 5 do
      if attempt > 1 then
        assert(os.remove(moved .. "/mudlet-spec-raced.xml"))
        assert(os.rename(moved, folder))
      end
      mark = getLastLineNumber("main")
      local ok = saveProfile(folder, "mudlet-spec-raced")
      movedAway, whyNot = os.rename(folder, moved)

      assert.is_true(ok)
      assert.is_true(waitForTheBulkySave(), "the profile save never finished")
      if not movedAway or not fileExists(moved .. "/mudlet-spec-raced.xml") then
        break
      end
    end
    if not movedAway and getOS() == "windows" then
      -- Windows will not move a folder while a file in it is open
      pending("the folder could not be moved away while it was being written to: " .. tostring(whyNot))
      return
    end
    assert.is_true(movedAway, "SETUP: the folder could not be moved away: " .. tostring(whyNot))
    assert.is_false(fileExists(moved .. "/mudlet-spec-raced.xml"), "SETUP: the write finished before its folder was moved away")
    assert.is_true(containsWrapped(textFrom(mark), "The profile could not be saved to"), textFrom(mark))
    -- the reason follows the file name, whatever words the platform uses for it
    assert.is_truthy(textFrom(mark):gsub("%s+", ""):find('mudlet%-spec%-raced%.xml":[^%[]'), textFrom(mark))
  end)

  it("refuses a second export while the first is still running", function()
    assert.is_true(waitForProfileSaveToPass(), "a profile save was still running")
    local ok = saveProfile(scratchDirectory, "mudlet-spec-exported-twice")
    defer(function()
      assert.is_true(waitForProfileSaveToPass(), "the export was still running")
      os.remove(scratchDirectory .. "/mudlet-spec-exported-twice.xml")
      -- a regression that let the refused export through would strand its file
      -- and take this file's own folder check down with it
      os.remove(scratchDirectory .. "/mudlet-spec-exported-thrice.xml")
    end)
    assert.is_true(ok)

    local again, reason = saveProfile(scratchDirectory, "mudlet-spec-exported-thrice")

    assert.is_nil(again)
    assert.is_true(contains(reason, "a save is already in progress"), tostring(reason))
    assert.is_false(fileExists(scratchDirectory .. "/mudlet-spec-exported-thrice.xml"))
  end)
end)

-- A package's VariablePackage is read and marked saved as a profile load does, so
-- installing what saveProfile() wrote brings it back through the profile reader.
describe("Tests a saved variable's round trip through a profile save", function()
  local name = "mudlet-spec-saved-variable"
  local reloadedName = name .. "-reloaded"
  local xml = getMudletHomeDir() .. "/" .. name .. ".xml"
  local reloadedXml = getMudletHomeDir() .. "/" .. reloadedName .. ".xml"
  local written, writtenRoot, reloaded

  -- mudletSpecSaved's own group out of the whole profile save, nested groups and all
  local function savedGroup(document)
    local from = document:find("<VariableGroup>%s*<name>mudletSpecSaved</name>")
    assert.is_not_nil(from, "the profile save does not hold mudletSpecSaved")
    local depth, position = 0, from
    repeat
      local _, tagEnd, closing = document:find("<(/?)VariableGroup>", position)
      assert.is_not_nil(tagEnd, "the profile save does not close mudletSpecSaved's group")
      depth = depth + (closing == "" and 1 or -1)
      position = tagEnd + 1
    until depth == 0
    return document:sub(from, position - 1)
  end

  setup(function()
    writePackageXml(xml, table.concat({
      '<VariablePackage>',
      '<VariableGroup><name>mudletSpecSaved</name><keyType>4</keyType><value></value><valueType>5</valueType>',
      '</VariableGroup>',
      '<Variable><name>mudletSpecSavedRoot</name><keyType>4</keyType><value>0</value><valueType>3</valueType></Variable>',
      '</VariablePackage>',
    }, "\n"))
    installAndConfirm(installPackage, xml, function() return packageInstalled(name) end, "the package " .. name)
    assert.is_table(mudletSpecSaved, "the package did not create mudletSpecSaved")
    -- busted gives the spec file its own globals, so a bare assignment would not reach _G
    _G.mudletSpecSavedRoot = 1 / 3

    mudletSpecSaved.third = 1 / 3
    mudletSpecSaved.pi = math.pi
    mudletSpecSaved.fifteenDigits = 123456789012345
    mudletSpecSaved.tenth = 0.1
    -- computed at run time: Lua 5.1 folds a -0.0 literal onto any earlier 0 constant
    mudletSpecSaved.negativeZero = 1 / -math.huge
    mudletSpecSaved.pastTwoToThe53 = 2 ^ 53 + 2
    mudletSpecSaved.hugeNegative = -1e300
    mudletSpecSaved.smallestSubnormal = 5e-324
    mudletSpecSaved.infinity = math.huge
    mudletSpecSaved.negativeInfinity = -math.huge
    mudletSpecSaved.nan = 0 / 0

    assert.is_true(waitForProfileSaveToPass(), "a profile save was still running")
    local ok, savedPath = saveProfile()
    assert.is_true(ok, savedPath)
    assert.is_true(waitForProfileSaveToPass(), "the profile save did not finish")
    local document = readFile(savedPath)
    written = savedGroup(document)
    writtenRoot = document:match("<Variable>%s*<name>mudletSpecSavedRoot</name>.-</Variable>")
    assert.is_not_nil(writtenRoot, "the profile save does not hold mudletSpecSavedRoot")

    _G.mudletSpecSaved = nil
    _G.mudletSpecSavedRoot = nil
    writePackageXml(reloadedXml, "<VariablePackage>\n" .. written .. "\n" .. writtenRoot .. "\n</VariablePackage>")
    installAndConfirm(installPackage, reloadedXml, function() return packageInstalled(reloadedName) end, "the package " .. reloadedName)
    reloaded = _G.mudletSpecSaved
    assert.is_table(reloaded, "the written group did not create mudletSpecSaved again")
  end)

  teardown(function()
    _G.mudletSpecSaved = nil
    _G.mudletSpecSavedRoot = nil
    removeFixturePackage(reloadedName)
    removeFixturePackage(name)
    os.remove(xml)
    os.remove(reloadedXml)
  end)

  it("writes a number with as many digits as it takes to read back the same number", function()
    assert.equals(1 / 3, reloaded.third)
    assert.equals(math.pi, reloaded.pi)
    assert.equals(123456789012345, reloaded.fifteenDigits)
    assert.is_true(contains(written, "<value>0.1</value>"), "0.1 was not written as short as it reads back: " .. written)
    assert.equals(1 / 3, _G.mudletSpecSavedRoot)
  end)

  it("keeps the numbers at the edges of what a double holds", function()
    assert.equals(-math.huge, 1 / reloaded.negativeZero, "-0 came back as 0")
    assert.equals(2 ^ 53 + 2, reloaded.pastTwoToThe53)
    assert.equals(-1e300, reloaded.hugeNegative)
    assert.equals(5e-324, reloaded.smallestSubnormal)
    assert.equals(math.huge, reloaded.infinity)
    assert.equals(-math.huge, reloaded.negativeInfinity)
  end)

  -- "nan" rather than glibc's "-nan", which QString::toDouble() reads as 0
  it("writes a NaN as nan and brings it back as NaN", function()
    assert.is_true(contains(written, "<value>nan</value>"), written)
    assert.is_number(reloaded.nan)
    assert.are_not.equal(reloaded.nan, reloaded.nan)
  end)
end)

-- A module with syncing on is written back out to its own file on every profile
-- save, by a writer of its own that only takes that module's items - so a
-- module is the one thing a spec can send out through the writer and read back
-- in through the reader without touching anything else in the profile.
describe("Tests a module round trip through the XML writer and reader", function()
  local name = "mudlet-spec-module-roundtrip"
  local modulePath = scratchDirectory .. "/" .. name .. ".xml"
  local rewritten

  -- the timer is counted as "at least one" because the whole spec run happens
  -- inside a tempTimer callback, so TimerUnit is always mid-execute and defers an
  -- uninstall's deletes (#9337) until no timer script is running - which is after
  -- the last spec. Every other kind is freed immediately.
  local function itemsAreInstalled()
    return exists(name .. " trigger", "trigger") == 1 and exists(name .. " timer", "timer") >= 1
       and exists(name .. " alias", "alias") == 1 and exists(name .. " button", "button") == 1
       and exists(name .. " script", "script") == 1 and exists(name .. " key", "keybind") == 1
  end

  setup(function()
    lfs.mkdir(scratchDirectory)
    writePackageXml(modulePath, table.concat({
      '<TriggerPackage>',
      '<Trigger isActive="yes" isFolder="no" isTempTrigger="no" isMultiline="no" isPerlSlashGOption="no"',
      '         isColorizerTrigger="no" isFilterTrigger="no" isSoundTrigger="no" isColorTrigger="no">',
      '<name>' .. name .. ' trigger</name><script></script>',
      '<triggerType>0</triggerType><conditonLineDelta>0</conditonLineDelta><mStayOpen>0</mStayOpen>',
      '<mCommand></mCommand><packageName></packageName>',
      '<regexCodeList><string>mudlet spec module line</string></regexCodeList>',
      '<regexCodePropertyList><integer>0</integer></regexCodePropertyList>',
      '</Trigger>',
      '</TriggerPackage>',
      '<TimerPackage>',
      '<Timer isActive="no" isFolder="no" isTempTimer="no">',
      '<name>' .. name .. ' timer</name><packageName></packageName><script></script>',
      '<command></command><time>00:00:30.000</time>',
      '</Timer>',
      '</TimerPackage>',
      '<AliasPackage>',
      '<Alias isActive="yes" isFolder="no">',
      '<name>' .. name .. ' alias</name><packageName></packageName><script></script>',
      '<command></command><regex>^' .. name .. '$</regex>',
      '</Alias>',
      '</AliasPackage>',
      '<ActionPackage>',
      '<Action isActive="no" isFolder="no" isPushButton="no" isFlatButton="no" useCustomLayout="no">',
      '<name>' .. name .. ' button</name><packageName></packageName><script></script><css></css>',
      '<commandButtonUp></commandButtonUp><commandButtonDown></commandButtonDown><icon></icon>',
      '<orientation>0</orientation><location>0</location><posX>0</posX><posY>0</posY>',
      '<mButtonState>1</mButtonState><sizeX>0</sizeX><sizeY>0</sizeY><buttonColumn>5</buttonColumn>',
      '<buttonFillerOffset>0</buttonFillerOffset><buttonRotation>0</buttonRotation>',
      '</Action>',
      '</ActionPackage>',
      '<ScriptPackage>',
      '<Script isActive="yes" isFolder="no">',
      '<name>' .. name .. ' script</name><packageName></packageName>',
      '<script>mudletSpecModuleRoundTripRuns = (mudletSpecModuleRoundTripRuns or 0) + 1</script>',
      '<eventHandlerList/>',
      '</Script>',
      '</ScriptPackage>',
      '<KeyPackage>',
      '<Key isActive="yes" isFolder="no">',
      '<name>' .. name .. ' key</name><packageName></packageName><script></script>',
      '<command></command><keyCode>16777269</keyCode><keyModifier>134217728</keyModifier>',
      '</Key>',
      '</KeyPackage>',
    }, "\n"))
    installAndConfirm(installModule, modulePath, function() return moduleInstalled(name) end, "the module " .. name)
  end)

  teardown(function()
    if moduleInstalled(name) then
      disableModuleSync(name)
    end
    removeFixtureModule(name)
    os.remove(modulePath)
    lfs.rmdir(scratchDirectory)
    _G.mudletSpecModuleRoundTripRuns = nil
  end)

  it("installs all six kinds of item the module holds", function()
    assert.is_true(itemsAreInstalled(), "the module did not install all of its items")
  end)

  it("writes all six kinds back out when a save catches the module syncing", function()
    assert.is_true(enableModuleSync(name))
    assert.is_true(waitForProfileSaveToPass(), "a profile save was still running")
    -- taking the file away first is what makes "the save wrote the module out"
    -- a plain yes or no rather than a guess about timestamps
    os.remove(modulePath)
    assert.is_false(fileExists(modulePath), "the module's file could not be cleared")

    assert.is_true(saveProfile())
    assert.is_true(waitUntil(function() return fileExists(modulePath) end, 10000), "the save never wrote the module out")
    assert.is_true(waitForProfileSaveToPass(), "a profile save was still running")
    rewritten = readFile(modulePath)

    for _, element in ipairs({"<Trigger ", "<Timer ", "<Alias ", "<Action ", "<Script ", "<Key "}) do
      assert.is_true(contains(rewritten, element), "the module was written out without any " .. element .. "in it")
    end
    -- the details a module's own writer has to carry, one per item kind that
    -- only that writer reaches
    assert.is_true(contains(rewritten, "<string>mudlet spec module line</string>"), rewritten)
    assert.is_true(contains(rewritten, "<buttonColumn>5</buttonColumn>"), rewritten)
    assert.is_true(contains(rewritten, "<keyCode>16777269</keyCode>"), rewritten)
  end)

  it("installs the same six items again from what the save wrote", function()
    assert.is_string(rewritten, "the spec that rewrites the module did not run first")
    local runsBefore = mudletSpecModuleRoundTripRuns

    assert.is_true(waitForProfileSaveToPass(), "a profile save was still running")
    assert.is_true(waitUntil(function() return uninstallModule(name) == true end, 5000))
    pumpEvents(200)
    assert.is_false(itemsAreInstalled(), "uninstalling the module left its items behind")
    -- an uninstall from inside a timer callback defers its deletes, so what the
    -- uninstall leaves behind is counted rather than assumed to be nothing
    local timersLeft = exists(name .. " timer", "timer")

    installAndConfirm(installModule, modulePath, function() return moduleInstalled(name) end, "the rewritten module")

    assert.is_true(itemsAreInstalled(), "the module the save wrote could not be installed again")
    assert.equals(timersLeft + 1, exists(name .. " timer", "timer"), "the module the save wrote came back without its timer")
    assert.is_true(mudletSpecModuleRoundTripRuns > runsBefore, "the reinstalled module's script did not run")
  end)
end)

-- A package's VariablePackage is saved with the profile, and installing what the save
-- wrote reads it back in the way the next profile load would.
describe("Tests a carriage return in a saved string through a profile save", function()
  local name = "mudlet-spec-saved-carriage-return"
  local reloadedName = name .. "-reloaded"
  local xml = getMudletHomeDir() .. "/" .. name .. ".xml"
  local reloadedXml = getMudletHomeDir() .. "/" .. reloadedName .. ".xml"
  local written, reloaded

  setup(function()
    writePackageXml(xml, table.concat({
      '<VariablePackage>',
      '<VariableGroup><name>mudletSpecSavedText</name><keyType>4</keyType><value></value><valueType>5</valueType>',
      '</VariableGroup>',
      '</VariablePackage>',
    }, "\n"))
    installAndConfirm(installPackage, xml, function() return packageInstalled(name) end, "the package " .. name)
    assert.is_table(mudletSpecSavedText, "the package did not create mudletSpecSavedText")
    mudletSpecSavedText.loneCarriageReturn = "a\rb"
    mudletSpecSavedText.carriageReturnLineFeed = "a\r\nb"

    assert.is_true(waitForProfileSaveToPass(), "a profile save was still running")
    local ok, savedPath = saveProfile()
    assert.is_true(ok, savedPath)
    assert.is_true(waitForProfileSaveToPass(), "the profile save did not finish")
    -- the group holds no nested groups, so its first closing tag is its own
    written = readFile(savedPath):match("<VariableGroup>%s*<name>mudletSpecSavedText</name>.-</VariableGroup>")
    assert.is_string(written, "the profile save does not hold mudletSpecSavedText")

    _G.mudletSpecSavedText = nil
    writePackageXml(reloadedXml, "<VariablePackage>\n" .. written .. "\n</VariablePackage>")
    installAndConfirm(installPackage, reloadedXml, function() return packageInstalled(reloadedName) end, "the package " .. reloadedName)
    reloaded = _G.mudletSpecSavedText
    assert.is_table(reloaded, "the written group did not create mudletSpecSavedText again")
  end)

  teardown(function()
    _G.mudletSpecSavedText = nil
    removeFixturePackage(reloadedName)
    removeFixturePackage(name)
    os.remove(xml)
    os.remove(reloadedXml)
  end)

  it("keeps a carriage return in a saved string", function()
    assert.equals("a\rb", reloaded.loneCarriageReturn)
    assert.equals("a\r\nb", reloaded.carriageReturnLineFeed)
    assert.is_false(contains(written, "\r"), "the save wrote a raw carriage return, which reads back as a line ending")
  end)
end)

-- A profile saved before carriage returns were written as &#13;, or a package made
-- elsewhere, holds them raw: XML reads each line ending in one as a line feed.
describe("Tests a raw carriage return in a package file", function()
  local name = "mudlet-spec-raw-carriage-return"
  local xml = getMudletHomeDir() .. "/" .. name .. ".xml"

  setup(function()
    writePackageXml(xml, table.concat({
      '<ScriptPackage>',
      '<Script isActive="no" isFolder="no"><name>mudletSpecRawCarriageReturn</name><packageName></packageName>',
      '<script>echo("a")\recho("b")\r\necho("c")</script><eventHandlerList/></Script>',
      '</ScriptPackage>',
      '<VariablePackage>',
      '<VariableGroup><name>mudletSpecRawCarriageReturn</name><keyType>4</keyType><value></value><valueType>5</valueType>',
      '<Variable><name>loneCarriageReturn</name><keyType>4</keyType><value>a\rb</value><valueType>4</valueType></Variable>',
      '<Variable><name>carriageReturnLineFeed</name><keyType>4</keyType><value>a\r\nb</value><valueType>4</valueType></Variable>',
      '</VariableGroup>',
      '</VariablePackage>',
    }, "\n"))
    installAndConfirm(installPackage, xml, function() return packageInstalled(name) end, "the package " .. name)
  end)

  teardown(function()
    _G.mudletSpecRawCarriageReturn = nil
    removeFixturePackage(name)
    os.remove(xml)
  end)

  it("reads a lone carriage return as a line feed rather than dropping it", function()
    assert.equals('echo("a")\necho("b")\necho("c")', getScript("mudletSpecRawCarriageReturn"))
    assert.is_table(mudletSpecRawCarriageReturn, "the package did not create mudletSpecRawCarriageReturn")
    assert.equals("a\nb", mudletSpecRawCarriageReturn.loneCarriageReturn)
    assert.equals("a\nb", mudletSpecRawCarriageReturn.carriageReturnLineFeed)
  end)
end)

-- Every kind of item compiles its Lua as it is read in, and each kind has its
-- own copy of the code that files a failure away for the install to own up to.
-- The script and trigger copies are pinned above; these are the other four.
describe("Tests installing a package whose timer, alias, button and key do not compile", function()
  local name = "mudlet-spec-broken-items"
  local xml = getMudletHomeDir() .. "/" .. name .. ".xml"
  local installAnswer, installReason

  setup(function()
    writePackageXml(xml, table.concat({
      '<TimerPackage>',
      '<Timer isActive="no" isFolder="no" isTempTimer="no">',
      '<name>' .. name .. ' timer</name><packageName></packageName><script>timer is not lua(</script>',
      '<command></command><time>00:00:30.000</time>',
      '</Timer>',
      '</TimerPackage>',
      '<AliasPackage>',
      '<Alias isActive="yes" isFolder="no">',
      '<name>' .. name .. ' alias</name><packageName></packageName><script>alias is not lua(</script>',
      '<command></command><regex>^' .. name .. '$</regex>',
      '</Alias>',
      '</AliasPackage>',
      '<ActionPackage>',
      '<Action isActive="no" isFolder="no" isPushButton="no" isFlatButton="no" useCustomLayout="no">',
      '<name>' .. name .. ' button</name><packageName></packageName><script>button is not lua(</script><css></css>',
      '<commandButtonUp></commandButtonUp><commandButtonDown></commandButtonDown><icon></icon>',
      '<orientation>0</orientation><location>0</location><posX>0</posX><posY>0</posY>',
      '<mButtonState>1</mButtonState><sizeX>0</sizeX><sizeY>0</sizeY><buttonColumn>1</buttonColumn>',
      '<buttonFillerOffset>0</buttonFillerOffset><buttonRotation>0</buttonRotation>',
      '</Action>',
      '</ActionPackage>',
      '<KeyPackage>',
      '<Key isActive="yes" isFolder="no">',
      '<name>' .. name .. ' key</name><packageName></packageName><script>key is not lua(</script>',
      '<command></command><keyCode>16777268</keyCode><keyModifier>67108864</keyModifier>',
      '</Key>',
      '</KeyPackage>',
    }, "\n"))
    installAnswer, installReason = installAndConfirm(installPackage, xml, function() return packageInstalled(name) end, "the package " .. name)
  end)

  teardown(function()
    removeFixturePackage(name)
    os.remove(xml)
  end)

  it("installs every item anyway, so each can be fixed in the editor", function()
    assert.equals(1, exists(name .. " timer", "timer"))
    assert.equals(1, exists(name .. " alias", "alias"))
    assert.equals(1, exists(name .. " button", "button"))
    assert.equals(1, exists(name .. " key", "keybind"))
  end)

  it("names each of the four in the reason installPackage() hands back", function()
    assert.is_true(installAnswer)
    for _, kind in ipairs({"timer", "alias", "button", "key"}) do
      assert.is_true(contains(installReason, name .. " " .. kind), "the broken " .. kind .. " was not reported: " .. tostring(installReason))
    end
  end)
end)

describe("Tests installing a package whose trigger pattern does not compile", function()
  local name = "mudlet-spec-broken-pattern"
  local xml = getMudletHomeDir() .. "/" .. name .. ".xml"
  local perl, luaCode, colour = 1, 4, 6

  -- patterns is a list of {pattern, kind}
  local function trigger(itemName, options)
    local strings, kinds = {}, {}
    for _, pattern in ipairs(options.patterns or {}) do
      strings[#strings + 1] = '<string>' .. pattern[1] .. '</string>'
      kinds[#kinds + 1] = '<integer>' .. pattern[2] .. '</integer>'
    end
    local tag = options.isFolder and 'TriggerGroup' or 'Trigger'
    return table.concat({
      '<' .. tag .. ' isActive="yes" isFolder="' .. (options.isFolder and 'yes' or 'no') .. '" isTempTrigger="no" isMultiline="no"',
      '         isPerlSlashGOption="no" isColorizerTrigger="no" isFilterTrigger="no" isSoundTrigger="no" isColorTrigger="' .. (options.isColor and 'yes' or 'no') .. '">',
      '<name>' .. itemName .. '</name><script>' .. (options.script or '') .. '</script>',
      '<triggerType>0</triggerType><conditonLineDelta>0</conditonLineDelta><mStayOpen>0</mStayOpen>',
      '<mCommand></mCommand><packageName></packageName>',
      '<regexCodeList>' .. table.concat(strings) .. '</regexCodeList>',
      '<regexCodePropertyList>' .. table.concat(kinds) .. '</regexCodePropertyList>',
      options.children or '',
      '</' .. tag .. '>',
    }, "\n")
  end

  local function install(body)
    defer(function()
      removeFixturePackage(name)
      os.remove(xml)
    end)
    writePackageXml(xml, '<TriggerPackage>\n' .. body .. '\n</TriggerPackage>')
    local ok, reason = installAndConfirm(installPackage, xml, function() return packageInstalled(name) end, "the package " .. name)
    assert.is_true(ok)
    return reason
  end

  -- the item names in the reason, in order, from its "<name>: <error>; " entries
  local function namesIn(reason)
    local names = {}
    for entry in (tostring(reason) .. "; "):gmatch("(.-); ") do
      names[#names + 1] = entry:match("^(.-): ")
    end
    return names
  end

  it("installs it and names the trigger in the reason installPackage() hands back", function()
    -- a trigger kept only for its script has no patterns either, and is just as legitimate
    local reason = install(trigger(name .. " group", {isFolder = true, children = trigger(name .. " placeholder", {})
                                                                           .. trigger(name .. " trigger", {patterns = {{"*(unclosed", perl}}})}))

    assert.equals(1, exists(name .. " trigger", "trigger"), "the broken trigger was not kept for fixing in the editor")
    assert.is_true(contains(reason, name .. " trigger: "), "the broken pattern was not reported: " .. tostring(reason))
    assert.is_true(contains(reason, '*(unclosed'), "the pattern that failed was not named: " .. tostring(reason))
    assert.is_false(contains(reason, name .. " group"), "the group was blamed for its child's pattern: " .. tostring(reason))
    assert.is_false(contains(reason, name .. " placeholder"), "a trigger with no patterns was reported as broken: " .. tostring(reason))
  end)

  it("names every pattern that does not compile, of each kind, as plain text", function()
    local reason = install(trigger(name .. " perl", {patterns = {{"*(first", perl}, {"fine", perl}, {"*(third", perl}}}) .. '\n'
                           .. trigger(name .. " lua", {patterns = {{"if then", luaCode}}}) .. '\n'
                           .. trigger(name .. " no colour", {isColor = true, patterns = {{"ANSI_COLORS_F{IGNORE}_B{IGNORE}", colour}}}) .. '\n'
                           .. trigger(name .. " unknown colour", {isColor = true, patterns = {{"ANSI_COLORS_F{300}_B{IGNORE}", colour}}}))

    assert.is_true(contains(reason, '*(first'), "only the last broken pattern was reported: " .. tostring(reason))
    assert.is_true(contains(reason, '*(third'), tostring(reason))
    assert.is_true(contains(reason, name .. ' lua: '), "a Lua condition that does not compile was not reported: " .. tostring(reason))
    assert.is_true(contains(reason, 'if then'), tostring(reason))
    assert.is_true(contains(reason, name .. ' no colour: '), "a colour pattern with no colours was not reported: " .. tostring(reason))
    assert.is_true(contains(reason, 'ANSI_COLORS_F{300}_B{IGNORE}'), "a colour pattern with no colour Mudlet knows was not reported: " .. tostring(reason))
    assert.is_nil(tostring(reason):find("<%/?%a+%s*%/?>"), "the reason carries the editor's markup: " .. tostring(reason))
  end)

  it("reports both the script and the pattern of a trigger where both fail, together", function()
    local reason = install(trigger(name .. " group", {isFolder = true, script = "if then", patterns = {{"*(group", perl}},
                                                      children = trigger(name .. " child", {script = "if then", patterns = {{"fine", 0}}})}))

    local names = namesIn(reason)
    local groupEntries = {}
    for index, entryName in ipairs(names) do
      if entryName == name .. " group" then
        groupEntries[#groupEntries + 1] = index
      end
    end
    assert.equals(2, #groupEntries, "the group's script and pattern were not both reported: " .. tostring(reason))
    assert.equals(groupEntries[1] + 1, groupEntries[2], "the group's errors were split up: " .. tostring(reason))
    assert.is_true(contains(reason, '*(group'), tostring(reason))
    assert.is_true(listContains(names, name .. " child"), tostring(reason))
  end)

  it("lists a group before the triggers in it, as the editor does", function()
    local reason = install(trigger(name .. " group", {isFolder = true, script = "if then",
                                                      children = trigger(name .. " child", {script = "if then", patterns = {{"*(child", perl}}})}))

    local names = namesIn(reason)
    assert.same({name .. " group", name .. " child", name .. " child"}, names, "the errors are not in document order: " .. tostring(reason))
  end)
end)

describe("Tests installing a package whose alias pattern does not compile", function()
  it("installs it and names the alias in the reason installPackage() hands back", function()
    local name = "mudlet-spec-broken-alias-pattern"
    local xml = getMudletHomeDir() .. "/" .. name .. ".xml"
    defer(function()
      removeFixturePackage(name)
      os.remove(xml)
    end)
    writePackageXml(xml, table.concat({
      '<AliasPackage>',
      '<Alias isActive="yes" isFolder="no">',
      '<name>' .. name .. ' alias</name><packageName></packageName><script></script>',
      '<command></command><regex>^(unclosed</regex>',
      '</Alias>',
      '<Alias isActive="yes" isFolder="no">',
      '<name>' .. name .. ' working alias</name><packageName></packageName><script></script>',
      '<command></command><regex>^' .. name .. '$</regex>',
      '</Alias>',
      '</AliasPackage>',
    }, "\n"))

    local ok, reason = installAndConfirm(installPackage, xml, function() return packageInstalled(name) end, "the package " .. name)

    assert.is_true(ok)
    assert.equals(1, exists(name .. " alias", "alias"), "the broken alias was not kept for fixing in the editor")
    assert.is_true(contains(reason, name .. " alias: "), "the broken pattern was not reported: " .. tostring(reason))
    assert.is_false(contains(reason, name .. " working alias"), "an alias whose pattern compiles was reported as broken: " .. tostring(reason))
  end)

  it("names an alias whose pattern comes before its name", function()
    local name = "mudlet-spec-broken-alias-pattern-first"
    local xml = getMudletHomeDir() .. "/" .. name .. ".xml"
    defer(function()
      removeFixturePackage(name)
      os.remove(xml)
    end)
    writePackageXml(xml, table.concat({
      '<AliasPackage>',
      '<Alias isActive="yes" isFolder="no">',
      '<regex>^(unclosed</regex><command></command>',
      '<name>' .. name .. ' alias</name><packageName></packageName><script></script>',
      '</Alias>',
      '</AliasPackage>',
    }, "\n"))

    local ok, reason = installAndConfirm(installPackage, xml, function() return packageInstalled(name) end, "the package " .. name)

    assert.is_true(ok)
    assert.is_true(contains(reason, name .. " alias: "), "the broken pattern was not reported under the alias's name: " .. tostring(reason))
  end)

  it("reports both the script and the pattern of an alias where both fail, under its name", function()
    local name = "mudlet-spec-broken-alias-pattern-and-script"
    local xml = getMudletHomeDir() .. "/" .. name .. ".xml"
    defer(function()
      removeFixturePackage(name)
      os.remove(xml)
    end)
    writePackageXml(xml, table.concat({
      '<AliasPackage>',
      '<Alias isActive="yes" isFolder="no">',
      '<name>' .. name .. ' regex first</name><packageName></packageName><command></command>',
      '<regex>^(first</regex><script>if then</script>',
      '</Alias>',
      '<Alias isActive="yes" isFolder="no">',
      '<script>if then</script><regex>^(second</regex><command></command>',
      '<name>' .. name .. ' name last</name><packageName></packageName>',
      '</Alias>',
      '</AliasPackage>',
    }, "\n"))

    local ok, reason = installAndConfirm(installPackage, xml, function() return packageInstalled(name) end, "the package " .. name)

    assert.is_true(ok)
    local function entriesFor(aliasName)
      local _, count = tostring(reason):gsub((aliasName .. ": "):gsub("%p", "%%%0"), "")
      return count
    end
    local _, scriptErrors = tostring(reason):gsub("near 'then'", "")
    assert.equals(2, scriptErrors, "a script error was reported more or less than once: " .. tostring(reason))
    assert.equals(2, entriesFor(name .. " regex first"), "a pattern error was lost to the script error after it: " .. tostring(reason))
    assert.equals(2, entriesFor(name .. " name last"), "the alias whose name comes last was not named for both its errors: " .. tostring(reason))
    assert.is_nil(("; " .. tostring(reason)):find("; : "), "an error was reported without the alias's name: " .. tostring(reason))
  end)

  it("lists a group before the aliases in it, as the editor does", function()
    local name = "mudlet-spec-broken-alias-group"
    local xml = getMudletHomeDir() .. "/" .. name .. ".xml"
    defer(function()
      removeFixturePackage(name)
      os.remove(xml)
    end)
    writePackageXml(xml, table.concat({
      '<AliasPackage>',
      '<AliasGroup isActive="yes" isFolder="yes">',
      '<name>' .. name .. ' group</name><packageName></packageName><script>if then</script><command></command><regex></regex>',
      '<Alias isActive="yes" isFolder="no">',
      '<name>' .. name .. ' child</name><packageName></packageName><script>if then</script><command></command><regex>^(child</regex>',
      '</Alias>',
      '</AliasGroup>',
      '</AliasPackage>',
    }, "\n"))

    local ok, reason = installAndConfirm(installPackage, xml, function() return packageInstalled(name) end, "the package " .. name)

    assert.is_true(ok)
    local names = {}
    for entry in (tostring(reason) .. "; "):gmatch("(.-); ") do
      names[#names + 1] = entry:match("^(.-): ")
    end
    assert.same({name .. " group", name .. " child", name .. " child"}, names, "the errors are not in document order: " .. tostring(reason))
  end)
end)

-- A save file numbers the sixteen basic colours its own way and the reader maps
-- them back to ANSI. Anything past sixteen has no old number, so it is taken as
-- the 256-colour index it already is - which is what lets a colour trigger on an
-- xterm colour survive a save and a load.
describe("Tests importing a colour trigger on a colour past the basic sixteen", function()
  local name = "mudlet-spec-colour-256"
  local xml = getMudletHomeDir() .. "/" .. name .. ".xml"

  setup(function()
    writePackageXml(xml, table.concat({
      '<TriggerPackage>',
      '<Trigger isActive="yes" isFolder="no" isTempTrigger="no" isMultiline="no" isPerlSlashGOption="no"',
      '         isColorizerTrigger="no" isFilterTrigger="no" isSoundTrigger="no" isColorTrigger="yes">',
      '<name>' .. name .. ' trigger</name>',
      '<script>mudletSpecColour256 = (mudletSpecColour256 or 0) + 1</script>',
      '<triggerType>0</triggerType><conditonLineDelta>0</conditonLineDelta><mStayOpen>0</mStayOpen>',
      '<mCommand></mCommand><packageName></packageName>',
      -- 196 in the foreground, and -2 (ignored) in the background
      '<regexCodeList><string>FG196BG-2</string></regexCodeList>',
      '<regexCodePropertyList><integer>6</integer></regexCodePropertyList>',
      '</Trigger>',
      '</TriggerPackage>',
    }, "\n"))
    installAndConfirm(installPackage, xml, function() return packageInstalled(name) end, "the package " .. name)
  end)

  teardown(function()
    removeFixturePackage(name)
    os.remove(xml)
    _G.mudletSpecColour256 = nil
  end)

  it("fires on text in that xterm colour, whatever the background", function()
    assert.is_nil(mudletSpecColour256)

    feedTriggers("\n\27[38;5;196;44mmudlet spec colour 256\27[0m\n")
    pumpEvents(50)

    assert.equals(1, mudletSpecColour256, "the trigger did not fire on xterm colour 196")
  end)

  it("does not fire on a neighbouring xterm colour", function()
    local before = mudletSpecColour256 or 0

    feedTriggers("\n\27[38;5;197mmudlet spec colour 197\27[0m\n")
    pumpEvents(50)

    assert.equals(before, mudletSpecColour256 or 0, "the trigger fired on xterm colour 197")
  end)
end)

describe("Tests uninstalling the Mudlet Tutorial", function()
  local name = "Mudlet Tutorial"
  local archive = ":/packages/mudlet-tutorial/mudlet-tutorial.mpackage"
  local mapperArchive = ":/packages/generic_mapper/generic_mapper.mpackage"

  -- Overrides a global for the rest of the spec; Package_spec's own environment
  -- would only shadow it, and the packages read their globals from _G
  local function override(globalName, value)
    local original = _G[globalName]
    defer(function() _G[globalName] = original end)
    _G[globalName] = value
    return original
  end

  -- The tutorial uninstalls the generic mapper as it starts and installs it again
  -- when it goes, so that is faked here rather than done to the shared profile;
  -- its clearing the screen and changing the map info are kept out of it too.
  -- The returned table says what the tutorial asked for.
  local function keepTheProfile()
    local profile = { hasMapper = true, mapperReinstalls = 0, mapInfoChanges = 0 }
    local realUninstall, realInstall, realGetPackages = _G.uninstallPackage, _G.installPackage, _G.getPackages
    override("uninstallPackage", function(packageName)
      if packageName == "generic_mapper" then
        profile.hasMapper = false
        return true
      end
      return realUninstall(packageName)
    end)
    override("installPackage", function(path, ...)
      if path == mapperArchive then
        profile.hasMapper = true
        profile.mapperReinstalls = profile.mapperReinstalls + 1
        return true
      end
      return realInstall(path, ...)
    end)
    override("getPackages", function()
      local packages = {}
      for _, package in ipairs(realGetPackages()) do
        if package ~= "generic_mapper" then
          packages[#packages + 1] = package
        end
      end
      if profile.hasMapper then
        packages[#packages + 1] = "generic_mapper"
      end
      return packages
    end)
    override("clearWindow", function() end)
    -- a profile has one map widget and an embedded one cannot be undone, so the lesson's mapper would break later specs
    for _, call in ipairs({ "createMapper", "openMapWidget", "closeMapWidget" }) do
      override(call, function() return true end)
    end
    for _, call in ipairs({ "enableMapInfo", "disableMapInfo" }) do
      override(call, function()
        profile.mapInfoChanges = profile.mapInfoChanges + 1
      end)
    end
    -- a profile that is to show the UI tour holds the lesson back until the tour ends
    local tourPending = mudlet.uiTourPending
    defer(function() mudlet.uiTourPending = tourPending end)
    mudlet.uiTourPending = nil
    defer(function()
      deleteNamedEventHandler("mudlet-tutorial", "parser")
      _G.hq = nil
    end)
    return profile
  end

  local function install()
    defer(function() removeFixturePackage(name) end)
    installAndConfirm(installPackage, archive, function() return packageInstalled(name) end, "the tutorial")
  end

  local function lessonStarted()
    return waitUntil(function() return type(_G.hq) == "table" and _G.hq.mainMenuContainer ~= nil end, 2000)
  end

  local function playersLabel(labelName)
    local label = Geyser.Label:new({ name = labelName, x = 0, y = 0, width = 10, height = 10 })
    defer(function() label:delete() end)
    return label
  end

  local function lessonWindowsLeft()
    local left = {}
    for windowName in pairs(Geyser.windowList) do
      if windowName:find("^hq%.") then
        left[#left + 1] = windowName
      end
    end
    return left
  end

  -- saving a script in the editor runs it again
  local function runAgain(script)
    assert.is_true(setScript(script, (getScript(script))) ~= -1, "could not run " .. script .. " again")
  end

  it("gives back the input, doSpeedWalk and windows it took", function()
    local playersSpeedWalk = function() end
    override("doSpeedWalk", playersSpeedWalk)
    local profile = keepTheProfile()
    -- timers the lesson's own scripts start, whether through hq.tempTimer or not
    local tutorialScripts = {}
    for _, script in ipairs({ "Mini Quest", "Mini-Game Intro", "Misc Functions", "GUI Tutorial", "Set up Map", "Room Scripts", "Init" }) do
      tutorialScripts['[string "Script: ' .. script .. '"]'] = true
    end
    local timers = {}
    local realTempTimer = _G.tempTimer
    override("tempTimer", function(...)
      local id = realTempTimer(...)
      if tutorialScripts[debug.getinfo(2, "S").short_src] then
        timers[#timers + 1] = id
      end
      return id
    end)
    local shownLabel = playersLabel("packageSpecTutorialLabel")
    local hiddenLabel = playersLabel("packageSpecTutorialHiddenLabel")
    hiddenLabel:hide()

    install()
    assert.is_true(lessonStarted(), "the lesson never started")
    assert.are_not.equal(playersSpeedWalk, _G.doSpeedWalk, "the tutorial did not take doSpeedWalk over")
    assert.is_true(shownLabel.hidden, "the lesson did not hide the player's windows")
    assert.is_false(profile.hasMapper, "the lesson did not take the generic mapper away")
    local lateLabel = playersLabel("packageSpecTutorialLateLabel")
    -- each step and the story after the name queue timers of their own
    _G.hq.guiTutorialStep1()
    assert.is_true(lateLabel.hidden, "the lesson did not hide a window made after it started")
    _G.hq.newGameScreen()
    raiseEvent("sysDataSendRequest", "Bob")

    removeFixturePackage(name)

    assert.are.same({}, getNamedEventHandlers("mudlet-tutorial"))
    assert.are.equal(playersSpeedWalk, _G.doSpeedWalk)
    assert.is_falsy(shownLabel.hidden)
    assert.is_falsy(lateLabel.hidden, "a window made during the lesson stayed hidden")
    assert.is_true(hiddenLabel.hidden, "a window hidden before the lesson was shown")
    -- a lesson panel left hidden would come back with Geyser.showAll(), Next button and all
    assert.are.same({}, lessonWindowsLeft())
    assert.is_nil(_G.hq)
    assert.is_true(profile.hasMapper, "the generic mapper was not installed again")
    assert.is_true(#timers > 0, "SETUP: the lesson queued no timers")
    for _, id in ipairs(timers) do
      assert.is_nil(remainingTime(id), "a lesson timer is still waiting to fire")
    end
  end)

  it("ends the lesson but stays installed when the player skips it", function()
    local playersSpeedWalk = function() end
    override("doSpeedWalk", playersSpeedWalk)
    local profile = keepTheProfile()
    local shownLabel = playersLabel("packageSpecTutorialSkipLabel")

    install()
    assert.is_true(lessonStarted(), "the lesson never started")
    _G.hq.mainMenuLabel.windowList["hq.mainMenuLabel.skipButton"].clickCallback()
    assert.is_true(waitUntil(function() return #getNamedEventHandlers("mudlet-tutorial") == 0 end, 2000),
                   "skipping left the lesson answering commands")

    assert.is_true(packageInstalled(name), "skipping uninstalled the tutorial")
    assert.are.equal(playersSpeedWalk, _G.doSpeedWalk)
    assert.is_falsy(shownLabel.hidden)
    assert.is_true(profile.hasMapper, "skipping did not give the generic mapper back")
    assert.are.same({}, lessonWindowsLeft())

    -- uninstalling after a skip has nothing left to give back
    removeFixturePackage(name)
    assert.are.equal(1, profile.mapperReinstalls)
    assert.are.equal(playersSpeedWalk, _G.doSpeedWalk)
    assert.is_nil(_G.hq)
  end)

  it("lets the player's commands through to the game once they have skipped it", function()
    keepTheProfile()
    install()
    assert.is_true(lessonStarted(), "the lesson never started")
    _G.hq.mainMenuLabel.windowList["hq.mainMenuLabel.skipButton"].clickCallback()
    assert.is_true(waitUntil(function() return #getNamedEventHandlers("mudlet-tutorial") == 0 end, 2000),
                   "skipping left the lesson answering commands")
    local sent = {}
    local handler = registerAnonymousEventHandler("sysDataSendRequest", function(_, command) sent[#sent + 1] = command end)
    defer(function() killAnonymousEventHandler(handler) end)

    local commands = { "north", "look", "i", "say hello", "buy apple", "quit" }
    for _, command in ipairs(commands) do
      expandAlias(command, false)
    end

    assert.are.same(commands, sent)
  end)

  it("still answers inventory during the story before the map", function()
    keepTheProfile()
    install()
    assert.is_true(lessonStarted(), "the lesson never started")
    _G.hq.state = "INTRODUCTION"
    _G.hq.char = {}
    local echoed = {}
    local realEcho = _G.echo
    override("echo", function(text, ...) echoed[#echoed + 1] = tostring(text) return realEcho(text, ...) end)

    expandAlias("i", false)

    assert.truthy(table.concat(echoed):find("You aren't carrying anything", 1, true), table.concat(echoed))
  end)

  it("says so when the tutorial could not be removed", function()
    keepTheProfile()
    install()
    assert.is_true(lessonStarted(), "the lesson never started")
    local realUninstall = _G.uninstallPackage
    override("uninstallPackage", function(packageName)
      if packageName == name then
        return nil, "a profile save is in progress, try again once it has finished"
      end
      return realUninstall(packageName)
    end)
    local echoed = {}
    local realEcho = _G.echo
    override("echo", function(text, ...) echoed[#echoed + 1] = tostring(text) return realEcho(text, ...) end)

    _G.hq.mainMenuLabel.windowList["hq.mainMenuLabel.skipArrow"].clickCallback()
    _G.hq.mainMenuLabel.windowList["hq.mainMenuLabel.skipMenu"].clickCallback()

    assert.is_true(waitUntil(function() return #echoed > 0 end, 2000), "the player was told nothing")
    assert.is_true(packageInstalled(name))
    assert.truthy(table.concat(echoed):find("Could not remove the tutorial", 1, true), table.concat(echoed))
  end)

  it("uninstalls itself when the player asks not to see it again", function()
    keepTheProfile()
    local shownLabel = playersLabel("packageSpecTutorialRemoveLabel")

    install()
    assert.is_true(lessonStarted(), "the lesson never started")
    local menu = _G.hq.mainMenuLabel.windowList["hq.mainMenuLabel.skipMenu"]
    assert.is_true(menu.hidden, "the Skip menu was open before its arrow was clicked")
    _G.hq.mainMenuLabel.windowList["hq.mainMenuLabel.skipArrow"].clickCallback()
    assert.is_falsy(menu.hidden, "the Skip arrow did not open its menu")
    assert.is_true(waitForProfileSaveToPass(), "a profile save never finished, so the uninstall would be refused")
    menu.clickCallback()

    assert.is_true(waitUntil(function() return not packageInstalled(name) end, 2000), "the tutorial is still installed")
    runTheQueuedProfileSave()
    assert.is_falsy(shownLabel.hidden)
    assert.are.same({}, lessonWindowsLeft())
  end)

  it("does not install a generic mapper the profile did not have", function()
    local profile = keepTheProfile()
    profile.hasMapper = false

    install()
    assert.is_true(lessonStarted(), "the lesson never started")
    removeFixturePackage(name)

    assert.are.equal(0, profile.mapperReinstalls)
  end)

  it("shows the player's windows again when the lesson ends", function()
    keepTheProfile()
    local label = playersLabel("packageSpecTutorialLabel")

    install()
    assert.is_true(lessonStarted(), "the lesson never started")
    _G.hq.guiTutorialStep1()
    expandAlias("quit")

    assert.is_falsy(label.hidden)
  end)

  it("gives back the player's map, map info and command line style", function()
    local realEnableMapInfo, realDisableMapInfo = _G.enableMapInfo, _G.disableMapInfo
    keepTheProfile()
    _G.enableMapInfo, _G.disableMapInfo = realEnableMapInfo, realDisableMapInfo
    local mapInfo = getMapInfo()
    defer(function()
      for contributor, enabled in pairs(mapInfo) do
        if enabled then enableMapInfo(contributor) else disableMapInfo(contributor) end
      end
    end)
    enableMapInfo("Short")
    local styleSheet = getCmdLineStyleSheet("main")
    defer(function() setCmdLineStyleSheet("main", styleSheet) end)
    local playersStyleSheet = "QPlainTextEdit { background-color: navy; }"
    setCmdLineStyleSheet("main", playersStyleSheet)
    local areaId = addAreaName("packageSpecTutorialArea")
    local roomId = createRoomID()
    defer(function()
      deleteRoom(roomId)
      deleteArea(areaId)
    end)
    addRoom(roomId)
    setRoomArea(roomId, areaId)
    setRoomName(roomId, "packageSpecTutorialRoom")

    install()
    assert.is_true(lessonStarted(), "the lesson never started")
    _G.hq.guiTutorialStep1()
    _G.hq.guiTutorialStep2()
    -- the second step blinks the command line, grey and black by turns
    pumpEvents(1100)
    _G.hq.newGameScreen()
    _G.hq.initVillage()
    assert.are_not.equal("packageSpecTutorialRoom", getRoomName(roomId), "SETUP: the lesson did not replace the map")
    removeFixturePackage(name)

    assert.are.equal("packageSpecTutorialRoom", getRoomName(roomId))
    assert.is_true(getMapInfo().Short)
    assert.are.equal(playersStyleSheet, getCmdLineStyleSheet("main"))
  end)

  it("gives back a global hq that a player's script had", function()
    keepTheProfile()
    local label = playersLabel("packageSpecTutorialLabel")
    local playersHq = { data = 42, label = label }
    _G.hq = playersHq

    install()
    assert.is_true(lessonStarted(), "the lesson never started")
    removeFixturePackage(name)

    assert.are.equal(playersHq, _G.hq)
    assert.are.same({ data = 42, label = label }, playersHq)
    assert.is_falsy(label.hidden)
  end)

  it("cleans up as well when it was installed as a module", function()
    keepTheProfile()
    local label = playersLabel("packageSpecTutorialLabel")

    defer(function() removeFixtureModule(name, "mudlet-tutorial") end)
    installAndConfirm(installModule, archive, function() return moduleInstalled(name) end, "the tutorial as a module")
    assert.is_true(lessonStarted(), "the lesson never started")
    removeFixtureModule(name, "mudlet-tutorial")

    assert.are.same({}, getNamedEventHandlers("mudlet-tutorial"))
    assert.is_nil(_G.hq)
    assert.is_falsy(label.hidden)
  end)

  it("keeps the lesson going when another package is uninstalled", function()
    keepTheProfile()

    install()
    assert.is_true(lessonStarted(), "the lesson never started")
    withFixturePackage(minimalPackage)
    removeFixturePackage(minimalPackage)

    assert.are.same({ "parser" }, getNamedEventHandlers("mudlet-tutorial"))
    assert.are.equal("table", type(_G.hq))
  end)

  it("gives back the player's windows even after its Init script was run again", function()
    keepTheProfile()
    local label = playersLabel("packageSpecTutorialLabel")

    install()
    assert.is_true(lessonStarted(), "the lesson never started")
    runAgain("Init")
    pumpEvents(100)
    removeFixturePackage(name)

    assert.is_falsy(label.hidden)
    assert.are.same({}, lessonWindowsLeft())
  end)

  it("does not start the lesson when the UI tour ends after it was uninstalled", function()
    local profile = keepTheProfile()
    mudlet.uiTourPending = true

    install()
    pumpEvents(100)
    removeFixturePackage(name)
    assert.is_nil(_G.hq)
    assert.are.same({}, getNamedEventHandlers("mudlet-tutorial"))
    install()
    pumpEvents(100)
    raiseEvent("sysUiTourFinished")
    pumpEvents(100)

    -- each lesson start turns the map's short and full info off and the empty one on
    assert.are.equal(3, profile.mapInfoChanges)
  end)

  it("does not start the lesson when the UI tour ends after its Init script was run again and it was uninstalled", function()
    local profile = keepTheProfile()
    mudlet.uiTourPending = true

    install()
    pumpEvents(100)
    runAgain("Init")
    removeFixturePackage(name)
    assert.is_nil(_G.hq)
    assert.are.same({}, getNamedEventHandlers("mudlet-tutorial"))
    install()
    pumpEvents(100)
    raiseEvent("sysUiTourFinished")
    pumpEvents(100)

    assert.are.equal(3, profile.mapInfoChanges)
  end)

  it("explains the main window and input line when no UI tour ran first", function()
    keepTheProfile()

    install()
    assert.is_true(lessonStarted(), "the lesson never started")
    _G.hq.mainMenuLabel.windowList["hq.mainMenuLabel.nextButton"].clickCallback()

    assert.is_not_nil(_G.hq.guiStep1Container, "the main window panel was not shown")
    assert.is_nil(_G.hq.guiStep3Container)
  end)

  it("does not explain the main window and input line again right after the UI tour", function()
    keepTheProfile()
    mudlet.uiTourPending = true

    install()
    pumpEvents(100)
    raiseEvent("sysUiTourFinished", true)
    assert.is_true(lessonStarted(), "the lesson never started after the UI tour")
    _G.hq.mainMenuLabel.windowList["hq.mainMenuLabel.nextButton"].clickCallback()

    assert.is_nil(_G.hq.guiStep1Container, "the main window panel repeated the UI tour")
    assert.is_nil(_G.hq.guiStep2Container, "the input line panel repeated the UI tour")
    assert.is_not_nil(_G.hq.guiStep3Container, "the lesson did not go on to the input line's buttons")
  end)

  it("still explains the main window and input line when the player skipped the UI tour", function()
    keepTheProfile()
    mudlet.uiTourPending = true

    install()
    pumpEvents(100)
    raiseEvent("sysUiTourFinished", false)
    assert.is_true(lessonStarted(), "the lesson never started after the UI tour")
    _G.hq.mainMenuLabel.windowList["hq.mainMenuLabel.nextButton"].clickCallback()

    assert.is_not_nil(_G.hq.guiStep1Container, "the main window panel was left out after a skipped tour")
  end)

  it("makes a panel's text smaller when the window shrinks, and larger again when it grows", function()
    keepTheProfile()

    install()
    assert.is_true(lessonStarted(), "the lesson never started")
    local hq = _G.hq
    local panel = hq.mainMenuLabel
    hq.mainMenuContainer:resize("800px", "600px")
    raiseEvent("sysWindowResizeEvent")
    assert.is_true(waitUntil(function() return panel.fontSize == hq.fontSize end, 2000),
                   "a large panel did not keep the full text size")

    hq.mainMenuContainer:resize("250px", "200px")
    raiseEvent("sysWindowResizeEvent")
    assert.is_true(waitUntil(function() return panel.fontSize < hq.fontSize end, 2000),
                   "the text was not made smaller to fit the smaller panel")

    hq.mainMenuContainer:resize("50px", "50px")
    raiseEvent("sysWindowResizeEvent")
    assert.is_true(waitUntil(function() return panel.fontSize == hq.minFontSize end, 2000),
                   "the text did not stop at the smallest size")

    hq.mainMenuContainer:resize("800px", "600px")
    raiseEvent("sysWindowResizeEvent")
    assert.is_true(waitUntil(function() return panel.fontSize == hq.fontSize end, 2000),
                   "the text did not grow back once the panel had room")
  end)

  it("stops listening for window resizes once the lesson is uninstalled", function()
    keepTheProfile()

    install()
    assert.is_true(lessonStarted(), "the lesson never started")
    local handler = _G.hq.resizeHandler
    assert.is_not_nil(handler, "SETUP: the welcome panel did not listen for window resizes")
    removeFixturePackage(name)

    assert.is_nil(killAnonymousEventHandler(handler), "the resize handler outlived the lesson")
  end)

  it("leaves no doSpeedWalk behind in a profile that had none, even after its map script was run again", function()
    override("doSpeedWalk", nil)
    keepTheProfile()

    install()
    assert.is_true(lessonStarted(), "the lesson never started")
    runAgain("Set up Map")
    removeFixturePackage(name)

    assert.is_nil(_G.doSpeedWalk)
  end)

  it("leaves alone a doSpeedWalk that a mapping script installed after it set", function()
    override("doSpeedWalk", _G.doSpeedWalk)
    keepTheProfile()
    local mappersSpeedWalk = function() end

    install()
    assert.is_true(lessonStarted(), "the lesson never started")
    _G.doSpeedWalk = mappersSpeedWalk
    removeFixturePackage(name)

    assert.are.equal(mappersSpeedWalk, _G.doSpeedWalk)
  end)

  it("gives back a mapping script's doSpeedWalk even after its map script was run again", function()
    override("doSpeedWalk", function() end)
    keepTheProfile()
    local mappersSpeedWalk = function() end

    install()
    assert.is_true(lessonStarted(), "the lesson never started")
    _G.doSpeedWalk = mappersSpeedWalk
    runAgain("Set up Map")
    removeFixturePackage(name)

    assert.are.equal(mappersSpeedWalk, _G.doSpeedWalk)
  end)
end)

describe("Tests installing a module whose XML cannot be read", function()
  it("says the module could not be loaded, and keeps it listed", function()
    local name = "mudlet-spec-badxml"
    defer(function() removeFixtureModule(name) end)
    assert.is_true(waitForProfileSaveToPass(), "a profile save was still running")

    local mark = getLastLineNumber("main")
    installFixtureModule(name)
    local text = textFrom(mark)

    -- installFixtureModule() only returns once the module is listed
    assert.is_true(containsWrapped(text, 'Failed to load module "' .. name .. '"'), text)
  end)

  it("announces a module whose XML stopped part-way, as its items are running", function()
    local name = "mudlet-spec-partialxml"
    local installEvents = collectEventsForSpec("sysInstall")
    local moduleEvents = collectEventsForSpec("sysLuaInstallModule")
    local _, ok, reason = withFixtureModule(name)
    assert.equals(1, exists(name .. " alias", "alias"), "SETUP: the fixture no longer imports items before its XML breaks")
    assert.is_true(ok)
    -- the reader's own message, as an item of the same name whose Lua failed would also give "<name>: "
    assert.is_true(contains(reason, name .. "/" .. name .. ".xml: Premature end of document."), tostring(reason))

    assert.is_true(waitUntil(function() return #installEvents > 0 and #moduleEvents > 0 end, 2000),
                   "the install events never came for a module whose items are running")
    assert.equals(name, installEvents[1][1])
    -- the trailing argument tells a handler the module did not load in full, as the script that asked was
    assert.equals(reason, installEvents[1][2])
    assert.equals(name, moduleEvents[1][1])
    assert.equals(reason, moduleEvents[1][3])
  end)

  it("announces a module whose XML stopped part-way after setting only a variable", function()
    local name = "mudlet-spec-cutaftervariablemodule"
    local path = scratchDirectory .. "/" .. name .. ".xml"
    local installEvents = collectEventsForSpec("sysInstall")
    defer(function()
      removeFixtureModule(name)
      os.remove(path)
      lfs.rmdir(scratchDirectory)
      mudletSpecCutAfterVariableModule = nil
    end)
    lfs.mkdir(scratchDirectory)
    local file = io.open(path, "wb")
    assert.is_not_nil(file, "could not write " .. path)
    file:write(table.concat({
      '<?xml version="1.0" encoding="UTF-8"?>',
      '<!DOCTYPE MudletPackage>',
      '<MudletPackage version="1.001">',
      '<VariablePackage>',
      '<Variable><name>mudletSpecCutAfterVariableModule</name><keyType>4</keyType><value>5</value><valueType>3</valueType></Variable>',
      '</VariablePackage>',
      '<AliasPack',
    }, "\n"))
    file:close()
    mudletSpecCutAfterVariableModule = nil

    installAndConfirm(installModule, path, function() return moduleInstalled(name) end, "the module cut off after its variable")
    assert.equals(5, mudletSpecCutAfterVariableModule, "SETUP: the variable before the break was not set")

    assert.is_true(waitUntil(function() return #installEvents > 0 end, 2000),
                   "a module whose variable is set was never announced")
    assert.equals(name, installEvents[1][1])
    assert.is_true(contains(installEvents[1][2], name .. ": Premature end of document."), tostring(installEvents[1][2]))
  end)

  it("tells of every file of a module archive that stopped part-way", function()
    local name = "mudlet-spec-twobrokenxml"
    local installEvents = collectEventsForSpec("sysInstall")
    local _, ok, reason = withFixtureModule(name)
    assert.equals(1, exists(name .. " alias a", "alias"), "SETUP: the first file no longer imports its alias")
    assert.equals(1, exists(name .. " alias b", "alias"), "SETUP: the second file no longer imports its alias")

    assert.is_true(ok)
    -- each named by its file, as both carry the module's name
    assert.is_true(contains(reason, name .. "/a.xml: Premature end of document."), tostring(reason))
    assert.is_true(contains(reason, name .. "/b.xml: Opening and ending tag mismatch."), tostring(reason))
    assert.is_true(waitUntil(function() return #installEvents > 0 end, 2000), "the module was never announced")
    assert.equals(reason, installEvents[1][2])
  end)

  it("tells of a module's broken Lua and its broken XML together", function()
    local name = "mudlet-spec-brokenluaandxml"
    local path = scratchDirectory .. "/" .. name .. ".xml"
    local installEvents = collectEventsForSpec("sysInstall")
    defer(function()
      removeFixtureModule(name)
      os.remove(path)
      lfs.rmdir(scratchDirectory)
    end)
    lfs.mkdir(scratchDirectory)
    local file = io.open(path, "wb")
    assert.is_not_nil(file, "could not write " .. path)
    file:write(table.concat({
      '<?xml version="1.0" encoding="UTF-8"?>',
      '<!DOCTYPE MudletPackage>',
      '<MudletPackage version="1.001">',
      '<ScriptPackage>',
      '<Script isActive="yes" isFolder="no"><name>brokenLuaAndXml</name><packageName></packageName><script>this is not lua</script><eventHandlerList/></Script>',
      '</ScriptPackage>',
      '<AliasPack',
    }, "\n"))
    file:close()

    local ok, reason = installAndConfirm(installModule, path, function() return moduleInstalled(name) end, "the module with broken Lua and XML")

    assert.is_true(ok)
    assert.is_true(contains(reason, "brokenLuaAndXml: "), tostring(reason))
    assert.is_true(contains(reason, "; " .. name .. ": Premature end of document."), tostring(reason))
    assert.is_true(waitUntil(function() return #installEvents > 0 end, 2000), "the module was never announced")
    assert.equals(reason, installEvents[1][2])
  end)

  it("tells a reload's handlers that the module's XML stopped part-way", function()
    local name = "mudlet-spec-partialxml"
    withFixtureModule(name)
    local syncEvents = collectEventsForSpec("sysSyncInstallModule")
    assert.is_true(waitForProfileSaveToPass(), "a profile save was still running")

    reloadModuleUntil(name, function() return #syncEvents > 0 end)

    assert.equals(name, syncEvents[1][1])
    assert.equals(name .. "/" .. name .. ".xml: Premature end of document.", syncEvents[1][3])
  end)

  it("announces only the latest of a module installed, uninstalled and installed again before its events", function()
    local name = "mudlet-spec-partialxml"
    local brokenPath = scratchDirectory .. "/" .. name .. ".mpackage"
    local fixedFolder = scratchDirectory .. "/fixed"
    local fixedPath = fixedFolder .. "/" .. name .. ".xml"
    defer(function()
      removeFixtureModule(name)
      os.remove(fixedPath)
      lfs.rmdir(fixedFolder)
      lfs.rmdir(scratchDirectory)
    end)
    lfs.mkdir(scratchDirectory)
    lfs.mkdir(fixedFolder)
    copyFile(fixtureDirectory .. "/" .. name .. ".mpackage", brokenPath)
    writePackageXml(fixedPath, '<AliasPackage><Alias isActive="yes" isFolder="no"><name>' .. name .. ' alias</name>'
      .. '<script></script><command></command><packageName></packageName><regex>^fixed$</regex></Alias></AliasPackage>')
    local installEvents = collectEventsForSpec("sysInstall")
    assert.is_true(waitForProfileSaveToPass(), "a profile save was still running")

    -- back to back, with no event loop pass between them, so the first install's events are still queued
    local brokenOk = installModule(brokenPath)
    local uninstalled = uninstallModule(name)
    local fixedOk, fixedReason = installModule(fixedPath)
    pumpEvents(300)

    assert.is_true(brokenOk and uninstalled and fixedOk, "SETUP: the module could not be installed, uninstalled and installed again")
    assert.is_nil(fixedReason)
    assert.equals(1, #installEvents, "the undone install was announced as well")
    assert.same({name}, installEvents[1], "the healthy module was announced with the undone install's errors")
  end)

  -- A reload takes the module apart and puts the same one straight back, which undoes nothing
  local function collectModuleEventsFor(name)
    local seen = {}
    for _, eventName in ipairs({"sysInstall", "sysLuaInstallModule", "sysSyncInstallModule"}) do
      local handler = registerAnonymousEventHandler(eventName, function(event, installed)
        if installed == name then
          seen[#seen + 1] = event
        end
      end)
      defer(function() killAnonymousEventHandler(handler) end)
    end
    return seen
  end

  local function withReloadableModule(name)
    local path = scratchDirectory .. "/" .. name .. ".xml"
    defer(function()
      removeFixtureModule(name)
      os.remove(path)
      lfs.rmdir(scratchDirectory)
    end)
    lfs.mkdir(scratchDirectory)
    writePackageXml(path, '<AliasPackage><Alias isActive="yes" isFolder="no"><name>' .. name .. ' alias</name>'
      .. '<script></script><command></command><packageName></packageName><regex>^' .. name .. '$</regex></Alias></AliasPackage>')
    return path
  end

  it("still announces a script's install of a module that was reloaded before its events", function()
    local name = "mudlet-spec-reloadedbeforeevents"
    local path = withReloadableModule(name)
    local seen = collectModuleEventsFor(name)
    assert.is_true(waitForProfileSaveToPass(), "a profile save was still running")

    -- back to back: the install's own save is not running yet, so the reload is carried out at once
    assert.is_true(installModule(path))
    reloadModule(name)
    pumpEvents(300)

    assert.is_true(moduleInstalled(name))
    assert.same({"sysInstall", "sysLuaInstallModule", "sysInstall", "sysSyncInstallModule"}, seen)
  end)

  it("still raises the detailed install event when a sysInstall handler reloads the module", function()
    local name = "mudlet-spec-reloadedbyhandler"
    local path = withReloadableModule(name)
    local seen = collectModuleEventsFor(name)
    local reloaded = false
    local handler = registerAnonymousEventHandler("sysInstall", function(_, installed)
      if installed == name and not reloaded then
        reloaded = true
        reloadModule(name)
      end
    end)
    defer(function() killAnonymousEventHandler(handler) end)
    assert.is_true(waitForProfileSaveToPass(), "a profile save was still running")

    assert.is_true(installModule(path))
    -- the handler's reload waits for the install's profile save, which takes as long as the machine makes it
    waitUntil(function() return #seen >= 4 end, 10000)

    assert.is_true(reloaded, "SETUP: the module was never announced, so nothing reloaded it")
    assert.is_true(moduleInstalled(name))
    assert.same({"sysInstall", "sysLuaInstallModule", "sysInstall", "sysSyncInstallModule"}, seen)
  end)

  it("does not announce a module whose XML broke before anything was read in", function()
    local name = "mudlet-spec-brokenatonce"
    local path = scratchDirectory .. "/" .. name .. ".xml"
    local installEvents = collectEventsForSpec("sysInstall")
    defer(function()
      removeFixtureModule(name)
      os.remove(path)
      lfs.rmdir(scratchDirectory)
    end)
    lfs.mkdir(scratchDirectory)
    local file = io.open(path, "wb")
    assert.is_not_nil(file, "could not write " .. path)
    file:write('<?xml version="1.0" encoding="UTF-8"?>\n<!DOCTYPE MudletPackage>\n<MudletPackage version="1.001">\n<AliasPa')
    file:close()

    installAndConfirm(installModule, path, function() return moduleInstalled(name) end, "the module that broke at once")
    pumpEvents(300)

    assert.same({}, installEvents, "a module with nothing running was announced as installed")
  end)

  -- Back to back, with no event loop pass between them, so the install events are still queued
  local function installThenUninstall(install, uninstall, path, name, installed)
    assert.is_true(waitForProfileSaveToPass(), "a profile save was still running")
    install(path)
    return installed(name) and uninstall(name) == true
  end

  it("does not announce a module that was uninstalled before its install events were raised", function()
    local path = scratchDirectory .. "/" .. minimalPackage .. ".mpackage"
    lfs.mkdir(scratchDirectory)
    copyFile(fixtureDirectory .. "/" .. minimalPackage .. ".mpackage", path)
    defer(function() removeFixtureModule(minimalPackage) end)
    local installEvents = collectEventsForSpec("sysInstall")
    local moduleEvents = collectEventsForSpec("sysLuaInstallModule")

    local uninstalled = installThenUninstall(installModule, uninstallModule, path, minimalPackage, moduleInstalled)
    pumpEvents(300)

    assert.is_true(uninstalled, "SETUP: the module could not be installed and uninstalled back to back")
    assert.is_false(moduleInstalled(minimalPackage))
    assert.same({}, installEvents, "a module that was already gone was announced as installed")
    assert.same({}, moduleEvents, "a module that was already gone was announced as installed")
  end)

  it("does not announce a package that was uninstalled before its install events were raised", function()
    defer(function() removeFixturePackage(minimalPackage) end)
    local installEvents = collectEventsForSpec("sysInstall")
    local packageEvents = collectEventsForSpec("sysInstallPackage")

    local uninstalled = installThenUninstall(installPackage, uninstallPackage, fixtureDirectory .. "/" .. minimalPackage .. ".mpackage", minimalPackage, packageInstalled)
    pumpEvents(300)

    assert.is_true(uninstalled, "SETUP: the package could not be installed and uninstalled back to back")
    assert.is_false(packageInstalled(minimalPackage))
    assert.same({}, installEvents, "a package that was already gone was announced as installed")
    assert.same({}, packageEvents, "a package that was already gone was announced as installed")
  end)

  it("does not raise the detailed install event for a package a sysInstall handler took away", function()
    local packageEvents = collectEventsForSpec("sysInstallPackage")
    local remover = registerAnonymousEventHandler("sysInstall", function(_, installed)
      if installed == minimalPackage then
        uninstallPackage(minimalPackage)
      end
    end)
    defer(function()
      killAnonymousEventHandler(remover)
      removeFixturePackage(minimalPackage)
    end)
    assert.is_true(waitForProfileSaveToPass(), "a profile save was still running")

    installPackage(fixtureDirectory .. "/" .. minimalPackage .. ".mpackage")
    pumpEvents(300)

    assert.is_false(packageInstalled(minimalPackage), "SETUP: the sysInstall handler did not uninstall the package")
    assert.same({}, packageEvents, "a package that was already gone was announced as installed")
  end)

  it("says so for a bare XML module too", function()
    local name = "mudlet-spec-badxml-bare"
    local path = scratchDirectory .. "/" .. name .. ".xml"
    defer(function()
      removeFixtureModule(name)
      os.remove(path)
      lfs.rmdir(scratchDirectory)
    end)
    lfs.mkdir(scratchDirectory)
    copyFile(fixtureDirectory .. "/sources/" .. name .. "/" .. name .. ".xml", path)
    assert.is_true(waitForProfileSaveToPass(), "a profile save was still running")

    local installEvents = collectEventsForSpec("sysInstall")

    local mark = getLastLineNumber("main")
    local ok, reason = installAndConfirm(installModule, path, function() return moduleInstalled(name) end, "the truncated bare XML module")

    assert.is_true(containsWrapped(textFrom(mark), 'Failed to load module "' .. name .. '"'), textFrom(mark))
    assert.is_true(ok)
    assert.equals(name .. ": Opening and ending tag mismatch.", reason)
    assert.is_true(waitUntil(function() return #installEvents > 0 end, 2000), "the module was never announced")
    assert.equals(reason, installEvents[1][2])
  end)
end)

-- gui-drop installs into fresh profiles, the self-test one included
describe("Tests uninstalling the gui-drop package", function()
  local name = "gui-drop"
  local archive = ":/packages/gui-drop/gui-drop.mpackage"
  local dropDirectory = getMudletHomeDir() .. "/GUIDropImages"

  -- drops an image the way TConsole::dropEvent() does, answering the copy it made in the profile
  local function dropByEvent(fileName)
    lfs.mkdir(scratchDirectory)
    local path = scratchDirectory .. "/" .. fileName
    copyFile(specDirectory .. "/fixtures/images/solid-magenta-4x4.png", path)
    defer(function()
      local key = fileName:match("^(.*)%.png$")
      if GUIDropImages and GUIDropImages[key] then
        GUIDropImages[key]:delete()
        GUIDropImages[key] = nil
        GUIDropImages[key .. "Label"] = nil
        GUIDropManager.createDropManager()
      end
      os.remove(getMudletHomeDir() .. "/AdjustableContainer/GUIDropImages." .. key .. ".lua")
      os.remove(path)
      os.remove(dropDirectory .. "/" .. fileName)
      lfs.rmdir(scratchDirectory)
    end)
    raiseEvent("sysDropEvent", path, "png", 10, 10, "main")
    return dropDirectory .. "/" .. fileName
  end

  local function hideTimersPerAdd()
    local hidden = Adjustable.Container:new({name = "packageSpecHidden", x = 0, y = 0, width = 50, height = 50, autoLoad = false, autoSave = false})
    hidden:hide()
    local timers = 0
    local tempTimer = _G.tempTimer
    _G.tempTimer = function(...)
      timers = timers + 1
      return tempTimer(...)
    end
    local ok, err = pcall(hidden.add, hidden, Geyser.Label:new({name = "packageSpecHiddenChild", x = 0, y = 0, width = 10, height = 10}))
    _G.tempTimer = tempTimer
    hidden:delete()
    Adjustable.Container.all[hidden.name] = nil
    local index = table.index_of(Adjustable.Container.all_windows, hidden.name)
    if index then
      table.remove(Adjustable.Container.all_windows, index)
    end
    assert.is_true(ok, tostring(err))
    return timers
  end

  -- the starter UI builds its sections hidden and shows them once their contents are in
  it("leaves a container shown that was shown again right after something was added to it while hidden", function()
    if not packageInstalled(name) then
      pending("gui-drop is not installed in this profile")
      return
    end
    local container = Adjustable.Container:new({name = "packageSpecShownAgain", x = 0, y = 0, width = 50, height = 50, autoLoad = false, autoSave = false})
    defer(function()
      container:delete()
      Adjustable.Container.all[container.name] = nil
      local index = table.index_of(Adjustable.Container.all_windows, container.name)
      if index then
        table.remove(Adjustable.Container.all_windows, index)
      end
    end)
    container:hide()
    Geyser.Label:new({name = "packageSpecShownAgainChild", x = 0, y = 0, width = 10, height = 10}, container)
    container:show()

    pumpEvents(100)

    assert.is_false(container.hidden)
  end)

  it("stops taking dropped images but keeps the ones already dropped working", function()
    if not packageInstalled(name) then
      pending("gui-drop is not installed in this profile")
      return
    end
    defer(function()
      installAndConfirm(installPackage, archive, function() return packageInstalled(name) end, name)
    end)
    -- uninstalling some other package must leave the drops working
    installFixturePackage(minimalPackage)
    removeFixturePackage(minimalPackage)
    assert.is_true(fileExists(dropByEvent("packageSpecKept.png")), "a dropped image was not copied into the profile")
    dropByEvent("packageSpecStored.png")
    local keptImage = GUIDropImages.packageSpecKept
    assert.is_not_nil(keptImage, "SETUP: the image was not dropped")
    keptImage:setDropImg()

    removeFixturePackage(name)

    assert.is_false(fileExists(dropByEvent("packageSpecAfterUninstall.png")), "the uninstalled package still copied a dropped image into the profile")
    local ok, err = pcall(keptImage.customItems.deleteImage[2], keptImage)
    assert.is_true(ok, tostring(err))
    assert.is_nil(GUIDropImages.packageSpecKept)
    -- the next start runs the GUIDropManager script, which still holds packageSpecStored, without the package
    local stored = assert(loadstring(getScript("GUIDropManager", 2)))
    local manager, images, setDropImg = _G.GUIDropManager, _G.GUIDropImages, Adjustable.Container.setDropImg
    _G.GUIDropManager, _G.GUIDropImages, Adjustable.Container.setDropImg = nil, nil, nil
    ok, err = pcall(stored)
    _G.GUIDropManager, _G.GUIDropImages, Adjustable.Container.setDropImg = manager, images, setDropImg
    local pending = _G.GUIDropPendingImages
    _G.GUIDropPendingImages = nil
    assert.is_true(ok, tostring(err))
    assert.is_truthy(pending and pending.packageSpecStored)
  end)

  it("brings back the images when the GUIDropManager script ran before the package", function()
    if not packageInstalled(name) then
      pending("gui-drop is not installed in this profile")
      return
    end
    defer(function()
      installAndConfirm(installPackage, archive, function() return packageInstalled(name) end, name)
    end)
    dropByEvent("packageSpecEarly.png")
    assert.is_not_nil(GUIDropImages.packageSpecEarly, "SETUP: the image was not dropped")
    local stored = assert(loadstring(getScript("GUIDropManager", 2)))
    GUIDropImages.packageSpecEarly:delete()
    GUIDropImages.packageSpecEarly, GUIDropImages.packageSpecEarlyLabel = nil, nil
    removeFixturePackage(name)

    -- how the next start runs them after a reinstall, which puts the package after the script
    _G.GUIDropManager = nil
    assert.is_true(pcall(stored))
    installAndConfirm(installPackage, archive, function() return packageInstalled(name) end, name)

    assert.is_not_nil(GUIDropImages.packageSpecEarly)
    assert.is_not_nil(GUIDropImages.packageSpecEarlyLabel)
  end)

  it("stops taking dropped images when it was installed as a module", function()
    if not packageInstalled(name) then
      pending("gui-drop is not installed in this profile")
      return
    end
    -- a module has to be a file it can write back to, and Lua cannot read the bundled archive
    local source = specDirectory .. "/../../packages/gui-drop/gui-drop.mpackage"
    if not fileExists(source) then
      pending("the gui-drop source archive is not next to these specs")
      return
    end
    local path = scratchDirectory .. "/gui-drop.mpackage"
    defer(function()
      removeFixtureModule(name)
      installAndConfirm(installPackage, archive, function() return packageInstalled(name) end, name)
    end)
    removeFixturePackage(name)
    lfs.mkdir(scratchDirectory)
    copyFile(source, path)
    installAndConfirm(installModule, path, function() return moduleInstalled(name) end, "gui-drop as a module")

    removeFixtureModule(name)

    assert.is_false(fileExists(dropByEvent("packageSpecAfterModule.png")), "the uninstalled module still copied a dropped image into the profile")
  end)

  it("does not wrap Adjustable.Container.add again when it is reinstalled", function()
    if not packageInstalled(name) then
      pending("gui-drop is not installed in this profile")
      return
    end
    defer(function()
      installAndConfirm(installPackage, archive, function() return packageInstalled(name) end, name)
    end)
    local timers = hideTimersPerAdd()

    removeFixturePackage(name)
    installAndConfirm(installPackage, archive, function() return packageInstalled(name) end, name)

    assert.are.equal(timers, hideTimersPerAdd())
  end)

  it("does not wrap Adjustable.Container.add twice after an upgrade from 1.3", function()
    if not packageInstalled(name) then
      pending("gui-drop is not installed in this profile")
      return
    end
    local oldName = "mudlet-spec-gui-drop-old-add"
    local xml = scratchDirectory .. "/" .. oldName .. ".xml"
    defer(function()
      removeFixturePackage(oldName)
      os.remove(xml)
      lfs.rmdir(scratchDirectory)
      installAndConfirm(installPackage, archive, function() return packageInstalled(name) end, name)
    end)
    local timers = hideTimersPerAdd()
    -- gui-drop 1.3's "workaround for add", which wrapped add again on every install
    lfs.mkdir(scratchDirectory)
    writePackageXml(xml, table.concat({
      '<ScriptPackage><Script isActive="yes" isFolder="no"><name>workaround for add</name><packageName></packageName><script>',
      'local addwrapper = Adjustable.Container.add',
      'function Adjustable.Container:add(window, cons)',
      '  addwrapper(self, window, cons)',
      '  if self.hidden then',
      '    tempTimer(0, function() self:hide() end)',
      '  end',
      'end',
      '</script><eventHandlerList/></Script></ScriptPackage>',
    }, "\n"))
    removeFixturePackage(name)
    installAndConfirm(installPackage, xml, function() return packageInstalled(oldName) end, oldName)
    removeFixturePackage(oldName)

    installAndConfirm(installPackage, archive, function() return packageInstalled(name) end, name)

    assert.are.equal(timers, hideTimersPerAdd())
  end)
end)

-- Once a package is gone nothing knows its commands' ids, so whatever its Lua
-- placed has to go with it: left behind, a command stays on screen, keeps
-- raising sysCommandClicked, and holds its shortcut against the same package's
-- command when it is installed again.
describe("Tests that uninstalling takes the addon commands it made", function()
  local shortcut = "Ctrl+Alt+Shift+F11"

  local function scriptXml(scriptName, code)
    return '<Script isActive="yes" isFolder="no"><name>' .. scriptName .. '</name><packageName></packageName>'
      .. "<script>" .. code .. "</script><eventHandlerList/></Script>"
  end

  local function scratchXml(name, body)
    lfs.mkdir(scratchDirectory)
    local path = scratchDirectory .. "/" .. name .. ".xml"
    writePackageXml(path, body)
    return path
  end

  -- Removed whatever happens, so a regression does not leave the key taken for
  -- every spec after this one
  local function forgetCommand(id)
    if type(id) == "number" then
      removeCommand(id)
    end
  end

  local function placeCommand(globalName, label, withShortcut)
    return globalName .. ' = addCommand{name = "' .. label .. '", menuPath = "MudletSpec"'
      .. (withShortcut and (', shortcut = "' .. shortcut .. '"') or "") .. "}"
  end

  local function withScratchPackage(name, path, globals)
    defer(function()
      for _, global in ipairs(globals) do
        forgetCommand(_G[global])
        _G[global] = nil
      end
      removeFixturePackage(name)
      os.remove(path)
      lfs.rmdir(scratchDirectory)
    end)
    installAndConfirm(installPackage, path, function() return packageInstalled(name) end, "the package " .. name)
  end

  it("removes a package's command, and lets the package have it back when reinstalled", function()
    local name = "mudlet-spec-command"
    local path = scratchXml(name, "<ScriptPackage>" .. scriptXml(name .. " script", placeCommand("mudletSpecPackageCommand", "mudlet-spec command", true)) .. "</ScriptPackage>")
    local first
    defer(function() forgetCommand(first) end)
    withScratchPackage(name, path, {"mudletSpecPackageCommand"})
    first = mudletSpecPackageCommand
    assert.is_number(first, "the package's script could not place its command")

    _G.mudletSpecPackageCommand = nil
    removeFixturePackage(name)
    assert.is_false(removeCommand(first), "the command outlived the package that made it")

    installAndConfirm(installPackage, path, function() return packageInstalled(name) end, "the command package, again")
    assert.is_number(mudletSpecPackageCommand, "the reinstalled package could not place its command - the old one still holds the shortcut")
  end)

  -- Each of these is a different way for a package's code to be the caller:
  -- a closure its script left behind, an alias, a trigger, a call through a C
  -- function, and a file in the package's folder. Code a package merely runs
  -- for someone else - here, Lua typed at a prompt the package provides - is
  -- that someone's, which is why only the nearest Lua frame is asked.
  it("removes the commands each kind of the package's code made, and only those", function()
    local name = "mudlet-spec-command-kinds"
    local trigger = "mudlet spec command kinds trigger"
    local path = scratchXml(name, table.concat({
      "<TriggerPackage>",
      '<Trigger isActive="yes" isFolder="no" isTempTrigger="no" isMultiline="no" isPerlSlashGOption="no"',
      '         isColorizerTrigger="no" isFilterTrigger="no" isSoundTrigger="no" isColorTrigger="no">',
      "<name>" .. name .. " trigger</name>",
      "<script>" .. placeCommand("mudletSpecTriggerCommand", "mudlet-spec trigger command") .. "</script>",
      "<triggerType>0</triggerType><conditonLineDelta>0</conditonLineDelta><mStayOpen>0</mStayOpen>",
      "<mCommand></mCommand><packageName></packageName>",
      "<regexCodeList><string>" .. trigger .. "</string></regexCodeList>",
      "<regexCodePropertyList><integer>0</integer></regexCodePropertyList>",
      "</Trigger>",
      "</TriggerPackage>",
      "<AliasPackage>",
      '<Alias isActive="yes" isFolder="no">',
      "<name>" .. name .. " alias</name><packageName></packageName>",
      "<script>" .. placeCommand("mudletSpecAliasCommand", "mudlet-spec alias command") .. "</script>",
      "<command></command><regex>^" .. name .. "$</regex>",
      "</Alias>",
      "</AliasPackage>",
      "<ScriptPackage>",
      scriptXml(name .. " script", table.concat({
        'mudletSpecHandler = registerAnonymousEventHandler("mudletSpecMakeCommand", function() '
          .. placeCommand("mudletSpecHandlerCommand", "mudlet-spec handler command") .. " end)",
        'mudletSpecPcallCommand = select(2, pcall(addCommand, {name = "mudlet-spec pcall command", menuPath = "MudletSpec"}))',
        -- not a tail call, which would take this function's own frame off the stack
        "function mudletSpecRunTyped(code) local typed = assert(loadstring(code)) typed() end",
        -- a tail call into a C function leaves the caller's frame where it was
        'function mudletSpecTail() return addCommand{name = "mudlet-spec tail command", menuPath = "MudletSpec"} end',
      }, "\n")),
      "</ScriptPackage>",
    }, "\n"))
    local globals = {"mudletSpecTriggerCommand", "mudletSpecAliasCommand", "mudletSpecHandlerCommand",
                     "mudletSpecPcallCommand", "mudletSpecFileCommand", "mudletSpecTypedCommand",
                     "mudletSpecTailCommand"}
    defer(function()
      if mudletSpecHandler then
        killAnonymousEventHandler(mudletSpecHandler)
      end
      _G.mudletSpecHandler, _G.mudletSpecRunTyped, _G.mudletSpecTail = nil, nil, nil
    end)
    withScratchPackage(name, path, globals)

    raiseEvent("mudletSpecMakeCommand")
    expandAlias(name, false)
    feedTriggers("\n" .. trigger .. "\n")
    pumpEvents(50)
    local folder = getMudletHomeDir() .. "/" .. name
    lfs.mkdir(folder)
    local file = io.open(folder .. "/command.lua", "wb")
    assert.is_not_nil(file, "could not write into the package's folder")
    file:write(placeCommand("mudletSpecFileCommand", "mudlet-spec file command"))
    file:close()
    dofile(folder .. "/command.lua")
    mudletSpecRunTyped(placeCommand("mudletSpecTypedCommand", "mudlet-spec typed command"))
    _G.mudletSpecTailCommand = mudletSpecTail()

    local ids = {}
    for _, global in ipairs(globals) do
      assert.is_number(_G[global], global .. " was never placed")
      ids[global] = _G[global]
    end

    removeFixturePackage(name)

    for _, global in ipairs(globals) do
      if global ~= "mudletSpecTypedCommand" then
        assert.is_false(removeCommand(ids[global]), global .. " outlived the package whose code made it")
      end
    end
    assert.is_true(removeCommand(ids.mudletSpecTypedCommand), "a command typed through the package's prompt was taken as the package's")
  end)

  -- Packages name scripts after their files, so "init" in one package and in
  -- the profile is ordinary - and must neither cost the package its cleanup
  -- nor take the profile's command with it.
  it("tells a package's script from a profile script of the same name", function()
    local name = "mudlet-spec-command-collide"
    local scriptName = name .. " script"
    -- The profile's handler is reached from the package's body through
    -- raiseEvent(), so it runs while a script of its own name is being compiled
    permScript(scriptName, "", placeCommand("mudletSpecProfileCommand", "mudlet-spec profile command") .. "\n"
      .. 'mudletSpecProfileHandler = registerAnonymousEventHandler("mudletSpecCollideEvent", function() '
      .. placeCommand("mudletSpecProfileHandlerCommand", "mudlet-spec profile handler command") .. " end)")
    defer(function()
      forgetCommand(mudletSpecProfileCommand)
      forgetCommand(mudletSpecProfileHandlerCommand)
      if mudletSpecProfileHandler then
        killAnonymousEventHandler(mudletSpecProfileHandler)
      end
      _G.mudletSpecProfileCommand, _G.mudletSpecProfileHandlerCommand, _G.mudletSpecProfileHandler = nil, nil, nil
      disableScript(scriptName)
    end)
    assert.is_number(mudletSpecProfileCommand, "the profile's script could not place its command")
    local path = scratchXml(name, "<ScriptPackage>" .. scriptXml(scriptName, table.concat({
      placeCommand("mudletSpecCollideCommand", "mudlet-spec collide command"),
      "local function place() " .. placeCommand("mudletSpecCollideLocalCommand", "mudlet-spec collide local command") .. " end",
      "place()",
      'raiseEvent("mudletSpecCollideEvent")',
    }, "\n")) .. "</ScriptPackage>")
    withScratchPackage(name, path, {"mudletSpecCollideCommand", "mudletSpecCollideLocalCommand"})
    local packageCommand = mudletSpecCollideCommand
    local localCommand = mudletSpecCollideLocalCommand
    local handlerCommand = mudletSpecProfileHandlerCommand
    assert.is_number(packageCommand, "the package's script could not place its command")
    assert.is_number(localCommand, "the package's local function could not place its command")
    assert.is_number(handlerCommand, "the profile's handler never placed its command")

    removeFixturePackage(name)

    assert.is_false(removeCommand(packageCommand), "the package's command outlived it because a profile script shares its script's name")
    assert.is_false(removeCommand(localCommand), "a command from a function the package's body called outlived the package")
    assert.is_true(removeCommand(mudletSpecProfileCommand), "uninstalling the package removed the profile's command")
    assert.is_true(removeCommand(handlerCommand), "uninstalling the package removed a command the profile's handler made during the package's install")
  end)

  -- A reload brings the module straight back with its Lua state, so a command
  -- it made once and kept the id of is not made again and has to survive
  it("keeps a module's command through a reload, and removes it with the module", function()
    local name = "mudlet-spec-command-module"
    local path = scratchXml(name, "<ScriptPackage>" .. scriptXml(name .. " script",
      "mudletSpecModuleLoads = (mudletSpecModuleLoads or 0) + 1 "
      .. 'mudletSpecModuleCommand = mudletSpecModuleCommand or addCommand{name = "mudlet-spec module command", menuPath = "MudletSpec", shortcut = "' .. shortcut .. '"}')
      .. "</ScriptPackage>")
    defer(function()
      forgetCommand(mudletSpecModuleCommand)
      _G.mudletSpecModuleCommand, _G.mudletSpecModuleLoads = nil, nil
      removeFixtureModule(name)
      os.remove(path)
      lfs.rmdir(scratchDirectory)
    end)

    installAndConfirm(installModule, path, function() return moduleInstalled(name) end, "the command module")
    local id = mudletSpecModuleCommand
    assert.is_number(id, "the module's script could not place its command")

    local loads = mudletSpecModuleLoads
    reloadModuleUntil(name, function() return mudletSpecModuleLoads > loads end)
    assert.is_true(enableCommand(id), "reloading the module removed the command it keeps the id of")

    loads = mudletSpecModuleLoads
    removeFixtureModule(name)
    -- a reload postponed by a profile save could otherwise be what removed it
    assert.equals(loads, mudletSpecModuleLoads, "the module was reloaded while being removed")
    assert.is_false(enableCommand(id), "the command outlived the module that made it")
  end)
end)

-- MedBootstrap is installed only for Medievia, so it is installed here from the
-- copy compiled into Mudlet
describe("Tests the MedBootstrap package", function()
  local name = "MedBootstrap"
  local archive = ":/packages/MedBootstrap/MedBootstrap.mpackage"
  local mpkgArchive = "https://github.com/Mudlet/mudlet-package-repository/raw/refs/heads/main/packages/mpkg.mpackage"
  local giveUpMessage = "the package listing did not arrive, so MedUI is not installed yet"
  local noMpkgMessage = "mpkg could not be installed, so MedUI is not installed yet"

  -- Overrides a global for the rest of the spec; Package_spec's own environment
  -- would only shadow it, and the packages read their globals from _G
  local function override(globalName, value)
    local original = _G[globalName]
    defer(function() _G[globalName] = original end)
    _G[globalName] = value
    return original
  end

  -- Stands in for mpkg, whose ready() starts a fresh download of the listing
  -- each time it finds none, as the real one does
  local function fakeMpkg(installs)
    local fake = { listingDownloads = 0, upgrades = {} }
    local function listingReady()
      return fake.packages ~= nil and fake.packages.packages ~= nil
    end
    fake.ready = function()
      if listingReady() then
        return true
      end
      fake.updatePackageList(true)
      return false
    end
    fake.updatePackageList = function()
      fake.listingDownloads = fake.listingDownloads + 1
    end
    fake.getInstalledVersion = function()
      return nil
    end
    fake.getRepositoryVersion = function()
      return "1"
    end
    fake.install = function(packageName)
      installs[#installs + 1] = { packageName, listingReady() }
    end
    fake.upgrade = function(packageName)
      fake.upgrades[#fake.upgrades + 1] = packageName
    end
    return fake
  end

  local function stubMpkgVersion(version)
    local realGetPackageInfo = _G.getPackageInfo
    local stub = { version = version }
    override("getPackageInfo", function(packageName, ...)
      if packageName == "mpkg" then
        return stub.version
      end
      return realGetPackageInfo(packageName, ...)
    end)
    return stub
  end

  -- Holds MedBootstrap's timers for the spec to fire by hand, so a minute of
  -- looks takes no time; every other timer still starts as usual. scheduled
  -- counts the 5s looks, held every timer
  local function holdLooks()
    local looks = { scheduled = 0, held = 0, errors = {}, pending = {} }
    local realTempTimer = _G.tempTimer
    override("tempTimer", function(delay, code, ...)
      local source = type(code) == "function" and debug.getinfo(code, "S").source or ""
      if not source:find("MedBootstrap", 1, true) then
        return realTempTimer(delay, code, ...)
      end
      looks.held = looks.held + 1
      if delay > 0 then
        looks.scheduled = looks.scheduled + 1
      end
      looks.pending[#looks.pending + 1] = { delay = delay, code = code }
      return -looks.held
    end)
    -- fires every held timer due within maxDelay (all of them without one),
    -- which makes the next look of every waiting copy; answers how many fired
    function looks.next(maxDelay)
      -- otherwise a spec that expects nothing to happen passes without a look
      assert(looks.held > 0, "no MedBootstrap timer was held")
      local due, kept = {}, {}
      for _, timer in ipairs(looks.pending) do
        if maxDelay == nil or timer.delay <= maxDelay then
          due[#due + 1] = timer
        else
          kept[#kept + 1] = timer
        end
      end
      looks.pending = kept
      for _, timer in ipairs(due) do
        local ok, err = pcall(timer.code)
        if not ok then
          looks.errors[#looks.errors + 1] = tostring(err)
        end
      end
      return #due
    end
    function looks.all()
      for _ = 1, 50 do
        if looks.next() == 0 then
          return
        end
      end
    end
    return looks
  end

  -- semver comes with mpkg, which the self-test profile does not have
  local function stubSemver()
    override("semver", function(version)
      assert(version ~= nil, "At least one parameter is needed")
      return tonumber(version)
    end)
  end

  local function install()
    -- the script keeps its run count in this global
    override("MedBootstrap", _G.MedBootstrap)
    defer(function() removeFixturePackage(name) end)
    installAndConfirm(installPackage, archive, function() return packageInstalled(name) end, name)
  end

  -- On a Medievia profile mpkg can be installed before MedBootstrap runs, while
  -- its package listing is still downloading - and mpkg.install() gives up then
  it("installs MedUI once mpkg has its package listing, not before", function()
    local installs = {}
    local mpkg = fakeMpkg(installs)
    override("mpkg", mpkg)
    stubMpkgVersion("1")
    local looks = holdLooks()

    install()
    looks.next()
    assert.are.same({}, installs, "MedUI was asked for while mpkg could not install it")

    mpkg.packages = { packages = {} }
    looks.next()
    assert.are.same({ { "MedUI", true } }, installs)
    assert.are.equal(0, mpkg.listingDownloads, "waiting for the listing started downloads of its own")
    assert.are.same({}, looks.errors)
  end)

  it("does not install MedUI once it has been uninstalled", function()
    local installs = {}
    local mpkg = fakeMpkg(installs)
    override("mpkg", mpkg)
    stubMpkgVersion("1")
    local looks = holdLooks()

    install()
    removeFixturePackage(name)
    mpkg.packages = { packages = {} }
    looks.all()

    assert.are.same({}, installs, "MedUI was installed after MedBootstrap was uninstalled")
  end)

  it("installs MedUI once when it is reinstalled while it waits", function()
    local installs = {}
    local mpkg = fakeMpkg(installs)
    override("mpkg", mpkg)
    stubMpkgVersion("1")
    local looks = holdLooks()

    install()
    removeFixturePackage(name)
    install()
    mpkg.packages = { packages = {} }
    looks.all()

    assert.are.same({ { "MedUI", true } }, installs)
  end)

  it("installs mpkg and then MedUI when the profile has no mpkg", function()
    local installs = {}
    local mpkg = fakeMpkg(installs)
    override("mpkg", nil)
    stubMpkgVersion("")
    local mpkgInstalls = 0
    local realInstallPackage = _G.installPackage
    override("installPackage", function(path, ...)
      if path == mpkgArchive then
        mpkgInstalls = mpkgInstalls + 1
        return true
      end
      return realInstallPackage(path, ...)
    end)
    local looks = holdLooks()

    install()
    looks.next()
    assert.are.equal(1, mpkgInstalls, "mpkg was not installed")
    _G.mpkg = mpkg
    looks.next()
    assert.are.same({}, installs, "MedUI was asked for while mpkg could not install it")

    mpkg.packages = { packages = {} }
    looks.next()
    assert.are.same({ { "MedUI", true } }, installs)
    assert.are.equal(1, mpkgInstalls, "mpkg was installed more than once")
  end)

  -- the preinstall list comes from a QHash, so the bundled mpkg can come next
  it("does not download mpkg when the bundled one is installed after it", function()
    local mpkgVersion = stubMpkgVersion("")
    override("mpkg", nil)
    local mpkgInstalls = 0
    local realInstallPackage = _G.installPackage
    override("installPackage", function(path, ...)
      if path == mpkgArchive then
        mpkgInstalls = mpkgInstalls + 1
        return true
      end
      return realInstallPackage(path, ...)
    end)
    local looks = holdLooks()

    install()
    mpkgVersion.version = "1"
    _G.mpkg = fakeMpkg({})
    looks.next()

    assert.are.equal(0, mpkgInstalls, "mpkg was downloaded although the bundled one was installed")
  end)

  -- mpkg itself retries a failed listing download only every 12 hours
  it("asks for the package listing again when its download failed", function()
    local installs = {}
    local mpkg = fakeMpkg(installs)
    mpkg.updatePackageList = function()
      mpkg.listingDownloads = mpkg.listingDownloads + 1
      mpkg.packages = { packages = {} }
    end
    override("mpkg", mpkg)
    stubMpkgVersion("1")
    local looks = holdLooks()

    install()
    looks.all()

    assert.are.same({ { "MedUI", true } }, installs)
    assert.are.equal(1, mpkg.listingDownloads)
  end)

  it("gives up after a minute and says the listing did not arrive", function()
    local installs = {}
    local mpkg = fakeMpkg(installs)
    override("mpkg", mpkg)
    stubMpkgVersion("1")
    local looks = holdLooks()
    local mark = getLastLineNumber("main")

    install()
    looks.all()

    assert.are.equal(12, looks.scheduled)
    assert.are.equal(2, mpkg.listingDownloads, "the listing was not asked for at 20s and 40s")
    assert.are.same({}, installs)
    assert.is_true(containsWrapped(textFrom(mark), giveUpMessage), textFrom(mark))
  end)

  it("gives up after a minute and says mpkg could not be installed", function()
    override("mpkg", nil)
    stubMpkgVersion("")
    local realInstallPackage = _G.installPackage
    override("installPackage", function(path, ...)
      if path == mpkgArchive then
        return true
      end
      return realInstallPackage(path, ...)
    end)
    local looks = holdLooks()
    local mark = getLastLineNumber("main")

    install()
    looks.all()

    local text = textFrom(mark)
    assert.is_true(containsWrapped(text, noMpkgMessage), text)
    assert.is_false(containsWrapped(text, giveUpMessage), text)
    assert.are.same({}, looks.errors)
  end)

  it("asks for mpkg again when its download failed", function()
    override("mpkg", nil)
    local mpkgVersion = stubMpkgVersion("")
    local installs = {}
    local mpkgInstalls = 0
    local realInstallPackage = _G.installPackage
    override("installPackage", function(path, ...)
      if path == mpkgArchive then
        mpkgInstalls = mpkgInstalls + 1
        -- the first download fails, the next one arrives
        if mpkgInstalls > 1 then
          mpkgVersion.version = "1"
          _G.mpkg = fakeMpkg(installs)
          _G.mpkg.packages = { packages = {} }
        end
        return true
      end
      return realInstallPackage(path, ...)
    end)
    local looks = holdLooks()

    install()
    looks.all()

    assert.are.equal(2, mpkgInstalls)
    assert.are.same({ { "MedUI", true } }, installs)
  end)

  -- an uninstalled mpkg leaves its table behind
  it("says mpkg could not be installed when only a stale mpkg table is left", function()
    override("mpkg", fakeMpkg({}))
    stubMpkgVersion("")
    local realInstallPackage = _G.installPackage
    override("installPackage", function(path, ...)
      if path == mpkgArchive then
        return true
      end
      return realInstallPackage(path, ...)
    end)
    local looks = holdLooks()
    local mark = getLastLineNumber("main")

    install()
    looks.all()

    local text = textFrom(mark)
    assert.is_true(containsWrapped(text, noMpkgMessage), text)
    assert.is_false(containsWrapped(text, giveUpMessage), text)
  end)

  it("asks for mpkg straight away when the profile has none", function()
    override("mpkg", nil)
    stubMpkgVersion("")
    local mpkgInstalls = 0
    local realInstallPackage = _G.installPackage
    override("installPackage", function(path, ...)
      if path == mpkgArchive then
        mpkgInstalls = mpkgInstalls + 1
        return true
      end
      return realInstallPackage(path, ...)
    end)
    local looks = holdLooks()

    install()
    looks.next(0)

    assert.are.equal(1, mpkgInstalls, "mpkg was not asked for before the first 5s look")
    assert.are.equal(1, looks.scheduled)
  end)

  -- the script runs on every load, and an installed MedUI only misses its update check
  it("says nothing when the listing does not arrive and MedUI is installed", function()
    override("mpkg", fakeMpkg({}))
    stubMpkgVersion("1")
    local realGetPackages = _G.getPackages
    override("getPackages", function()
      local packages = realGetPackages()
      packages[#packages + 1] = "MedUI"
      return packages
    end)
    local looks = holdLooks()
    local mark = getLastLineNumber("main")

    install()
    looks.all()

    assert.are.equal(12, looks.scheduled)
    assert.is_false(containsWrapped(textFrom(mark), "MedUI is not installed yet"), textFrom(mark))
  end)

  it("upgrades MedUI when the listing has a newer one", function()
    local installs = {}
    local mpkg = fakeMpkg(installs)
    mpkg.getInstalledVersion = function()
      return "1"
    end
    mpkg.getRepositoryVersion = function()
      return "2"
    end
    override("mpkg", mpkg)
    stubMpkgVersion("1")
    stubSemver()
    local looks = holdLooks()

    install()
    mpkg.packages = { packages = {} }
    looks.next()

    assert.are.same({ "MedUI" }, mpkg.upgrades)
    assert.are.same({}, installs)
    assert.are.same({}, looks.errors)
  end)

  it("leaves MedUI alone when the listing has none", function()
    local mpkg = fakeMpkg({})
    mpkg.getInstalledVersion = function()
      return "1"
    end
    mpkg.getRepositoryVersion = function()
      return nil, "Package does not exist in repository."
    end
    override("mpkg", mpkg)
    stubMpkgVersion("1")
    stubSemver()
    local looks = holdLooks()

    install()
    mpkg.packages = { packages = {} }
    looks.next()

    assert.are.same({}, mpkg.upgrades)
    assert.are.same({}, looks.errors)
  end)
end)

-- These loaders are installed only for their own game, so each is installed
-- here from the copy compiled into Mudlet
describe("Tests the game loader packages", function()
  local loaders = {
    {
      name = "CF_Loader",
      archive = ":/packages/CF-loader/CF-loader.mpackage",
      download = "CFGUI.zip",
      profile = "Carrion Fields",
      url = "https://mudlet-cdn.carrionfields.net/cfgui/latest/CFGUI.zip",
      globals = { "downloadPkg", "installReady", "downloadFailed" },
      downloadFailed = "Your Carrion Fields client could not be downloaded:",
      installFailed = "Installing your Carrion Fields client failed:",
      handInstall = [[cecho("<lime_green>Package installed!\n")]],
      handInstalled = "Package installed!",
    },
    {
      name = "mg-loader",
      archive = ":/packages/mg-loader/mg-loader.mpackage",
      download = "MorgenGrauen.mpackage",
      profile = "MorgenGrauen",
      url = "https://github.com/MorgenGrauen/mg-mudlet/releases/latest/download/MorgenGrauen.mpackage",
      globals = { "downloadPackage", "installReady", "downloadFailed" },
      downloadFailed = "Das Mudlet-Paket fürs MorgenGrauen konnte nicht heruntergeladen werden:",
      installFailed = "Das Mudlet-Paket fürs MorgenGrauen konnte nicht installiert werden:",
      handInstall = [[cecho("<gold>Paket installiert!\n")]],
      handInstalled = "Paket installiert!",
    },
    {
      name = "icesus-loader",
      archive = ":/packages/icesus-loader/icesus-loader.mpackage",
      download = "Icesus.mpackage",
      profile = "Icesus",
      url = "https://github.com/Icesus-mud/mudlet-package/releases/latest/download/Icesus.mpackage",
      globals = { "downloadPackage", "installReady", "downloadFailed" },
      downloadFailed = "The Icesus Mudlet package could not be downloaded:",
      installFailed = "The Icesus Mudlet package could not be installed:",
      handInstall = [[cecho("<gold>Package installed!\n")]],
      handInstalled = "Package installed!",
    },
  }

  local function override(globalName, value)
    local original = _G[globalName]
    defer(function() _G[globalName] = original end)
    _G[globalName] = value
  end

  -- The loaders, and the command they give the player to paste, register their
  -- handlers by function name and never keep the ids, so they are caught here to kill.
  local function killingHandlersItRegisters(fn)
    local handlerIds = {}
    defer(function()
      for _, id in ipairs(handlerIds) do
        killAnonymousEventHandler(id)
      end
    end)
    local realRegister = _G.registerAnonymousEventHandler
    _G.registerAnonymousEventHandler = function(...)
      local id = realRegister(...)
      handlerIds[#handlerIds + 1] = id
      return id
    end
    local ok, err = pcall(fn)
    _G.registerAnonymousEventHandler = realRegister
    assert(ok, err)
    return #handlerIds
  end

  -- What fn had the loader echo, before cecho()/decho() made anything of the colour tags
  local function echoedBy(fn)
    local said = {}
    local real = { echo = _G.echo, cecho = _G.cecho, decho = _G.decho }
    for name, echo in pairs(real) do
      _G[name] = function(...)
        for _, argument in ipairs({...}) do
          said[#said + 1] = tostring(argument)
        end
        return echo(...)
      end
    end
    local ok, err = pcall(fn)
    for name, echo in pairs(real) do
      _G[name] = echo
    end
    assert(ok, err)
    return table.concat(said, "\n")
  end

  -- Raises sysDownloadDone for the file, and answers a check for whether the
  -- installs the loader deferred from it have run, and how many it deferred.
  -- The loaders defer their install by a second or two; these specs care that it
  -- is deferred, not for how long, so it is cut to 0.1s here.
  local function downloadDone(path)
    local pending = 0
    local realTempTimer = _G.tempTimer
    _G.tempTimer = function(delay, code, ...)
      pending = pending + 1
      return realTempTimer(math.min(delay, 0.1), function()
        local ok, err = pcall(type(code) == "string" and assert(loadstring(code)) or code)
        pending = pending - 1
        assert(ok, err)
      end, ...)
    end
    local ok, err = pcall(raiseEvent, "sysDownloadDone", path)
    _G.tempTimer = realTempTimer
    assert(ok, err)
    return function() return pending == 0 end, pending
  end

  -- Runs the command the loader shows when its download fails, as the player would
  local function pasteTheCommand(path)
    local shown = echoedBy(function()
      raiseEvent("sysDownloadError", "mudlet-spec-host-not-found", path)
    end)
    local command = shown:match("\nlua ([^\n]+)")
    assert.is_string(command, "no command to paste was shown: " .. shown)
    override("d", nil)
    killingHandlersItRegisters(function() assert(loadstring(command))() end)
  end

  -- Installs the loader with downloadFile() stubbed out, and answers the list
  -- the downloads it starts land in.
  local function install(loader)
    for _, globalName in ipairs(loader.globals) do
      override(globalName, nil)
    end
    override("installRequested", nil)
    override("packagesBeforeDownload", nil)
    local downloads = {}
    local path = getMudletHomeDir() .. "/" .. loader.download
    override("downloadFile", function(file, url)
      if file == path then
        downloads[#downloads + 1] = { file, url }
      end
      return true
    end)
    defer(function() os.remove(path) end)
    defer(function() removeFixturePackage(loader.name) end)

    local registered = killingHandlersItRegisters(function()
      installAndConfirm(installPackage, loader.archive, function() return packageInstalled(loader.name) end, loader.name)
    end)
    assert.is_true(registered > 0, "the loader registered no event handlers")

    raiseEvent("sysConnectionEvent")
    assert.are.same({ { path, loader.url } }, downloads, "connecting did not start the download")
    -- the loader uninstalls itself, which a profile save that outlasts its wait can refuse
    assert.is_true(waitForProfileSaveToPass(), "a profile save never finished")
    return downloads, path
  end

  for _, loader in ipairs(loaders) do
    it(loader.name .. " tells the player how to fetch the package by hand when the download fails", function()
      local _, path = install(loader)

      local mark = getLastLineNumber("main")
      raiseEvent("sysDownloadError", "mudlet-spec-unrelated-error", getMudletHomeDir() .. "/mudlet-spec-other.zip")
      raiseEvent("sysDownloadError", "mudlet-spec-host-not-found", path)
      local shown = textFrom(mark)

      assert.is_false(contains(shown, "mudlet-spec-unrelated-error"), "the loader reported another download's failure")
      assert.is_true(containsWrapped(shown, loader.downloadFailed .. " mudlet-spec-host-not-found"), shown)
      assert.is_true(containsWrapped(shown, loader.url), "the failure gave no way to fetch the package by hand: " .. shown)
      if loader.handInstall then
        assert.is_true(containsWrapped(shown, loader.handInstall), "the command to paste is not the one to run: " .. shown)
      end
      assert.is_true(packageInstalled(loader.name), "the loader removed itself without installing anything")
    end)

    it(loader.name .. " does not download again on a reconnect once its package is installed", function()
      local downloads, path = install(loader)
      defer(function() removeFixturePackage(minimalPackage) end)
      copyFile(fixtureDirectory .. "/" .. minimalPackage .. ".mpackage", path)

      assert.is_true(waitUntil(downloadDone(path), 10000), "the deferred install never ran")
      assert.is_true(packageInstalled(minimalPackage), "the downloaded package was never installed")
      assert.is_true(waitUntil(function() return not packageInstalled(loader.name) end, 5000),
                     "the loader did not uninstall itself")

      raiseEvent("sysConnectionEvent")
      assert.are.equal(1, #downloads, "a reconnect downloaded the installed package again")

      -- a player who removes the package and installs the loader again wants it back
      removeFixturePackage(minimalPackage)
      killingHandlersItRegisters(function()
        installAndConfirm(installPackage, loader.archive, function() return packageInstalled(loader.name) end, loader.name)
      end)
      raiseEvent("sysConnectionEvent")
      assert.are.equal(2, #downloads, "the loader installed again did not download the package")
    end)

    -- as the MorgenGrauen and Icesus packages do with generic_mapper
    it(loader.name .. " does not download again once installed a package that removes another", function()
      local downloads, path = install(loader)
      local removeOther = "mudlet-spec-removeother"
      override("mudletSpecRemoveOtherResult", nil)
      withFixturePackage(minimalPackage)
      defer(function() removeFixturePackage(removeOther) end)
      copyFile(fixtureDirectory .. "/" .. removeOther .. ".mpackage", path)
      assert.is_true(waitForProfileSaveToPass(), "a profile save never finished")

      assert.is_true(waitUntil(downloadDone(path), 10000), "the deferred install never ran")
      assert.is_true(packageInstalled(removeOther), "the downloaded package was never installed")
      assert.is_false(packageInstalled(minimalPackage), "the downloaded package did not remove the other one")

      raiseEvent("sysConnectionEvent")
      assert.are.equal(1, #downloads, "a reconnect downloaded the installed package again")
    end)

    it(loader.name .. " installs once when the player runs the command it gave after a failed download", function()
      local downloads, path = install(loader)
      defer(function() removeFixturePackage(minimalPackage) end)
      pasteTheCommand(path)
      assert.are.equal(2, #downloads, "the pasted command did not start the download")
      copyFile(fixtureDirectory .. "/" .. minimalPackage .. ".mpackage", path)

      local mark = getLastLineNumber("main")
      assert.is_true(waitUntil(downloadDone(path), 10000), "the deferred install never ran")
      assert.is_true(packageInstalled(minimalPackage), "the downloaded package was never installed")
      assert.is_false(containsWrapped(textFrom(mark), loader.installFailed), textFrom(mark))

      raiseEvent("sysConnectionEvent")
      assert.are.equal(2, #downloads, "a reconnect downloaded the installed package again")
    end)

    it(loader.name .. " installs once when the command it gave sees the download before the loader does", function()
      local downloads, path = install(loader)
      defer(function() removeFixturePackage(minimalPackage) end)
      pasteTheCommand(path)
      copyFile(fixtureDirectory .. "/" .. minimalPackage .. ".mpackage", path)

      -- anonymous handlers run in no set order
      d("sysDownloadDone", path)
      assert.is_true(packageInstalled(minimalPackage), "the pasted command did not install the package")
      assert.is_true(waitUntil(downloadDone(path), 10000), "the deferred install never ran")

      raiseEvent("sysConnectionEvent")
      assert.are.equal(2, #downloads, "a reconnect downloaded the installed package again")
    end)

    it(loader.name .. " gave a command that leaves the profile's other downloads alone", function()
      local _, path = install(loader)
      pasteTheCommand(path)
      -- a profile's home is named after it, and the game's package downloads its own files there
      local stem = loader.download:match("^(.-)%.[^.]+$")
      local other = getMudletHomeDir() .. "/mudlet-spec-" .. stem .. "-" .. loader.profile .. "-map.dat"
      io.open(other, "w"):close()
      defer(function() os.remove(other) end)

      local tried = {}
      local realInstall = installPackage
      override("installPackage", function(file, ...)
        tried[#tried + 1] = file
        return realInstall(file, ...)
      end)
      raiseEvent("sysDownloadDone", other)
      assert.are.same({}, tried, "the pasted command took another download for its package")
      assert.is_true(io.exists(other), "the pasted command removed another download")
    end)

    it(loader.name .. " gave a command that leaves a download whose file name only ends in its package's", function()
      local _, path = install(loader)
      pasteTheCommand(path)
      local other = getMudletHomeDir() .. "/mudlet-spec-old" .. loader.download
      copyFile(fixtureDirectory .. "/" .. minimalPackage .. ".mpackage", other)
      defer(function() os.remove(other) end)
      defer(function() removeFixturePackage(minimalPackage) end)

      local tried = {}
      local realInstall = installPackage
      override("installPackage", function(file, ...)
        tried[#tried + 1] = file
        return realInstall(file, ...)
      end)
      raiseEvent("sysDownloadDone", other)
      assert.are.same({}, tried, "the pasted command took another download for its package")
      assert.is_true(io.exists(other), "the pasted command removed another download")
    end)

    it(loader.name .. " gave a command that leaves a download in a folder named after its package's file", function()
      local _, path = install(loader)
      pasteTheCommand(path)
      local outer = getMudletHomeDir() .. "/mudlet-spec-downloads"
      local folder = outer .. "/" .. loader.download
      local other = folder .. "/" .. minimalPackage .. ".mpackage"
      lfs.mkdir(outer)
      lfs.mkdir(folder)
      copyFile(fixtureDirectory .. "/" .. minimalPackage .. ".mpackage", other)
      defer(function()
        os.remove(other)
        lfs.rmdir(folder)
        lfs.rmdir(outer)
      end)
      defer(function() removeFixturePackage(minimalPackage) end)

      local tried = {}
      local realInstall = installPackage
      override("installPackage", function(file, ...)
        tried[#tried + 1] = file
        return realInstall(file, ...)
      end)
      raiseEvent("sysDownloadDone", other)
      assert.are.same({}, tried, "the pasted command took another download for its package")
      assert.is_true(io.exists(other), "the pasted command removed another download")
    end)

    it(loader.name .. " reports a download a module's name blocks, and tries again on the next connection", function()
      local downloads, path = install(loader)
      withFixtureModule(minimalPackage)
      copyFile(fixtureDirectory .. "/" .. minimalPackage .. ".mpackage", path)
      assert.is_true(waitForProfileSaveToPass(), "a profile save never finished")

      local mark = getLastLineNumber("main")
      assert.is_true(waitUntil(downloadDone(path), 10000), "the deferred install never ran")
      assert.is_false(packageInstalled(minimalPackage), "the download was installed over the module")
      assert.is_true(containsWrapped(textFrom(mark), loader.installFailed), "the refused install was not reported: " .. textFrom(mark))

      raiseEvent("sysConnectionEvent")
      assert.are.equal(2, #downloads, "the next connection did not try the download again")
    end)

    it(loader.name .. " installs once when more connections come before the download finishes", function()
      local downloads, path = install(loader)
      raiseEvent("sysConnectionEvent")
      raiseEvent("sysConnectionEvent")
      local started = #downloads
      defer(function() removeFixturePackage(minimalPackage) end)
      copyFile(fixtureDirectory .. "/" .. minimalPackage .. ".mpackage", path)

      local mark = getLastLineNumber("main")
      local installed = downloadDone(path)
      local _, deferredAgain = downloadDone(path)
      assert.are.equal(0, deferredAgain, "the second download was installed again")
      raiseEvent("sysDownloadError", "mudlet-spec-host-not-found", path)
      assert.is_true(waitUntil(installed, 10000), "the deferred install never ran")
      assert.is_true(packageInstalled(minimalPackage), "the downloaded package was never installed")
      local shown = textFrom(mark)
      assert.is_false(containsWrapped(shown, loader.installFailed), shown)
      assert.is_false(containsWrapped(shown, loader.downloadFailed), shown)

      raiseEvent("sysConnectionEvent")
      assert.are.equal(started, #downloads, "a reconnect downloaded the installed package again")
    end)

    it(loader.name .. " tries again on the next connection when the command it gave fails to install", function()
      local downloads, path = install(loader)
      pasteTheCommand(path)
      copyFile(fixtureDirectory .. "/mudlet-spec-notazip.mpackage", path)

      local mark = getLastLineNumber("main")
      assert.is_true(waitUntil(downloadDone(path), 10000), "the deferred install never ran")
      local shown = textFrom(mark)
      assert.is_false(contains(shown, loader.handInstalled), "the command it gave claimed a failed install worked: " .. shown)
      assert.is_true(containsWrapped(shown, loader.installFailed), "the failed install was not reported: " .. shown)
      raiseEvent("sysConnectionEvent")
      assert.are.equal(3, #downloads, "the next connection did not try the download again")
    end)

    it(loader.name .. " stays quiet about a download that is already installed", function()
      local downloads, path = install(loader)
      withFixturePackage(minimalPackage)
      copyFile(fixtureDirectory .. "/" .. minimalPackage .. ".mpackage", path)
      assert.is_true(waitForProfileSaveToPass(), "a profile save never finished")

      local mark = getLastLineNumber("main")
      assert.is_true(waitUntil(downloadDone(path), 10000), "the deferred install never ran")
      assert.is_false(containsWrapped(textFrom(mark), loader.installFailed), textFrom(mark))

      raiseEvent("sysConnectionEvent")
      assert.are.equal(1, #downloads, "a reconnect downloaded the installed package again")
    end)

    it(loader.name .. " reports a download that will not install, and tries again on the next connection", function()
      local downloads, path = install(loader)
      copyFile(fixtureDirectory .. "/mudlet-spec-notazip.mpackage", path)

      local mark = getLastLineNumber("main")
      downloadDone(path)
      assert.is_true(waitUntil(function() return containsWrapped(textFrom(mark), loader.installFailed) end, 10000),
                     "the failed install was not reported: " .. textFrom(mark))

      raiseEvent("sysConnectionEvent")
      assert.are.equal(2, #downloads, "the next connection did not try the download again")
    end)
  end
end)

describe("The package specs clean up after themselves", function()
  it("leaves no fixture package, module or folder behind", function()
    for _, name in ipairs(getPackages()) do
      assert.is_nil(name:find("mudlet%-spec%-"), "left the package " .. name .. " installed")
    end
    for _, name in ipairs(getModules()) do
      assert.is_nil(name:find("mudlet%-spec%-"), "left the module " .. name .. " installed")
    end
    for entry in lfs.dir(getMudletHomeDir()) do
      assert.is_nil(entry:find("mudlet%-spec%-"), "left the folder " .. entry .. " behind")
    end
    assert.is_false(fileExists(scratchDirectory), "left the fixture scratch folder behind")

    -- A profile save that catches the sync spec's module while syncing is on
    -- copies it into the shared module backup folder. That is Mudlet working as
    -- intended rather than a leak to fail the run over, but the copy is this
    -- file's to take away again.
    local configurationDirectory = getMudletHomeDir():match("^(.*)[/\\]profiles[/\\]")
    assert.is_string(configurationDirectory, "could not work out the configuration folder from " .. getMudletHomeDir())
    local backups = configurationDirectory .. "/moduleBackups"
    if fileExists(backups) then
      for entry in lfs.dir(backups) do
        if entry:find("mudlet%-spec%-") then
          os.remove(backups .. "/" .. entry)
        end
      end
    end

    -- Let the profile save that the last uninstall queued run while the profile
    -- is still up, rather than leaving it to be stopped by the profile close.
    runTheQueuedProfileSave()
  end)
end)

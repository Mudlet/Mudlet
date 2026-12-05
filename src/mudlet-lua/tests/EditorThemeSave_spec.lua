local function readFile(path)
  local handle = io.open(path, "rb")
  if not handle then
    return nil
  end
  local contents = handle:read("*a")
  handle:close()
  return contents
end

local testMode = os.getenv("MUDLET_TEST_MODE")

describe("Tests the script editor theme a profile is saved with", function()
  -- The write runs on a pool thread, so the file turns up after saveProfile() has answered
  it("saves the bundled light theme under the names older Mudlets know", function()
    if not testMode then
      pending("only test mode can pump the event loop to wait for the save")
      return
    end
    local folder = getMudletHomeDir() .. "/editortheme-spec"
    lfs.mkdir(folder)
    local saved, path
    finally(function()
      if saved then
        os.remove(path)
      end
      lfs.rmdir(folder)
    end)
    for _ = 1, 100 do
      saved, path = saveProfile(folder)
      if saved or not tostring(path):find("a save is already in progress", 1, true) then
        break
      end
      pumpEvents(50)
    end
    assert.is_true(saved, path)
    local contents
    for _ = 1, 200 do
      contents = readFile(path)
      if contents and contents:find("</MudletPackage>", 1, true) then
        break
      end
      pumpEvents(50)
    end
    assert.is_truthy(contents and contents:find("</MudletPackage>", 1, true), "the profile save never finished writing " .. tostring(path))
    assert.is_truthy(contents:find('mEditorTheme="Mudlet"', 1, true), "the saved profile does not name the light theme as older Mudlets know it")
    assert.is_truthy(contents:find('mEditorThemeFile="Mudlet.tmTheme"', 1, true), "the saved profile does not name the light theme's file as older Mudlets know it")
  end)
end)

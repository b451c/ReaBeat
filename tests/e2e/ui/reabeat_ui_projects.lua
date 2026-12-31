-- Opens project A and project B in the same tab in turn, the ReaBeat window closed in between, and
-- counts how often the window still shows A's recording when B's item is selected
local U = dofile(os.getenv("REABEAT_E2E_DIR") .. "/ui_lib.lua")
local N = tonumber(os.getenv("SWITCHES") or "40")
local function project(name)
  local wav, rpp = U.OUT .. U.SEP .. name .. ".wav", U.OUT .. U.SEP .. name .. ".rpp"
  local from, to = assert(io.open(U.WAV, "rb")), assert(io.open(wav, "wb")); to:write(from:read("a")); from:close(); to:close()
  local f = assert(io.open(rpp, "w"))
  f:write(('<REAPER_PROJECT 0.1 "7.0" 0\n  <TRACK\n    <ITEM\n      POSITION 0\n      LENGTH 20\n      IGUID %s\n      GUID %s\n      <SOURCE WAVE\n        FILE "%s"\n      >\n    >\n  >\n>\n')
    :format(reaper.genGuid(""), reaper.genGuid(""), wav)); f:close()
  return rpp
end
local function toggle() reaper.Main_OnCommand(reaper.NamedCommandLookup("_ReaBeat_ShowWindow"), 0) end
U.run(function()
  local a, b = project("first"), project("second")
  local stale, item_same, both_same = 0, 0, 0
  for i = 1, N do
    reaper.Main_openProject("noprompt:" .. a)
    local item = reaper.GetMediaItem(0, 0); reaper.SetMediaItemSelected(item, true)
    local p, q = tostring(item), tostring(reaper.GetActiveTake(item))
    toggle(); U.waitFor(function() return U.state().source:find("first", 1, true) end, 3)
    toggle(); U.sleep(0.05)
    reaper.Main_openProject("noprompt:" .. b)
    item = reaper.GetMediaItem(0, 0); reaper.SetMediaItemSelected(item, true)
    local si, st = tostring(item) == p, tostring(reaper.GetActiveTake(item)) == q
    item_same = item_same + (si and 1 or 0); both_same = both_same + (si and st and 1 or 0)
    toggle(); U.sleep(0.5)
    if not U.state().source:find("second", 1, true) then stale = stale + 1 end
    toggle(); U.sleep(0.05)
  end
  U.log(string.format("SWITCHES %d, item at the old address %d, item and take %d, window shows the old recording %d", N, item_same, both_same, stale))
  U.check("the window always shows the new item", stale == 0, stale .. " of " .. N)
end)

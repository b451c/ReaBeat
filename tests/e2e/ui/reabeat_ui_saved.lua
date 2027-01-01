-- Results live in the project file: beats put right by hand are there again when the project is opened
-- later. The file is opened with other GUIDs, so nothing can come from the memory of the running window
local U = dofile(os.getenv("REABEAT_E2E_DIR") .. "/ui_lib.lua")
local check, state, nums, rect, sleep = U.check, U.state, U.nums, U.rect, U.sleep
local function read(path) local f = assert(io.open(path, "rb")); local s = f:read("a"); f:close(); return s end
local function write(path, s) local f = assert(io.open(path, "wb")); f:write(s); f:close() end
local function clickWave(t, button, clicks)
  local r, v = rect(state().wave), nums(state().view)
  U.click(r.x + (t - v[1]) / v[2] * r.w, r.y + r.h * 0.4, button, clicks); sleep(0.3)
end
-- As another session sees the file
local function newGuids(text)
  for id in text:gmatch("\n%s*I?GUID (%b{})") do
    text = text:gsub(id:gsub("%p", "%%%0"), (reaper.genGuid("")))
  end
  return text
end
local function open(path)
  reaper.Main_openProject("noprompt:" .. path); sleep(0.3)
  U.selectOnly(reaper.GetMediaItem(0, 0))
end
U.run(function()
  local path = U.OUT .. U.SEP .. "saved.rpp"
  reaper.Main_OnCommand(reaper.NamedCommandLookup("_ReaBeat_ShowWindow"), 0); sleep(0.5)
  local item = U.addItem(); U.selectOnly(item)
  U.waitFor(function() return state().detectEnabled == "1" and state().detectText == "Detect Beats" end, 30)
  check("detected", U.detect(), state().status)
  reaper.Main_SaveProjectEx(0, path, 8); sleep(0.3)
  check("a detection alone is saved too", read(path):find("<REABEAT {", 1, true) ~= nil)
  check("nothing to save", reaper.IsProjectDirty(0) == 0)
  clickWave(nums(state().firstBeats)[4], 2)
  check("an edit makes the project ask before it is closed", reaper.IsProjectDirty(0) ~= 0)
  U.clickOn("double")
  local s0 = state()
  check("edited", s0.edited == "1" and s0.gapText ~= "-", s0.beats .. " beats, " .. s0.bpmExact)
  reaper.Main_SaveProjectEx(0, path, 8); sleep(0.3)
  local text = read(path)
  U.log("file " .. #text .. " bytes")

  local function same(name)
    local s = state()
    for _, key in ipairs { "beats", "downbeats", "firstBeats", "firstDownbeats", "bpmExact", "detectedBpm", "meterId", "meterText",
                           "edited", "gapText", "part", "shown", "view", "confidenceText", "beatCountText", "source" } do
      check(name .. ": " .. key, s[key] == s0[key], tostring(s[key]) .. " was " .. tostring(s0[key]))
    end
    check(name .. ": detected", s.detected == "1", s.status)
  end
  write(path .. "2.rpp", newGuids(text))
  open(path .. "2.rpp"); same("opened later")
  U.snapshot("opened-later")
  U.clickOn("double"); U.clickOn("half"); sleep(0.2)

  -- The window is closed while the project is opened and saved: nothing gets lost
  reaper.Main_OnCommand(reaper.NamedCommandLookup("_ReaBeat_ShowWindow"), 0); sleep(0.3)
  write(path .. "3.rpp", newGuids(text))
  reaper.Main_openProject("noprompt:" .. path .. "3.rpp"); sleep(0.3)
  reaper.Main_SaveProjectEx(0, path .. "4.rpp", 0); sleep(0.3)
  write(path .. "4.rpp", newGuids(read(path .. "4.rpp")))
  reaper.Main_OnCommand(reaper.NamedCommandLookup("_ReaBeat_ShowWindow"), 0); sleep(0.5)
  open(path .. "4.rpp"); same("saved without the window")

  -- After Apply the beats are still those of the recording
  U.setMode("stretch", "2"); U.clickOn("apply"); sleep(0.5)
  local applied = state()
  check("applied", reaper.GetTakeNumStretchMarkers(reaper.GetActiveTake(reaper.GetMediaItem(0, 0))) > 10, applied.status)
  reaper.Main_SaveProjectEx(0, path .. "5.rpp", 0); sleep(0.3)
  write(path .. "5.rpp", newGuids(read(path .. "5.rpp")))
  open(path .. "5.rpp")
  check("with stretch markers", state().beats == applied.beats and state().shown == applied.shown and state().edited == "1",
        state().beats .. " beats, shown " .. state().shown .. " was " .. applied.shown .. ", " .. state().status)

  -- A damaged block, or one of a later version, costs the result and nothing else
  -- (another file, or the beats would come from the items above)
  local wav = assert(io.open(U.WAV, "rb")); local audio = wav:read("a"); wav:close()
  write(U.OUT .. U.SEP .. "other.wav", audio); write(U.OUT .. U.SEP .. "third.wav", audio)
  text = text:gsub('FILE "[^"]*"', function() return 'FILE "' .. U.OUT .. U.SEP .. 'other.wav"' end)
  write(path .. "6.rpp", newGuids((text:gsub("VERSION 1", "VERSION 9"))))
  open(path .. "6.rpp")
  check("unknown version: the project opens, no result", reaper.CountMediaItems(0) == 1 and state().detected == "0", state().status)
  write(path .. "7.rpp", newGuids((text:gsub("BEATS ", "BEATS x ", 1))))
  open(path .. "7.rpp")
  check("damaged: the project opens, no result", reaper.CountMediaItems(0) == 1 and state().detected == "0", state().status)
  check("and can be detected again", U.detect(), state().status)

  -- Split: the right part brings the corrected beats along, and edits there are its own
  write(path .. "9.rpp", newGuids(text))
  open(path .. "9.rpp")
  local left = reaper.GetMediaItem(0, 0)
  local right = reaper.SplitMediaItem(left, 12)
  U.selectOnly(right); s0 = state()
  check("split: the right part has its beats", s0.detected == "1" and s0.edited == "1" and s0.status:find("Beats of the same recording: 24 beats", 1, true) ~= nil
        and s0.shown:find("^12") ~= nil, s0.status .. " " .. s0.shown)
  clickWave(12.5, 2)
  local cut = state().beatCountText
  U.selectOnly(left)
  check("split: the left part keeps its own", state().beatCountText:find("^23 beats") ~= nil, state().beatCountText)
  U.selectOnly(right)
  check("split: an edit stays in the part it was made in", state().beatCountText == cut and cut:find("^23 beats") ~= nil, cut)
  reaper.SetMediaItemSelected(right, true)
  reaper.Main_OnCommand(40698, 0); reaper.SetEditCurPos(40, false, false); reaper.Main_OnCommand(42398, 0); sleep(0.5)
  check("a copy has them too", reaper.CountMediaItems(0) == 3 and state().detected == "1" and state().beatCountText == cut, state().beatCountText)
  reaper.Main_SaveProjectEx(0, path .. "10.rpp", 0); sleep(0.3)
  local pieces = read(path .. "10.rpp"); local _, full = pieces:gsub("\n%s*TOP ", ""); local _, short = pieces:gsub("PEAKSOF ", "")
  check("the waveform of one recording is saved once", full == 1 and short == 2, full .. " and " .. short)
  write(path .. "10.rpp", newGuids(pieces)); reaper.Main_openProject("noprompt:" .. path .. "10.rpp"); sleep(0.3)
  U.selectOnly(reaper.GetMediaItem(0, 1))
  check("and every piece has it again", state().detected == "1" and state().beatCountText == cut, state().beatCountText); U.snapshot("piece-loaded")
  local track = reaper.GetTrack(0, 0)
  reaper.SetEditCurPos(80, false, false); reaper.InsertMedia(U.OUT .. U.SEP .. "third.wav", 0)
  U.selectOnly(reaper.GetTrackMediaItem(track, reaper.CountTrackMediaItems(track) - 1))
  check("another file of the same length is another recording", state().source:find("third", 1, true) ~= nil and state().detected == "0", state().source .. " " .. state().status)
  reaper.Main_openProject("noprompt:" .. path .. "7.rpp"); sleep(0.3)

  -- An item that is not in the project is not written into it
  reaper.DeleteTrackMediaItem(reaper.GetMediaItem_Track(reaper.GetMediaItem(0, 0)), reaper.GetMediaItem(0, 0))
  reaper.Main_SaveProjectEx(0, path .. "8.rpp", 0); sleep(0.3)
  check("no result of a deleted item", not read(path .. "8.rpp"):find("<REABEAT", 1, true))
  reaper.Undo_DoUndo2(0)

  -- Two versions of a project open side by side: their items have the same GUIDs, each keeps its own beats
  local function beatsIn(name) return read(path .. name):match("\n%s*BEATS ([^\n]*)") end
  write(path .. "11.rpp", newGuids(text)); open(path .. "11.rpp"); clickWave(nums(state().firstBeats)[3], 2)
  local first, project = state().beats, reaper.EnumProjects(-1)
  reaper.Main_SaveProjectEx(0, path .. "12.rpp", 0); sleep(0.3)
  reaper.Main_OnCommand(40859, 0); open(path .. "11.rpp")     -- a new tab
  local second = state().beats
  check("two versions: the older one has its own beats", tonumber(second) == tonumber(first) + 1, first .. " and " .. second)
  reaper.Main_SaveProjectEx(0, path .. "13.rpp", 0); sleep(0.3)
  reaper.SelectProjectInstance(project); sleep(0.5); U.selectOnly(reaper.GetMediaItem(0, 0))
  check("two versions: and the other one still has its own", state().beats == first, state().beats)
  reaper.Main_SaveProjectEx(0, path .. "14.rpp", 0); sleep(0.3)
  check("two versions: saved as they are", beatsIn("14.rpp") == beatsIn("12.rpp") and beatsIn("13.rpp") == beatsIn("11.rpp") and beatsIn("12.rpp") ~= beatsIn("11.rpp"))
  reaper.SelectProjectInstance(reaper.EnumProjects(1)); reaper.Main_openProject("noprompt:" .. path .. "13.rpp"); reaper.Main_OnCommand(40860, 0); sleep(0.3)   -- close the tab, nothing unsaved
end)

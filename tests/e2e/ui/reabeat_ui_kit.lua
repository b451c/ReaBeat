-- Several items selected or grouped: the window stays with the item it shows, a click on another track of the group
-- shows the item there, edits of single stretch markers go to the items that have the same markers, and a project that
-- is opened again has the beats of its file
local U = dofile(os.getenv("REABEAT_E2E_DIR") .. "/ui_lib.lua")
local check, state, nums, rect, sleep = U.check, U.state, U.nums, U.rect, U.sleep
local function clickWave(t, button, clicks)
  local r, v = rect(state().wave), nums(state().view)
  U.click(r.x + (t - v[1]) / v[2] * r.w, r.y + r.h * 0.4, button, clicks); sleep(0.4)
end
local function shows(name) return state().source:find(name, 1, true) ~= nil end
local function markers(item) return reaper.GetTakeNumStretchMarkers(reaper.GetActiveTake(item)) end
U.run(function()
  reaper.Main_OnCommand(reaper.NamedCommandLookup("_ReaBeat_ShowWindow"), 0); sleep(0.5)
  local kick, room, snare = U.addItem("kick"), U.addItem("room"), U.addItem("snare")
  local function all() for _, i in ipairs { kick, room, snare } do reaper.SetMediaItemSelected(i, true) end; reaper.UpdateArrange(); sleep(0.6) end
  U.selectOnly(room)
  U.waitFor(function() return state().detectEnabled == "1" and state().detectText == "Detect Beats" end, 30)
  check("detected in the second item", U.detect() and shows("room"), state().status)
  all()
  check("the others selected too: the window stays", shows("room") and state().detected == "1" and shows("+ 2 items"), state().source)
  U.selectOnly(nil); all()
  check("all selected at once: the one whose beats are known", shows("room") and state().detected == "1", state().source)

  -- a group: REAPER selects all of it with every click
  if reaper.GetToggleCommandState(1156) ~= 1 then reaper.Main_OnCommand(1156, 0) end
  for _, i in ipairs { kick, room, snare } do reaper.SetMediaItemInfo_Value(i, "I_GROUPID", 1) end
  reaper.SetOnlyTrackSelected(reaper.GetTrack(0, 1)); reaper.Main_OnCommand(40914, 0); sleep(0.6)  -- last touched = selected
  reaper.SetOnlyTrackSelected(reaper.GetTrack(0, 2)); reaper.Main_OnCommand(40914, 0); sleep(0.6)
  check("its track touched, a fader for example: the beats stay", shows("room") and state().detected == "1", state().source)
  reaper.SetMediaItemInfo_Value(snare, "I_GROUPID", 0); U.selectOnly(snare); check("(snare detected)", U.detect() and shows("snare"), state().source)
  reaper.SetMediaItemInfo_Value(snare, "I_GROUPID", 1); U.selectOnly(room); all()
  reaper.SetOnlyTrackSelected(reaper.GetTrack(0, 0)); reaper.Main_OnCommand(40914, 0); sleep(0.6)
  reaper.SetOnlyTrackSelected(reaper.GetTrack(0, 2)); reaper.Main_OnCommand(40914, 0); sleep(0.6)
  check("another track of the group with a result: the window shows it", shows("snare") and state().detected == "1", state().source)
  reaper.SetOnlyTrackSelected(reaper.GetTrack(0, 1)); reaper.Main_OnCommand(40914, 0); sleep(0.6)
  check("and back", shows("room") and state().detected == "1", state().source)

  -- markers: first the same on all three, then one of them gets its own
  U.setMode("stretch", "2"); U.clickOn("apply"); sleep(0.6)
  local n = markers(room)
  check("markers on all three", n > 10 and markers(kick) == n and markers(snare) == n and state().markerMode == "1", state().status)
  local first = nums(state().firstBeats)
  local w = rect(state().wave)
  for _ = 1, 12 do U.wheel(w.x + 5, w.y + w.h * 0.4, 0.5) end; sleep(0.3)   -- zoom in at the start: room between two markers
  check("(zoomed in)", nums(state().view)[2] < 6 and nums(state().view)[1] < first[3], state().view)
  clickWave((first[3] + first[4]) / 2, 1, 2)
  check("a marker added by hand is on all three", markers(room) == n + 1 and markers(kick) == n + 1 and markers(snare) == n + 1, state().status)
  check("the status says so", state().status:find("in 3 items", 1, true) ~= nil, state().status)
  reaper.DeleteTakeStretchMarkers(reaper.GetActiveTake(snare), 0, 5); local own = markers(snare)
  clickWave((first[3] + first[4]) / 2, 2, 1)
  check("an item with markers of its own keeps them", markers(room) == n and markers(kick) == n and markers(snare) == own,
        markers(room) .. " " .. markers(kick) .. " " .. markers(snare) .. " " .. state().status)
  reaper.SetMediaItemInfo_Value(kick, "C_LOCK", 1)
  clickWave((first[3] + first[4]) / 2, 1, 2)
  check("a locked one: nothing is changed, the status says why", markers(room) == n and markers(kick) == n and state().status:find("locked", 1, true) ~= nil, state().status)
  reaper.SetMediaItemInfo_Value(kick, "C_LOCK", 0)

  -- opened again without saving: the beats of the file, not those of the session
  for _, i in ipairs { kick, snare } do reaper.DeleteTrackMediaItem(reaper.GetMediaItem_Track(i), i) end
  reaper.DeleteTakeStretchMarkers(reaper.GetActiveTake(room), 0, n); U.selectOnly(room); sleep(1)
  local path = U.OUT .. U.SEP .. "again.rpp"
  reaper.Main_SaveProjectEx(0, path, 8); sleep(0.3)
  local beats = state().beats
  clickWave(first[2], 2, 1); clickWave(first[4], 2, 1)
  check("(beats deleted)", tonumber(state().beats) == tonumber(beats) - 2, state().beats .. " of " .. beats)
  reaper.Main_openProject("noprompt:" .. path); sleep(0.5); U.selectOnly(reaper.GetMediaItem(0, 0))
  check("opened again: the beats of the file", state().beats == beats and state().detected == "1", state().beats .. " of " .. beats)
  reaper.Main_SaveProjectEx(0, path, 8); sleep(0.3)
  reaper.Main_openProject("noprompt:" .. path); sleep(0.5); U.selectOnly(reaper.GetMediaItem(0, 0))
  check("and after saving it once more", state().beats == beats, state().beats)
end)

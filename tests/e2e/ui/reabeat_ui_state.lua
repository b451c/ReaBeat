-- ReaBeat UI test 2: what the window remembers and hands to REAPER. Exact BPM,
-- time signature, undo, cancelled detections, item switches, the match target,
-- and the layout of the four actions at every UI scale.
-- Run with --bpm 119.97 --seconds 24: the BPM field then shows a rounded value.

local U = dofile(os.getenv("REABEAT_E2E_DIR") .. "/ui_lib.lua")
local check, state, rect, nums, sleep = U.check, U.state, U.rect, U.nums, U.sleep
local waitFor, click, clickOn, detect, setMode = U.waitFor, U.click, U.clickOn, U.detect, U.setMode
local UNDO, REDO, ALL = "\26", "\25", "\1"

local function keys(s) reaper.ReaBeat_Test_UiType(s); sleep(0.3) end
local function near(a, b, eps) return math.abs(tonumber(a) - tonumber(b)) <= (eps or 2e-5) end
local function combo(name, id) local r = reaper.ReaBeat_Test_UiCombo(name, id); sleep(0.3); return r == 1 end
-- Script edits make no undo point; without one, undoing the next action takes them along
local function undoPoint(name) reaper.Undo_OnStateChangeEx2(0, name, -1, -1) end
local function typeBpm(field, text) clickOn(field); keys(ALL .. text .. "\n") end

-- Clicks in the waveform at a source time
local function clickWave(time, button, clicks)
  local s = state()
  local r, v = rect(s.wave), nums(s.view)
  click(r.x + (time - v[1]) / v[2] * r.w, r.y + r.h * 0.4, button, clicks)
  sleep(0.2)
end

local function exactBpm()
  local s = state()
  local d, shown = s.detectedBpm, s.bpmText
  check("the field shows a rounded value", math.abs(tonumber(d) - tonumber(shown)) > 0.002, d .. " shown as " .. shown)
  check("detected BPM is kept exactly", s.bpmExact == d, s.bpmExact)

  clickOn("half")
  check("/2 halves the exact value", near(state().bpmExact, d / 2), state().bpmExact .. " wanted " .. d / 2)
  check("'was' hint appears", state().hintText == "(was " .. shown .. ")", state().hintText)
  clickOn("double")
  check("x2 brings it back", near(state().bpmExact, d) and state().hintText == "-", state().bpmExact)

  typeBpm("bpm", shown)
  check("typing the shown number counts", near(state().bpmExact, shown, 0), state().bpmExact)
  setMode("tempomap", "1"); clickOn("apply")
  check("it reaches the action", near(state().ranBpm, shown, 0), state().ranBpm)
  local n = reaper.CountTempoTimeSigMarkers(0)
  local _, _, _, _, bpm = reaper.GetTempoTimeSigMarker(0, n - 1)
  check("and REAPER's tempo marker", n > 0 and near(bpm, shown, 1e-6), n .. " markers, " .. tostring(bpm))

  -- REAPER's range: out of it the value stays and the status says why
  typeBpm("bpm", "500"); clickOn("double")
  check("x2 at 500 BPM is refused with a message", near(state().bpmExact, 500, 0) and state().status:find("960") ~= nil,
        state().bpmExact .. " " .. state().status)
  typeBpm("bpm", "30"); clickOn("half")
  check("/2 at 30 BPM is refused with a message", near(state().bpmExact, 30, 0) and state().status:find("960") ~= nil,
        state().bpmExact .. " " .. state().status)
  clickOn("bpm"); keys(ALL .. "961"); clickOn("apply")
  check("961 BPM is refused", reaper.CountTempoTimeSigMarkers(0) == n and state().status:find("960") ~= nil, state().status)
  typeBpm("bpm", "960")
  check("960 BPM is accepted", near(state().bpmExact, 960, 0), state().bpmExact)
  typeBpm("bpm", shown)

  -- Undo in beat mode: the Apply, but never somebody else's edit
  keys(UNDO)
  check("undo key takes the Apply back", reaper.CountTempoTimeSigMarkers(0) == 0, reaper.CountTempoTimeSigMarkers(0) .. " markers")
  check("the result is still shown", state().detected == "1" and state().bpmExact == state().ranBpm,
        state().status .. " / " .. reaper.CountMediaItems(0) .. " items")
  keys(REDO)
  check("redo key brings it back", reaper.CountTempoTimeSigMarkers(0) == n, reaper.CountTempoTimeSigMarkers(0) .. " markers")
  reaper.Undo_BeginBlock(); reaper.InsertTrackAtIndex(0, false); reaper.Undo_EndBlock("Other edit", -1)
  local tracks = reaper.CountTracks(0)
  keys(UNDO)
  check("undo key leaves newer REAPER edits alone", reaper.CountTracks(0) == tracks and reaper.CountTempoTimeSigMarkers(0) == n)
  reaper.Undo_DoUndo2(0); reaper.Undo_DoUndo2(0); sleep(0.3)
  check("(cleaned up)", reaper.CountTempoTimeSigMarkers(0) == 0)
end

local function meterAndUndo(item)
  local s0 = state()
  local beats, bars, firstBars = tonumber(s0.beats), tonumber(s0.downbeats), s0.firstDownbeats
  check("Auto is the choice, the detected meter is shown", s0.meterId == "1" and s0.meterText:find("^%d+/%d+ $"), s0.meterText)

  local t = nums(s0.firstBeats)[4]
  clickWave(t, 2)
  check("right click deletes a beat", tonumber(state().beats) == beats - 1, state().beats)
  keys("n")
  local view = state().view
  check("N zooms to the gap", view ~= s0.view, view)

  combo("meter", 3)
  local s = state()
  check("3/4: other bars", s.meterId == "3" and tonumber(s.downbeats) > bars, s.downbeats .. " bars, was " .. bars)
  check("a meter change keeps the zoom", s.view == view, s.view)
  keys(UNDO); s = state()
  check("undo: meter back to Auto, beats untouched", s.meterId == "1" and s.meterText == s0.meterText
        and tonumber(s.beats) == beats - 1, s.meterText .. " " .. s.beats)
  keys(REDO)
  check("redo: 3/4 again", state().meterId == "3" and state().meterText == "3/4", state().meterText)

  U.selectOnly(nil)
  check("nothing selected: results hidden", state().detected == "0")
  U.selectOnly(item); s = state()
  check("reselected: edits, meter and BPM are back", s.meterId == "3" and tonumber(s.beats) == beats - 1
        and s.bpmExact == s0.bpmExact, s.meterText .. " " .. s.beats .. " " .. s.bpmExact)
  combo("meter", 1); s = state()
  check("Auto after reselecting: detected bars", s.meterText == s0.meterText and s.firstDownbeats == firstBars,
        s.firstDownbeats .. " wanted " .. firstBars)

  -- A bar line set by hand in Auto survives a detour through another meter
  local second = nums(s.firstBeats)[2]
  clickWave(second, 1, 2)
  local edited = tonumber(state().downbeats)
  combo("meter", 5); combo("meter", 1)
  check("hand-made bar line survives a meter change", tonumber(state().downbeats) == edited and edited ~= bars
        and edited ~= tonumber(s.downbeats), edited .. " -> " .. state().downbeats)
end

local function cancelKeepsWork()
  local s0 = state()
  local function same(s)
    return s.detected == "1" and s.beats == s0.beats and s.downbeats == s0.downbeats
       and s.bpmExact == s0.bpmExact and s.meterId == s0.meterId
  end
  clickOn("detect")
  check("re-detection starts", state().detecting == "1")
  clickOn("detect")
  waitFor(function() return state().detecting == "0" end, 60)
  check("cancel keeps all edits", same(state()) and state().status == "Detection cancelled",
        state().status .. " beats " .. state().beats .. " of " .. s0.beats)

  -- A detection that fails (file gone). First take the media offline: REAPER
  -- keeps the files of online items open, and a new source for the same path may
  -- read through that handle, so the detection could still succeed.
  reaper.Main_OnCommand(40100, 0); sleep(0.5)  -- Item: Set all media offline
  local ok, err = os.rename(U.WAV, U.WAV .. ".away")
  if check("(file taken away)", ok, err) then
    clickOn("detect")
    waitFor(function() return state().detecting == "0" end, 60)
    os.rename(U.WAV .. ".away", U.WAV)
    check("failed detection keeps all edits", same(state()), state().status)
    check("and says why", state().status ~= "(cached)" and state().status ~= "", state().status)
  end
  reaper.Main_OnCommand(40101, 0); sleep(0.5)  -- Item: Set all media online
end

local function markerModePerItem(a, b)
  setMode("stretch", "2"); clickOn("apply"); sleep(0.4)
  check("Apply enters marker mode", state().markerMode == "1", state().status)
  local take = reaper.GetActiveTake(a)
  local n = reaper.GetTakeNumStretchMarkers(take)
  keys(UNDO); sleep(0.5)
  local s = state()
  check("undo key removes the markers, back to beat mode", reaper.GetTakeNumStretchMarkers(reaper.GetActiveTake(a)) == 0
        and s.markerMode == "0" and s.detected == "1",
        s.status .. " / marker mode " .. s.markerMode .. " / detected " .. s.detected)
  keys(REDO); sleep(0.5)
  check("redo key brings the markers back", reaper.GetTakeNumStretchMarkers(reaper.GetActiveTake(a)) == n and n > 10,
        reaper.GetTakeNumStretchMarkers(reaper.GetActiveTake(a)) .. " of " .. n)
  clickOn("apply"); sleep(0.4)
  check("Apply again: marker mode", state().markerMode == "1", state().status .. " / hit " .. state().hit)
  combo("meter", 3)
  check("a meter change stays in marker mode", state().markerMode == "1")
  combo("meter", 1)
  U.selectOnly(b)
  check("other item: no result yet", state().detected == "0" and state().markerMode == "0")
  U.selectOnly(a)
  check("back: marker mode again", state().markerMode == "1" and state().detected == "1")
end

local function target(a, b)
  setMode("match", "0")
  reaper.SetCurrentBPM(0, 97.25, false)
  check("target follows the session tempo", waitFor(function()
    local s = state(); return near(s.targetExact, 97.25) and s.matchTo:find("^Project %(97%.%d BPM%)$") end, 2),
    state().matchTo .. " target " .. state().targetExact)
  typeBpm("target", "100")
  reaper.SetCurrentBPM(0, 110, false); undoPoint("Tempo"); sleep(0.6)
  local s = state()
  check("a typed target stays", s.targetTyped == "1" and near(s.targetExact, 100, 0) and s.targetText == "100", s.targetText)
  check("while the label follows", s.matchTo == "Project (110.0 BPM)", s.matchTo)
  clickOn("apply")
  check("typed target reaches the action", near(state().ranTarget, 100, 0), state().ranTarget .. " " .. state().status)
  keys(UNDO)

  U.selectOnly(b)
  check("second item detected", detect(), state().status)
  s = state()
  check("new item: target follows the session again", s.targetTyped == "0" and near(s.targetExact, 110), s.targetExact)
  local bpm = s.bpmExact
  U.selectOnly(a)
  check("first item is offered with the other as reference", state().matchItems == "2" and combo("matchto", 2), state().matchItems)
  s = state()
  check("reference: target shows its tempo", near(s.targetExact, bpm), s.targetExact .. " wanted " .. bpm)
  combo("matchto", 1)
  check("back to Project", near(state().targetExact, 110), state().targetExact)

  -- With a tempo map: the tempo where the item plays, which is what Apply uses
  reaper.SetMediaItemInfo_Value(a, "C_BEATATTACHMODE", 0)
  reaper.SetMediaItemInfo_Value(a, "D_POSITION", 10)
  reaper.SetTempoTimeSigMarker(0, -1, 0, -1, -1, 110, 0, 0, false)
  reaper.SetTempoTimeSigMarker(0, -1, 8, -1, -1, 80, 0, 0, false)
  reaper.UpdateTimeline(); sleep(0.6)
  s = state()
  check("tempo map: target is the tempo at the item", near(s.targetExact, 80) and s.matchTo == "Project (80.0 BPM)",
        s.matchTo .. " target " .. s.targetExact)
end

local LONG = "120 markers, but the session tempo (120) is not the item's (100) - insert a tempo map first - looped item: first pass only"
local function layout()
  for _, pct in ipairs({ 100, 125, 150, 200 }) do
    reaper.ReaBeat_Test_UiSetScale(pct); sleep(0.4)
    for _, m in ipairs({ { "match", "0" }, { "tempomap", "1" }, { "stretch", "2" }, { "click", "3" } }) do
      local tag = pct .. "% " .. m[1]
      if check(tag .. " selected", setMode(m[1], m[2]), state().hit) then
        reaper.ReaBeat_Test_UiStatus(LONG)
        local s = state()
        U.checkNoOverlap(tag, s)
      end
      U.snapshot("layout-" .. pct .. "-" .. m[1])
      if pct == 100 then U.snapshot("zoom2-" .. m[1], 2) end  -- as for a Retina screen
    end
  end
end

U.run(function()
  U.log("REAPER " .. reaper.GetAppVersion())
  local b = U.addItem()
  local a = U.addItem()
  reaper.Main_OnCommand(reaper.NamedCommandLookup("_ReaBeat_ShowWindow"), 0)
  U.selectOnly(a)
  undoPoint("Test items")
  waitFor(function() return state().detectEnabled == "1" and state().detectText == "Detect Beats" end, 30)
  if not check("detection", detect(), state().status) then return end
  exactBpm()
  meterAndUndo(a)
  cancelKeepsWork()
  markerModePerItem(a, b)
  target(a, b)
  U.selectOnly(a)
  layout()
end)

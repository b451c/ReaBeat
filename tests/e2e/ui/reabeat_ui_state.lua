-- ReaBeat UI test 2: what the window remembers and hands to REAPER. Exact BPM,
-- time signature, undo, cancelled and repeated detections, item switches, the
-- BEATS | MARKERS switch, the match target. The layout has its own test.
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
  check("the detected BPM is shown next to it", state().bpmHintText == "detected: " .. shown .. " BPM", state().bpmHintText)
  U.selectOnly(nil); U.selectOnly(reaper.GetTrackMediaItem(reaper.GetTrack(0, 1), 0))
  check("also after selecting the item again", state().bpmHintText == "detected: " .. shown .. " BPM", state().bpmHintText)
  clickOn("double")
  check("x2 brings it back", near(state().bpmExact, d) and state().bpmHintText == "", state().bpmExact)

  typeBpm("bpm", "128")
  check("a typed number is shown with one decimal", state().bpmText == "128.0" and near(state().bpmExact, 128, 0), state().bpmText)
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
  check("960 BPM is accepted", near(state().bpmExact, 960, 0), state().bpmExact .. " shown " .. state().bpmText .. ", hit " .. state().hit)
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
  keys("n")
  check("N without gaps says so", state().status == "No gaps between beats" and state().gapText == "-", state().status)
  clickWave(t, 2)
  check("right click deletes a beat", tonumber(state().beats) == beats - 1, state().beats)
  check("the gap is counted", state().gapText == "1 gap - press N", state().gapText)
  clickWave(t, 1, 2)
  check("double-click in the gap adds the beat, not zoomed in", tonumber(state().beats) == beats and state().gapText == "-"
        and state().downbeats == s0.downbeats, state().beats .. " beats, " .. state().downbeats .. " bars")
  keys(UNDO)
  check("the gestures are listed", state().helpText:find("^Double%-click: add beat") ~= nil, state().helpText)
  local r, v = rect(s0.wave), nums(s0.view)
  click(r.x + (nums(s0.firstBeats)[2] - v[1]) / v[2] * r.w, r.y + r.h * 0.4, 1, 0)
  check("over a beat: what the mouse does to it", state().hitHelp:find("^Drag: move   Double%-click: bar line on/off") ~= nil, state().hitHelp)
  keys("n")
  local view = state().view
  check("N zooms to the gap", view ~= s0.view, view)

  combo("meter", 5)
  local h = state()
  check("6/8: the hint says what REAPER gets", h.bpmHintText == string.format("= %.1f BPM in quarter notes", h.bpmExact * 1.5),
        h.bpmHintText)
  keys(UNDO)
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
  -- Edits are at stake: the first click only asks
  clickOn("detect")
  local s = state()
  check("edited beats: Detect asks first", s.detecting == "0" and s.detectText == "Discard edits?"
        and s.status:find("Click again to continue", 1, true) ~= nil and s.edited == "1", s.detectText .. " / " .. s.status)
  sleep(5)
  check("and takes the question back", state().detectText == "Detect Beats" and state().status == "", state().status)
  clickOn("detect"); clickOn("detect")
  check("second click: re-detection starts", state().detecting == "1", state().detectText)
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
    clickOn("detect"); clickOn("detect")
    waitFor(function() return state().detecting == "0" end, 60)
    os.rename(U.WAV .. ".away", U.WAV)
    check("failed detection keeps all edits", same(state()), state().status)
    check("and says why", not state().status:find("^Earlier result") and state().status ~= "", state().status)
  end
  reaper.Main_OnCommand(40101, 0); sleep(0.5)  -- Item: Set all media online

  -- Detecting again replaces the edits; the undo key brings them back
  clickOn("detect"); clickOn("detect")
  waitFor(function() return state().detecting == "0" end, 60)
  s = state()
  check("detected again: fresh beats", s.edited == "0" and s.beats ~= s0.beats and s.status:find("BPM") ~= nil, s.beats .. " " .. s.status)
  keys(UNDO)
  check("undo key: the edited beats are back", same(state()) and state().edited == "1", state().beats .. " of " .. s0.beats .. " " .. state().status)
  keys(REDO)
  check("redo key: the new detection", state().beats == s.beats and state().edited == "0", state().beats .. " " .. state().status)
  keys(UNDO)
  check("undo key again", same(state()), state().status)
end

-- The switch in the corner of the waveform
local function switch(a)
  local take = reaper.GetActiveTake(a)
  local function press(part)
    local r = rect(state()[part])
    click(r.x + r.w / 2, r.y + r.h / 2); sleep(0.3)
  end
  local n, cursor = reaper.GetTakeNumStretchMarkers(take), reaper.GetCursorPosition()
  check("the take has markers: the switch is there", state().switchBeats ~= "-" and state().markerMode == "1", state().switchBeats)
  press("switchBeats")
  local s = state()
  check("BEATS: beat mode, help for beats, REAPER untouched", s.markerMode == "0" and s.helpText:find("add beat") ~= nil
        and reaper.GetTakeNumStretchMarkers(take) == n and reaper.GetCursorPosition() == cursor, s.markerMode .. " " .. s.helpText)
  sleep(1.5)
  check("it stays in beat mode", state().markerMode == "0")
  clickWave(nums(s.firstBeats)[4], 2)
  check("beats can be edited now", tonumber(state().beats) == tonumber(s.beats) - 1, state().beats)
  press("switchMarkers")
  check("MARKERS: marker mode, help for markers", state().markerMode == "1" and state().helpText:find("add marker") ~= nil, state().helpText)
  press("switchBeats")
  clickOn("apply"); sleep(0.4)
  check("Apply from BEATS replaces the markers", state().markerMode == "1" and reaper.GetTakeNumStretchMarkers(take) > 10,
        reaper.GetTakeNumStretchMarkers(take) .. " markers, " .. state().status)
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
  switch(a)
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
  check("a typed target stays", s.targetTyped == "1" and near(s.targetExact, 100, 0) and s.targetText == "100.0", s.targetText)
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

  -- 120 BPM at the project start, 97 where the item is: shown AND used
  reaper.SetTempoTimeSigMarker(0, 0, 0, -1, -1, 120, 0, 0, false)
  reaper.SetTempoTimeSigMarker(0, 1, 8, -1, -1, 97, 0, 0, false)
  reaper.UpdateTimeline(); undoPoint("Tempo map"); sleep(0.6)
  s = state()
  check("120 at 0, 97 at the item: 97 is shown", near(s.targetExact, 97) and s.matchTo == "Project (97.0 BPM)" and s.targetText == "97.0",
        s.matchTo .. " target " .. s.targetText)
  local itemBpm = tonumber(s.bpmExact)
  clickOn("apply"); sleep(0.3)
  local rate = reaper.GetMediaItemTakeInfo_Value(reaper.GetActiveTake(a), "D_PLAYRATE")
  check("and Apply uses 97", near(rate, 97 / itemBpm, 1e-4), rate .. " wanted 97 / " .. itemBpm .. " " .. state().status)
  keys(UNDO)

  -- One tempo for a project that has a map would destroy the map
  clickOn("setsession"); sleep(0.3)
  local _, _, _, _, second = reaper.GetTempoTimeSigMarker(0, 1)
  check("Set project tempo refuses with a tempo map", state().status == "Project has a tempo map - use Insert Tempo Map instead"
        and reaper.CountTempoTimeSigMarkers(0) == 2 and near(second, 97, 1e-6), state().status)
end

-- A choice is kept for the next REAPER session
local function remembered()
  local function saved(key) return reaper.GetExtState("ReaBeat", key) end
  setMode("stretch", "2"); combo("quantize", 3); combo("density", 2); combo("quality", 2)
  setMode("tempomap", "1"); combo("tempomode", 2)
  check("choices are saved", saved("action") == "1" and saved("quantize") == "3" and saved("markers") == "2"
        and saved("stretchmode") == "2" and saved("tempomode") == "2", state().choices)
end

-- The meter in the window is the one the tempo map gets, at every BPM. Made-up
-- beats, two per second (120 BPM), so that the relation to the BPM is known.
local function meterLabel()
  local item = U.addItem()
  U.selectOnly(item)
  if not check("meter: detection", detect(), state().status) then return end
  local function result(perBar, bpm)
    local beats, bars = {}, {}
    for i = 0, 43 do
      beats[#beats + 1] = 1 + i / 2
      if i % perBar == 0 then bars[#bars + 1] = 1 + i / 2 end
    end
    reaper.ReaBeat_Test_UiSetResult(table.concat(beats, ","), table.concat(bars, ","), bpm, perBar, 4)
    sleep(0.3)
  end
  local function shown() return (state().meterText:gsub(" $", "")) end
  local function barLength() local d = nums(state().firstDownbeats); return d[2] - d[1] end
  -- The signature Apply writes at the first beat (1 s); a marker before it
  -- only keeps the tempo the project had
  local function written(mode)
    setMode("tempomap", "1"); combo("tempomode", mode)
    undoPoint("Before the map")
    clickOn("apply"); sleep(0.3)
    local sig, all = "none", ""
    for i = 0, reaper.CountTempoTimeSigMarkers(0) - 1 do
      local _, time, _, _, bpm, num, denom = reaper.GetTempoTimeSigMarker(0, i)
      if near(time, 1, 0.01) then sig = num .. "/" .. denom end
      if i < 4 then all = all .. string.format(" %.2f:%.1f:%d/%d", time, bpm, num, denom) end
    end
    local status = state().status
    for i = reaper.CountTempoTimeSigMarkers(0) - 1, 0, -1 do reaper.DeleteTempoTimeSigMarker(0, i) end
    return sig, status, all
  end
  local function expect(name, text, bar, map)
    check("meter " .. name .. ": shows " .. text, shown() == text, shown() .. ", hint: " .. state().bpmHintText)
    check("meter " .. name .. ": bars of " .. bar .. " s", near(barLength(), bar, 0.01), barLength())
    for mode, label in ipairs({ "constant", "bars" }) do
      local sig, _, all = written(mode)
      check("meter " .. name .. ": Apply writes it (" .. label .. ")", sig == (map or text), sig .. " in" .. all)
    end
  end

  result(6, 60);  expect("6 per bar at half the rate", "3/4", 3)
  result(4, 240); expect("4 per bar at double", "4/4", 2)
  result(4, 120); expect("4 per bar", "4/4", 2)
  clickOn("half"); expect("Auto after /2", "2/4", 2)
  combo("meter", 4); expect("4/4 picked after /2", "4/4", 4)
  check("meter: no warning when it is written as picked", not state().bpmHintText:find("written as"), state().bpmHintText)

  U.selectOnly(nil); U.selectOnly(item)
  check("meter: BPM and pick are back after a switch", state().bpmText == "60.0" and state().meterId == "4", state().bpmText)
  expect("restored", "4/4", 4)
  clickOn("double"); expect("picked, then x2", "4/4", 2)
  typeBpm("bpm", "60"); expect("picked, then 60 typed", "4/4", 4)

  result(4, 120); clickOn("half"); combo("meter", 4)
  keys(UNDO)
  check("meter: undo takes the pick back, not the BPM", state().meterId == "1" and state().bpmText == "60.0", state().bpmText)
  check("meter: the detected bars are back", shown() == "2/4" and near(barLength(), 2, 0.01), shown() .. " " .. barLength())
  keys(REDO); expect("redone", "4/4", 4)

  -- Bars of an undone step were counted at another BPM
  result(4, 120); combo("meter", 3); combo("meter", 4); clickOn("half"); keys(UNDO)
  expect("3/4 back after /2", "3/4", 3)

  -- Bar lines set by hand cannot be counted again: undo brings them back, with
  -- the BPM they belong to. Without any, the recount is no step (see above).
  local function byHand(name, change, bpm)
    result(4, 120); combo("meter", 3)
    clickWave(1.5, 1, 2)  -- the second beat becomes a bar line
    local s0 = state()
    check("by hand, " .. name .. ": bar line set", near(barLength(), 0.5, 0.01), s0.firstDownbeats)
    change()
    local s = state()
    check("by hand, " .. name .. ": counted again", s.bpmText == bpm and near(barLength(), 3, 0.01), s.bpmText .. " " .. s.firstDownbeats)
    check("by hand, " .. name .. ": the window says so", s.status:find("Undo brings your bar lines back", 1, true) ~= nil, s.status)
    keys(UNDO)
    s = state()
    check("by hand, " .. name .. ": undo brings bars and BPM back", s.firstDownbeats == s0.firstDownbeats and s.downbeats == s0.downbeats
          and s.bpmExact == s0.bpmExact and s.meterText == "3/4", s.bpmText .. " " .. s.firstDownbeats)
    return s0
  end
  local s0 = byHand("/2", function() clickOn("half") end, "60.0")
  keys(REDO)
  check("by hand: redo counts again", state().bpmText == "60.0" and near(barLength(), 3, 0.01), state().firstDownbeats)
  keys(UNDO)
  check("by hand: undo again", state().bpmText == "120.0" and state().firstDownbeats == s0.firstDownbeats, state().firstDownbeats)
  keys(UNDO)
  check("by hand: the next undo takes the bar line itself", near(barLength(), 1.5, 0.01) and state().meterId == "3", state().firstDownbeats)
  byHand("typed", function() typeBpm("bpm", "60") end, "60.0")

  -- While the stretch markers are shown, undo belongs to REAPER
  result(4, 120); combo("meter", 3); clickWave(1.5, 1, 2); s0 = state()
  setMode("stretch", "2"); combo("quantize", 3); undoPoint("Before the markers"); clickOn("apply"); sleep(1)
  local take = reaper.GetActiveTake(item)
  local markers = reaper.GetTakeNumStretchMarkers(take)
  clickOn("half")
  check("by hand, MARKERS: the window says where undo works", state().markerMode == "1"
        and state().status:find("Click BEATS, then undo", 1, true) ~= nil, state().status)
  local beatsPart = rect(state().switchBeats)
  click(beatsPart.x + beatsPart.w / 2, beatsPart.y + beatsPart.h / 2); sleep(0.3); keys(UNDO)
  check("by hand, MARKERS: back after BEATS and undo, the markers stay", state().firstDownbeats == s0.firstDownbeats
        and state().bpmText == "120.0" and markers > 0 and reaper.GetTakeNumStretchMarkers(take) == markers,
        state().bpmText .. " " .. state().firstDownbeats .. ", " .. markers .. " markers")
  reaper.DeleteTakeStretchMarkers(take, 0, markers); sleep(1.5)

  -- The same bar line, replaced by another pick first
  result(4, 120); combo("meter", 3); clickWave(1.5, 1, 2); s0 = state()
  clickOn("double")
  check("by hand: x2 keeps the bars, their count is the same", state().firstDownbeats == s0.firstDownbeats, state().firstDownbeats)
  clickOn("half"); combo("meter", 4); clickOn("half"); keys(UNDO)
  check("by hand: undo of a pick at another BPM brings them back", state().firstDownbeats == s0.firstDownbeats
        and state().bpmText == "120.0" and state().meterText == "3/4", state().bpmText .. " " .. state().firstDownbeats)

  -- 4 against 3: three slower beats have no whole number of detected ones
  result(4, 120); combo("meter", 3); typeBpm("bpm", "160")
  check("meter: the window says what is written instead", state().bpmHintText == "written as 4/4 at this BPM", state().bpmHintText)
  expect("3/4 at 4:3", "3/4", 1.5, "4/4")
  U.snapshot("meter-written-as")
  typeBpm("bpm", "120")
  check("meter: the hint goes with the reason", state().bpmHintText == "", state().bpmHintText)

  result(4, 120); typeBpm("bpm", "143")
  local _, status = written(1)
  check("meter: a BPM that fits nothing", status == "Grid set to 143.0 BPM, but the item's bars do not fit it. Check the BPM.", status)
  reaper.ReaBeat_Test_UiStatus(status); sleep(0.2)
  U.checkLayout("meter: BPM that fits nothing", state())
  U.snapshot("meter-no-fit")
end

-- A click on anything but a text field leaves the keyboard with the window:
-- Space plays, Enter applies once, and the exact BPM is not replaced by the
-- rounded one in the field (113.058403 became 113.1).
local function keyboard()
  local BPM = 113.058403
  local item = U.addItem()
  U.selectOnly(item)
  if not check("keyboard: detection", detect(), state().status) then return end
  reaper.ReaBeat_Test_UiSetResult("1,1.53,2.06,2.59,3.12,3.65,4.18,4.71,5.24", "1,3.12,5.24", BPM, 4, 4); sleep(0.3)
  local function playing() return reaper.GetPlayState() & 1 == 1 end
  local function exact(want) return near(state().bpmExact, want or BPM, 1.5e-6) end
  local function space(name, want)
    local to = state().keysTo
    keys(" "); local plays = playing()
    keys(" "); local stops = not playing()
    if not stops then reaper.OnStopButton(); sleep(0.2) end
    check(name .. ": Space plays and stops, the BPM stays", to == "window" and plays and stops and exact(want),
          "keys " .. to .. ", play " .. tostring(plays) .. ", stop " .. tostring(stops) .. ", " .. state().bpmExact)
  end
  -- From the window, and from a field that was clicked into but not typed in
  local function each(control, want, after)
    for _, field in ipairs({ "", "bpm" }) do
      if field ~= "" then clickOn(field); check("a click into the field gives it the keyboard", state().keysTo == field, state().keysTo) end
      if clickOn(control) then
        if after then after() end
        space(control .. (field ~= "" and " from the BPM field" or ""), want)
      else check(control .. " is clicked", false, state().hit) end
      if control == "double" then clickOn("half") elseif control == "half" then clickOn("double") end
    end
  end
  local function closeList()
    local open = waitFor(function() return state().popups ~= "-" end, 2)
    local r = rect(state().sourceRect)
    click(r.x + r.w / 2, r.y + r.h / 2)
    check("the list opens and closes", open and waitFor(function() return state().popups == "-" end, 2), state().popups)
  end
  local function twice(control) return function() clickOn(control) end end

  setMode("click", "3")
  each("double", BPM * 2); each("half", BPM / 2); each("setsession")
  each("metronome", nil, twice("metronome"))  -- off again, so that nothing clicks
  each("timesig", nil, closeList); each("options", nil, closeList); each("support", nil, closeList)
  for _, m in ipairs(U.MODES) do each(m[1]) end
  setMode("match", "0"); each("matchref", nil, closeList); each("align", nil, twice("align"))
  setMode("tempomap", "1"); each("tempomode", nil, closeList)
  setMode("stretch", "2"); each("strength")
  for _, list in ipairs({ "quantize", "density", "quality" }) do each(list, nil, closeList) end

  -- Enter: one new track each time
  setMode("click", "3")
  for _, c in ipairs({ "metronome", "double", "half", "setsession", "timesig", "options" }) do
    clickOn("bpm"); clickOn(c)
    if c == "metronome" then clickOn(c) elseif c == "timesig" or c == "options" then closeList() end
    local n = reaper.CountTracks(0)
    undoPoint("Before Enter"); keys("\n"); sleep(0.3)
    local want = c == "double" and BPM * 2 or BPM
    check(c .. ": Enter applies once", reaper.CountTracks(0) == n + 1 and near(state().ranBpm, want, 1.5e-6) and exact(want)
          and state().keysTo == "window", reaper.CountTracks(0) - n .. " tracks, ran " .. state().ranBpm .. " " .. state().status)
    keys(UNDO)
    U.selectOnly(item)
  end

  -- In the field: only the characters of a number do something
  clickOn("bpm"); keys(" "); keys("x")
  check("Space in the field changes nothing", exact() and state().bpmText == "113.1" and state().keysTo == "bpm" and not playing(),
        state().bpmText .. " " .. state().bpmExact)
  keys(ALL .. " ")
  check("not even with the number selected", exact() and state().bpmText == "113.1", state().bpmText .. " " .. state().bpmExact)
  keys("\n"); check("Return leaves the field, the BPM is still exact", exact() and state().keysTo == "window", state().bpmExact)
  typeBpm("bpm", "131.5")
  check("a typed number still counts", near(state().bpmExact, 131.5, 0) and state().keysTo == "window", state().bpmExact)
  space("after typing", 131.5)
  clickOn("bpm"); keys(ALL .. "128"); clickOn("metronome"); clickOn("metronome"); sleep(0.2)
  check("a click elsewhere ends typing", near(state().bpmExact, 128, 0) and state().bpmText == "128.0", state().bpmText .. " " .. state().bpmExact)
  space("typed, then clicked elsewhere", 128)
  setMode("match", "0"); typeBpm("target", "101.5")
  check("so does a typed target", near(state().targetExact, 101.5, 0) and state().keysTo == "window", state().targetExact)

  clickOn("detect"); keys(" ")
  check("Detect Beats: Space plays", playing() and state().keysTo == "window", state().keysTo)
  keys(" "); waitFor(function() return state().detecting == "0" end, 90)
end

-- A project that is closed gives its memory back, and REAPER may create an item of the next one
-- at the same address. The window kept the old recording then, and Apply wrote its beats into the
-- new item. A changed GUID in place is the same for the window; so is another file in the take.
local function otherRecording(item)
  U.selectOnly(nil); U.selectOnly(item)
  if state().detected ~= "1" and not check("(detected)", detect(), state().status) then return end
  setMode("stretch", "1")
  local take = reaper.GetActiveTake(item)
  local source, beats = state().source, state().beats
  local function markers() return reaper.GetTakeNumStretchMarkers(take) end
  local before = markers()

  local old, others = reaper.GetMediaItemTake_Source(take), {}
  local from = assert(io.open(U.WAV, "rb")); local wav = from:read("a"); from:close()
  local _, guid = reaper.GetSetMediaItemInfo_String(item, "GUID", "", false)
  local function becomes(id, src)
    reaper.GetSetMediaItemInfo_String(item, "GUID", id, true); reaper.SetMediaItemTake_Source(take, src); reaper.UpdateArrange(); sleep(0.5)
  end
  do
    local path = U.OUT .. U.SEP .. "as long.wav"
    local to = assert(io.open(path, "wb")); to:write(wav); to:close()
    others[1] = { reaper.PCM_Source_CreateFromFile(path), path }
    becomes(reaper.genGuid(""), others[1][1])
    check("a new item at the old address has no beats yet", state().detected == "0" and state().source:find("as long", 1, true) ~= nil,
          state().source .. " / " .. state().status)
    clickOn("apply")
    check("and Apply writes nothing into it", markers() == before, markers() .. " markers, before " .. before)
    becomes(reaper.genGuid(""), old)
    check("a copy of the item has the beats of its recording", state().detected == "1" and state().beats == beats
          and state().status:find("Beats of the same recording", 1, true) ~= nil, state().status)
    becomes(guid, old)
  end
  check("the first item still has its beats", state().detected == "1" and state().beats == beats and state().source == source, state().status)
  local function play(name, content)
    local path = U.OUT .. U.SEP .. name .. ".wav"
    local to = assert(io.open(path, "wb")); to:write(content); to:close()
    others[#others + 1] = { reaper.PCM_Source_CreateFromFile(path), path }
    reaper.SetMediaItemTake_Source(take, others[#others][1]); reaper.UpdateArrange(); sleep(0.5)
    return state()
  end
  local s = play("renamed", wav)
  check("a renamed file keeps its beats", s.detected == "1" and s.beats == beats and s.source:find("renamed", 1, true) ~= nil, s.source)
  local half = (#wav - 44) // 4 * 2  -- the first half of the samples
  s = play("other recording", wav:sub(1, 4) .. string.pack("<I4", half + 36) .. wav:sub(9, 40) .. string.pack("<I4", half) .. wav:sub(45, 44 + half))
  check("another recording in the take has no beats yet", s.detected == "0" and s.source:find("other recording", 1, true) ~= nil,
        s.source .. " / " .. s.status)
  reaper.SetMediaItemTake_Source(take, old); reaper.UpdateArrange(); sleep(0.5)
  check("with its own file they are back", state().detected == "1" and state().beats == beats and state().source == source, state().source)
  for _, other in ipairs(others) do reaper.PCM_Source_Destroy(other[1]); os.remove(other[2]) end

  reaper.Main_OnCommand(40440, 0); sleep(0.5)  -- Item: Set selected media temporarily offline
  s = state()
  check("offline media keeps its beats", s.detected == "1" and s.beats == beats and s.source == source, s.source .. " / " .. s.status)
  reaper.Main_OnCommand(40439, 0); sleep(0.5)  -- Item: Set selected media online
  check("and online again", state().detected == "1" and state().source == source, state().source)
end

U.run(function()
  U.log("REAPER " .. reaper.GetAppVersion())
  local b = U.addItem("recording B")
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
  meterLabel()
  keyboard()
  otherRecording(a)
  remembered()
end)

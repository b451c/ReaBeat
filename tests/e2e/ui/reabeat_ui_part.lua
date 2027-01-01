-- An item that plays a part of its file: the window shows, analyses and edits that part. A longer
-- item, or a cut to a part at another tempo, asks for a new detection. The bar starts empty.
local U = dofile(os.getenv("REABEAT_E2E_DIR") .. "/ui_lib.lua")
local check, state, nums, sleep = U.check, U.state, U.nums, U.sleep

-- 100 BPM for a minute, then 130 for another, every fourth click lower and louder
local function recording(path)
  local sr, data, at = 22050, {}, 0
  local function click(t, hz, level)
    local start = math.floor(t * sr + 0.5)
    data[#data + 1] = string.rep("\0\0", start - at)
    for i = 0, 1499 do
      data[#data + 1] = string.pack("<i2", math.floor(level * 32767 * math.sin(2 * math.pi * hz * i / sr) * (1 - i / 1500) ^ 2))
    end
    at = start + 1500
  end
  for i = 0, 99 do click(0.5 + i * 0.6, i % 4 == 0 and 90 or 1200, i % 4 == 0 and 0.9 or 0.4) end
  for i = 0, 129 do click(60.5 + i * 60 / 130, i % 4 == 0 and 90 or 1200, i % 4 == 0 and 0.9 or 0.4) end
  data[#data + 1] = string.rep("\0\0", 121 * sr - at)
  local s = table.concat(data)
  local f = assert(io.open(path, "wb"))
  f:write("RIFF", string.pack("<I4", 36 + #s), "WAVEfmt ", string.pack("<I4I2I2I4I4I2I2", 16, 1, 1, sr, sr * 2, 2, 16),
          "data", string.pack("<I4", #s), s)
  f:close()
end

local function near(a, b, tolerance) return a and math.abs(a - b) <= tolerance end
local MORE, OTHER = "plays more than was analysed", "has another tempo"

U.run(function()
  local file = U.OUT .. U.SEP .. "two tempi.wav"
  recording(file)
  reaper.SetCurrentBPM(0, 120, false)
  reaper.InsertTrackAtIndex(0, false)
  local track = reaper.GetTrack(0, 0)
  reaper.SetOnlyTrackSelected(track)
  reaper.SetEditCurPos(0, false, false)
  reaper.InsertMedia(file, 0)
  local item = reaper.GetTrackMediaItem(track, 0)
  local take = reaper.GetActiveTake(item)
  local function plays(from, to)
    reaper.SetMediaItemInfo_Value(item, "D_POSITION", 5)
    reaper.SetMediaItemInfo_Value(item, "D_LENGTH", (to - from) / reaper.GetMediaItemTakeInfo_Value(take, "D_PLAYRATE"))
    reaper.SetMediaItemTakeInfo_Value(take, "D_STARTOFFS", from)
    reaper.UpdateArrange()
    sleep(0.6)  -- the window polls the item
  end
  local function detectAgain(snapshot)
    U.clickOn("detect")
    if snapshot then U.snapshot(snapshot) end
    return U.waitFor(function() local s = state(); return s.detected == "1" and s.detecting == "0" end, 90)
  end

  plays(75, 99)
  reaper.Main_OnCommand(reaper.NamedCommandLookup("_ReaBeat_ShowWindow"), 0)
  U.selectOnly(item)
  U.waitFor(function() return state().detectEnabled == "1" and state().detectText == "Detect Beats" end, 60)  -- the model loads
  if not check("detected", detectAgain()) then return U.log("NOTE  " .. state().raw) end
  local s = state()
  local r = U.rect(s.wave)
  U.click(r.x + r.w * 0.75, r.y + r.h * 0.45); sleep(0.4)
  check("a click right after the detection seeks to the right place", near(reaper.GetCursorPosition(), 5 + 24 * 0.75, 0.15),
        string.format("%.3f", reaper.GetCursorPosition()))
  s = state()
  local part, view = nums(s.part), nums(s.view)
  check("the result is that of the part", near(part[1], 75, 0.01) and near(part[2], 99, 0.01), s.part)
  check("the waveform shows the part", near(view[1], 75, 0.01) and near(view[2], 24, 0.01), s.view)
  check("its BPM, not that of the file", near(tonumber(s.bpmExact), 130, 0.2), s.bpmExact)
  check("its beats only", near(tonumber(s.beats), 52, 1), s.beats)
  check("nothing to complain about", not s.status:find("detect again"), s.status)
  U.snapshot("part", 2)

  -- The mouse: a click seeks to the place clicked, on the waveform and on the ruler
  for _, at in ipairs({ { 0.5, 0.45, "waveform" }, { 0.25, 0.97, "ruler" } }) do
    U.click(r.x + r.w * at[1], r.y + r.h * at[2]); sleep(0.4)
    local cursor = reaper.GetCursorPosition()
    check("a click on the " .. at[3] .. " seeks there", near(cursor, 5 + 24 * at[1], 0.15), string.format("%.3f", cursor))
  end
  -- Zoom and pan stay inside the part
  for _ = 1, 6 do U.wheel(r.x + 3, r.y + r.h * 0.4, 1) end
  view = nums(state().view)
  check("zoomed in at the left edge", near(view[1], 75, 0.2) and view[2] < 12, state().view)
  U.snapshot("part-zoomed", 2)
  for _ = 1, 30 do U.wheel(r.x + r.w - 3, r.y + r.h * 0.4, -1) end
  view = nums(state().view)
  check("zoomed out: the part again", near(view[1], 75, 0.01) and near(view[2], 24, 0.01), state().view)

  -- Match Tempo uses the BPM of the part
  U.setMode("match", "0")
  U.clickOn("apply"); sleep(0.5)
  local rate = reaper.GetMediaItemTakeInfo_Value(take, "D_PLAYRATE")
  check("Match Tempo: 130 to 120 BPM", near(rate, 120 / 130, 0.002), rate .. " " .. state().status)
  check("the same part is still played: no warning", not state().status:find("detect again"), state().status)
  reaper.Undo_DoUndo2(0); sleep(0.6)
  item = reaper.GetTrackMediaItem(reaper.GetTrack(0, 0), 0); take = reaper.GetActiveTake(item)

  -- The item gets longer: its new part was never analysed
  plays(50, 99)
  check("a longer item asks for a new detection", state().status:find(MORE, 1, true) ~= nil, state().status)
  plays(75, 99)
  check("as before: the text goes", not state().status:find("detect again"), state().status)
  plays(74.9, 99.1)
  check("a crossfade does not count", not state().status:find("detect again"), state().status)
  plays(80, 90)
  check("a shorter part of the same tempo is fine", not state().status:find("detect again"), state().status)

  -- The window goes along with the shorter item: its waveform, its numbers, its markers
  local function counts() local b, d = state().beatCountText:match("(%d+) beats, (%d+) bars"); return tonumber(b), tonumber(d) end
  view = nums(state().view)
  check("shorter: the waveform shows the item", near(view[1], 80, 0.01) and near(view[2], 10, 0.01), state().view)
  check("shorter: the beats of the item are counted", near(counts(), 22, 1), state().beatCountText)
  U.click(r.x + r.w * 0.5, r.y + r.h * 0.45); sleep(0.4)
  check("shorter: a click seeks to the place clicked", near(reaper.GetCursorPosition(), 5 + 5, 0.1),
        string.format("%.3f", reaper.GetCursorPosition()))
  U.snapshot("part-shorter", 2)
  reaper.SelectAllMediaItems(0, false); reaper.UpdateArrange(); sleep(0.6)
  U.selectOnly(item); sleep(0.6)
  check("shorter: the same after selecting it again", state().status:find("Earlier result: " .. counts() .. " beats", 1, true) ~= nil,
        state().status)
  U.setMode("stretch", "2")
  local heard = counts()
  U.clickOn("apply"); sleep(0.8)
  check("shorter: the markers of the item are reported", state().status:find("Inserted " .. heard .. " stretch markers", 1, true) ~= nil,
        heard .. ": " .. state().status)
  check("shorter: those behind its edges are there too", reaper.GetTakeNumStretchMarkers(take) > heard + 20,
        tostring(reaper.GetTakeNumStretchMarkers(take)))
  check("shorter: Apply does not move the view", near(nums(state().view)[1], 80, 0.01) and near(nums(state().view)[2], 10, 0.01),
        state().view)
  reaper.Undo_DoUndo2(0); sleep(0.8)
  item = reaper.GetTrackMediaItem(reaper.GetTrack(0, 0), 0); take = reaper.GetActiveTake(item)
  -- Four bars, cut at the bar line behind them: 60.5 s + 11 and 15 bars of 240 / 130 s
  plays(80.79, 88.21)
  local beats, bars = counts()
  check("four bars are four, not five", beats == 17 and bars == 4, state().beatCountText)
  U.snapshot("part-four-bars", 2)
  -- The left edge at a bar line, then a little behind it, as a cut by hand or at the attack: the
  -- same bars. RED in 2.1.5: a bar number 0 up to 10 ms behind it, one bar less in the counts
  local function numbers() return state().barNumbers or "" end
  local one = nums(state().firstDownbeats)
  local bar = one and one[4]
  if check("the detected bar lines are known", bar ~= nil, state().firstDownbeats) then
    for _, zoomed in ipairs({ false, true }) do
      plays(bar, bar + 9.0)
      local r2, want = U.rect(state().wave), nil
      for _, ms in ipairs({ 0, 1, 2, 5, 9, 10, 11, 20, 29, 35, 60 }) do
        plays(bar + ms / 1000, bar + 9.0)
        if zoomed and ms == 0 then U.wheel(r2.x, r2.y + r2.h * 0.4, 1); sleep(0.2) end
        local b2, bars2 = counts()
        want = want or { b2, bars2, numbers() }
        local tag = string.format("start %d ms behind a bar line%s: ", ms, zoomed and ", zoomed" or "")
        if ms < 30 then
          check(tag .. "the same beats and bars", b2 == want[1] and bars2 == want[2], state().beatCountText .. ", want " .. want[1] .. " / " .. want[2])
          check(tag .. "the first number is 1", numbers():match("^1,2,") ~= nil, numbers())
        else
          check(tag .. "that bar is not in the item", b2 == want[1] - 1 and bars2 == want[2] - 1, state().beatCountText)
          check(tag .. "the first number is 1", numbers():match("^1,2") ~= nil, numbers())
        end
        if ms == 9 and not zoomed then U.snapshot("part-behind-the-one", 2) end
      end
    end
    -- Two bars and a little of the third: it is not counted, so it gets no number. A beat more: it is
    for _, c in ipairs({ { 0.003, "1,2" }, { 0.15, "1,2" }, { 0.5, "1,2,3" } }) do
      plays(bar, bar + 2 * 240 / 130 + c[1])
      local _, bars2 = counts()
      check(string.format("cut %.3f s behind two bars: numbers and count agree", c[1]),
            numbers() == c[2] and select(2, c[2]:gsub("%d", "")) == bars2, numbers() .. " | " .. state().beatCountText)
    end
    -- The same item detected anew
    plays(bar + 0.02, bar + 9.0)
    local b2, bars2 = counts()
    check("detected anew", detectAgain())
    sleep(0.4)
    local b3, bars3 = counts()
    check("detected anew: the same beats, bars and numbers", b3 == b2 and bars3 == bars2 and numbers():match("^1,2,") ~= nil,
          state().beatCountText .. " " .. numbers())
    plays(75, 99)
    check("the long item detected again", detectAgain())
  end
  plays(75, 99)
  view = nums(state().view)
  check("longer again: everything is back", near(counts(), 52, 1) and near(view[1], 75, 0.01) and near(view[2], 24, 0.01),
        state().beatCountText .. " " .. state().view)

  -- The whole file, then only its slow half
  plays(0, 121)
  check("the bar of a second detection", detectAgain("progress-start"))
  view = nums(state().view)
  check("the whole file is shown", near(view[1], 0, 0.01) and near(view[2], 121, 0.01), state().view)
  local whole = tonumber(state().bpmExact)
  plays(10, 40)
  check("a cut to another tempo asks for a new detection", near(whole, 100, 1) or state().status:find(OTHER, 1, true) ~= nil,
        whole .. " " .. state().status)
  plays(75, 99)
  check("so does a cut to the other one", near(whole, 130, 1) or state().status:find(OTHER, 1, true) ~= nil,
        whole .. " " .. state().status)
  check("detected again", detectAgain())
  check("the BPM of the part again", near(tonumber(state().bpmExact), 130, 0.2), state().bpmExact)

  -- Stretch markers may move the end of the item in its source: that is no reason to detect again
  U.setMode("stretch", "2")
  U.clickOn("apply"); sleep(0.8)
  check("stretch markers written", reaper.GetTakeNumStretchMarkers(take) > 40, tostring(reaper.GetTakeNumStretchMarkers(take)))
  check("no warning after stretch markers", not state().status:find("detect again"), state().status)
end)

-- (g) MIDI click track: one note per beat, where the beat is heard, also after tempo edits.
-- New in v2.1.0. RED without the "ignore project tempo" setting: the notes follow the grid
-- when the tempo changes later (5.33 -> 6.30 s).
local r = reaper
return function(T)
  local b, d = T.beats(0.53, 0.6, 30, 4, 1)
  local file = T.wav("click", b, 20)
  local function notes(track)
    local it = r.GetTrackMediaItem(r.GetTrack(0, track), 0)
    local tk, o = it and r.GetActiveTake(it), {}
    if not tk then return o end
    local _, n = r.MIDI_CountEvts(tk)
    for i = 0, n - 1 do
      local _, _, _, s, e, _, pitch, vel = r.MIDI_GetNote(tk, i)
      o[#o + 1] = { t = r.MIDI_GetProjTimeFromPPQPos(tk, s), len = r.MIDI_GetProjTimeFromPPQPos(tk, e) - r.MIDI_GetProjTimeFromPPQPos(tk, s), pitch = pitch, vel = vel }
    end
    return o, it
  end
  local cases = {
    { "plain", { file = file, pos = 2, len = 20 } },
    { "trimmed, rate 1.25", { file = file, pos = 2, len = 12, offs = 3, rate = 1.25 } },
    { "quantized before", { file = file, pos = 2, len = 20 }, "action=stretch;quantize=straight;userBpm=103" },
    { "tempo map before", { file = file, pos = 2, len = 20 }, "action=tempomap;tempomode=beats" } }
  for _, c in ipairs(cases) do
    local tag, x = "g " .. c[1] .. ": ", c[2]
    local item = T.open({ timebase = 1, items = { x, { file = file, len = 5 } } })
    r.SetMediaItemInfo_Value(item, "C_BEATATTACHMODE", 0) -- the audio itself must not be stretched below
    T.set(item, b, d, 100)
    if c[3] then T.apply(item, c[3]) end
    local len = T.info(item).len  -- a quantized item ends with its music
    local tk, want = r.GetActiveTake(item), {}
    local sm, off, rate = T.stretch(item), x.offs or 0, x.rate or 1
    for i, t in ipairs(b) do
      local pos = t - off
      for _, m in ipairs(sm) do if math.abs(m.src - t) < 1e-5 then pos = m.pos end end
      local tl = x.pos + pos / rate
      if tl >= x.pos and tl < x.pos + len - 0.005 then want[#want + 1] = { t = tl, down = (i - 2) % 4 == 0 } end
    end
    T.check(tag .. "returns the number of audible beats", T.apply(item, "action=click") == #want, "want " .. #want)
    local n, midi = notes(1)
    local _, name = r.GetTrackName(r.GetTrack(0, 1))
    T.check(tag .. "new track directly below", r.CountTracks(0) == 3 and name == "ReaBeat click", name)
    local function compare(what)
      -- REAPER < 7.19 may move the audio item itself together with the bars before it
      local got, worst, moved = notes(1), 0, T.info(item).pos - x.pos
      for i, w in ipairs(want) do worst = math.max(worst, got[i] and math.abs(got[i].t - w.t - moved) or 99) end
      T.check(tag .. what, #got == #want and worst < 0.0015, string.format("%d notes, max %.2f ms", #got, worst * 1000))
    end
    compare("notes on the beats")
    local ok, longest = #n > 0, 0
    for i, w in ipairs(want) do if n[i] then
      ok = ok and (n[i].pitch == (w.down and 76 or 77)) and (n[i].vel > 100) == w.down
      longest = math.max(longest, n[i].len) end end
    T.check(tag .. "downbeats use another, louder note", ok)
    T.check(tag .. "notes are at most 50 ms", longest <= 0.0515, string.format("%.1f ms", longest * 1000))
    if midi then
      T.near(tag .. "MIDI item start", r.GetMediaItemInfo_Value(midi, "D_POSITION"), x.pos, 1e-6)
      T.near(tag .. "MIDI item length", r.GetMediaItemInfo_Value(midi, "D_LENGTH"), len, 1e-6)
    end
    r.SetCurrentBPM(0, 87, true); r.SetTempoTimeSigMarker(0, -1, 6, -1, -1, 150, 0, 0, false); r.UpdateTimeline()
    compare("notes stay on the beats after tempo changes")
  end
end

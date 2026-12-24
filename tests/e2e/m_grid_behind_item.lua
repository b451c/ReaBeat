-- (m) A tempo map covers the audible beats only. Behind them the project keeps its bar lines,
-- tempo and meter; markers of the next song survive even inside a silent tail.
-- RED on bb3b773: bars behind the item 0.36 s off, 6/8 leaked into the rest, next song's marker deleted.
local r = reaper
return function(T)
  local function vary(t0, n, step)
    local b, d, t = {}, {}, t0
    for i = 0, n - 1 do b[#b + 1] = t; if i % 4 == 0 then d[#d + 1] = t end; t = t + step + (i % 8 < 4 and -0.005 or 0.005) end
    return b, d
  end
  local function same(name, before, times)
    for _, t in ipairs(times) do
      local now, old = T.grid(t), before[t]
      T.check(string.format("%sgrid at %g s unchanged", name, t),
        math.abs(now.off - old.off) < 0.0005 and math.abs(now.bpm - old.bpm) < 0.001 and now.sig == old.sig,
        string.format("%.4f %.3f %s, was %.4f %.3f %s", now.off, now.bpm, now.sig, old.off, old.bpm, old.sig))
    end
  end
  local function grids(times) local o = {} for _, t in ipairs(times) do o[t] = T.grid(t) end return o end
  local at = { 39, 45.3, 52, 60, 64.7, 71 }
  for _, sig in ipairs({ { 4, 4 }, { 6, 8 } }) do for _, mode in ipairs({ "constant", "bars", "beats" }) do
    for _, later in ipairs({ "plain", "signed", "item" }) do
      local name = string.format("m %d/%d %s, later %s: ", sig[1], sig[2], mode, later)
      local b, d = vary(0.9, 58, 0.505)
      if sig[2] == 8 then d = {}; for i = 1, #b, 2 do d[#d + 1] = b[i] end end
      local items = { { file = T.wav("gb", {}, 31), pos = 7.3, len = 30 } }
      if later == "item" then items[2] = { file = items[1].file, pos = 60, len = 12 } end
      local item = T.open({ items = items, markers = later == "plain" and { { 0, 120 }, { 60, 140 } } or nil })
      if later == "signed" then r.SetTempoTimeSigMarker(0, -1, 60, -1, -1, 140, 4, 4, false); r.UpdateTimeline() end
      T.set(item, b, d, 118.8, sig[1], sig[2])
      local before = grids(at)
      T.apply(item, "action=tempomap;tempomode=" .. mode)
      same(name, before, at)
      -- a constant grid goes where most beats are: the first downbeat is 11 ms beside it
      T.near(name .. "downbeats of the item on bar lines", mode == "constant" and T.bar_distance(7.3 + d[1])
        or T.max_dev(d, function(t) return T.bar_distance(7.3 + t) end), 0, mode == "constant" and 0.015 or 0.001)
      local count = r.CountTempoTimeSigMarkers(0)
      T.apply(item, "action=tempomap;tempomode=" .. mode)
      T.check(name .. "applying again adds no markers", r.CountTempoTimeSigMarkers(0) == count, r.CountTempoTimeSigMarkers(0) .. " vs " .. count)
    end
  end end
  -- next song's marker inside the silent tail of song 1
  do
    local b, d = T.beats(0.53, 0.6, 90, 4)
    local item = T.open({ markers = { { 0, 120 }, { 60, 90 } }, items = { { file = T.wav("ta", {}, 62), len = 62 } } })
    T.set(item, b, d, 100); local before = grids({ 60, 70 })
    T.apply(item, "action=tempomap;tempomode=constant"); same("m marker in the silent tail: ", before, { 60, 70 })
  end
  -- two songs, both orders, and Sync in front of a mapped song
  for _, order in ipairs({ "1 then 2", "2 then 1" }) do
    local name = "m two songs, " .. order .. ": "
    local b, d = vary(0.9, 58, 0.505)
    local b2, d2 = T.beats(0.53, 0.6, 40, 4)
    local one, two = T.open({ timebase = 1, items = { { file = T.wav("o1", {}, 31), len = 30 }, { file = T.wav("o2", {}, 26), pos = 41.3, len = 26 } } })
    T.set(one, b, d, 118.8); T.set(two, b2, d2, 100)
    for _, k in ipairs(order == "1 then 2" and { one, two } or { two, one }) do T.apply(k, "action=tempomap;tempomode=bars") end
    T.near(name .. "song 1 on bar lines", T.max_dev(d, T.bar_distance), 0, 0.001)
    T.near(name .. "song 2 on bar lines", T.max_dev(d2, function(t) return T.bar_distance(41.3 + t) end), 0, 0.001)
    T.near(name .. "song 2 tempo", T.grid(50).bpm, 100, 0.01)
    T.near(name .. "song 2 not moved", T.info(two).pos, 41.3, 1e-6)
  end
  do
    local b, d = T.beats(0.53, 0.6, 26, 4)
    local b2, d2 = T.beats(0.9, 0.5, 30, 4)
    local ref, item = T.open({ items = { { file = T.wav("y1", {}, 17), pos = 1, len = 17 }, { file = T.wav("y2", {}, 17), pos = 3, len = 17 }, { file = T.wav("y3", {}, 5), pos = 50, len = 5 } } })
    r.SetTempoTimeSigMarker(0, -1, 60, -1, -1, 140, 3, 4, false); r.UpdateTimeline()
    T.set(ref, b, d, 100); T.set(item, b2, d2, 120)
    local before = grids({ 30, 50, 60, 66 })
    T.apply(item, "action=sync;ref=" .. T.guid(ref)); same("m sync: ", before, { 30, 50, 60, 66 })
  end
  -- a single song: no extra marker at the end
  do
    local b, d = T.beats(0.53, 0.6, 26, 4)
    local item = T.open({ items = { { file = T.wav("si", {}, 17), len = 17 } } })
    T.set(item, b, d, 100); T.apply(item, "action=tempomap;tempomode=constant")
    T.near("m single song: tempo continues", T.grid(100).bpm, 100, 0.001)
  end
  -- the marker before the item ramps: its slope and the bar lines before the item stay
  for _, t0 in ipairs({ 0, 0.4 }) do
    local name = string.format("m ramp before the item, first beat %.1f: ", t0)
    local item = T.open({ items = { { file = T.wav("rp", {}, 11), len = 11 } } })
    r.SetTempoTimeSigMarker(0, -1, 0, -1, -1, 120, 4, 4, true); r.SetTempoTimeSigMarker(0, -1, 40, -1, -1, 80, 0, 0, false); r.UpdateTimeline()
    local _, m = r.TimeMap2_timeToBeats(0, 20)
    local bar = r.TimeMap2_beatsToTime(0, 0, m)
    r.SetMediaItemInfo_Value(item, "D_POSITION", bar)
    local b, d = T.beats(t0, 0.6, 16, 4)
    T.set(item, b, d, 100)
    local old = {}
    for i = 1, m - 1 do old[i] = r.TimeMap2_beatsToTime(0, 0, i) end
    local later = grids({ 36, 45 })
    T.apply(item, "action=tempomap;tempomode=constant")
    T.near(name .. "earlier bar lines stay", T.max_dev(old, function(v, i) return r.TimeMap2_beatsToTime(0, 0, i) - v end), 0, 0.0001)
    T.near(name .. "downbeats on bar lines", T.max_dev(d, function(t) return T.bar_distance(bar + t) end), 0, 0.001)
    T.check(name .. "no stub bar", select(2, r.TimeMap2_timeToBeats(0, bar + t0 + 0.01)) == m + (t0 > 0 and 1 or 0))
    same(name, later, { 36, 45 })
  end
end

-- (l) Project grid and Sync count beats: item beat n goes to grid beat n. A drift of half a
-- beat, a missing or an extra beat must not drop, double or shift anything.
-- RED on bb3b773: every beat was snapped to its nearest line (rates of 0.5x and 2x, dropped beats).
local r = reaper
return function(T)
  for _, dev in ipairs({ 0.25, 0.5, 1 }) do
    local name = string.format("l sync, reference +/-%g BPM: ", dev)
    local n, b, d, t = 597, {}, {}, 0.5
    for i = 0, n - 1 do
      b[#b + 1] = t; if i % 4 == 0 then d[#d + 1] = t end
      t = t + 60 / (i < n / 2 and 120 - dev or 120 + dev)
    end
    local b2, d2 = T.beats(0.5, 0.5, n, 4)
    local ref, item = T.open({ items = { { file = T.wav("dr", {}, 301), pos = 10, len = 301 }, { file = T.wav("st", {}, 301), pos = 10, len = 301 } } })
    T.set(ref, b, d, 120); T.set(item, b2, d2, 120)
    T.apply(item, "action=sync;ref=" .. T.guid(ref))
    T.near(name .. "all beats in step", T.max_dev(b, function(v, i) return T.heard(ref, v) - T.heard(item, b2[i]) end), 0, 0.001)
    T.near(name .. "all downbeats on bar lines", T.max_dev(d, function(v) return T.bar_distance(T.heard(ref, v)) end), 0, 0.001)
    local lo, hi = T.rates(ref)
    T.check(name .. "rates within 0.9-1.1", lo > 0.9 and hi < 1.1, string.format("%.3f-%.3f", lo, hi))
  end
  for _, bpm in ipairs({ 120.5, 121, 125 }) do
    local name = string.format("l project grid, %g BPM in a 120 project: ", bpm)
    local n = math.floor(179 * bpm / 60)
    local b, d = T.beats(0.5, 60 / bpm, n, 4)
    local item = T.open({ items = { { file = T.wav("pg", {}, 180), len = 180 } } })
    T.set(item, b, d, bpm)
    T.check(name .. "a marker for every beat", T.apply(item, "action=stretch;quantize=grid") == n, #T.stretch(item) .. " of " .. n)
    local lo, hi = T.rates(item)
    T.check(name .. "uniform rate", math.abs(lo - 120 / bpm) < 0.002 and math.abs(hi - 120 / bpm) < 0.002, string.format("%.4f-%.4f", lo, hi))
  end
  for _, c in ipairs({ { "missing beat", 14 }, { "extra beat", nil, 14 } }) do
    local b, d = T.beats(0.5, 60 / 123, 60, 4)
    if c[2] then table.remove(b, c[2]) end
    if c[3] then table.insert(b, c[3] + 1, b[c[3]] + 0.1) end
    for _, q in ipairs({ "grid", "bars" }) do
      local name = "l " .. q .. ", " .. c[1] .. ": "
      local item = T.open({ items = { { file = T.wav("mb", {}, 31), len = 31 } } })
      T.set(item, b, d, 123); T.apply(item, "action=stretch;quantize=" .. q)
      local lo, hi = T.rates(item)
      T.check(name .. "even rate", hi / lo < 1.01, string.format("%.4f-%.4f", lo, hi))
      if q == "grid" then T.near(name .. "downbeats on bar lines", T.max_dev(d, function(v) return T.bar_distance(T.heard(item, v)) end), 0, 0.001) end
    end
  end
  -- no downbeats: beats go to beat lines; a changing project tempo is followed
  do
    local b = T.beats(0.45, 0.5, 40, 4)
    local item = T.open({ markers = { { 0, 120 }, { 8, 126 }, { 13, 117 } }, items = { { file = T.wav("nd", {}, 21), len = 21 } } })
    T.set(item, b, {}, 120); T.apply(item, "action=stretch;quantize=grid")
    T.near("l no downbeats, tempo map: beat n on grid beat n", T.max_dev(b, function(v, i) return T.qn(T.heard(item, v)) - i end), 0, 0.001)
  end
  -- grid beat length follows the meter of the project
  for _, c in ipairs({ { 2, 2, 0.5, 2 }, { 7, 8, 0.5, 4 }, { 6, 8, 0.75, 2 } }) do
    local name = string.format("l project in %d/%d: ", c[1], c[2])
    local b, d = T.beats(0.52, c[3] * 0.98, 38, c[4])
    local item = T.open({ items = { { file = T.wav("ms", {}, 31), len = 31 } } })
    r.SetTempoTimeSigMarker(0, -1, 0, -1, -1, 120, c[1], c[2], false); r.UpdateTimeline()
    T.set(item, b, c[1] == 7 and {} or d, 60 / (c[3] * 0.98)); T.apply(item, "action=stretch;quantize=grid")
    local lo, hi = T.rates(item)
    T.check(name .. "a marker for every beat", #T.stretch(item) == 38, #T.stretch(item) .. " of 38")
    if c[1] ~= 7 then T.check(name .. "uniform rate", hi / lo < 1.01, string.format("%.4f-%.4f", lo, hi)) end
  end
  -- beats behind the item end do not bend the last audible segment (another tempo follows)
  do
    local b, d = T.beats(0.31, 0.6, 60, 4)
    local item = T.open({ tempo = 100, markers = { { 0, 100 }, { 32.4, 70 } }, items = { { file = T.wav("tl", {}, 37), pos = 2.09, len = 30 } } })
    T.set(item, b, d, 100); T.apply(item, "action=stretch;quantize=grid")
    local x = T.info(item)
    local rate = (T.heard(item, 29.95) - T.heard(item, 29.75)) / 0.2
    T.near("l other tempo right behind the item: last segment keeps its speed", rate, 1, 0.02)
  end
  -- a beat just before the start of an item at project start must not be pulled to time 0
  do
    local b, d = T.beats(0.76, 0.46, 40, 4)
    local item = T.open({ items = { { file = T.wav("hd", {}, 20), len = 15, offs = 0.83 } } })
    T.set(item, b, d, 60 / 0.46); T.apply(item, "action=tempomap;tempomode=constant"); T.apply(item, "action=stretch;quantize=grid")
    T.near("l hidden beat before the item: start keeps its speed", (T.heard(item, 1.2) - T.heard(item, 0.84)) / 0.36, 1, 0.02)
  end
  -- strength 50 %, trimmed item at rate 1.25, judged by the rendered audio
  do
    local b, d = T.beats(0.53, 0.6, 26, 4)
    for i = 1, #b do b[i] = b[i] + (i % 4 == 2 and 0.03 or 0) end
    local file = T.wav("sg", b, 17)
    local spec = { items = { { file = file, pos = 2, len = 9, offs = 1.4, rate = 1.25 } } }
    local item = T.open(spec); T.set(item, b, d, 100)
    local before = T.render_onsets("l_before", 13)
    T.apply(item, "action=stretch;quantize=straight;strength=100"); local full = T.render_onsets("l_full", 13)
    item = T.open(spec); T.set(item, b, d, 100)
    T.apply(item, "action=stretch;quantize=straight;strength=50"); local half = T.render_onsets("l_half", 13)
    local ok = #before == #full and #before == #half and #before > 10
    T.check("l strength 50 %: same number of clicks heard", ok, #before .. "/" .. #full .. "/" .. #half)
    if ok then
      local moved = T.max_dev(full, function(v, i) return v - before[i] end)
      T.check("l strength 100 % moves the late clicks", moved > 0.018, string.format("%.1f ms", moved * 1000))
      T.near("l strength 50 %: heard halfway", T.max_dev(half, function(v, i) return v - (before[i] + full[i]) / 2 end), 0, 0.005)
    end
  end
end

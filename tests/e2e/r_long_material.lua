-- (r) 90 minutes, 15,000 beats. REAPER's own SetTempoTimeSigMarker gets slower with every marker
-- (15,000 plain insertions from Lua: 15-29 s), so the tempo map is compared with that.
local r = reaper
return function(T)
  local n = 15000
  local b, d, t = {}, {}, 0.5
  for i = 0, n - 1 do
    b[#b + 1] = t; if i % 7 == 0 or i % 7 == 4 then d[#d + 1] = t end  -- bars of 4 and 3
    t = t + 0.36 + 0.004 * math.sin(i / 50)
  end
  -- one short WAV is enough: the actions never read audio, the item length is what counts
  for _, c in ipairs({ { "tempomap;tempomode=beats", 120 }, { "tempomap;tempomode=bars", 20 }, { "stretch;quantize=straight", 3 }, { "stretch;quantize=grid", 3 } }) do
    local item = T.open({ items = { { file = T.wav("lg", {}, 1), len = t + 1 } } })
    r.SetMediaItemInfo_Value(item, "B_LOOPSRC", 0)
    T.set(item, b, d, 60 / 0.36)
    local t0 = r.time_precise()
    local count = T.apply(item, "action=" .. c[1])
    local took = r.time_precise() - t0
    T.check(string.format("r %s, %d beats: %d markers in %.2f s", c[1], n, count, took), count > 4000 and took < c[2])
  end
  do
    local m = 4000
    local item = T.open({ items = { { file = T.wav("lg", {}, 1), len = b[m] + 1 } } })
    r.PreventUIRefresh(1)
    local t0 = r.time_precise()
    for i = 1, m - 1 do r.SetTempoTimeSigMarker(0, -1, b[i], -1, -1, 150 + i % 7, 0, 0, false) end
    local raw = r.time_precise() - t0
    r.PreventUIRefresh(-1)
    item = T.open({ items = { { file = T.wav("lg", {}, 1), len = b[m] + 1 } } })
    local down = {}
    for _, v in ipairs(d) do if v <= b[m] then down[#down + 1] = v end end
    T.set(item, { table.unpack(b, 1, m) }, down, 60 / 0.36)
    t0 = r.time_precise(); T.apply(item, "action=tempomap;tempomode=beats")
    local took = r.time_precise() - t0
    T.check(string.format("r %d markers: %.2f s, REAPER alone %.2f s", m - 1, took, raw), took < 3 * raw + 0.5)
  end
end

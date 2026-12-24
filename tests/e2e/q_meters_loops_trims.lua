-- (q) 9/8 and 12/8, looped items, Sync with trimmed items at rates other than 1.
local r = reaper
return function(T)
  for _, c in ipairs({ { 9, 3 }, { 12, 4 } }) do for _, mode in ipairs({ "constant", "bars", "beats" }) do
    local name = string.format("q %d/8 %s: ", c[1], mode)
    local b, d = T.beats(0.53, 0.6, 25, c[2])
    local item = T.open({ items = { { file = T.wav("cm", {}, 17), pos = 3, len = 16 } } })
    T.set(item, b, d, 100, c[1], 8); T.apply(item, "action=tempomap;tempomode=" .. mode)
    T.near(name .. "downbeats on bar lines", T.max_dev(d, function(t) return T.bar_distance(3 + t) end), 0, 0.001)
    T.near(name .. "quarter tempo", T.grid(8).bpm, 150, 0.01)
    T.check(name .. "signature", T.grid(8).sig == c[1] .. "/8", T.grid(8).sig)
    T.near(name .. "a beat is 1.5 quarters", T.qn(3 + b[6]) - T.qn(3 + b[5]), 1.5, 0.001)
  end end
  do -- looped item: the first pass is mapped, the project behind it is not touched
    local b, d = T.beats(0.0, 0.6, 16, 4)
    local item = T.open({ markers = { { 0, 120 }, { 60, 90 } }, items = { { file = T.wav("lp", b, 9.6), pos = 4, len = 28.8 } } })
    r.SetMediaItemInfo_Value(item, "B_LOOPSRC", 1); T.set(item, b, d, 100)
    T.apply(item, "action=tempomap;tempomode=constant")
    T.check("q looped item: says so", T.status():find("only the first pass was done") ~= nil, T.status())
    T.near("q looped item: first pass on bar lines", T.max_dev(d, function(t) return T.bar_distance(4 + t) end), 0, 0.001)
    T.near("q looped item: later marker at its bar", T.grid(60).off, 0, 0.001)
  end
  do -- Sync, both trimmed, both at a rate other than 1, judged by rendered clicks
    local b, d = T.beats(0.53, 0.6, 40, 4)
    local b2, d2 = T.beats(0.9, 0.5, 48, 4)
    local ref, item = T.open({ items = { { file = T.wav("t1", b, 25), pos = 5, len = 12, offs = 3.1, rate = 1.1 }, { file = T.wav("t2", b2, 25), pos = 9, len = 12, offs = 2.2, rate = 0.9 } } })
    T.set(ref, b, d, 100); T.set(item, b2, d2, 120)
    T.apply(item, "action=sync;ref=" .. T.guid(ref))
    T.near("q sync trimmed: slave plays at the reference tempo", T.info(item).rate, 110 / 120, 1e-6)
    local x, y = T.info(ref), T.info(item)
    for _, c in ipairs({ { ref, d, x, "reference" }, { item, d2, y, "slave" } }) do
      T.near("q sync trimmed: " .. c[4] .. " downbeats on bar lines", T.max_dev(c[2], function(t)
        local at = T.heard(c[1], t); return (at < c[3].pos or at > c[3].pos + c[3].len) and 0 or T.bar_distance(at) end), 0, 0.001)
    end
    r.SetMediaTrackInfo_Value(r.GetTrack(0, 0), "B_MUTE", 1); local slave = T.render_onsets("q_slave", 25)
    r.SetMediaTrackInfo_Value(r.GetTrack(0, 0), "B_MUTE", 0); r.SetMediaTrackInfo_Value(r.GetTrack(0, 1), "B_MUTE", 1)
    local reference = T.render_onsets("q_ref", 25)
    local worst, common = 0, 0
    for _, s in ipairs(slave) do
      local best = 9; for _, t in ipairs(reference) do best = math.min(best, math.abs(s - t)) end
      if s > reference[1] - 0.1 and s < reference[#reference] + 0.1 then worst, common = math.max(worst, best), common + 1 end
    end
    T.check("q sync trimmed: clicks heard together", common > 10 and worst <= 0.006, string.format("%d clicks, max %.1f ms", common, worst * 1000))
  end
end

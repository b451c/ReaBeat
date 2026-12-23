-- (n) Beats before the first downbeat are on the grid too; wrong beats do not make wrong tempi.
-- RED on bb3b773: the first bar of a trimmed loop kept the old tempo, a duplicate beat gave
-- 600 BPM, a missing one 60 BPM and 3/4.
return function(T)
  for _, mode in ipairs({ "constant", "bars", "beats" }) do
    -- item cut 10 ms after its downbeat
    local b, d = T.beats(0.53, 0.6, 30, 4)
    local item = T.open({ items = { { file = T.wav("cu", {}, 19), pos = 10, len = 15, offs = 0.54 } } })
    T.set(item, b, d, 100); T.apply(item, "action=tempomap;tempomode=" .. mode)
    local first = T.qn(10 + b[2] - 0.54)
    T.near("n cut item, " .. mode .. ": beats one quarter apart", T.max_dev(b, function(t, i)
      return (i < 2 or i > 24) and 0 or T.qn(10 + t - 0.54) - first - (i - 2) end), 0, 0.001)
    T.near("n cut item, " .. mode .. ": downbeats on bar lines", T.max_dev({ 0.53 + 2.4, 0.53 + 4.8, 0.53 + 9.6 }, function(t) return T.bar_distance(10 + t - 0.54) end), 0, 0.001)
    -- pickup of three beats
    b, d = T.beats(0.53, 0.6, 27, 4, 3)
    item = T.open({ items = { { file = T.wav("pu", {}, 17), len = 17 } } })
    T.set(item, b, d, 100); T.apply(item, "action=tempomap;tempomode=" .. mode)
    first = T.qn(b[1])
    T.near("n pickup, " .. mode .. ": beats one quarter apart", T.max_dev(b, function(t, i) return T.qn(t) - first - (i - 1) end), 0, 0.001)
    T.near("n pickup, " .. mode .. ": downbeats on bar lines", T.max_dev(d, T.bar_distance), 0, 0.001)
    T.near("n pickup, " .. mode .. ": pickup starts a bar", T.bar_distance(b[1]), 0, 0.001)
  end
  for _, c in ipairs({ { "duplicate beat", nil, 6 }, { "missing beat", 6 } }) do for _, mode in ipairs({ "bars", "beats" }) do
    local name = "n " .. c[1] .. ", " .. mode .. ": "
    local b, d = T.beats(0.5, 0.5, 40, 4)
    if c[2] then table.remove(b, c[2]) else table.insert(b, c[3] + 1, b[c[3]] + 0.1) end
    local item = T.open({ items = { { file = T.wav("du", {}, 21), len = 21 } } })
    T.set(item, b, d, 120); T.apply(item, "action=tempomap;tempomode=" .. mode)
    local lo, hi, sig = 9999, 0, true
    for _, m in ipairs(T.tempo_markers()) do lo, hi = math.min(lo, m.bpm), math.max(hi, m.bpm); sig = sig and (m.num <= 0 or m.num == 4 or m.t < 0.5) end
    T.check(name .. "120 BPM throughout", lo > 119.9 and hi < 120.1, string.format("%.2f-%.2f", lo, hi))
    T.check(name .. "4/4 throughout", sig)
    T.near(name .. "downbeats on bar lines", T.max_dev(d, T.bar_distance), 0, 0.001)
  end end
  -- the bar phase comes from a downbeat outside the item when none is audible
  do
    local b, d = T.beats(0.5, 0.5, 40, 4)
    local item = T.open({ items = { { file = T.wav("ph", {}, 21), pos = 0, len = 1.2, offs = 4.8 } } })
    T.set(item, b, d, 120); T.apply(item, "action=tempomap;tempomode=constant")
    T.near("n no audible downbeat: next one still on a bar line", T.bar_distance(6.5 - 4.8), 0, 0.001)
  end
end

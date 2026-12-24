-- (s) Items at project start: an item cannot begin before 0, and a computed start of a few
-- hundredths of a millisecond below 0 must not push it a whole bar to the right.
-- RED on bb3b773: Sync and Match + Align moved the item to about 2 s.
return function(T)
  for _, c in ipairs({ { 0.500, 119.99, 0.500, 120 }, { 0.500, 120, 0.505, 120 }, { 0.505, 120, 0.500, 120 }, { 0.500, 120, 0.500, 120 } }) do
    local name = string.format("s sync, downbeats %.3f/%.3f, %g/%g BPM: ", table.unpack({ c[1], c[3], c[2], c[4] }))
    local b, d = T.beats(c[1], 60 / c[2], 40, 4)
    local b2, d2 = T.beats(c[3], 60 / c[4], 40, 4)
    local ref, item = T.open({ items = { { file = T.wav("z1", b, 21), len = 21 }, { file = T.wav("z2", b2, 21), len = 21 } } })
    T.set(ref, b, d, c[2]); T.set(item, b2, d2, c[4])
    T.apply(item, "action=sync;ref=" .. T.guid(ref))
    T.near(name .. "slave stays at the start", T.info(item).pos, 0, 0.0061)
    T.near(name .. "beats coincide", T.max_dev(b, function(_, i) return T.heard(item, b2[i]) - T.heard(ref, b[i]) end), 0, 0.001)
    T.near(name .. "downbeats on bar lines", T.max_dev(d2, function(t) return T.bar_distance(T.heard(item, t)) end), 0, 0.001)
  end
  for _, t0 in ipairs({ 0, 0.003, 0.020 }) do
    local b, d = T.beats(t0, 0.6, 20, 4)
    local file = T.wav("al", b, 13)
    for _, marked in ipairs({ false, true }) do
      local name = string.format("s align, first downbeat %.3f%s: ", t0, marked and ", with stretch markers" or "")
      local item = T.open({ items = { { file = file, len = 13 } } })
      T.set(item, b, d, 100)
      if marked then T.apply(item, "action=stretch;quantize=off") end
      T.apply(item, "action=match;target=120;align=1")
      local x = T.info(item)
      T.near(name .. "item stays at the start", x.pos, 0, 1e-6)
      -- nothing is cut from the start, so the few ms before the downbeat stay
      T.near(name .. "downbeat at bar 1", T.heard(item, t0), 0, t0 + 1e-4)
      T.near(name .. "start of the item not cut", x.offs, 0, 1e-9)
      T.near(name .. "same end of the source", x.offs + x.len * x.rate, 13, 1e-4)
    end
  end
  -- a real deficit still moves to the next bar
  local b, d = T.beats(1.5, 0.6, 20, 4)
  local item = T.open({ items = { { file = T.wav("al", b, 14), len = 14 } } })
  T.set(item, b, d, 100); T.apply(item, "action=match;target=120;align=1")
  T.near("s align, first downbeat 1.5: on a bar line", T.bar_distance(T.heard(item, 1.5)), 0, 1e-4)
  -- the reference's downbeat is taken over by bar 1 (18 ms) and the slave starts one bar later
  do
    local b, d = T.beats(0.018, 0.4, 60, 2)
    local b2, d2 = T.beats(0.76, 0.5, 60, 2)
    local ref, slave = T.open({ items = { { file = T.wav("w1", {}, 25), len = 24.5 }, { file = T.wav("w2", {}, 32), len = 31 } } })
    T.set(ref, b, d, 150, 6, 8); T.set(slave, b2, d2, 120, 6, 8)
    T.apply(slave, "action=sync;ref=" .. T.guid(ref))
    T.near("s sync, slave one bar later: downbeats on bar lines", T.max_dev(d2, function(t) return T.bar_distance(T.heard(slave, t)) end), 0, 0.001)
  end
  -- the slave has a longer pickup than fits before the reference's downbeat: the reference's own
  -- pickup is on the grid all the same
  do
    local b, d = T.beats(0.067, 0.46, 50, 4, 2)
    local b2, d2 = T.beats(0.1, 0.5, 50, 4, 3)
    local ref, slave = T.open({ tempo = 110, items = { { file = T.wav("v1", {}, 24), len = 23 }, { file = T.wav("v2", {}, 26), len = 25 } } })
    T.set(ref, b, d, 60 / 0.46); T.set(slave, b2, d2, 120)
    T.apply(slave, "action=sync;ref=" .. T.guid(ref))
    local lo, hi = T.rates(ref)
    T.check("s sync, slave pickup does not fit: reference keeps its speed", lo > 0.99 and hi < 1.01, string.format("%.3f-%.3f", lo, hi))
  end
end

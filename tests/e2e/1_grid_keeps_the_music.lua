-- (1) Insert Stretch Markers, Project grid, on an item that does not start on a bar line: the music
-- goes to the nearest bar line and the item goes along, so nothing of it falls off an edge.
-- RED in 2.1.6: the item stayed, and everything up to the first beats was cut off without a word.
local r = reaper
return function(T)
  local step = 0.6
  local b, d = T.beats(0.35, step, 90, 4)
  local file = T.wav("grid", b, 56)
  local function inside(list, from, to)
    local out = {}
    for _, t in ipairs(list) do if t >= from and t <= to then out[#out + 1] = t end end
    return out
  end
  -- what plays at a project time
  local function source_at(item, time)
    local lo, hi = -10, 70
    for _ = 1, 60 do local mid = (lo + hi) / 2; if T.heard(item, mid) < time then lo = mid else hi = mid end end
    return lo
  end

  -- Nothing plays before 0. There an item may lose what it has before its first beat, and the status says so
  local function lost_at_start() return tonumber(T.status():match("its first (%d+) ms have no room at the project start") or 0) / 1000 end

  -- starts: on the "one", half a beat before it, on beat 4, on beat 3 (pickup of two beats), between two beats
  for _, start in ipairs({ { "one", d[4] }, { "beat 4", d[4] - step }, { "before the one", d[4] - 0.3 }, { "beat 3", d[4] - 2 * step }, { "between beats", d[4] - 1.5 * step } }) do
    for _, rate in ipairs({ 1, 0.8, 1.25 }) do for _, pos in ipairs({ 0, 0.4, 1.3, 3, 4, 6.05, 9.3, 21.77 }) do
      local tag = string.format("1 from %s, rate %g, at %g: ", start[1], rate, pos)
      local src = 16
      local item = T.open({ tempo = 100 * rate * 1.03, items = { { file = file, pos = pos, offs = start[2], rate = rate, len = src / rate } } })
      T.set(item, b, d, 100)
      local beats, downs = inside(b, start[2] - 1e-6, start[2] + src), inside(d, start[2] - 1e-6, start[2] + src)
      local before = T.snapshot()
      local n = T.apply(item, "action=stretch;quantize=grid")
      local x, bar = T.info(item), 4 * 60 / (100 * rate * 1.03)
      T.check(tag .. "a marker for every beat", n == #beats, n .. ", want " .. #beats)
      T.check(tag .. "item not before 0, same speed", x.pos >= 0 and x.rate == rate)
      T.near(tag .. "it ends where its music ends", x.pos + x.len, T.heard(item, start[2] + src), 0.001)
      T.near(tag .. "downbeats on bar lines", T.max_dev(downs, function(t) return T.bar_distance(T.heard(item, t)) end), 0, 0.0005)
      local lost = lost_at_start()
      T.near(tag .. "the item still starts with the same sound", source_at(item, x.pos) - lost * rate, start[2], 0.04)   -- the part before the first beat is stretched too
      T.check(tag .. "nothing lost but before the first beat at 0", lost == 0 or x.pos == 0 and lost * rate < beats[1] - start[2] + 0.031, string.format("%.3f", lost))
      T.check(tag .. "the first beat is in the item", T.heard(item, beats[1]) >= x.pos - 0.0305, string.format("%.4f, item from %.4f", T.heard(item, beats[1]), x.pos))
      T.check(tag .. "no beat piled up at the front", T.heard(item, beats[2]) - T.heard(item, beats[1]) > 0.8 * step / rate)
      local moved = x.pos - pos
      local way_there = T.heard(item, downs[1]) - (pos + (downs[1] - start[2]) / rate)
      T.check(tag .. "goes to the nearest bar", math.abs(way_there) <= bar / 2 + 0.0005 or (pos < bar and way_there > 0 and way_there <= bar + 0.0005), string.format("%.4f", way_there))
      local ms, way = T.status():match("item moved (%d+) ms (%a+)")
      T.check(tag .. "the status says so", math.abs(moved) < 0.0005 and ms == nil
        or ms ~= nil and math.abs(tonumber(ms) - math.abs(moved) * 1000) <= 1 and way == (moved < 0 and "left" or "right"), T.status())
      local first = x.pos
      T.apply(item, "action=stretch;quantize=grid")
      T.near(tag .. "applied again: stays", T.info(item).pos, first, 0.0305)
      r.Undo_DoUndo2(0); r.Undo_DoUndo2(0)
      T.check(tag .. "one undo per action", T.snapshot() == before)
    end end
  end

  -- At the project start, with something before the "one": stays there. With a beat before it: the next bar line, not the next beat
  for _, lead in ipairs({ 0.02, 0.2, 0.5, step, step + 0.1 }) do for _, n in ipairs({ 1, 4, 6 }) do
    local item = T.open({ tempo = 103, items = { { file = file, pos = 0, offs = d[4] - lead, len = lead + n * step - 0.1 } } })
    T.set(item, b, d, 100)
    T.apply(item, "action=stretch;quantize=grid")
    local tag = string.format("1 %d beats at 0, %g s before the one: ", n, lead)
    T.near(tag .. "the one is on a bar line", T.bar_distance(T.heard(item, d[4])), 0, 0.0005)
    T.near(tag .. "which one", T.heard(item, d[4]), lead < step and 0 or 240 / 103, 0.0005)
    local lost = lost_at_start()
    T.near(tag .. "what is lost at 0", lost, (lead == 0.2 or lead == 0.5) and lead or 0, 0.011)
    T.near(tag .. "the item still starts with the same sound", source_at(item, T.info(item).pos) - lost, d[4] - lead, 0.04)
  end end
  -- No bars known: a beat line
  for _, pos in ipairs({ 0, 0.1, 7.9 }) do
    local item = T.open({ tempo = 103, items = { { file = file, pos = pos, offs = b[12] - 0.25, len = 12 } } })
    T.set(item, b, {}, 100)
    T.apply(item, "action=stretch;quantize=grid")
    local q = T.qn(T.heard(item, b[12]))
    T.near("1 no downbeats, at " .. pos .. ": the first beat on a beat line", q - math.floor(q + 0.5), 0, 0.001)
    T.near("1 no downbeats, at " .. pos .. ": the item still starts with the same sound", source_at(item, T.info(item).pos) - lost_at_start(), b[12] - 0.25, 0.04)
  end

  -- On the bar line already: not moved
  for _, tempo in ipairs({ 100, 103, 97 }) do
    local pos = 2 * 4 * 60 / tempo
    local item = T.open({ tempo = tempo, items = { { file = file, pos = pos, offs = d[4], len = 16 } } })
    T.set(item, b, d, 100)
    T.apply(item, "action=stretch;quantize=grid")
    T.near("1 on a bar line at " .. tempo .. " BPM: not moved", T.info(item).pos, pos, 1e-9)
    T.check("1 on a bar line at " .. tempo .. " BPM: nothing about it in the status", not T.status():find("moved"), T.status())
  end

  -- On the map made from it: not moved, wherever it starts
  for _, mode in ipairs({ "constant", "bars", "beats" }) do for _, offs in ipairs({ d[4], d[4] - 0.3, d[4] + 0.02 }) do
    local item = T.open({ tempo = 120, items = { { file = file, pos = 5.3, offs = offs, len = 16 } } })
    T.set(item, b, d, 100)
    T.apply(item, "action=tempomap;tempomode=" .. mode)
    T.apply(item, "action=stretch;quantize=grid")
    T.near(string.format("1 own %s map, from %.2f: not moved", mode, offs), T.info(item).pos, 5.3, 0.001)
  end end

  -- Strength is for the looseness of the beats: the item as a whole goes onto the grid or stays
  for _, strength in ipairs({ 0, 50, 100 }) do
    local item = T.open({ tempo = 100, items = { { file = file, pos = 3, offs = d[4], len = 16 } } })    -- bar line at 2.4
    T.set(item, b, d, 100)
    T.apply(item, string.format("action=stretch;quantize=grid;strength=%g", strength))
    T.near("1 strength " .. strength .. " %: position", T.info(item).pos, strength > 0 and 2.4 or 3, 0.001)
    T.near("1 strength " .. strength .. " %: the first beat is at the start", T.heard(item, d[4]), T.info(item).pos, 0.001)
  end

  -- The other modes do not move anything
  for _, mode in ipairs({ "off", "straight", "bars" }) do
    local item = T.open({ tempo = 100, items = { { file = file, pos = 3, offs = d[4], len = 16 } } })
    T.set(item, b, d, 100)
    T.apply(item, "action=stretch;quantize=" .. mode)
    T.near("1 " .. mode .. ": not moved", T.info(item).pos, 3, 1e-9)
  end

  -- An item cut at a beat that came late: no grid takes its attack away
  for _, late in ipairs({ 0.01, 0.025, 0.05 }) do for _, mode in ipairs({ "straight", "bars", "grid" }) do
    local lb = { table.unpack(b) }; lb[13] = lb[13] + late          -- d[4]
    local ld = { table.unpack(d) }; ld[4] = lb[13]
    for _, downs in ipairs({ ld, {} }) do
      local item = T.open({ tempo = 100, items = { { file = file, pos = 4.8, offs = lb[13], len = 16 } } })
      T.set(item, lb, downs, 100)
      T.apply(item, "action=stretch;quantize=" .. mode)
      T.check(string.format("1 first beat %g ms late, %s, %d downbeats: still in the item", late * 1000, mode, #downs),
        T.heard(item, lb[13]) >= T.info(item).pos - 0.0011, string.format("%.4f, item from %.4f", T.heard(item, lb[13]), T.info(item).pos))
    end
  end end

  -- The same with a late beat that is no downbeat, and with one the even grid leaves out
  for _, mode in ipairs({ "straight", "bars", "grid" }) do for _, k in ipairs({ 14, 15 }) do for _, extra in ipairs({ 0, 0.25, 0.35 }) do
  if not (mode == "bars" and extra == 0.25) then      -- too close to its neighbour: Bars sets no marker there
    local lb = { table.unpack(b) }; lb[k] = lb[k] + 0.04
    local cut = lb[k]
    if extra > 0 then cut = lb[k] + extra; table.insert(lb, k + 1, cut) end
    local item = T.open({ tempo = 100, items = { { file = file, pos = 4.8, offs = cut, len = 16 } } })
    T.set(item, lb, d, 100)
    T.apply(item, "action=stretch;quantize=" .. mode)
    local tag = string.format("1 from beat %d%s, %s: ", k, extra > 0 and " + " .. extra or ", late", mode)
    T.check(tag .. "still in the item", T.heard(item, cut) >= T.info(item).pos - 0.0011, string.format("%.4f, item from %.4f", T.heard(item, cut), T.info(item).pos))
    if mode == "bars" then
      T.near(tag .. "downbeats stay", T.max_dev({ 5, 6, 7 }, function(i) return T.heard(item, d[i]) - (4.8 + d[i] - cut) end), 0, 1e-6)
    end
  end
  end end end

  -- In the sound itself
  for _, pos in ipairs({ 3, 4, 0.9 }) do
    local item = T.open({ tempo = 103, items = { { file = file, pos = pos, offs = d[4] - 0.01, len = 12 } } })
    T.set(item, b, d, 100)
    local want = #inside(b, d[4] - 0.001, d[4] + 11.9)
    T.apply(item, "action=stretch;quantize=grid")
    local on = T.render_onsets("grid_out_" .. math.floor(pos * 10), 20)
    T.check("1 rendered, at " .. pos .. ": every beat is heard", on and #on >= want and #on <= want + 1, on and (#on .. ", want " .. want) or "no render")
    T.near("1 rendered, at " .. pos .. ": the first one on a bar line", on and on[1] and T.bar_distance(on[1]) or 9, 0, 0.012)
  end
end

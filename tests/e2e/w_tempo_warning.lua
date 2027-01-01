-- (w) Project grid warns when the project runs at another tempo than the item. The project's
-- tempo was read at one point, the first downbeat, after the markers were set: on a map made
-- from the item itself that is the tempo of one bar or beat, or of the time before the map.
-- 9 of 53 real songs got the warning for nothing. RED on 6117ff1.
-- Match to Project took its target from the same point and stretched an item that was already
-- in time with the project by up to 48 %.
return function(T)
  local silent = T.wav("quiet", {}, 60)
  local function open(o) o.items = { { file = silent, len = 60 } }; return T.open(o) end
  local function warned() return T.status():find("but the item plays at", 1, true) ~= nil end

  -- bars of very different length, the first one the odd one out
  for _, first in ipairs({ 0.42, 0.85 }) do
    local b, d, t = {}, {}, 0.5
    for bar = 0, 19 do
      d[#d + 1] = t
      local gap = bar == 0 and first or 0.6 * (1 + 0.09 * math.sin(bar * 2.3))
      for i = 0, 3 do b[#b + 1] = t; t = t + gap * (i % 2 == 0 and 1.06 or 0.94) end
    end
    for _, mode in ipairs({ "bars", "beats" }) do
      local item = open({}); T.set(item, b, d, 100)
      T.apply(item, "action=tempomap;tempomode=" .. mode); T.apply(item, "action=match")
      T.near(string.format("w first bar %.2f s a beat, map by %s, then match to project: rate", first, mode), T.info(item).rate, 1, 0.04)
      item = open({}); T.set(item, b, d, 100)
      T.apply(item, "action=tempomap;tempomode=" .. mode); T.apply(item, "action=stretch;quantize=grid")
      T.check(string.format("w first bar %.2f s a beat, map by %s, then project grid: no warning", first, mode), not warned(), T.status())
      T.apply(item, "action=stretch;quantize=grid")
      T.check(string.format("w first bar %.2f s a beat, map by %s, applied again: no warning", first, mode), not warned(), T.status())
    end
  end

  -- constant map that starts behind the first downbeat (0.053 s early)
  do
    local b, d, t = { 0.279 }, { 0.279 }, 0.279 + 0.4
    for i = 0, 150 do b[#b + 1] = t; if i % 2 == 0 and i > 0 then d[#d + 1] = t end; t = t + 60 / 171 end
    local item = open({}); T.set(item, b, d, 171, 2, 4); T.apply(item, "action=tempomap;tempomode=constant")
    local m = T.tempo_markers(); local start; for _, v in ipairs(m) do if math.abs(v.bpm - 171) < 0.01 then start = start or v.t end end
    T.check("w constant map starts behind the first downbeat", start and start > d[1] + 0.02, tostring(start))
    for _, align in ipairs({ 0, 1 }) do
      T.apply(item, "action=match;align=" .. align); local x = T.info(item)
      T.near("w constant map behind the first downbeat, then match to project, align " .. align .. ": rate", x.rate, 1, 1e-6)
      T.near("w constant map behind the first downbeat, then match to project, align " .. align .. ": position", x.pos, 0, 0.001)
    end
    T.apply(item, "action=stretch;quantize=grid")
    T.check("w constant map behind the first downbeat, then project grid: no warning", not warned(), T.status())
  end

  -- a project at another tempo still gets it, with both numbers; an octave apart does not
  local b, d = T.beats(0.5, 60 / 171, 160, 4)
  for _, c in ipairs({ { 120, true }, { 171, false }, { 85.5, false }, { 342, false }, { 165, false }, { 150, true } }) do
    local item = open({ tempo = c[1] }); T.set(item, b, d, 171); T.apply(item, "action=stretch;quantize=grid")
    T.check(string.format("w project at %g, item at 171: %s", c[1], c[2] and "warning" or "no warning"), warned() == c[2], T.status())
    if c[2] then T.check(string.format("w project at %g: right numbers", c[1]), T.status():find(string.format("item plays at 171 BPM and the project at %d", c[1]), 1, true) ~= nil, T.status()) end
  end
  -- a map under a small part of the item does not make it fit
  local item = open({ markers = { { 0, 171 }, { 8, 120 } } }); T.set(item, b, d, 171); T.apply(item, "action=stretch;quantize=grid")
  T.check("w project at the item's tempo only for its first 8 s: warning", warned() and T.status():find("the project at 120", 1, true) ~= nil, T.status())
  -- an item on its own constant map is in place already, wherever its first beats are
  for name, start in pairs({ ["first beat late, its line before 0"] = { 0.014 }, ["slow start"] = { 1.1, 1.66, 2.7, 3.76, 4.8, 6.02, 6.96 }, ["first beat early"] = { 0.3 } }) do
    for _, pos in ipairs({ 0, 7.3 }) do
      local e, ed = {}, { start[1] }; for i, t in ipairs(start) do e[i] = t end
      local from = name == "first beat late, its line before 0" and 0.36 or name == "slow start" and 7.9 or 0.9
      for i = 0, 90 do e[#e + 1] = from + i * 0.5; if i % 4 == 3 then ed[#ed + 1] = e[#e] end end
      local own = T.open({ items = { { file = silent, pos = pos, len = 60 } } }); T.set(own, e, ed, 120)
      T.apply(own, "action=tempomap;tempomode=constant"); T.apply(own, "action=match;align=1")
      T.near("w " .. name .. ", item at " .. pos .. ": match with alignment leaves it in place", T.info(own).pos, pos, 0.001)
      T.near("w " .. name .. ", item at " .. pos .. ": rate", T.info(own).rate, 1, 1e-6)
    end
  end
  -- match goes by the tempo under most of the item
  item = open({ markers = { { 0, 171 }, { 8, 120 } } }); T.set(item, b, d, 171); T.apply(item, "action=match")
  T.near("w match to project: the tempo most of the item plays at", T.info(item).rate, 120 / 171, 1e-6)
  -- two beats
  item = open({}); T.set(item, { 0.5, 0.9 }, { 0.5 }, 150); T.apply(item, "action=tempomap;tempomode=beats"); T.apply(item, "action=stretch;quantize=grid")
  T.check("w item of two beats on its own map: no warning", not warned(), T.status())
end

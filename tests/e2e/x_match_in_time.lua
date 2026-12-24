-- (x) Match to Project on an item that is in time with the project already, always so on a
-- tempo map made from the item: nothing changes, no undo point, and the status says so.
-- RED on 497858a: on variable maps the rate changed by up to 2 % and Align moved the item.
-- Everything else is matched as before; on somebody else's variable map Align uses the
-- project's own bar lines. The start of the item is never cut.
local r = reaper
return function(T)
  local TEXT = "The item already follows the project grid - nothing to change"
  local silent = T.wav("quiet", {}, 90)
  -- bars of uneven length, a pickup of two beats, one bar of three
  local b, d, t = {}, {}, 0.35
  for bar = 0, 30 do
    local gap = 0.55 * (1 + 0.07 * math.sin(bar * 1.7))
    for i = bar == 0 and 2 or 1, bar == 12 and 3 or 4 do
      if i == 1 then d[#d + 1] = t end
      b[#b + 1] = t; t = t + gap * (i % 2 == 0 and 1.04 or 0.96)
    end
  end
  local steady, steady_d = T.beats(0.02, 0.5, 100, 4)     -- its bar lines begin close to 0
  local bpm = 60 / 0.55

  local function untouched(tag, item, spec)
    local before, undo = T.snapshot(), r.Undo_CanUndo2(0)
    local n = T.apply(item, spec)
    T.check(tag .. "returns 0, not an error", n == 0, tostring(n))
    T.check(tag .. "nothing changed", T.snapshot() == before)
    T.check(tag .. "no undo point", r.Undo_CanUndo2(0) == undo, tostring(r.Undo_CanUndo2(0)))
    T.check(tag .. "says so", T.status() == TEXT, T.status())
  end

  for _, v in ipairs({ { "at 0" }, { "at 7.3", pos = 7.3 }, { "trimmed", offs = 11.1, pos = 2 }, { "rate 0.9", rate = 0.9 }, { "rate 0.9, trimmed, at 5", rate = 0.9, offs = 6.2, pos = 5 } }) do
    for _, mode in ipairs({ "constant", "bars", "beats" }) do for align = 0, 1 do
      for name, m in pairs({ uneven = { b, d, bpm }, steady = { steady, steady_d, 120 } }) do
        local item = T.open({ tempo = 97, items = { { file = silent, pos = v.pos, offs = v.offs, rate = v.rate, len = 45 } } })
        T.set(item, m[1], m[2], m[3]); T.apply(item, "action=tempomap;tempomode=" .. mode)
        untouched(string.format("x %s item %s, own map %s, align %d: ", name, v[1], mode, align), item, "action=match;align=" .. align)
      end
    end end
  end
  -- another take of the song, a few ms off, on the first one's map
  do
    local item = T.open({ items = { { file = silent, len = 80 } } })
    T.set(item, b, d, bpm); T.apply(item, "action=tempomap;tempomode=bars")
    local b2, d2, on = {}, {}, {}; for _, x in ipairs(d) do on[x] = true end
    for i, x in ipairs(b) do b2[i] = x + 0.012 * math.sin(i * 2.1); if on[x] then d2[#d2 + 1] = b2[i] end end
    T.set(item, b2, d2, bpm * 1.004)
    untouched("x other take on the same map: ", item, "action=match;align=1")
  end

  -- the normal use still works: { project, item, first downbeat, position, length }
  for _, c in ipairs({ { 120, 100, 0.5, 4, 30 }, { 100, 99, 0, 0, 2.3 }, { 100, 98, 0, 2.4, 4.8 }, { 151.6637, 155.0008, 0, 0, 6.2 }, { 170.33, 170.99, 0, 1.409029, 2.8 }, { 120, 120, 0.02, 4, 30 }, { 120, 119.9, 0, 0, 40 }, { 120, 120, 0.5, 0, 30 } }) do
    local project, own, first, pos, len = table.unpack(c)
    local e, ed = T.beats(first, 60 / own, math.floor((len - first) * own / 60), 4)
    local item = T.open({ tempo = project, items = { { file = silent, pos = pos, len = len } } })
    T.set(item, e, ed, own); T.apply(item, "action=match;align=1")
    local tag = string.format("x item at %g BPM, project %g, %d beats: ", own, project, #e)
    T.near(tag .. "rate", T.info(item).rate, project / own, 1e-6)
    T.near(tag .. "downbeats on bar lines", T.max_dev(ed, function(x) return T.bar_distance(T.heard(item, x)) end), 0, 0.001)
  end
  -- a refusal still returns -1
  do
    local item = T.open({ items = { { file = silent, len = 40 } } }); T.set(item, steady, steady_d, 120)
    r.SetMediaItemInfo_Value(item, "C_LOCK", 1)
    T.check("x locked item: -1", T.apply(item, "action=match") == -1, T.status())
  end
  -- a typed target is always applied
  do
    local item = T.open({ items = { { file = silent, len = 40 } } }); T.set(item, steady, steady_d, 120)
    T.apply(item, "action=match;target=60"); T.near("x typed target an octave away: applied", T.info(item).rate, 0.5, 1e-6)
  end

  -- somebody else's variable map: the first downbeat goes to the bar line nearest to it
  for _, pos in ipairs({ 6, 20.7 }) do
    local other = T.open({ items = { { file = silent, len = 80 } } })
    T.set(other, b, d, bpm); T.apply(other, "action=tempomap;tempomode=bars")
    local e, ed = T.beats(0.4, 0.45, 50, 4)
    r.SetMediaItemInfo_Value(other, "D_POSITION", pos); r.SetMediaItemInfo_Value(other, "D_LENGTH", 23)
    T.set(other, e, ed, 60 / 0.45); T.apply(other, "action=match")
    local lands, bars = T.heard(other, ed[1]), {}
    for m = 0, 60 do bars[#bars + 1] = r.TimeMap2_beatsToTime(0, 0, m) end
    table.sort(bars, function(x, y) return math.abs(x - lands) < math.abs(y - lands) end)
    T.apply(other, "action=match;align=1")
    T.near("x on another item's map, at " .. pos .. ": first downbeat on the nearest bar line", T.heard(other, ed[1]), bars[1], 0.001)
  end

  -- start of the project: up to 30 ms are left, more goes to the next bar; nothing is cut
  for _, first in ipairs({ 0.02, 0.1 }) do
    for _, marked in ipairs({ false, true }) do
      local e, ed = T.beats(first, 0.6, 40, 4)
      local item = T.open({ items = { { file = silent, len = 24 } } }); T.set(item, e, ed, 100)
      if marked then T.apply(item, "action=stretch;quantize=off") end
      T.apply(item, "action=match;align=1")
      local x, tag = T.info(item), string.format("x first downbeat at %.2f%s: ", first, marked and ", with stretch markers" or "")
      T.near(tag .. "start of the item not cut", x.offs, 0, 1e-9)
      T.near(tag .. "length", x.len * x.rate, 24, 1e-6)
      T.near(tag .. "position", x.pos, first < 0.03 and 0 or 2 - first / 1.2, 1e-4)
    end
  end
end

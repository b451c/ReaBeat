-- (x) Match to Project on an item that is in time with the project already, always so on a
-- tempo map made from the item: nothing changes, no undo point, and the status says so.
-- RED on 497858a: on variable maps the rate changed by up to 2 % and Align moved the item.
-- Everything else is matched as before; on somebody else's variable map Align uses the
-- project's own bar lines. The start of the item is never cut.
local r = reaper
return function(T)
  local TEXT = "The item already follows the project grid - nothing to change"
  local silent, long = T.wav("quiet", {}, 90), T.wav("quiet3", {}, 190)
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

  -- A piece that speeds up fits no grid: its first downbeat goes to a bar line. RED in 2.1.5: the
  -- middle of the item did, the first downbeat was up to 0.3 s beside it and the status silent
  for _, c in ipairs({ { 114, 122, 33, 3 }, { 114, 122, 33, 0 }, { 122, 114, 49, 3 }, { 100, 120, 65, 7.3 }, { 114, 122, 33, 3, 0.02 } }) do
    local b4, d4, t4 = {}, {}, 1.0
    for i = 0, c[3] - 1 do
      b4[#b4 + 1] = t4; if i % 4 == 0 then d4[#d4 + 1] = t4 end
      t4 = t4 + 60 / (c[1] + (c[2] - c[1]) * i / (c[3] - 1))
    end
    local own = 60 * (c[3] - 1) / (b4[#b4] - b4[1])
    local tag = string.format("x %g to %g BPM, %d bars, at %g%s: ", c[1], c[2], c[3] // 4, c[4], c[5] and ", cut 20 ms behind the one" or "")
    local item = T.open({ tempo = 113, items = { { file = long, pos = c[4], offs = 1 + (c[5] or 0), len = b4[#b4] - 1 } } })
    T.set(item, b4, d4, own); T.apply(item, "action=match;align=1")
    T.near(tag .. "first downbeat on a bar line", T.bar_distance(T.heard(item, d4[1])), 0, 0.0005)
    T.check(tag .. "the status names the bar", T.status():find("first downbeat on bar %d") ~= nil, T.status())
    untouched(tag .. "again: ", item, "action=match;align=1")
  end
  -- A steady song with an intro that was read wrongly keeps the grid of its other beats, and the
  -- status says what happened
  do
    local b5, d5 = T.beats(1, 0.5, 120, 4)
    for i = 1, 12 do b5[i] = b5[i] - 0.09 end; for i = 1, 3 do d5[i] = d5[i] - 0.09 end
    local item = T.open({ tempo = 113, items = { { file = long, pos = 3, offs = 0.5, len = 61 } } })
    T.set(item, b5, d5, 120); T.apply(item, "action=match;align=1")
    T.near("x wrong intro: the other downbeats on bar lines", T.max_dev({ table.unpack(d5, 4) }, function(x) return T.bar_distance(T.heard(item, x)) end), 0, 0.0005)
    T.check("x wrong intro: the status says so", T.status():find("first downbeat 96 ms off the bar", 1, true) ~= nil, T.status())
    untouched("x wrong intro, again: ", item, "action=match;align=1")
  end

  -- Steady or not is decided by the recording: the same at every project tempo
  for _, tempo in ipairs({ 60, 75, 113, 170 }) do
    local b6, d6 = T.beats(1, 0.5, 120, 4)
    for i = 1, 120 do if i % 4 ~= 1 and i % 5 < 2 then b6[i] = b6[i] + 0.022 end end
    b6[1] = b6[1] + 0.05; d6[1] = b6[1]
    local item = T.open({ tempo = tempo, items = { { file = long, pos = 9, offs = 0.5, len = 61 } } })
    T.set(item, b6, d6, 120); T.apply(item, "action=match;align=1")
    -- At 60 the song of 120 BPM keeps its speed and is counted in half time: two of its bars fill one of the project
    local half = tempo == 60
    T.near("x loosely played, project at " .. tempo .. ": downbeats on bar lines", T.max_dev({ table.unpack(d6, 2) }, function(x)
      local t = T.heard(item, x); return half and math.min(T.bar_distance(t), T.bar_distance(t - 2)) or T.bar_distance(t) end), 0, 0.0005)
    if half then T.near("x not half as fast", T.info(item).rate, 1, 1e-6) end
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
  -- The status names the bar of the first downbeat, as the ruler does; only if it is on one
  local function bar_at(t)      -- counted by hand: bar lines up to t
    local n = 0
    while r.TimeMap2_beatsToTime(0, 0, n) < t + 0.001 do n = n + 1 end
    return n
  end
  local function says(tag, bar, beside)
    local text = T.status()
    local want = bar and ", first downbeat on bar " .. bar .. " of the project" or beside and ", first downbeat " .. beside .. " ms off the bar" or ""
    T.check(tag .. ": status ends with '" .. want .. "'", text:match("^Item now plays at [%d.]+ BPM %(rate [%d.]+x%)(.*)$") == want, text)
  end
  for _, c in ipairs({
    { "downbeat at 0.1", first = 0.1, bar = 2 }, { "downbeat at 0", first = 0, bar = 1 },
    { "downbeat at 0.01, stays beside bar 1", first = 0.01 }, { "downbeat at 0.03, stays beside bar 1", first = 0.03 },
    { "no Align", first = 0.1, spec = "action=match" }, { "no downbeats", first = 0.1, plain = true },
    { "in the middle of the project", first = 0.7, pos = 61.3, bar = 32 },
    { "typed target", first = 0.7, pos = 61.3, spec = "action=match;align=1;target=110", bar = 32 },
    { "measure offset 4", first = 0.1, measoffs = 4, bar = 6 }, { "measure offset -3", first = 0.1, measoffs = -3, bar = -1 },
    { "first downbeat 8 ms off its grid", first = 0.7, pos = 61.3, off = 0.008, bar = 32 },
    { "first downbeat 90 ms off its grid", first = 0.7, pos = 61.3, off = 0.09, beside = 75 },
  }) do
    local e, ed = T.beats(c.first, 0.6, 40, 4)
    if c.off then e[1] = e[1] + c.off; ed[1] = e[1] end
    local item = T.open({ measoffs = c.measoffs, items = { { file = silent, pos = c.pos, len = 24 } } })
    T.set(item, e, c.plain and {} or ed, 100)
    T.apply(item, c.spec or "action=match;align=1")
    says("x " .. c[1], c.bar, c.beside)
    if c.bar then T.check("x " .. c[1] .. ": it is there", bar_at(T.heard(item, ed[1] - (c.off or 0))) == c.bar - (c.measoffs or 0)) end
  end
  -- a typed target is always applied
  do
    local item = T.open({ items = { { file = silent, len = 40 } } }); T.set(item, steady, steady_d, 120)
    T.apply(item, "action=match;target=60"); T.near("x typed target an octave away: applied", T.info(item).rate, 0.5, 1e-6)
  end
  -- at another tempo than the project only one bar can be on a bar line: the first
  for _, target in ipairs({ 60, 97, 110, 131.5 }) do for _, pos in ipairs({ 0, 61.3 }) do
    local e, ed = T.beats(0.7, 0.6, 60, 4)
    local item = T.open({ items = { { file = silent, pos = pos, len = 37 } } }); T.set(item, e, ed, 100)
    T.apply(item, "action=match;align=1;target=" .. target)
    T.near(string.format("x typed target %g, item at %g: first downbeat on a bar line", target, pos), T.bar_distance(T.heard(item, ed[1])), 0, 0.001)
  end end
  -- so the first downbeat itself, where no grid of the item can stand in for it. RED on 73c66fa
  local songs = {}
  do  -- 3 minutes at 100 BPM; the tempo rises by 1 %, or the first downbeat is a beat early
    local e, ed, t = {}, {}, 0.7
    for i = 0, 299 do e[#e + 1] = t; if i % 4 == 0 then ed[#ed + 1] = t end; t = t + 0.6 * (1 - 0.01 * i / 300) end
    songs[#songs + 1] = { "tempo drifts", e, ed }
    songs[#songs + 1] = { "tempo drifts, bar 1 at 0.01", {}, {}, stays = true }
    for i, v in ipairs(e) do songs[2][2][i] = v - 0.69 end
    for i, v in ipairs(ed) do songs[2][3][i] = v - 0.69 end
    local o, od = T.beats(0.7, 0.6, 300, 4, 3); table.insert(od, 1, o[3])
    songs[#songs + 1] = { "first downbeat in another bar phase", o, od }
  end
  for _, s in ipairs(songs) do for _, pos in ipairs({ 0, 7.3 }) do
    local item = T.open({ items = { { file = long, pos = pos, len = 185 } } }); T.set(item, s[2], s[3], 100)
    T.apply(item, "action=match;align=1;target=105")
    local tag, at = string.format("x typed target, %s, item at %g", s[1], pos), T.heard(item, s[3][1])
    if s.stays and pos == 0 then
      T.near(tag .. ": left at 0", T.info(item).pos, 0, 1e-9); says(tag)
    else
      T.near(tag .. ": first downbeat on a bar line", T.bar_distance(at), 0, 0.001); says(tag, bar_at(at))
    end
    T.near(tag .. ": start not cut", T.info(item).offs, 0, 1e-9)
  end end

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
    says("x on another item's map, at " .. pos, bar_at(bars[1]))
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

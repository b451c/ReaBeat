-- (j) Quantize modes, Match Tempo and refusals.
-- RED on v2.0.3: irregular bars dragged beats by a fraction of a beat (M7), project grid lines
-- interpolated linearly inside a bar (M12), last downbeat not on the grid (m1), "Downbeats only"
-- filled every beat (m2), 6/8 matched at 1.5x speed (M13), alignment lost near 0 (M11).
local r = reaper
return function(T)
  local b, d = T.beats(0.53, 0.6, 26, 4)
  local file = T.wav("quant", b, 17)
  local function open(o)
    o = o or {}
    local item = T.open({ tempo = o.tempo, items = { { file = o.file or file, pos = o.pos or 0, len = o.len or 17, extra = o.extra } } })
    T.set(item, o.b or b, o.d or d, o.bpm or 100, o.num, o.den)
    return item
  end
  local function worst_shift(item)
    local x = T.info(item)
    return T.max_dev(T.stretch(item), function(m) return m.pos + x.offs - m.src end)
  end

  -- steady beats with irregular downbeats: nothing has to move
  local odd = { b[1], b[5], b[8], b[15], b[19], b[23] }
  local item = open({ d = odd })
  T.check("j bars, irregular bars: every beat has a marker", T.apply(item, "action=stretch;quantize=bars") == #b)
  T.near("j bars, irregular bars: steady beats stay", worst_shift(item), 0, 0.001)

  -- grid made from the same hand-played beats: snapping must not move them
  local hb, hd = {}, {}
  for line in io.lines(T.dir .. "fixtures/hand_played_clicks.txt") do
    local v = tonumber(line); if v then hb[#hb + 1] = v + 1; if (#hb - 1) % 4 == 0 then hd[#hd + 1] = v + 1 end end
  end
  item = open({ b = hb, d = hb, bpm = 98.4, file = T.wav("hand1", hb, 25), len = 25 })
  T.set(item, hb, hd, 98.4); T.apply(item, "action=tempomap;tempomode=beats")
  T.set(item, hb, hb, 98.4) -- anchors on every beat: isolates the snapping itself
  T.apply(item, "action=stretch;quantize=grid")
  T.near("j project grid follows tempo changes inside a bar", worst_shift(item), 0, 0.001)

  -- 100 BPM material on a 100 BPM grid that starts elsewhere
  item = open({ tempo = 100 })
  local n = T.apply(item, "action=stretch;quantize=grid")
  T.check("j project grid: every beat has a marker", n == #b, n .. " of " .. #b)
  T.near("j project grid: all markers on beat lines, incl. the last bar", T.max_dev(T.stretch(item), function(m)
    local q = T.qn(T.info(item).pos + m.pos); return q - math.floor(q + 0.5) end), 0, 1e-4)
  for _, q in ipairs({ "bars", "grid" }) do
    item = open({ tempo = 100 })
    T.check("j downbeats only, " .. q .. ": one marker per downbeat", T.apply(item, "action=stretch;downbeatsOnly=1;quantize=" .. q) == #d)
  end

  -- match tempo
  item = open({ tempo = 90, num = 6, den = 8, bpm = 60 })
  T.apply(item, "action=match")
  T.near("j match: 6/8 at dotted quarter = 60 fits a 90 BPM project", T.info(item).rate, 1.0, 1e-6)
  item = open({ tempo = 100 })
  T.apply(item, "action=match;align=1")
  T.near("j match: first downbeat on a bar line although it would start before 0", T.bar_distance(T.info(item).pos + d[1]), 0, 1e-5)
  item = open({ num = 6, den = 8, bpm = 60 })
  T.apply(item, "action=setsession")
  T.near("j set session: 6/8 in quarters", (r.GetProjectTimeSignature2(0)), 90, 1e-6)

  -- refusals leave the project alone and say why
  item = open({ extra = "LOCK 1" })
  local before = T.snapshot()
  T.check("j locked item refused", T.apply(item, "action=stretch;quantize=off") < 0 and T.status():find("locked") and T.snapshot() == before)
  item = open(); r.SetMediaItemSelected(item, true); r.Main_OnCommand(41051, 0) -- toggle take reverse
  T.set(item, b, d, 100); before = T.snapshot()
  T.check("j reversed item refused", T.apply(item, "action=tempomap") < 0 and T.status():find("Reversed") and T.snapshot() == before, T.status())
  item = open({ b = { 100, 100.6, 101.2 }, d = { 100 } }); before = T.snapshot()
  T.check("j no beats inside the item: nothing deleted", T.apply(item, "action=tempomap;tempomode=beats") < 0 and T.snapshot() == before)
end

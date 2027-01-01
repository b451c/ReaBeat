-- (0) An item cut a few ms behind a bar line (by hand, or right at the attack): up to 30 ms of the
-- source that bar is the first one of the item, in every action, as if it was cut on the line.
-- RED in 2.1.5: the first bar was missing, tempo maps began with a bar of three beats.
local r = reaper
return function(T)
  local step, first = 0.6, 0.35
  local b, d = T.beats(first, step, 90, 4)
  local file = T.wav("one", b, 56)
  local one = d[4]                            -- the item starts here, or a little later
  local function open(ms, rate, pos, o)
    o = o or {}
    o.items = { { file = file, pos = pos, offs = one + ms / 1000, rate = rate, len = (o.src or 20) / rate } }
    local item = T.open(o)
    T.set(item, b, d, 100)
    return item
  end
  local function inside(list, from, to)       -- source times
    local out = {}
    for _, t in ipairs(list) do if t >= from and t <= to then out[#out + 1] = t end end
    return out
  end
  local late = 0                              -- largest distance of a first downbeat
  for _, rate in ipairs({ 1, 0.5, 1.6 }) do for _, pos in ipairs({ 0, 6, 9.3 }) do
    for _, ms in ipairs({ 0, 1, 5, 10, 20, 29, 35, 60 }) do
      local tag = string.format("0 %d ms, rate %g, at %g: ", ms, rate, pos)
      local from = ms < 30 and one - 1e-6 or one + 0.1
      local beats, downs = inside(b, from, one + ms / 1000 + 20), inside(d, from, one + ms / 1000 + 20)

      -- click track: the first note is the "one", at the start of the item
      local item = open(ms, rate, pos)
      local sounding = inside(beats, 0, one + ms / 1000 + 20 - 0.005 * rate)
      T.check(tag .. "click: number of beats", T.apply(item, "action=click") == #sounding, "want " .. #sounding)
      local tk = r.GetActiveTake(r.GetTrackMediaItem(r.GetTrack(0, 1), 0))
      local _, _, _, s, _, _, pitch = r.MIDI_GetNote(tk, 0)
      local at = r.MIDI_GetProjTimeFromPPQPos(tk, s)
      T.near(tag .. "click: the first note", at, pos + math.max(0, beats[1] - one - ms / 1000) / rate, 0.002)
      T.check(tag .. "click: it is a downbeat where it should be", (pitch == 76) == (ms < 30), tostring(pitch))

      -- tempo maps: every bar line of the song on one of the grid, no bar before them cut short
      for _, mode in ipairs({ "constant", "bars", "beats" }) do
        item = open(ms, rate, pos)
        T.check(tag .. mode .. " map: written", T.apply(item, "action=tempomap;tempomode=" .. mode) > 0)
        local rest = { table.unpack(downs, 2) }
        T.near(tag .. mode .. " map: bar lines", T.max_dev(rest, function(t) return T.bar_distance(T.heard(item, t)) end), 0, 0.0005)
        local q = T.qn(T.heard(item, beats[2]))
        T.near(tag .. mode .. " map: beats one quarter apart from the second one on",
          T.max_dev(beats, function(t, i) return i < 2 and 0 or T.qn(T.heard(item, t)) - q - (i - 2) end), 0, 0.002)   -- 1 ms is the same place
        if ms < 30 then
          local off = T.bar_distance(T.heard(item, downs[1]))
          late = math.max(late, off)
          T.check(tag .. mode .. " map: the first bar too", off <= ms / 1000 / rate + 1e-4, string.format("%.4f", off))
          local _, m1 = r.TimeMap2_timeToBeats(0, T.heard(item, downs[2]) - 0.02)
          local line = r.TimeMap2_beatsToTime(0, 0, m1)
          T.near(tag .. mode .. " map: the first bar starts with the item", line, pos, ms / 1000 / rate + 0.0005)
          if pos ~= 9.3 then T.near(tag .. mode .. " map: the bar line at the item stays", T.bar_distance(pos), 0, 1e-4) end
          local num = r.TimeMap_GetTimeSigAtTime(0, pos + 0.1)
          T.check(tag .. mode .. " map: the first bar has four beats", num == 4, tostring(num))
        end
        T.check(tag .. mode .. " map: applied again, Match finds it in place", T.apply(item, "action=match;align=1") == 0, T.status())
      end

      -- Match + Align and the project grid
      item = open(ms, rate, pos)
      T.apply(item, "action=match;align=1")
      T.near(tag .. "match: bar lines", T.max_dev(downs, function(t) return T.bar_distance(T.heard(item, t)) end), 0, 0.0005)
      T.check(tag .. "match: not before 0", T.info(item).pos >= 0)
      item = open(ms, rate, pos, { tempo = 100 * rate * 1.02 })
      local n = T.apply(item, "action=stretch;quantize=grid")
      T.check(tag .. "project grid: number of beats", n == #beats, n .. ", want " .. #beats)
      T.near(tag .. "project grid: bar lines", T.max_dev(downs, function(t) return T.bar_distance(T.heard(item, t)) end), 0, 0.0005)
      item = open(ms, rate, pos)
      n = T.apply(item, "action=stretch;quantize=off")
      T.check(tag .. "markers only: number of beats", n == #beats, n .. ", want " .. #beats)
      local x = T.info(item)
      T.near(tag .. "markers only: the audio stays", T.max_dev(T.stretch(item), function(m) return m.pos - (m.src - x.offs) end), 0, 1e-6)
    end
  end end
  T.log(string.format("      first downbeats at most %.1f ms off", late * 1000))

  -- Sync: both items cut behind their "one"
  for _, c in ipairs({ { 5, 20, 0 }, { 20, 0, 0 }, { 0, 29, 6 }, { 29, 12, 6 }, { 15, 15, 9.3 } }) do
    local tag = string.format("0 sync, %d and %d ms, at %g: ", c[1], c[2], c[3])
    local b2, d2 = T.beats(0.2, 0.5, 100, 4)
    local ref, item = T.open({ items = { { file = file, pos = c[3], offs = one + c[1] / 1000, len = 20 },
      { file = T.wav("slave", b2, 52), pos = 3, offs = d2[3] + c[2] / 1000, len = 20 } } })
    T.set(ref, b, d, 100); T.set(item, b2, d2, 120)
    T.check(tag .. "done", T.apply(item, "action=sync;ref=" .. T.guid(ref)) > 0, T.status())
    T.near(tag .. "the first bars coincide", T.heard(item, d2[3]), T.heard(ref, one), 0.0005)
    T.near(tag .. "so do all others", T.max_dev({ 1, 2, 3, 4, 5, 6 }, function(i) return T.heard(item, d2[3 + i]) - T.heard(ref, d[4 + i]) end), 0, 0.0005)
    T.near(tag .. "on bar lines", T.max_dev({ 0, 1, 2, 3, 4, 5, 6 }, function(i) return T.bar_distance(T.heard(ref, d[4 + i])) end), 0, 0.0005)
  end

  -- Two songs back to back, the second one cut behind its "one": each keeps its own grid
  for _, ms in ipairs({ 0, 5, 20, 29 }) do
    for _, mode in ipairs({ "constant", "bars", "beats" }) do
      local tag = string.format("0 second song %d ms, %s: ", ms, mode)
      local b2, d2 = T.beats(0.2, 0.47, 100, 4)
      local second, joint = T.wav("second", b2, 50), 5 * 2.4          -- five bars of the first one
      local a, c = T.open({ tempo = 97, items = { { file = file, offs = one, len = joint },
        { file = second, pos = joint, offs = d2[3] + ms / 1000, len = 20 } } })
      T.set(a, b, d, 100); T.set(c, b2, d2, 60 / 0.47)
      T.apply(a, "action=tempomap;tempomode=" .. mode)
      T.apply(c, "action=tempomap;tempomode=" .. mode)
      T.near(tag .. "the first one", T.max_dev({ 0, 1, 2, 3, 4, 5 }, function(i) return T.bar_distance(T.heard(a, d[4 + i])) end), 0, 0.0005)
      T.near(tag .. "the second one", T.max_dev({ 1, 2, 3, 4, 5, 6 }, function(i) return T.bar_distance(T.heard(c, d2[3 + i])) end), 0, 0.0005)
      local _, m1 = r.TimeMap2_timeToBeats(0, T.heard(c, d2[4]) - 0.02)
      local _, m0 = r.TimeMap2_timeToBeats(0, T.heard(a, d[8]) - 0.02)
      T.check(tag .. "no bar too many at the joint", m1 - m0 == 2, tostring(m1 - m0))
    end
  end

  -- A short item right behind a tempo change: the beat before it does not bring the old tempo along
  for _, tempo in ipairs({ 80, 130 }) do
    local item = open(20, 1, 6, { src = 1.3, tempo = tempo, markers = { { 0, tempo }, { 6, 110 } } })
    T.apply(item, "action=match")
    T.near("0 behind a change from " .. tempo .. " BPM: the tempo at the item", T.info(item).rate, 1.1, 1e-4)
  end
end

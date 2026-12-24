-- (u) Found on 53 real songs. (1) Two short gaps made Project grid count every later beat twice.
-- (2) A run at another tempo moved the audio behind it by up to 39 s in Project grid and Sync.
-- (3) A constant grid hung on the first downbeat, so one early beat put a whole steady song beside
-- it. (4) With a BPM shown at half or twice the beat rate, bars had the wrong length.
-- RED on f5eda26.
local r = reaper
return function(T)
  local function build(gaps, t0, per)
    local b, d, t = { t0 }, { t0 }, t0
    for i, g in ipairs(gaps) do t = t + g; b[#b + 1] = t; if i % (per or 4) == 0 then d[#d + 1] = t end end
    return b, d
  end
  local function gaps(...)
    local o = {}
    for _, part in ipairs({ ... }) do for _ = 1, part[2] do o[#o + 1] = part[1] end end
    return o
  end
  local silent = T.wav("quiet", {}, 330)
  local function open(o, len, pos) o.items = { { file = silent, pos = pos or 0, len = len } }; return T.open(o) end
  -- rate of the audio between two source times
  local function rate(item, a, z) return (z - a) / (T.heard(item, z) - T.heard(item, a)) * 1 end
  local function off_beat(t, beat) local q = T.qn(t) / (beat or 1); return math.abs(q - math.floor(q + 0.5)) end

  -- (1) a counting reference cannot walk away, whatever the short or long gaps
  for name, odd in pairs({ ["0.42 0.32"] = { { 0.42, 1 }, { 0.32, 1 } }, ["0.85 1.15"] = { { 0.85, 1 }, { 1.15, 1 } },
      ["0.5 0.43 0.37 0.32"] = { { 0.5, 1 }, { 0.43, 1 }, { 0.37, 1 }, { 0.32, 1 } }, ["0.7 0.8 0.95 1.1"] = { { 0.7, 1 }, { 0.8, 1 }, { 0.95, 1 }, { 1.1, 1 } } }) do
    local g = gaps({ 0.6, 20 }, table.unpack(odd)); for _ = 1, 60 do g[#g + 1] = 0.6 end
    local b, d = build(g, 0.5)
    for _, q in ipairs({ "grid", "straight" }) do
      local item = open({ tempo = 100 }, 70); T.set(item, b, d, 100); T.apply(item, "action=stretch;quantize=" .. q)
      T.near("u gaps " .. name .. ", " .. q .. ": later beats keep their speed", rate(item, b[#b - 50], b[#b]), 1, 0.001)
      T.near("u gaps " .. name .. ", " .. q .. ": nothing moves by a beat", T.max_dev(b, function(t) return T.heard(item, t) - t - (T.heard(item, b[1]) - b[1]) end), 0, 0.6)
    end
  end
  -- slow drift is followed beat by beat: 100 -> 118 -> 90 BPM, with missing beats
  do
    local g = {}
    for i = 1, 160 do local bpm = i < 80 and 100 + i * 0.225 or 118 - (i - 80) * 0.35; g[i] = 60 / bpm * (i % 23 == 0 and 2 or 1) end
    local b, d = build(g, 0.5, 4); local n, place = 0, { 0 }
    for i = 1, #g do n = n + (i % 23 == 0 and 2 or 1); place[i + 1] = n end
    local item = open({ tempo = 104 }, b[#b] + 1); T.set(item, b, { b[1] }, 104); T.apply(item, "action=stretch;quantize=grid")
    local q0 = T.qn(T.heard(item, b[1]))
    T.near("u drift 100-118-90 BPM: beat n on grid beat n", T.max_dev(b, function(t, i) return T.qn(T.heard(item, t)) - q0 - place[i] end), 0, 0.001)
  end

  -- (2) runs at another tempo in Project grid: speed kept, on the grid behind it
  for _, step in ipairs({ 0.4, 0.45, 0.8571, 0.92 }) do
    local b, d = build(gaps({ 0.6, 40 }, { step, 41 }, { 0.6, 60 }), 0.5)
    local tag = string.format("u run of %.4f s beats, ", step)
    local first, last, len = b[42], b[82], b[#b] + 1
    for _, tempo in ipairs({ 100, 108 }) do
      local item = open({ tempo = tempo }, len); T.set(item, b, d, 100); T.apply(item, "action=stretch;quantize=grid")
      -- up to 1.5 beats are spent on bringing the bars behind it back onto bar lines
      T.near(tag .. tempo .. " BPM project: the run keeps the speed of the item", rate(item, first, last) * 100 / tempo, 1, 1.5 / (T.qn(T.heard(item, last)) - T.qn(T.heard(item, first))))
      T.near(tag .. tempo .. " BPM project: beats behind it on the grid", T.max_dev(b, function(t, i) return i > 82 and off_beat(T.heard(item, t)) or 0 end), 0, 0.001)
    end
    -- the grid made from the item itself: nothing moves
    for _, mode in ipairs({ "beats", "bars" }) do
      local item = open({}, len); T.set(item, b, d, 100); T.apply(item, "action=tempomap;tempomode=" .. mode); T.apply(item, "action=stretch;quantize=grid")
      T.near(tag .. "on its own map by " .. mode .. ": nothing moves", T.max_dev(b, function(t) return T.heard(item, t) - t end), 0, mode == "beats" and 0.001 or 0.32)
    end
    -- Sync: the run in the reference, in the slave, and both items in step behind it
    local s, sd = build(gaps({ 0.5, 200 }), 0.3)
    for _, where in ipairs({ "reference", "slave" }) do
      local one, two = T.open({ items = { { file = silent, len = len }, { file = silent, pos = 3, len = 90 } } })
      T.set(one, b, d, 100); T.set(two, s, sd, 120)
      local ref, slave = one, two; if where == "slave" then ref, slave = two, one end
      T.apply(slave, "action=sync;ref=" .. T.guid(ref))
      local bpm = where == "reference" and 100 or 120
      T.near(tag .. "sync, in the " .. where .. ": first downbeats together", T.heard(one, b[1]) - T.heard(two, s[1]), 0, 0.001)
      T.near(tag .. "sync, in the " .. where .. ": the run keeps its speed", (last - first) / (T.heard(one, last) - T.heard(one, first)), bpm / 100, 0.02 * bpm / 100)
      T.near(tag .. "sync, in the " .. where .. ": in step behind it", T.max_dev(b, function(t, i) return i > 82 and off_beat(T.heard(one, t)) or 0 end), 0, 0.001)
      T.near(tag .. "sync, in the " .. where .. ": the other item everywhere on the grid", T.max_dev(s, function(t) return off_beat(T.heard(two, t)) end), 0, 0.001)
    end
  end

  -- (3) first beats 70, 50, 30, 10 ms early (late): the grid is where the other beats are
  for _, sign in ipairs({ -1, 1 }) do
    local tag = sign < 0 and "u first beats early, " or "u first beats late, "
    local b, d = T.beats(2, 0.6, 80, 4)
    for i, e in ipairs({ 0.07, 0.05, 0.03, 0.01 }) do b[i] = b[i] + sign * e end
    d[1] = b[1]
    local function rest(fn) return T.max_dev(b, function(t, i) return i > 4 and fn(t, i) or 0 end) end
    local item = open({}, 51); T.set(item, b, d, 100); T.apply(item, "action=tempomap;tempomode=constant")
    T.near(tag .. "constant map: downbeats on bar lines", T.max_dev(d, function(t, i) return i > 1 and T.bar_distance(t) or 0 end), 0, 0.002)
    T.near(tag .. "constant map: beats on the grid", rest(function(t) return off_beat(t) * 0.6 end), 0, 0.002)
    item = open({}, 51); T.set(item, b, d, 100); T.apply(item, "action=stretch;quantize=straight")
    T.near(tag .. "straight: the other beats stay", rest(function(t) return T.heard(item, t) - t end), 0, 0.002)
    T.near(tag .. "straight: the first beat moves onto the grid", T.heard(item, b[1]), 2, 0.002)
    item = open({}, 51); T.set(item, b, d, 100); T.apply(item, "action=stretch;quantize=bars")
    T.near(tag .. "bars: no other bar moves", T.max_dev(b, function(t, i) return i > 4 and T.heard(item, t) - t or 0 end), 0, 0.001)
    item = open({}, 51); T.set(item, b, d, 100); T.apply(item, "action=tempomap;tempomode=bars")
    T.near(tag .. "map by bars: every downbeat on a bar line", T.max_dev(d, T.bar_distance), 0, 0.001)
    T.near(tag .. "map by bars: only the first bar has another tempo", T.max_dev(d, function(t, i) return i > 1 and i < #d and T.grid(t + 1).bpm - 100 or 0 end), 0, 0.01)
    item = open({ tempo = 100 }, 51); T.set(item, b, d, 100); T.apply(item, "action=match;align=1")
    T.near(tag .. "match: beats on the project grid", rest(function(t) return off_beat(T.heard(item, t)) * 0.6 end), 0, 0.002)
    local one, two = T.open({ items = { { file = silent, len = 51 }, { file = silent, pos = 1, len = 51 } } })
    T.set(one, b, d, 100); local s, sd = T.beats(1, 0.5, 80, 4); T.set(two, s, sd, 120)
    T.apply(two, "action=sync;ref=" .. T.guid(one))
    T.near(tag .. "sync: the reference stays in place", rest(function(t) return T.heard(one, t) - t end), 0, 0.002)
  end
  -- the first downbeat is the odd one out: bars go by the others
  do
    local b = T.beats(1, 0.6, 81, 4); local d = { b[1] }; for i = 4, 81, 4 do d[#d + 1] = b[i] end
    local item = open({ tempo = 100 }, 52); T.set(item, b, d, 100); T.apply(item, "action=tempomap;tempomode=constant")
    T.near("u first downbeat wrong, constant map: the others on bar lines", T.max_dev(d, function(t, i) return i > 1 and T.bar_distance(t) or 0 end), 0, 0.001)
    T.apply(item, "action=stretch;quantize=grid")
    T.near("u first downbeat wrong, grid on that map: nothing moves", T.max_dev(b, function(t) return T.heard(item, t) - t end), 0, 0.001)
  end
  -- five minutes, steady, 8 ms of jitter, first beat 40 ms early: the exact BPM goes into the map
  do
    local bpm, b, d = 123.4567, {}, {}
    for i = 0, 610 do b[#b + 1] = 0.5 + i * 60 / bpm + 0.008 * math.sin(i * 2.4) + (i == 0 and -0.04 or 0); if i % 4 == 0 then d[#d + 1] = b[#b] end end
    local item = open({}, 300); T.set(item, b, d, bpm); T.apply(item, "action=tempomap;tempomode=constant")
    T.near("u 5 minutes: exact tempo written", T.grid(200).bpm, bpm, 1e-4)
    local on = 0; for _, t in ipairs(b) do if off_beat(t) * 60 / bpm <= 0.03 then on = on + 1 end end
    T.check("u 5 minutes: beats within 30 ms of the grid", on >= #b - 1, string.format("%.1f %%", 100 * on / #b))
  end

  -- (4) every downbeat on a bar line at the tempo written. { beats per bar, denominator, beat length
  -- in quarters at the item's tempo, factor, signature }
  for _, c in ipairs({ { 4, 4, 4, 0.5, "2/4" }, { 4, 4, 4, 2, "4/4" }, { 2, 4, 2, 2, "2/4" }, { 3, 4, 3, 2, "3/4" }, { 6, 8, 2, 2, "6/8" }, { 3, 4, 3, 0.5, "3/8" }, { 6, 4, 6, 0.5, "3/4" }, { 5, 4, 5, 0.5, "5/8" }, { 4, 4, 4, 0.25, "1/4" },
      { 6, 8, 2, 1, "6/8" }, { 9, 8, 3, 1, "9/8" }, { 12, 8, 4, 1, "12/8" }, { 6, 8, 2, 0.5, "3/8" }, { 12, 8, 4, 0.5, "6/8" }, { 4, 4, 4, 1, "4/4" }, { 3, 4, 3, 4 / 3, "4/4" } }) do
    local num, den, per, factor, sig = table.unpack(c)
    local b, d = T.beats(0.9, 0.5, 10 * per + 2, per, 1)
    for _, mode in ipairs({ "constant", "bars", "beats" }) do
      local tag = string.format("u %d/%d at %.4g times the BPM, map %s: ", num, den, factor, mode)
      local item = open({}, b[#b] + 1); T.set(item, b, d, 120, num, den); T.apply(item, "action=tempomap;tempomode=" .. mode .. string.format(";userBpm=%.6f", 120 * factor))
      T.near(tag .. "every downbeat on a bar line", T.max_dev(d, T.bar_distance), 0, 0.001)
      local at = T.grid(d[4] + 0.1)
      T.check(tag .. "tempo and signature", math.abs(at.bpm - 120 * factor * (den == 8 and 1.5 or 1)) < 0.01 and at.sig == sig, string.format("%.3f %s", at.bpm, at.sig))
      T.near(tag .. "beats on the grid", T.max_dev(b, function(t)
        local q = (T.qn(t) - T.qn(d[1])) / (factor * (den == 8 and 1.5 or 1)); return t > d[1] and q - math.floor(q + 0.5) or 0 end), 0, 0.001)
    end
    if factor ~= 4 / 3 then
      local tag = string.format("u %d/%d at %.4g times the BPM, ", num, den, factor)
      -- Sync: the reference shows that BPM
      local s, sd = T.beats(0.6, 0.45, 90, 4)
      local ref, slave = T.open({ items = { { file = silent, len = b[#b] + 1 }, { file = silent, pos = 2, len = 41 } } })
      T.set(ref, b, d, 120 * factor, num, den); T.set(slave, s, sd, 60 / 0.45 * factor)
      if T.apply(slave, "action=sync;ref=" .. T.guid(ref)) > 0 then
        T.near(tag .. "sync: the reference's downbeats on bar lines", T.max_dev(d, function(t) return T.bar_distance(T.heard(ref, t)) end), 0, 0.001)
      else T.check(tag .. "sync applied", false, T.status()) end
      -- the click track accents the detected downbeats, whatever BPM is shown
      local item = open({}, b[#b] + 1); T.set(item, b, d, 120, num, den); T.apply(item, string.format("action=click;userBpm=%.6f", 120 * factor))
      local take, wrong = r.GetActiveTake(r.GetTrackMediaItem(r.GetTrack(0, 1), 0)), 0
      for i = 1, #b do local _, _, _, _, _, _, pitch = r.MIDI_GetNote(take, i - 1); if (pitch == 76) ~= ((i - 2) % per == 0 and i > 1) then wrong = wrong + 1 end end
      T.check(tag .. "click: accents on the downbeats", wrong == 0, wrong .. " wrong")
    end
  end
  -- a real song whose BPM comes out of detection at twice the beat rate (8 of 53 did): the
  -- grid keeps its 4/4, two bars from downbeat to downbeat. Gaps between beats in ms.
  do
    local g = {
      788, 770, 759, 791, 771, 776, 776, 769, 761, 791, 762, 804, 763, 769, 769, 780, 779, 763, 778, 781, 770, 771, 779, 
      780, 761, 781, 776, 776, 766, 765, 776, 769, 792, 778, 773, 768, 787, 771, 743, 797, 779, 770, 772, 778, 780, 763, 
      779, 778, 779, 764, 766, 780, 781, 770, 769, 784, 776, 767, 762, 781, 782, 760, 781, 773, 782, 765, 779, 776, 769, 
      775, 779, 774, 775, 775, 776, 777, 732, 810, 764, 785, 772, 781, 769, 786, 767, 774, 766, 779, 779, 768, 773, 780, 
      780, 773, 774, 759, 793, 780, 762, 778, 779, 762, 779, 764, 793, 763, 764, 777, 781, 762, 777, 780, 781, 761, 780, 
      765, 790, 763, 779, 779, 770, 774, 771, 770, 777, 764, 781, 784, 771, 770, 789, 761, 780, 767, 784, 769, 779, 780, 
      770, 775, 776, 767, 772, 783, 761, 777, 780, 776, 779, 764, 780, 765, 784, 773, 766, 791, 770, 769, 769, 787, 769, 
      769, 766, 774, 784, 757, 787, 763, 780, 777, 775, 777, 771, 761, 794, 764, 780, 769, 771, 779, 773, 771, 783, 771, 
      770, 785, 766, 781, 769, 772, 779, 750, 795, 776, 775, 781, 774, 770, 778, 776, 783, 761, 767, 781, 772, 778, 767, 
      794, 762, 761, 780, 779, 772, 769, 779, 779, 780, 765, 779, 778, 777, 764, 776, 780, 779, 765, 776, 763, 779, 780, 
      760, 780, 780, 763, 777, 779, 779, 762, 780, 778, 773, 770, 780, 777, 780, 762, 778, 765, 779, 777, 766, 775, 779, 
      763, 779, 780, 779, 761, 779, 754 }
    local b, d, t = { 0.0 }, {}, 0.0
    for i, ms in ipairs(g) do t = t + ms / 1000; b[i + 1] = t end
    -- a downbeat on every fourth beat from beat 4, one bar of 2 before beat 122
    for i = 4, 120, 4 do d[#d + 1] = b[i] end
    for i = 122, #b, 4 do d[#d + 1] = b[i] end
    for _, mode in ipairs({ "constant", "bars", "beats" }) do
      local item = open({}, b[#b] + 1); T.set(item, b, d, 155.0008, 4, 4); T.apply(item, "action=tempomap;tempomode=" .. mode)
      local tag, other, on = "u song at twice its beat rate, map " .. mode .. ": ", {}, 0
      for _, x in ipairs(b) do local at = T.grid(x + 0.1); if x >= d[1] and at.sig ~= "4/4" then other[#other + 1] = at.sig end end
      T.check(tag .. "4/4 from the first downbeat on", #other == 0, #other .. " beats in " .. tostring(other[1]))
      for _, x in ipairs(d) do if T.bar_distance(x) <= 0.03 then on = on + 1 end end
      T.check(tag .. "downbeats on bar lines", on >= #d - (mode == "constant" and 1 or 0), on .. " of " .. #d)
      T.near(tag .. "tempo at twice the beat rate", T.grid(b[100] + 0.01).bpm, 155.0008, mode == "beats" and 8 or 2)
    end
  end
  -- a BPM that has nothing to do with the beats is written as asked, with a note
  do
    local b, d = T.beats(0.9, 0.5, 60, 4)
    local item = open({}, 32); T.set(item, b, d, 120); T.apply(item, "action=tempomap;tempomode=constant;userBpm=143")
    T.near("u unrelated BPM: written as typed", T.grid(5).bpm, 143, 0.001)
    T.check("u unrelated BPM: says so", T.status():find("do not fit") ~= nil, T.status())
    T.apply(item, "action=tempomap;tempomode=constant;userBpm=121")
    T.check("u nearly the item's BPM: no note", not T.status():find("do not fit"), T.status())
  end
end

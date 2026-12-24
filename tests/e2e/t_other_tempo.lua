-- (t) A stretch tapped in another tempo (double time, 3 against 2). The network does that for
-- whole 30 s blocks of ordinary songs. Straight, Project grid and Sync leave the beats of a run
-- at another tempo out: nothing is forced onto the grid, the run keeps its speed, and behind it
-- the count goes on at the nearest grid line. Project grid and Sync keep double and half time as
-- subdivisions of the beat. Bars keeps every downbeat. The tempo map and the click track follow
-- the beats as detected and never move audio.
-- RED without the fix: the audio behind a double-time block was moved by up to 30 s.
local r = reaper
return function(T)
  -- parts: { spacing, end time }; every 4th beat of a part is a downbeat
  local function song(parts)
    local b, d, t = {}, {}, 0.5
    for _, part in ipairs(parts) do
      local i = 0
      while t < part[2] - 0.001 do
        b[#b + 1] = t
        if i % 4 == 0 then d[#d + 1] = t end
        t = t + part[1]; i = i + 1
      end
    end
    return b, d
  end
  local function moved(item, list) return T.max_dev(list, function(t) return T.heard(item, t) - T.info(item).pos - t end) end
  local function part(list, from, to) local o = {} for _, t in ipairs(list) do if t > from and t < to then o[#o + 1] = t end end return o end

  for _, step in ipairs({ 0.3, 0.3003, 0.2997, 0.4, 0.8571 }) do
    local b, d = song({ { 0.6, 30.3 }, { step, 50.3 }, { 0.6, 90 } })
    local tag = string.format("t block of %.4f s beats: ", step)
    local item = T.open({ items = { { file = T.wav("level", b, 92), pos = 0, len = 92 } } })
    local before = step ~= 0.3 and T.render_onsets("t_block_before", 92)
    T.set(item, b, d, 100)
    T.check(tag .. "markers inserted", T.apply(item, "action=stretch;quantize=straight") >= 110)
    T.near(tag .. "no beat moved by more than half a beat", T.max_dev(T.stretch(item), function(m) return m.pos - m.src end), 0, 0.301)
    T.near(tag .. "neither did the beats inside the block", moved(item, b), 0, 0.301)
    T.near(tag .. "beats behind the block on the grid", T.max_dev(part(b, 51, 90), function(t)
      local n = (T.heard(item, t) - 0.5) / 0.6; return (n - math.floor(n + 0.5)) * 0.6 end), 0, 0.001)
    local inside, first, last = 0, T.heard(item, 32), T.heard(item, 48)
    inside = 16 / (last - first)
    T.check(tag .. "block keeps its speed (half a beat spread over 20 s)", math.abs(inside - 1) < 0.016, string.format("%.5f", inside))
    local worst = 0
    for t = 32, 46, 2 do worst = math.max(worst, math.abs(2 / (T.heard(item, t + 2) - T.heard(item, t)) - inside)) end
    T.near(tag .. "the same speed everywhere in the block", worst, 0, 1e-5)
    if before then
      -- What is heard: nothing is smeared across the ends of the block. Inside it REAPER's
      -- stretching lags behind by up to 11 ms (1 % over 20 s) until the next marker.
      local after = T.render_onsets("t_block_after", 92)
      local out, within = 0, 0
      for i, t in ipairs(before) do
        local e = math.abs((after[i] or 0) - T.heard(item, t))
        if t < 30.4 or t > 51 then out = math.max(out, e) else within = math.max(within, e) end
      end
      T.check(tag .. "same number of clicks heard", #after == #before, #after .. " of " .. #before)
      T.near(tag .. "rendered clicks around the block where the markers put them", out, 0, 0.002)
      T.near(tag .. "rendered clicks inside the block", within, 0, 0.015)
    end
  end

  -- a block that lasts whole beats changes nothing at all: 36 beats tapped 72, 54, 18 times
  for _, step in ipairs({ 0.3, 0.4, 1.2 }) do
    local b, d = song({ { 0.6, 29.3 }, { step, 50.9 }, { 0.6, 86.9 } })
    local tag = string.format("t whole-beat block of %.1f s beats, ", step)
    local function open(o)
      o.items = o.items or { { file = T.wav("whole", {}, 89), pos = o.pos or 0, len = 88 } }
      return T.open(o)
    end
    for _, spec in ipairs({ "straight", "straight;downbeatsOnly=1", "bars" }) do
      local item = open({}); T.set(item, b, d, 100); T.apply(item, "action=stretch;quantize=" .. spec)
      T.near(tag .. spec .. ": nothing moves", moved(item, b), 0, 0.001)
    end
    if step ~= 0.4 then
      -- 100 BPM project, the first downbeat on a bar line: conforming has nothing to do
      local item = open({ tempo = 100, pos = 1.9 }); T.set(item, b, d, 100); T.apply(item, "action=stretch;quantize=grid")
      T.near(tag .. "grid: nothing moves", moved(item, b), 0, 0.001)
      -- 104 BPM project: one even rate, no line counted twice
      item = open({ tempo = 104, pos = 1.9 }); T.set(item, b, d, 100); T.apply(item, "action=stretch;quantize=grid")
      local lo, hi = T.rates(item)
      T.check(tag .. "grid: one even rate", math.abs(lo - 100 / 104 * 1.0816) < 0.002 and hi - lo < 0.002, string.format("%.4f-%.4f", lo, hi))
      T.near(tag .. "grid: downbeats behind the block on bar lines", T.max_dev(part(d, 50, 90), function(t) return T.bar_distance(T.heard(item, t)) end), 0, 0.001)
      -- Sync: the block in the reference; the marker of the next song behind it survives
      local b2, d2 = T.beats(0.5, 0.5, 140, 4)
      local ref, slave = open({ markers = { { 0, 120 }, { 95, 77 } }, items = { { file = T.wav("wr", {}, 89), len = 88 }, { file = T.wav("ws", {}, 72), pos = 1, len = 71 } } })
      T.set(ref, b, d, 100); T.set(slave, b2, d2, 120)
      T.apply(slave, "action=sync;ref=" .. T.guid(ref))
      T.near(tag .. "sync: reference stays in place", moved(ref, b), 0, 0.001)
      T.near(tag .. "sync: slave beats on the reference's", T.max_dev(b2, function(t, i) return T.heard(slave, t) - T.heard(ref, 0.5 + (i - 1) * 0.6) end), 0, 0.001)
      T.near(tag .. "sync: marker of the next song kept", T.grid(96).bpm, 77, 0.001)
    end
  end

  -- blocks that begin and end in the middle of a bar: 50 beats, block of 34 beats, 60 beats, with
  -- the downbeats where the song has them
  for _, step in ipairs({ 0.3, 0.4 }) do
    local b, d = {}, {}
    for i = 0, 49 do b[#b + 1] = 0.5 + i * 0.6 end
    for i = 0, math.floor(34 * 0.6 / step + 0.5) - 1 do b[#b + 1] = 30.5 + i * step end
    for i = 0, 59 do b[#b + 1] = 50.9 + i * 0.6 end
    for i = 0, 143, 4 do d[#d + 1] = 0.5 + i * 0.6 end
    local n, len = #b, 88
    local tag = string.format("t block of %.1f s beats from the middle of a bar, ", step)
    local file = T.wav("mid", {}, 89)
    local function open(o) o.items = { { file = file, pos = 1.9, len = len } }; local item = T.open(o); T.set(item, b, d, 100); return item end

    local item = open({}); T.apply(item, "action=stretch;quantize=bars")
    T.near(tag .. "bars: no downbeat moves", moved(item, d), 0, 0.001)
    T.near(tag .. "bars: nothing moves outside the two bars at the ends", math.max(moved(item, part(b, 0, 29.2)), moved(item, part(b, 32, 48.4)), moved(item, part(b, 51, 88))), 0, 0.001)

    if step == 0.4 then
      -- 34 beats tapped 51 times: the downbeats get markers, and nothing moves
      item = open({ tempo = 100 }); T.near(tag .. "grid: only downbeats have markers in the block", T.apply(item, "action=stretch;quantize=grid"), n - 40, 4)
      local shift = T.heard(item, b[1]) - 1.9 - b[1]
      T.near(tag .. "grid: the audio moves as one piece", T.max_dev(b, function(t) return T.heard(item, t) - 1.9 - t - shift end), 0, 0.001)
    end

    -- click track: a note for every detected beat at its time
    item = open({})
    local before = T.snapshot():gsub("tracks %d+", "")
    T.check(tag .. "click: one note per detected beat", T.apply(item, "action=click") == n)
    local take = r.GetActiveTake(r.GetTrackMediaItem(r.GetTrack(0, 1), 0))
    T.near(tag .. "click: notes on the beats", T.max_dev(b, function(t, i)
      local _, _, _, ppq = r.MIDI_GetNote(take, i - 1); return r.MIDI_GetProjTimeFromPPQPos(take, ppq) - 1.9 - t end), 0, 0.002)

    -- tempo map: the block gets its own tempo, the rest does not notice
    for _, mode in ipairs({ "beats", "bars", "constant" }) do
      item = open({ timebase = 1 }); local x = T.info(item)
      T.apply(item, "action=tempomap;tempomode=" .. mode)
      local y = T.info(item)
      T.check(tag .. mode .. ": audio not touched", x.pos == y.pos and x.len == y.len and x.rate == y.rate and #T.stretch(item) == 0)
      T.near(tag .. mode .. ": downbeats on bar lines", T.max_dev(d, function(t) return T.bar_distance(1.9 + t) end), 0, 0.001)
      T.near(tag .. mode .. ": tempo before", T.grid(1.9 + 20).bpm, 100, 0.01)
      T.near(tag .. mode .. ": tempo in the block", T.grid(1.9 + 40).bpm, mode == "constant" and 100 or 60 / step, 0.01)
      T.near(tag .. mode .. ": tempo behind", T.grid(1.9 + 70).bpm, 100, 0.01)
    end
  end
end

-- (2) MIDI when the grid changes: parts on the old grid go to the new one, parts played along with the
-- recording keep their time, whatever the project timebase is.
-- RED on 2.1.8: played notes ended 1.3 s early in a project on Beats and on Time, and one item per bar
-- was 1.4 s beside the recording on Time.
local r = reaper
return function(T)
  local N = 32
  local b, d, t = {}, {}, 2.0
  for i = 0, N - 1 do
    b[#b + 1] = t; if i % 4 == 0 then d[#d + 1] = t end
    t = t + 60 / (115 + 45 * i / (N - 1))
  end
  local dur = t + 1
  local file = T.wav("mi", b, dur)
  math.randomseed(7)
  local function jit(ms) return (math.random() * 2 - 1) * ms / 1000 end
  local function beat_time(x)
    local i = math.floor(x); local a = b[i + 1]
    return a + (x - i) * ((b[i + 2] or 2 * a - b[i]) - a)
  end
  local grid, human, swing, played, chords = {}, {}, {}, {}, {}
  for i = 0, N - 1 do
    grid[#grid + 1] = 2 + i * 0.5; human[#human + 1] = 2 + i * 0.5 + jit(18)
    swing[#swing + 1] = 2 + i * 0.5; swing[#swing + 1] = 2 + (i + 0.64) * 0.5
  end
  for i = 0, 2 * N - 3 do played[#played + 1] = beat_time(i / 2) + jit(15) end
  for i = 0, N / 4 - 1 do for k = 0, 2 do chords[#chords + 1] = beat_time(4 * i) + 0.02 + k * 0.006 end end
  local bars, cuts = {}, {}
  for k = 0, 7 do
    bars[#bars + 1] = { 2 + 2 * k, 4 + 2 * k }
    cuts[#cuts + 1] = { beat_time(4 * k) - 0.05, k < 7 and beat_time(4 * k + 4) - 0.05 or dur }
  end
  local kinds = {
    { "grid, one item", grid, { { 0, 18 } }, "grid" }, { "grid, one item per bar", grid, bars, "grid" },
    { "grid, humanized", human, { { 1.9, 18.1 } }, "grid" }, { "grid, swing", swing, { { 2, 18 } }, "grid" },
    { "played, from 0", played, { { 0, dur } }, "keep" }, { "played, from its first note", played, { { 1.95, dur } }, "keep" },
    { "played, in 8 pieces", played, cuts, "keep" }, { "played, one chord a bar", chords, { { 1.9, dur } }, "keep" } }

  local function add(kind)
    local n = r.CountTracks(0); r.InsertTrackAtIndex(n, false)
    local set = { items = {}, track = r.GetTrack(0, n) }
    for _, c in ipairs(kind[3]) do
      local it = r.CreateNewMIDIItemInProj(set.track, c[1], c[2], false); local tk = r.GetActiveTake(it)
      for _, x in ipairs(kind[2]) do if x >= c[1] - 1e-6 and x < c[2] - 1e-6 then
        local s = r.MIDI_GetPPQPosFromProjTime(tk, x); r.MIDI_InsertNote(tk, false, false, s, s + 60, 0, 60, 100, true)
      end end
      local s = r.MIDI_GetPPQPosFromProjTime(tk, (c[1] + c[2]) / 2)
      r.MIDI_InsertCC(tk, false, false, s, 0xB0, 0, 1, 77); r.MIDI_InsertTextSysexEvt(tk, false, false, s, 1, "word")
      r.MIDI_Sort(tk); set.items[#set.items + 1] = it
    end
    return set
  end
  local function read(set)
    local o = { notes = {}, other = {}, ends = {}, edges = {} }
    for _, it in ipairs(set.items) do
      local tk = r.GetActiveTake(it); local _, notes = r.MIDI_CountEvts(tk)
      for i = 0, notes - 1 do local _, _, _, s, e = r.MIDI_GetNote(tk, i)
        o.notes[#o.notes + 1] = r.MIDI_GetProjTimeFromPPQPos(tk, s); o.ends[#o.ends + 1] = r.MIDI_GetProjTimeFromPPQPos(tk, e) end
      local _, _, _, cc = r.MIDI_GetCC(tk, 0); local _, _, _, tx = r.MIDI_GetTextSysexEvt(tk, 0)
      o.other[#o.other + 1] = r.MIDI_GetProjTimeFromPPQPos(tk, cc); o.other[#o.other + 1] = r.MIDI_GetProjTimeFromPPQPos(tk, tx)
      local p = r.GetMediaItemInfo_Value(it, "D_POSITION")
      o.edges[#o.edges + 1] = p; o.edges[#o.edges + 1] = p + r.GetMediaItemInfo_Value(it, "D_LENGTH")
    end
    return o
  end
  local function worst(a, c) local w = 0; for i = 1, math.max(#a, #c) do w = math.max(w, math.abs((a[i] or 1e9) - (c[i] or -1e9))) end; return w end
  local function open(tb) local item = T.open({ tempo = 120, timebase = tb, items = { { file = file, len = dur } } }); T.set(item, b, d, 137); return item end

  for _, tb in ipairs({ 1, 0 }) do for _, mode in ipairs({ "beats", "bars" }) do
    local item, sets, before = open(tb), {}, {}
    for i, k in ipairs(kinds) do sets[i] = add(k); before[i] = read(sets[i]) end
    local tag = string.format("2 project on %s, %s: ", tb == 1 and "Beats" or "Time", mode)
    T.apply(item, "action=tempomap;tempomode=" .. mode)
    T.check(tag .. "status counts them", T.status():find("MIDI: 11 items on the new grid, 11 items as played", 1, true) ~= nil, T.status())
    for i, k in ipairs(kinds) do
      local now, was = read(sets[i]), before[i]
      if k[4] == "keep" then
        T.near(tag .. k[1] .. ", notes stay", worst(now.notes, was.notes), 0, 0.001)
        T.near(tag .. k[1] .. ", their ends, controllers and text", math.max(worst(now.ends, was.ends), worst(now.other, was.other)), 0, 0.001)
        T.near(tag .. k[1] .. ", item edges", worst(now.edges, was.edges), 0, 0.001)
      else
        -- the same places in the beats: 120 BPM from 2 s on is beat 0 of the recording
        local want = {}; for j, x in ipairs(was.notes) do want[j] = mode == "beats" and beat_time((x - 2) * 2) or false end
        local w, inside = 0, true
        for j, x in ipairs(now.notes) do
          local target = want[j] or beat_time((was.notes[j] - 2) * 2)
          w = math.max(w, math.abs(x - target))
        end
        T.near(tag .. k[1] .. ", on the beats of the recording", w, 0, mode == "beats" and 0.004 or 0.020)
      end
    end
  end end

  -- what the user asks for wins over what the notes say, and a timebase of its own over both
  local item = open(1); local g, p = add(kinds[1]), add(kinds[5]); local g0, p0 = read(g), read(p)
  r.Undo_OnStateChange("items")
  T.apply(item, "action=tempomap;tempomode=beats;midi=grid")
  T.check("2 all follow the grid", worst(read(p).notes, p0.notes) > 1 and worst(read(g).notes, g0.notes) > 1, T.status())
  r.Undo_DoUndo2(0)
  T.near("2 one undo brings the notes back", math.max(worst(read({ items = { r.GetMediaItem(0, 1) } }).notes, g0.notes), worst(read({ items = { r.GetMediaItem(0, 2) } }).notes, p0.notes)), 0, 0.001)
  item = open(1); g, p = add(kinds[2]), add(kinds[5]); g0, p0 = read(g), read(p)
  T.apply(item, "action=tempomap;tempomode=beats;midi=keep")
  T.near("2 all stay as played", math.max(worst(read(g).notes, g0.notes), worst(read(p).notes, p0.notes)), 0, 0.001)
  item = open(1); g, p = add(kinds[1]), add(kinds[5]); g0, p0 = read(g), read(p)
  r.SetMediaTrackInfo_Value(g.track, "C_BEATATTACHMODE", 0); r.SetMediaTrackInfo_Value(p.track, "C_BEATATTACHMODE", 1)
  T.apply(item, "action=tempomap;tempomode=beats")
  T.near("2 track on Time stays", worst(read(g).notes, g0.notes), 0, 0.001)
  T.check("2 track on Beats follows", worst(read(p).notes, p0.notes) > 1)

  -- a trimmed and a faster item, two takes
  item = open(1); p = add(kinds[5]); local it = p.items[1]
  local right = r.SplitMediaItem(it, beat_time(9) - 0.1); p.items = { it, right }; p0 = read(p)
  T.apply(item, "action=tempomap;tempomode=beats")
  local all, was = read(p), p0
  T.near("2 split item, every note stays", worst(all.notes, was.notes), 0, 0.001)
  T.near("2 split item, edges stay", worst(all.edges, was.edges), 0, 0.001)

  -- automation of a track with only such MIDI goes along, that of a played part stays
  for _, which in ipairs({ 1, 5 }) do
    item = open(0); local s = add(kinds[which])
    r.SetOnlyTrackSelected(s.track); r.Main_OnCommand(40406, 0)
    local env = r.GetTrackEnvelopeByName(s.track, "Volume"); r.InsertEnvelopePoint(env, 12, 0.5, 0, 0, false, true); r.Envelope_SortPoints(env)
    T.apply(item, "action=tempomap;tempomode=beats")
    T.near("2 automation with " .. kinds[which][1], select(2, r.GetEnvelopePoint(env, r.CountEnvelopePoints(env) - 1)), which == 1 and beat_time(20) or 12, 0.003)
  end

  -- another song behind: its MIDI stays with its audio; a part that goes on without a gap goes along
  for _, tb in ipairs({ 1, 0 }) do
    local second = T.wav("mi2", {}, 10)
    item = T.open({ tempo = 120, timebase = tb, items = { { file = file, len = dur }, { file = second, pos = 40, len = 10 } } })
    T.set(item, b, d, 137)
    local first, long, later = {}, { { 2, 4 } }, { { 40, 44 } }
    for k = 1, 11 do long[#long + 1] = { 2 + 2 * k, 4 + 2 * k } end
    local many = {}; for i = 0, 47 do many[#many + 1] = 2 + i * 0.5 end
    first = add({ "", many, long }); local song2 = add({ "", { 40, 40.5, 41, 41.5, 42, 42.5, 43, 43.5 }, later }); local s0 = read(song2)
    T.apply(item, "action=tempomap;tempomode=beats")
    T.near("2 song behind, its MIDI, timebase " .. tb, worst(read(song2).notes, s0.notes), 0, 0.001)
    T.near("2 song behind, its item", worst(read(song2).edges, s0.edges), 0, 0.001)
    local e, gap = read(first).edges, 0
    for i = 3, #e, 2 do gap = math.max(gap, math.abs(e[i] - e[i - 1])) end
    T.near("2 a part that goes on has no gap, timebase " .. tb, gap, 0, 0.001)
  end

  -- project tempo and Sync
  for _, tb in ipairs({ 1, 0 }) do
    item = open(tb); g, p = add(kinds[2]), add(kinds[5]); g0, p0 = read(g), read(p)
    T.apply(item, "action=setsession")
    local want = {}; for i, x in ipairs(g0.notes) do want[i] = x * 120 / 137 end
    T.near("2 project tempo, grid part, timebase " .. tb, worst(read(g).notes, want), 0, 0.001)
    T.near("2 project tempo, played part, timebase " .. tb, worst(read(p).notes, p0.notes), 0, 0.001)
  end
  local other = T.wav("mi3", b, dur)
  local ref, slave = T.open({ tempo = 120, timebase = 1, items = { { file = file, len = dur }, { file = other, len = dur } } })
  T.set(ref, b, d, 137); T.set(slave, b, d, 137)
  local on_beat = {}; for i, x in ipairs(b) do on_beat[i] = x + 0.001 end
  p = add({ "", on_beat, { { 0, dur } } })
  T.apply(slave, "action=sync;ref=" .. T.guid(ref))
  local n, w = read(p).notes, 0
  for i, x in ipairs(n) do w = math.max(w, math.abs(x - T.heard(ref, b[i]))) end
  if w > 0.004 then for i, x in ipairs(n) do T.log(string.format("  %d was %.3f now %.3f audio %.3f", i, b[i], x, T.heard(ref, b[i]))) end end
  T.near("2 Sync: MIDI played with the reference stays with it", w, 0, 0.004)
end

-- (5) Items that are changed together, in the less simple cases: looped microphones, crossfaded pieces, programmed MIDI in
-- the same selection, shared MIDI, loops of other tempos, two kits in one selection, items that begin before the analysed one.
local r = reaper
return function(T)
  local function song(name, bpm, first, n, tail)
    local step = 60 / bpm; local b, d = T.beats(first, step, n, 4); local len = first + n * step + (tail or 0.5)
    return T.wav(name, b, len), b, d, len
  end
  local function says(tag, text, no) T.check("5 " .. tag .. ": the status says " .. (no and "nothing of it" or "so"), (T.status():find(text, 1, true) ~= nil) ~= (no == true), T.status()) end
  local function bars(item, d) return T.max_dev(d, function(x) return T.bar_distance(T.heard(item, x)) end) end
  local function grouping() if r.GetToggleCommandState(1156) ~= 1 then r.Main_OnCommand(1156, 0) end end
  local function group(id, ...) grouping(); for _, i in ipairs({ ... }) do r.SetMediaItemInfo_Value(i, "I_GROUPID", id) end end
  local function pick(...) for _, i in ipairs({ ... }) do r.SetMediaItemSelected(i, true) end end
  local function midi(times, from, to)
    r.InsertTrackAtIndex(r.CountTracks(0), false)
    local m = r.CreateNewMIDIItemInProj(r.GetTrack(0, r.CountTracks(0) - 1), from, to, false); local tk = r.GetActiveTake(m)
    for _, x in ipairs(times) do local q = r.MIDI_GetPPQPosFromProjTime(tk, x); r.MIDI_InsertNote(tk, false, false, q, q + 40, 0, 40, 99, true) end
    r.MIDI_Sort(tk); return m
  end
  local function notes(m)
    local tk, t = r.GetActiveTake(m), {}
    for i = 0, ({ r.MIDI_CountEvts(tk) })[2] - 1 do
      t[#t + 1] = r.MIDI_GetProjTimeFromPPQPos(tk, ({ r.MIDI_GetNote(tk, i) })[4])
    end
    return t
  end
  local function worst(a, b) local w = #a == #b and 0 or 1e9; for i = 1, math.min(#a, #b) do w = math.max(w, math.abs(a[i] - b[i])) end return w end

  do -- a looped groove on two microphones
    local b, d = {}, {}
    for i = 0, 15 do b[#b + 1] = i * 0.6 + (i > 0 and (i % 3 - 1) * 0.02 or 0); if i % 4 == 0 then d[#d + 1] = b[#b] end end
    local f, f2 = T.wav("groove", b, 9.6), T.wav("groove2", b, 9.6)
    for _, q in ipairs({ "straight", "grid" }) do
      local a, c = T.open({ tempo = 104, items = { { file = f, len = 38.4 }, { file = f2, len = 38.4 } } }); T.set(a, b, d, 100)
      r.SetMediaItemInfo_Value(a, "B_LOOPSRC", 1); r.SetMediaItemInfo_Value(c, "B_LOOPSRC", 1); group(3, a, c)
      T.apply(a, "action=stretch;quantize=" .. q)
      local w = 0; for pass = 0, 3 do for _, x in ipairs(b) do w = math.max(w, math.abs(T.heard(a, x + pass * 9.6) - T.heard(c, x + pass * 9.6))) end end
      T.near("5 looped microphones, " .. q .. ": together in every pass", w, 0, 0.001)
    end
  end

  do -- programmed MIDI selected with the recording is not played with it; the same MIDI played along is
    local b, d, t = {}, {}, 0.5
    for i = 0, 47 do b[#b + 1] = t; if i % 4 == 0 then d[#d + 1] = t end; t = t + 60 / (103 + 6 * math.sin(i / 4)) end
    local f = T.wav("hand5", b, t + 0.5)
    for _, spec in ipairs({ "match;align=0", "stretch;quantize=straight" }) do
      local a = T.open({ tempo = 120, items = { { file = f, len = t + 0.5 } } }); T.set(a, b, d, 103)
      local grid = {}; for i = 0, 39 do grid[#grid + 1] = i * 0.5 end
      local programmed, played = midi(grid, 0, 20), midi(b, 0, t + 0.5); pick(a, programmed, played)
      T.apply(a, "action=" .. spec)
      T.near("5 programmed MIDI in the selection stays, " .. spec, worst(notes(programmed), grid), 0, 0.002)
      local want = {}; for i, x in ipairs(b) do want[i] = T.heard(a, x) end
      T.near("5 played MIDI in the selection goes along, " .. spec, worst(notes(played), want), 0, 0.002)
    end
    -- once both are on the project grid, the notes do not tell any more: the status does
    local a = T.open({ tempo = 103, items = { { file = f, len = t + 0.5 } } }); T.set(a, b, d, 103); local played = midi(b, 0, t + 0.5); pick(a, played)
    T.apply(a, "action=stretch;quantize=grid"); local was = notes(played)
    T.near("5 played MIDI on the grid with the recording", worst(was, (function() local w = {}; for i, x in ipairs(b) do w[i] = T.heard(a, x) end; return w end)()), 0, 0.002)
    T.apply(a, "action=match;target=90;align=0"); says("MIDI that may belong to it", "1 selected MIDI item was not changed: to change MIDI and audio together, group them")
    T.near("5 and it stays", worst(notes(played), was), 0, 0.002)
    for _, mode in ipairs({ "auto", "grid" }) do
      local a = T.open({ tempo = 120, items = { { file = f, len = t + 0.5 } } }); T.set(a, b, d, 103)
      local m = midi(b, 0, t + 0.5); group(4, a, m); local function between() return r.TimeMap2_timeToQN(0, notes(m)[30]) - r.TimeMap2_timeToQN(0, notes(m)[20]) end; local qn = between()
      T.apply(a, "action=tempomap;tempomode=beats;midi=" .. mode)
      if mode == "auto" then T.near("5 grouped MIDI, automatic: as played", worst(notes(m), b), 0, 0.002)
      else T.near("5 grouped MIDI, follow the grid: as the user asked", between(), qn, 0.001) end
      T.check("5 its timebase stays as it was", r.GetMediaItemInfo_Value(m, "C_BEATATTACHMODE") == -1)
    end
    -- two items that share their notes cannot be as played at both places
    local a = T.open({ tempo = 120, timebase = 1, items = { { file = f, len = t + 0.5 } } }); T.set(a, b, d, 103)
    local m = midi({ b[1], b[2], b[3], b[4], b[5], b[6], b[7], b[8], b[9] }, 0, 5.5)
    r.SelectAllMediaItems(0, false); r.SetMediaItemSelected(m, true); r.SetEditCurPos(8, false, false); r.SetOnlyTrackSelected(r.GetMediaItem_Track(m))
    r.Main_OnCommand(40698, 0); r.Main_OnCommand(41072, 0)    -- copy, paste as pooled source data
    if T.check("5 (shared copy)", r.CountTrackMediaItems(r.GetMediaItem_Track(m)) == 2) ~= false then
      local function between() return r.TimeMap2_timeToQN(0, notes(m)[9]) - r.TimeMap2_timeToQN(0, notes(m)[5]) end; local q0 = between()
      T.apply(a, "action=tempomap;tempomode=beats"); T.near("5 shared MIDI stays whole on the grid", between(), q0, 0.001); says("shared MIDI", "MIDI: 2 items on the new grid")
    end
  end

  do -- loops of different tempos selected together: each is its own recording
    local f, b, d, len = song("l100", 100, 0, 16, 0); local f2, b2, d2, len2 = song("l90", 90, 0, 16, 0)
    local a, c = T.open({ tempo = 120, items = { { file = f, len = len }, { file = f2, len = len2 } } }); T.set(a, b, d, 100); T.set(c, b2, d2, 90); pick(a, c)
    T.apply(a, "action=match;align=1"); T.near("5 another loop keeps its speed", T.info(c).rate, 1, 1e-9); says("another loop", "1 more selected item was not changed")
    local m1, m2 = T.open({ tempo = 110, items = { { file = f, len = len }, { file = T.wav("hat", b, len), len = len } } }); T.set(m1, b, d, 100); T.set(m2, b2, d2, 75); pick(m1, m2)
    T.apply(m1, "action=match;align=1"); T.near("5 a microphone that was detected wrongly goes along", T.info(m2).rate, 1.1, 1e-6)
    -- parts of two songs, cut at the same places: each its own
    m1, m2 = T.open({ tempo = 120, items = { { file = f, pos = 4, offs = 2, len = 16 }, { file = f2, pos = 4, offs = 5, len = 16 } } }); T.set(m1, b, d, 100); T.set(m2, b2, d2, 90); pick(m1, m2)
    T.apply(m1, "action=match;align=1"); T.near("5 another song cut at the same places stays", T.info(m2).rate, 1, 1e-9); says("another song cut at the same places", "1 more selected item was not changed")
    a, c = T.open({ tempo = 120, items = { { file = f, len = len }, { file = f2, len = len2 } } }); T.set(a, b, d, 100); T.set(c, b2, d2, 90); pick(a, c); T.apply(a, "action=match;align=1")
    T.apply(c, "action=match;align=1"); T.near("5 and gets its own", T.info(c).rate, 120 / 90, 1e-6); T.near("5 the first one is left alone", T.info(a).rate, 1.2, 1e-6)
  end

  do -- pieces with crossfades: as long as before in music
    local f, b, d, len = song("fades", 126, 0, 64, 0); local q, x = len / 4, 0.04
    for _, project in ipairs({ 120, 134 }) do
      local p = { T.open({ tempo = project, items = { { file = f, len = q + x }, { file = f, pos = q, offs = q, len = q + x }, { file = f, pos = 2 * q, offs = 2 * q, len = q + x }, { file = f, pos = 3 * q, offs = 3 * q, len = q } } }) }
      for i = 2, 4 do r.MoveMediaItemToTrack(p[i], r.GetMediaItem_Track(p[1])) end
      pick(table.unpack(p)); T.set(p[1], b, d, 126); T.apply(p[1], "action=match;align=1")
      for i = 1, 3 do T.near("5 crossfade " .. i .. " at " .. project, T.info(p[i]).pos + T.info(p[i]).len - T.info(p[i + 1]).pos, x * 126 / project, 1e-4) end
    end
  end

  do -- two kits in one selection, Sync: each microphone once, with its own kit
    local f, b, d, len = song("kitA", 100, 0.5, 40); local g, b2, d2, len2 = song("kitB", 104, 0.7, 40)
    local a1, a2, c1, c2 = T.open({ tempo = 120, items = { { file = f, len = len }, { file = T.wav("kitA2", b, len), len = len }, { file = g, pos = 1, len = len2 }, { file = T.wav("kitB2", b2, len2), pos = 1, len = len2 } } })
    T.set(a1, b, d, 100); T.set(c1, b2, d2, 104); pick(a1, a2, c1, c2)
    T.apply(c1, "action=sync;ref=" .. T.guid(a1)); says("two kits", "4 items now follow"); says("two kits", "stayed as", true)
    T.near("5 two kits: the reference", T.max_dev(b, function(x) return T.heard(a1, x) - T.heard(a2, x) end), 0, 0.0005)
    T.near("5 two kits: the other", T.max_dev(b2, function(x) return T.heard(c1, x) - T.heard(c2, x) end), 0, 0.0005)
    -- everything cut to the same start and end, one kit selected, the reference beside it: the kit stays one
    do
      local q = { T.open({ tempo = 120, items = { { file = f, len = 20 }, { file = f, len = 20 }, { file = f, len = 20 }, { file = f, len = 20 }, { file = g, len = 20 } } }) }
      T.set(q[1], b, d, 100); T.set(q[5], b2, d2, 104); pick(q[1], q[2], q[3], q[4]); T.apply(q[1], "action=sync;ref=" .. T.guid(q[5]))
      for i = 2, 4 do T.near("5 one kit beside the reference, track " .. i, T.max_dev({ table.unpack(b, 1, 30) }, function(x) return T.heard(q[1], x) - T.heard(q[i], x) end), 0, 0.0005) end
    end
    a1, a2, c1 = T.open({ tempo = 120, items = { { file = f, len = len }, { file = f, len = len }, { file = g, len = len } } })
    T.set(a1, b, d, 100); T.set(c1, b2, d2, 104); group(1, a1, a2); T.apply(c1, "action=sync;ref=" .. T.guid(a1)); says("as long as the other one, but changed", "stayed as", true)
    -- the microphone of the reference is selected with the other performance, as the status advises
    a1, a2, c1 = T.open({ tempo = 120, items = { { file = f, len = len }, { file = f, len = len }, { file = g, pos = 1, len = len2 } } })
    T.set(a1, b, d, 100); T.set(c1, b2, d2, 104); T.apply(c1, "action=sync;ref=" .. T.guid(a1)); says("microphone of the reference", "1 other item"); r.Undo_DoUndo2(0)
    a1, a2, c1 = r.GetMediaItem(0, 0), r.GetMediaItem(0, 1), r.GetMediaItem(0, 2); pick(a2, c1); T.apply(c1, "action=sync;ref=" .. T.guid(a1))
    T.near("5 selected as advised: with the reference", T.max_dev(b, function(x) return T.heard(a1, x) - T.heard(a2, x) end), 0, 0.0005)
    -- a microphone of the other kit that began earlier: both performances still begin in the same bar
    local e = {}; for i, x in ipairs(b2) do e[i] = x + 0.9 end
    a1, c1, c2 = T.open({ tempo = 120, items = { { file = f, pos = 0.9, len = len }, { file = g, pos = 0.9, len = len2 }, { file = T.wav("early5", e, len2 + 0.9), pos = 0, len = len2 + 0.9 } } })
    T.set(a1, b, d, 100); T.set(c1, b2, d2, 104); group(1, c1, c2); T.apply(c1, "action=sync;ref=" .. T.guid(a1))
    T.near("5 Sync with an earlier microphone: same bar", T.heard(c1, d2[1]), T.heard(a1, d[1]), 0.005); T.near("5 and in time", T.max_dev(b2, function(x) return T.heard(c1, x) - T.heard(c2, x + 0.9) end), 0, 0.0005)
    says("earlier microphone in Sync", "of the items beside it had no room")
  end

  do -- what the status has to say: an action that is not what the user wants
    local f, b, d, len = song("told5", 100, 0.5, 64); local a = T.open({ tempo = 110, items = { { file = f, len = len } } }); T.set(a, b, d, 100)
    T.apply(a, "action=match;align=1"); T.apply(a, "action=match;align=1;target=125"); T.apply(a, "action=setsession")
    T.near("5 the project gets the tempo that is heard", r.Master_GetTempo(), 125, 0.001); says("tempo as played", "Project tempo set to 125.0 BPM, as the item plays (rate 1.250x)")
    T.apply(a, "action=match;align=1"); T.near("5 and the item has that tempo", T.info(a).rate, 1.25, 1e-9)
    T.apply(a, "action=stretch;quantize=bars;downbeatsOnly=1"); says("bars with markers on the downbeats", "set Markers to Every beat")
    T.apply(a, "action=stretch;quantize=bars"); says("bars", "set Markers", true)
    T.apply(a, "action=tempomap;tempomode=constant"); says("constant map on a steady song", "Variable", true)
    local lb, ld, t = {}, {}, 0.5
    for i = 0, 95 do lb[#lb + 1] = t; if i % 4 == 0 then ld[#ld + 1] = t end; t = t + 60 / (100 + 8 * math.sin(i / 12)) end
    a = T.open({ tempo = 120, items = { { file = T.wav("live5", lb, t), len = t } } }); T.set(a, lb, ld, 100)
    T.apply(a, "action=tempomap;tempomode=constant"); says("constant map on a live recording", "many beats leave it. If the tempo changes, use Variable - bars")
    r.Undo_DoUndo2(0); T.apply(a, "action=tempomap;tempomode=bars"); says("variable map", "leave it", true)
    a = T.open({ tempo = 120, items = { { file = T.wav("live5", lb, t), len = t } } }); T.set(a, lb, ld, 100)
    T.apply(a, "action=match;align=1"); says("match of a live recording", "Insert Stretch Markers with Project grid holds it"); r.Undo_DoUndo2(0)
    local mic = r.GetMediaItem(0, 0); r.InsertTrackAtIndex(1, false); local other = r.AddMediaItemToTrack(r.GetTrack(0, 1)); local tk = r.AddTakeToMediaItem(other)
    r.SetMediaItemTake_Source(tk, r.PCM_Source_CreateFromFile(T.wav("live5b", lb, t))); r.SetMediaItemInfo_Value(other, "D_LENGTH", T.info(mic).len); a = mic
    T.apply(a, "action=match;align=1"); says("and of its microphone, in spite of the first remark", "1 other item with the same start and end stayed"); says("still the first one", "Insert Stretch Markers with Project grid holds it")
    T.apply(a, "action=stretch;quantize=grid"); T.near("5 and that is what happens", T.max_dev(ld, function(x) return T.bar_distance(T.heard(a, x)) end), 0, 0.001)
  end

  do -- one microphone began earlier: nothing of it is cut when there is another bar to go to
    local f, b, d, len = song("late", 100, 0.1, 40); local eb = {}; for i, x in ipairs(b) do eb[i] = x + 0.9 end; local e = T.wav("early", eb, len + 0.9)
    local a, c = T.open({ tempo = 97, items = { { file = f, pos = 1.0, len = len }, { file = e, pos = 0.1, len = len + 0.9 } } }); T.set(a, b, d, 100); group(2, a, c)
    T.apply(a, "action=match;align=1")
    T.check("5 earlier microphone keeps its start", T.info(c).offs == 0 and T.info(c).pos >= 0, string.format("offs %.3f pos %.3f", T.info(c).offs, T.info(c).pos))
    T.near("5 and is in time", T.max_dev(b, function(x) return T.heard(a, x) - T.heard(c, x + 0.9) end), 0, 0.0005); T.near("5 on the bars", bars(a, d), 0, 0.001)
    -- where the item has to stay, the status says what is lost, and the markers the other one had stay right
    a, c = T.open({ tempo = 100, items = { { file = f, pos = 1.0, len = len }, { file = e, pos = 0.1, len = len + 0.9 } } }); T.set(a, b, d, 100); group(2, a, c)
    local tk = r.GetActiveTake(c); for _, x in ipairs({ 1, 11, 21 }) do r.SetTakeStretchMarker(tk, -1, eb[x] + 0.05, eb[x]) end
    local was = T.heard(c, eb[15]) - T.heard(a, b[15]); T.apply(a, "action=match;align=0;target=80")
    T.near("5 own markers of a microphone go along", T.heard(c, eb[15]) - T.heard(a, b[15]), was * 100 / 80, 0.001)
  end

  do -- markers with the same number
    local loop = song("bar5", 120, 0, 4, 0); local f, b, d, len = song("rec5", 100, 0.5, 24)
    local a = T.open({ tempo = 120, timebase = 1, items = { { file = f, pos = 1.234, len = len }, { file = loop, pos = 16, len = 2 } } }); T.set(a, b, d, 100)
    r.AddProjectMarker2(0, false, 8, 0, "one", 3, 0); r.AddProjectMarker2(0, false, 24, 0, "two", 3, 0); r.AddProjectMarker2(0, true, 8, 24, "area", 3, 0)
    T.apply(a, "action=setsession"); local at = {}
    for i = 0, 5 do local ok, isr, p, e, name = r.EnumProjectMarkers(i); if ok > 0 then at[name] = { p, e } end end
    T.near("5 first marker 3", at.one and at.one[1] or 0, 9.6, 1e-6); T.near("5 second marker 3", at.two and at.two[1] or 0, 28.8, 1e-6)
    T.check("5 region 3", at.area and math.abs(at.area[1] - 9.6) < 1e-6 and math.abs(at.area[2] - 28.8) < 1e-6)
  end

  do -- click track: a long track name below, and the click of one piece of a cut song
    local f, b, d, len = song("c5", 100, 0, 32, 0)
    for _, n in ipairs({ 200, 5000 }) do
      local a = T.open({ tempo = 100, items = { { file = f, len = len }, { file = f, len = len } } }); T.set(a, b, d, 100)
      r.GetSetMediaTrackInfo_String(r.GetTrack(0, 1), "P_NAME", ("x"):rep(n), true)
      T.check("5 name of " .. n .. " letters below", T.apply(a, "action=click") == 32 and r.CountTracks(0) == 3, T.status())
    end
    local a = T.open({ tempo = 100, items = { { file = f, len = len } } }); T.set(a, b, d, 100); T.apply(a, "action=click")
    local second = r.SplitMediaItem(a, 9.6); T.set(second, b, d, 100); T.apply(second, "action=click")
    local all, t = {}, r.GetTrack(0, 1); for i = 0, r.CountTrackMediaItems(t) - 1 do for _, x in ipairs(notes(r.GetTrackMediaItem(t, i))) do all[#all + 1] = x end end
    table.sort(all); T.near("5 clicks of both pieces, none twice", worst(all, b), 0, 0.002)
    -- after Match of both pieces the old click of the first one reaches into the second
    a = T.open({ tempo = 110, items = { { file = f, len = len } } }); T.set(a, b, d, 100); second = r.SplitMediaItem(a, 9.6); T.set(second, b, d, 100); T.apply(a, "action=click")
    pick(a, second); T.apply(a, "action=match;align=1"); T.apply(a, "action=click"); t = r.GetTrack(0, 1)
    T.check("5 no rest of the old click", r.CountTrackMediaItems(t) == 1 and #notes(r.GetTrackMediaItem(t, 0)) == 16, r.CountTrackMediaItems(t) .. " items")
  end

  do -- a slow song heard in double time, on the grid and then split in the middle of a bar: the part is in its place
    local f, _, _, len = song("slow5", 72, 0, 48, 0); local b, d = T.beats(0, 60 / 144, 96, 4)
    local a = T.open({ tempo = 76, items = { { file = f, len = len } } }); T.set(a, b, d, 144); T.apply(a, "action=match;align=1")
    local second = r.SplitMediaItem(a, 60 / 76 * 18); T.set(second, b, d, 144); local was = T.info(second).pos
    T.check("5 split in the middle of a bar: nothing to change", T.apply(second, "action=match;align=1") == 0 and T.info(second).pos == was, T.status())
  end

  do -- an automation point exactly on the joint of two pieces, both ways
    local f, b, d, len = song("joint", 120, 0, 32, 0)
    for _, project in ipairs({ 133, 127, 109 }) do
      local p1, p2 = T.open({ tempo = project, items = { { file = f, len = len / 2 }, { file = f, pos = len / 2, offs = len / 2, len = len / 2 } } }); r.MoveMediaItemToTrack(p2, r.GetMediaItem_Track(p1)); pick(p1, p2); T.set(p1, b, d, 120)
      local track = r.GetMediaItem_Track(p1); r.SetOnlyTrackSelected(track); r.Main_OnCommand(40406, 0); local env = r.GetTrackEnvelopeByName(track, "Volume")
      if r.GetToggleCommandState(40070) ~= 1 then r.Main_OnCommand(40070, 0) end
      r.DeleteEnvelopePointRange(env, -1, 1e6); for _, x in ipairs({ 3, len / 2, 12 }) do r.InsertEnvelopePoint(env, x, 0.5, 0, 0, false, true) end; r.Envelope_SortPoints(env)
      T.apply(p1, "action=match;align=1"); local at = {}
      for i = 0, r.CountEnvelopePoints(env) - 1 do local x = ({ r.GetEnvelopePoint(env, i) })[2]; if x > 0 then at[#at + 1] = x end end
      T.near("5 point on the joint at " .. project, worst(at, { 3 * 120 / project, len / 2 * 120 / project, 12 * 120 / project }), 0, 0.001)
    end
  end
end

-- (4) What a user expects around the change itself: slow songs are not played at half speed, pieces of one take stay
-- together, a loop is done in every pass, neighbours and automation are not damaged without a word.
-- RED on 2.1.8: each block below failed, most of them with a success status.
local r = reaper
return function(T)
  local function song(name, bpm, first, n, tail)
    local step = 60 / bpm; local b, d = T.beats(first, step, n, 4)
    return T.wav(name, b, first + n * step + (tail or 0.5)), b, d, first + n * step + (tail or 0.5)
  end
  local function says(tag, text) T.check("4 " .. tag .. ": the status says so", T.status():find(text, 1, true) ~= nil, T.status()) end
  local function bars(item, d) return T.max_dev(d, function(x) return T.bar_distance(T.heard(item, x)) end) end
  local function group(items) for _, i in ipairs(items) do r.SetMediaItemInfo_Value(i, "I_GROUPID", 7) end
    if r.GetToggleCommandState(1156) ~= 1 then r.Main_OnCommand(1156, 0) end end

  do -- a song of 72 BPM that the detection hears at 144
    local f, _, _, len = song("slow", 72, 0.5, 48); local b, d = T.beats(0.5, 60 / 144, 96, 4)
    local item = T.open({ tempo = 72, items = { { file = f, pos = 10 / 3 - 0.5, len = len } } }); T.set(item, b, d, 143.99)
    T.apply(item, "action=match;align=0"); T.near("4 slow song at its own tempo keeps its speed", T.info(item).rate, 1, 0.001)
    item = T.open({ tempo = 76, items = { { file = f, pos = 4, len = len } } }); T.set(item, b, d, 144)
    T.apply(item, "action=match;align=1"); T.near("4 slow song, project at 76", T.info(item).rate, 76 / 72, 1e-6); says("octave", "counted as 72.0 BPM, not 144.0")
    item = T.open({ tempo = 76, items = { { file = f, pos = 4, len = len } } }); T.set(item, b, d, 144)
    T.apply(item, "action=match;align=0;target=72"); T.near("4 a typed BPM is taken as it is", T.info(item).rate, 0.5, 1e-6)
    item = T.open({ tempo = 76, items = { { file = f, pos = 4, len = len } } }); T.set(item, b, d, 144)
    T.apply(item, "action=match;align=0;userBpm=288"); T.near("4 and so is a corrected one", T.info(item).rate, 76 / 288, 1e-6)
    for _, n in ipairs({ 90, 92, 94, 96 }) do  -- however long it is: the first downbeat begins a bar, not its third beat
      item = T.open({ tempo = 76, items = { { file = f, pos = 4, len = len } } }); T.set(item, { table.unpack(b, 1, n) }, d, 144)
      T.apply(item, "action=match;align=1"); T.near("4 slow song, " .. n .. " beats: first downbeat", T.bar_distance(T.heard(item, d[1])), 0, 0.001)
      T.check("4 and again: nothing to change", T.apply(item, "action=match;align=1") == 0, T.status())
    end
    -- two takes of it, one heard at 80, the other at 152
    local f1, b1, d1, l1 = song("take1", 80, 0.5, 40); local f2, _, _, l2 = song("take2", 76, 0.8, 40); local b2, d2 = T.beats(0.8, 60 / 152, 80, 8)
    local ref, other = T.open({ tempo = 120, items = { { file = f1, len = l1 }, { file = f2, len = l2 } } }); T.set(ref, b1, d1, 80); T.set(other, b2, d2, 152)
    T.apply(other, "action=sync;ref=" .. T.guid(ref)); T.near("4 Sync of a slow take", T.info(other).rate, 80 / 76, 0.001)
  end

  do -- a later change of the tempo map keeps what plays together together
    local f, b, d, len = song("kit", 100, 0.5, 40)
    for _, spec in ipairs({ "tempomap;tempomode=constant", "tempomap;tempomode=bars", "sync" }) do
      local a, room, piece, own = T.open({ tempo = 120, timebase = 1, items = { { file = f, pos = 3, len = len }, { file = T.wav("room4", b, len), pos = 3, len = len }, { file = f, pos = 40, len = 8, offs = 2 }, { file = f, pos = 3, len = len } } })
      r.SetMediaItemInfo_Value(own, "C_BEATATTACHMODE", 1)
      T.set(a, b, d, 100); T.set(room, b, d, 100)
      T.apply(a, "action=" .. spec .. (spec == "sync" and ";ref=" .. T.guid(room) or ""))
      local x, y = T.info(a), T.info(room)
      for i = r.CountTempoTimeSigMarkers(0) - 1, 0, -1 do r.DeleteTempoTimeSigMarker(0, i) end
      r.SetCurrentBPM(0, 90, false); r.UpdateTimeline()
      local x2, y2 = T.info(a), T.info(room)
      T.check("4 " .. spec .. ", map deleted later: both where they were", math.abs(x2.pos - x.pos) < 1e-6 and math.abs(y2.pos - y.pos) < 1e-6 and y2.rate == y.rate and y2.len == y.len,
        string.format("%.3f %.3f rate %.3f %.3f", x2.pos - x.pos, y2.pos - y.pos, y2.rate, y.rate))
      T.check("4 " .. spec .. ": a timebase the user chose stays", T.info(own).attach == 1)
    end
  end

  do -- a kit that is neither grouped nor selected: a word about it
    local f, b, d, len = song("loose", 100, 0.5, 24)
    local a, c = T.open({ tempo = 110, items = { { file = f, pos = 2, len = len }, { file = f, pos = 2, len = len } } }); T.set(a, b, d, 100)
    T.apply(a, "action=match;align=1"); says("other microphone", "1 other item with the same start and end stayed as it was: undo, select it too, Apply again")
    a, c = T.open({ tempo = 110, items = { { file = f, pos = 2, len = len }, { file = f, pos = 40, len = len } } }); T.set(a, b, d, 100)
    r.SetMediaItemSelected(a, true); r.SetMediaItemSelected(c, true)
    T.apply(a, "action=stretch;quantize=straight"); says("another song selected", "1 more selected item was not changed")
  end

  do -- neighbours on the track
    local f, b, d, len = song("long", 126, 0.5, 64)
    local a, n = T.open({ tempo = 120, items = { { file = f, pos = 2, len = len }, { file = f, pos = 2 + len, len = 10 } } }); T.set(a, b, d, 126)
    r.MoveMediaItemToTrack(n, r.GetMediaItem_Track(a))
    T.apply(a, "action=match;align=1"); says("overlap", "s into the next item")
    T.check("4 the next item stays", math.abs(T.info(n).pos - 2 - len) < 1e-6)
  end

  do -- pitch, snap offset, envelopes, other takes
    local f, b, d, len = song("sample", 100, 0.5, 32)
    local a = T.open({ tempo = 110, items = { { file = f, pos = 2, len = len / 0.8, rate = 0.8 } } }); T.set(a, b, d, 100)
    local tk = r.GetActiveTake(a); r.SetMediaItemTakeInfo_Value(tk, "B_PPITCH", 0); r.SetMediaItemInfo_Value(a, "D_SNAPOFFSET", 0.5 / 0.8)
    T.apply(a, "action=match;align=1")
    T.near("4 slowed-down sample keeps its pitch", r.GetMediaItemTakeInfo_Value(tk, "D_PITCH"), 12 * math.log(0.8, 2), 1e-6)
    T.near("4 snap offset stays on the first downbeat", T.info(a).pos + r.GetMediaItemInfo_Value(a, "D_SNAPOFFSET"), T.heard(a, 0.5), 1e-4)

    a = T.open({ tempo = 110, items = { { file = f, pos = 2, len = len } } }); T.set(a, b, d, 100)
    local second = r.AddTakeToMediaItem(a); r.SetMediaItemTake_Source(second, r.PCM_Source_CreateFromFile(f))
    T.apply(a, "action=match;align=1")
    T.near("4 the other take gets the speed too", r.GetMediaItemTakeInfo_Value(second, "D_PLAYRATE"), 1.1, 1e-6)

    for _, follows in ipairs({ true, false }) do
      a = T.open({ tempo = 110, items = { { file = f, pos = 2, len = len } } }); T.set(a, b, d, 100)
      local track = r.GetMediaItem_Track(a); r.SetOnlyTrackSelected(track); r.Main_OnCommand(40406, 0)   -- volume envelope
      local env = r.GetTrackEnvelopeByName(track, "Volume")
      if T.check("4 (volume envelope)", env ~= nil) ~= false and env then
        if (r.GetToggleCommandState(40070) == 1) ~= follows then r.Main_OnCommand(40070, 0) end
        r.DeleteEnvelopePointRange(env, -1, 1e6)
        for _, x in ipairs({ b[5], b[25], b[32] }) do r.InsertEnvelopePoint(env, 2 + x, 0.5, 0, 0, false, true) end
        r.InsertEnvelopePoint(env, 60, 1, 0, 0, false, true); r.Envelope_SortPoints(env)
        T.apply(a, "action=match;align=1")
        local at = {}
        for i = 0, r.CountEnvelopePoints(env) - 1 do local t = select(2, r.GetEnvelopePoint(env, i)); if t > 0 then at[#at + 1] = t end end
        local w = 0; for i, x in ipairs({ b[5], b[25], b[32] }) do w = math.max(w, math.abs((at[i] or 0) - (follows and T.heard(a, x) or 2 + x))) end
        T.near("4 automation, envelope points move with items " .. tostring(follows), w, 0, 0.001)
        T.near("4 automation elsewhere stays", at[#at] or 0, 60, 1e-6)
        T.check("4 no point lost or doubled", #at == 4, #at)
      end
    end
    if r.GetToggleCommandState(40070) ~= 1 then r.Main_OnCommand(40070, 0) end
  end

  do -- looped item: stretch markers in every pass
    local f, b, d, len = song("loop", 100, 0, 16, 0)
    for _, q in ipairs({ "grid", "straight" }) do
      local a = T.open({ tempo = 104, items = { { file = f, pos = 0, len = len * 4 } } }); r.SetMediaItemInfo_Value(a, "B_LOOPSRC", 1)
      local loose, ld = {}, {}; for i, x in ipairs(b) do loose[i] = x + (i % 3 - 1) * 0.02; if i == 1 then loose[1] = 0 end end
      for i = 1, 16, 4 do ld[#ld + 1] = loose[i] end
      T.set(a, loose, ld, 100); T.apply(a, "action=stretch;quantize=" .. q)
      local w, step = 0, q == "grid" and 60 / 104 or 0.6
      for pass = 0, 3 do for i, x in ipairs(loose) do local t = T.heard(a, x + pass * len); if t < T.info(a).len - 0.2 then w = math.max(w, math.abs(t - step * math.floor(t / step + 0.5))) end end end
      T.near("4 loop, " .. q .. ": every pass is even", w, 0, 0.002)
      T.check("4 loop, " .. q .. ": no excuse in the status", T.status():find("first pass", 1, true) == nil, T.status())
    end
  end

  do -- click track twice: updated, not doubled; the instrument stays; inside the folder
    local f, b, d, len = song("click", 100, 0.5, 24)
    local a = T.open({ tempo = 100, items = { { file = f, pos = 2, len = len } } }); T.set(a, b, d, 100)
    T.apply(a, "action=click"); local n = r.CountTracks(0)
    r.GetSetMediaTrackInfo_String(r.GetTrack(0, 1), "P_NAME", "ReaBeat click", true); r.SetMediaTrackInfo_Value(r.GetTrack(0, 1), "D_VOL", 0.25)
    T.apply(a, "action=match;target=120"); T.apply(a, "action=click")
    T.check("4 second click track: none", r.CountTracks(0) == n and r.CountTrackMediaItems(r.GetTrack(0, 1)) == 1, r.CountTracks(0) .. " tracks"); says("click", "updated")
    T.check("4 its track settings stay", r.GetMediaTrackInfo_Value(r.GetTrack(0, 1), "D_VOL") == 0.25)
    local _, notes = r.MIDI_CountEvts(r.GetActiveTake(r.GetTrackMediaItem(r.GetTrack(0, 1), 0))); T.check("4 as many notes as beats", notes == 24, notes)
    a = T.open({ tempo = 100, items = { { file = f, pos = 90, len = 1 }, { file = f, pos = 2, len = len }, { file = f, pos = 90, len = 1 } } })
    local inside = r.GetMediaItem(0, 1); T.set(inside, b, d, 100)
    r.SetMediaTrackInfo_Value(r.GetTrack(0, 0), "I_FOLDERDEPTH", 1); r.SetMediaTrackInfo_Value(r.GetTrack(0, 1), "I_FOLDERDEPTH", -1)
    T.apply(inside, "action=click")
    T.check("4 click of the last track of a folder stays in it", r.GetParentTrack(r.GetTrack(0, 2)) == r.GetTrack(0, 0) and r.GetParentTrack(r.GetTrack(0, 3)) == nil)
  end

  do -- project grid at half strength: the song is on the grid, its beats keep half of their looseness
    local step = 60 / 100; local b, d, off = {}, {}, {}
    for i = 0, 47 do off[#off + 1] = ((i * 7) % 5 - 2) * 0.008; b[#b + 1] = 0.5 + i * step + off[#off]; if i % 4 == 0 then d[#d + 1] = b[#b] end end
    local a = T.open({ tempo = 100, items = { { file = T.wav("half", b, 30), pos = 3.365, len = 30 } } }); T.set(a, b, d, 100)
    T.apply(a, "action=stretch;quantize=grid;strength=50")
    local w, kept = 0, 0
    for i, x in ipairs(b) do local t = T.heard(a, x); local e = t - step * math.floor(t / step + 0.5); w = math.max(w, math.abs(e)); kept = kept + math.abs(e) end
    T.check("4 half strength: no beat far from the grid", w < 0.016, string.format("%.4f", w))
    T.check("4 half strength: half of the looseness is left", kept / #b > 0.003 and kept / #b < 0.008, string.format("%.4f", kept / #b))
    T.check("4 half strength: bars on bar lines", bars(a, d) < 0.016, string.format("%.4f", bars(a, d)))
  end

  do -- a take cut into four pieces, and loop copies side by side
    local f, b, d, len = song("cut", 126, 0, 64, 0)
    for _, project in ipairs({ 120, 134 }) do
      local p = { T.open({ tempo = project, items = { { file = f, pos = 0, len = len / 4 }, { file = f, pos = len / 4, offs = len / 4, len = len / 4 }, { file = f, pos = len / 2, offs = len / 2, len = len / 4 }, { file = f, pos = len * 3 / 4, offs = len * 3 / 4, len = len / 4 } } }) }
      for i = 2, 4 do r.MoveMediaItemToTrack(p[i], r.GetMediaItem_Track(p[1])) end
      for _, x in ipairs(p) do r.SetMediaItemSelected(x, true) end
      T.set(p[1], b, d, 126); T.apply(p[1], "action=match;align=1")
      local gap = 0; for i = 2, 4 do gap = math.max(gap, math.abs(T.info(p[i]).pos - T.info(p[i - 1]).pos - T.info(p[i - 1]).len)) end
      T.near("4 pieces at " .. project .. ": no hole, no overlap", gap, 0, 1e-4)
      T.near("4 pieces at " .. project .. ": the last one on the bars", bars(p[4], { b[49], b[53], b[57] }), 0, 0.001); says("pieces", "4 items now play")
    end
  end

  do -- Sync of a part that lies inside the reference
    local f, b, d, len = song("whole", 100, 0.5, 96); local p, pb, pd, pl = song("part", 104, 0.3, 16)
    local ref, part = T.open({ tempo = 120, items = { { file = f, len = len }, { file = p, pos = 20, len = pl } } }); T.set(ref, b, d, 100); T.set(part, pb, pd, 104)
    T.apply(part, "action=sync;ref=" .. T.guid(ref))
    T.near("4 part in Sync stays near its place", T.heard(part, pd[1]), 0.5 + 8 * 2.4, 0.005); says("part", "from bar 9 of the reference on")
    T.near("4 its bars on those of the reference", bars(part, pd), 0, 0.001)
  end

  do -- hand-made stretch markers and Off
    local f, b, d, len = song("hand", 100, 0.5, 24); local a = T.open({ tempo = 100, items = { { file = f, pos = 2, len = len } } }); T.set(a, b, d, 100)
    r.SetTakeStretchMarker(r.GetActiveTake(a), -1, 2.95, 2.9); T.apply(a, "action=stretch;quantize=off"); says("older markers", "the earlier ones and their stretching are gone")
  end

  do -- Set project tempo in an arrangement: what is programmed goes along, the recording stays
    local loop = song("bar", 120, 0, 4, 0); local f, b, d, len = song("recorded", 100, 0.5, 24)
    local a, l1, l2 = T.open({ tempo = 120, timebase = 1, items = { { file = f, pos = 1.234, len = len }, { file = loop, pos = 16, len = 2 }, { file = loop, pos = 32, len = 2 } } }); T.set(a, b, d, 100)
    r.AddProjectMarker2(0, true, 16, 32, "Chorus", 1, 0); r.AddProjectMarker2(0, false, 3.3, 0, "take starts", 2, 0)
    T.apply(a, "action=setsession")
    T.near("4 loop at its bar", T.info(l1).pos, 19.2, 1e-6); T.near("4 and the next", T.info(l2).pos, 38.4, 1e-6); T.near("4 loop fits the tempo", T.info(l1).len, 2.4, 1e-6)
    local x = T.info(a); T.check("4 the recording stays", math.abs(x.pos - 1.234) < 1e-6 and x.rate == 1 and math.abs(x.len - len) < 1e-6)
    local region, free
    for i = 0, 5 do local ok, isr, p, e, name = r.EnumProjectMarkers(i); if ok > 0 and name == "Chorus" then region = { p, e } elseif ok > 0 and name == "take starts" then free = p end end
    T.check("4 region at its bars", region and math.abs(region[1] - 19.2) < 1e-6 and math.abs(region[2] - 38.4) < 1e-6, region and region[1] .. " " .. region[2])
    T.check("4 marker off the grid stays", free and math.abs(free - 3.3) < 1e-6, free); says("loops", "2 audio items cut to the old tempo went along")
    says("first downbeat", "ms off the bar: Match Tempo with Align moves it there")
    T.apply(a, "action=match;align=1"); T.near("4 Match Tempo aligns it", bars(a, d), 0, 0.001); T.near("4 and leaves the speed", T.info(a).rate, 1, 1e-9)
  end
end

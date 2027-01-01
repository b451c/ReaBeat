-- (3) Items recorded together (the microphones of a drum kit, grouped or selected together): every change of the
-- timing is made to all of them, so that they stay in time with each other. And an item that gets faster or
-- slower ends where its music ends.
-- RED on 2.1.8: only the analysed item was changed, the others were up to 400 ms beside it.
local r = reaper
return function(T)
  local b, d, t = {}, {}, 2.0
  for i = 0, 31 do
    b[#b + 1] = t; if i % 4 == 0 then d[#d + 1] = t end
    t = t + 60 / (112 + 20 * math.sin(i / 5)) 
  end
  local dur = t + 1
  local kick, room = T.wav("kick", b, dur), T.wav("room", b, dur)
  local later = {}; for i, x in ipairs(b) do if x > 5.1 then later[#later + 1] = x - 5.1 end end
  local punch = T.wav("punch", later, dur - 5.1 - 2)   -- starts later and ends earlier than the others

  -- grouped: 1 and 2 and 4; 3 is something else
  local function open(how, o)
    o = o or {}
    local a, c, other, p = T.open({ tempo = o.tempo or 120, timebase = 1, items = { { file = kick, pos = 10, len = dur }, { file = room, pos = 10, len = dur },
      { file = room, pos = 10, len = dur }, { file = punch, pos = 15.1, len = dur - 7.1 } } })
    T.set(a, b, d, 112)
    for _, it in ipairs({ a, c, p }) do
      if how == "group" then r.SetMediaItemInfo_Value(it, "I_GROUPID", 5) else r.SetMediaItemSelected(it, true) end
    end
    if how == "group" and r.GetToggleCommandState(1156) ~= 1 then r.Main_OnCommand(1156, 0) end
    return a, c, other, p
  end
  local function beside(a, c, shift)
    local w = 0
    for _, x in ipairs(b) do if x > shift + 0.2 and x < dur - 2.3 then w = math.max(w, math.abs(T.heard(a, x) - T.heard(c, x - shift))) end end
    return w
  end
  local function check(tag, a, c, other, p, o0)
    T.near(tag .. "second microphone with the first", beside(a, c, 0), 0, 0.0005)
    T.near(tag .. "late one with the first", beside(a, p, 5.1), 0, 0.0005)
    local x = T.info(other)
    T.check(tag .. "an item that is not one of them stays", x.pos == o0.pos and x.len == o0.len and x.rate == o0.rate and #T.stretch(other) == 0)
    T.near(tag .. "same end", T.info(a).pos + T.info(a).len, T.info(c).pos + T.info(c).len, 1e-6)
  end
  for _, how in ipairs({ "group", "selection" }) do
    for _, spec in ipairs({ "action=stretch;quantize=straight", "action=stretch;quantize=bars", "action=stretch;quantize=grid", "action=stretch;quantize=straight;strength=50",
        "action=match;align=1", "action=match;target=100", "action=stretch;quantize=off" }) do
      local a, c, other, p = open(how)
      local o0 = T.info(other)
      local tag = "3 " .. how .. ", " .. spec .. ": "
      T.check(tag .. "applied", T.apply(a, spec) > 0)
      T.check(tag .. "status names the items", T.status():find("3 items", 1, true) ~= nil, T.status())
      check(tag, a, c, other, p, o0)
      if spec:find("straight") then  -- a second time, and another way: always from the recording
        T.apply(a, "action=stretch;quantize=bars"); check(tag .. "then bars: ", a, c, other, p, o0)
        T.apply(a, "action=stretch;quantize=off"); check(tag .. "then off: ", a, c, other, p, o0)
        T.near(tag .. "off restores the length", T.info(a).len, dur, 1e-4)
      end
    end
  end
  -- switched off by the user, or refused as a whole
  local a, c = open("group"); r.Main_OnCommand(1156, 0)
  T.apply(a, "action=stretch;quantize=straight")
  T.check("3 grouping switched off: one item", #T.stretch(c) == 0, T.status()); r.Main_OnCommand(1156, 0)
  a, c = open("group"); r.SetMediaItemInfo_Value(c, "C_LOCK", 1); local s0 = T.snapshot()
  T.check("3 a locked one: refused, nothing changed", T.apply(a, "action=stretch;quantize=straight") == -1 and T.snapshot() == s0, T.status())
  a, c = open("group"); s0 = T.snapshot(); T.apply(a, "action=stretch;quantize=straight"); r.Undo_DoUndo2(0)
  T.check("3 one undo for all", T.snapshot() == s0)

  -- Sync: both kits stay whole
  local r1, r2, s1, s2 = T.open({ tempo = 120, items = { { file = kick, len = dur }, { file = room, len = dur }, { file = kick, pos = 3, len = dur }, { file = room, pos = 3, len = dur } } })
  T.set(r1, b, d, 112); T.set(s1, b, d, 112)
  for i, it in ipairs({ r1, r2, s1, s2 }) do r.SetMediaItemInfo_Value(it, "I_GROUPID", i < 3 and 1 or 2) end
  T.apply(s1, "action=sync;ref=" .. T.guid(r1))
  T.near("3 Sync, kit of the reference", beside(r1, r2, 0), 0, 0.0005)
  T.near("3 Sync, kit of the other", beside(s1, s2, 0), 0, 0.0005)
  T.near("3 Sync, both together", beside(r1, s1, 0), 0, 0.002)

  -- MIDI of the same performance
  local one = T.open({ tempo = 120, items = { { file = kick, len = dur } } }); T.set(one, b, d, 112)
  r.InsertTrackAtIndex(1, false); local m = r.CreateNewMIDIItemInProj(r.GetTrack(0, 1), 0, dur, false); local tk = r.GetActiveTake(m)
  for _, x in ipairs(b) do local q = r.MIDI_GetPPQPosFromProjTime(tk, x); r.MIDI_InsertNote(tk, false, false, q, q + 50, 0, 36, 99, true) end
  r.MIDI_Sort(tk); r.SetMediaItemInfo_Value(one, "I_GROUPID", 1); r.SetMediaItemInfo_Value(m, "I_GROUPID", 1)
  for _, spec in ipairs({ "action=stretch;quantize=straight", "action=match;target=100", "action=stretch;quantize=off" }) do
    T.apply(one, spec); local w = 0
    for i, x in ipairs(b) do local _, _, _, q = r.MIDI_GetNote(tk, i - 1); w = math.max(w, math.abs(r.MIDI_GetProjTimeFromPPQPos(tk, q) - T.heard(one, x))) end
    T.near("3 MIDI of the same performance, " .. spec, w, 0, 0.001)
  end

  -- where the music ends. 100 BPM onto 108 and onto 93: faster and slower
  local eb, ed = T.beats(0.5, 0.6, 40, 4); local song = T.wav("song", eb, 24.5)
  for _, tempo in ipairs({ 108, 93 }) do
    local x = T.open({ tempo = tempo, items = { { file = song, pos = 7, len = 24.5 } } }); T.set(x, eb, ed, 100)
    T.apply(x, "action=stretch;quantize=grid"); local i = T.info(x)
    T.near("3 item ends with its music, project " .. tempo, i.pos + i.len, T.heard(x, 24.5), 0.001)
    T.apply(x, "action=stretch;quantize=off"); T.near("3 and is as long as before with Off", T.info(x).len, 24.5, 0.001)
  end
  do -- as 2.1.8 left it: faster, but as long as before, so the song began again at its end
    local x = T.open({ tempo = 108, items = { { file = song, pos = 7, len = 24.5 } } }); T.set(x, eb, ed, 100); r.SetMediaItemInfo_Value(x, "B_LOOPSRC", 1)
    T.apply(x, "action=stretch;quantize=grid"); r.SetMediaItemInfo_Value(x, "D_LENGTH", 24.5)
    T.apply(x, "action=stretch;quantize=grid"); local i = T.info(x)
    T.near("3 an item of an older version ends with its music after Apply", i.pos + i.len, T.heard(x, 24.5), 0.001)
    T.check("3 and is no loop", T.stretch(x)[#T.stretch(x)].src < 24.5, T.stretch(x)[#T.stretch(x)].src)
  end
  local x, y = T.open({ tempo = 93, items = { { file = song, pos = 7, len = 24.5 }, { file = song, pos = 40, len = 5 } } }); T.set(x, eb, ed, 100)
  r.MoveMediaItemToTrack(y, r.GetMediaItem_Track(x)); r.SetMediaItemInfo_Value(y, "D_POSITION", 32)
  T.apply(x, "action=stretch;quantize=grid"); local i = T.info(x)
  T.near("3 not into the next item", i.pos + i.len, 32, 0.001)
  T.check("3 the status says what is lost", T.status():find("have no room before the next item", 1, true) ~= nil, T.status())
end

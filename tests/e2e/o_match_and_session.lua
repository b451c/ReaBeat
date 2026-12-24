-- (o) Match to Project uses the tempo where the item plays; Set session is refused when the
-- project has a tempo map; no false warnings; impossible values are refused.
-- RED on bb3b773: rate 1.2 instead of 0.97, a marker inserted at the edit cursor, warning after
-- the recommended step, clamped tempi reported as success.
local r = reaper
return function(T)
  local b, d = T.beats(0.53, 0.6, 26, 4)
  local file = T.wav("mp", {}, 17)
  local item = T.open({ markers = { { 0, 120 }, { 8, 97 } }, items = { { file = file, pos = 8, len = 17 } } })
  T.set(item, b, d, 100); T.apply(item, "action=match")
  T.near("o match to project: tempo at the item", T.info(item).rate, 0.97, 1e-6)
  for _, cur in ipairs({ 0, 5, 20, 25, 35 }) do
    item = T.open({ markers = { { 0, 120 }, { 20, 140 }, { 30, 90 } }, items = { { file = file, len = 17 } } })
    T.set(item, b, d, 100); r.SetEditCurPos(cur, false, false)
    local before = T.snapshot(); T.apply(item, "action=setsession")
    T.check("o set session with a map, cursor " .. cur .. ": nothing changed", T.snapshot() == before)
    T.check("o set session with a map, cursor " .. cur .. ": reason given", T.status():find("tempo map") ~= nil)
  end
  for _, marker in ipairs({ false, true }) do
    item = T.open({ markers = marker and { { 0, 120 } } or nil, items = { { file = file, len = 17 } } })
    T.set(item, b, d, 100); r.SetEditCurPos(25, false, false); T.apply(item, "action=setsession")
    T.near("o set session without a map" .. (marker and " (one marker at 0)" or "") .. ": start", T.grid(0).bpm, 100, 0.001)
    T.near("o set session without a map" .. (marker and " (one marker at 0)" or "") .. ": later", T.grid(40).bpm, 100, 0.001)
  end
  item = T.open({ items = { { file = file, len = 17 } } })
  T.set(item, b, d, 100); T.apply(item, "action=tempomap;tempomode=constant"); T.apply(item, "action=stretch;quantize=grid")
  T.check("o project grid after a tempo map: no warning", not T.status():find("Insert Tempo Map first"), T.status())
  T.apply(item, "action=stretch;quantize=grid;userBpm=50")
  T.check("o project grid, BPM an octave away: no warning", not T.status():find("Insert Tempo Map first"), T.status())
  item = T.open({ tempo = 140, items = { { file = file, len = 17 } } })
  T.set(item, b, d, 100); T.apply(item, "action=stretch;quantize=grid")
  T.check("o project grid without a tempo map: warning", T.status():find("Insert Tempo Map first") ~= nil, T.status())
  item = T.open({ items = { { file = file, len = 17 } } })
  T.set(item, b, d, 999, 6, 8)
  local before = T.snapshot()
  T.check("o 1498 quarter BPM refused", T.apply(item, "action=tempomap;tempomode=constant;userBpm=999") <= 0 and T.snapshot() == before and T.status():find("cannot use"), T.status())
  -- test hook: no NaN, infinity or text as numbers
  for _, bad in ipairs({ "0.5,nan,1.5", "0.5,inf", "0.5,x", "0.5,1e999" }) do
    r.ReaBeat_Test_SetBeats(item, bad, "0.5", 100, 4, 4)
    T.check("o hook rejects " .. bad, T.status():find("not a number") ~= nil, T.status())
  end
end

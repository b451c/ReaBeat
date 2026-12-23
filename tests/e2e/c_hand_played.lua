-- (c) Variable tempo map on a hand-played metronome take (tempo jumps from 100 to 173 BPM).
-- RED on v2.0.3: markers more than 25% away from the average were dropped and tempi outside
-- 40-240 folded by an octave: 26 of 47 markers, grid up to 6 quarters off.
return function(T)
  local b, d = {}, {}
  for line in io.lines(T.dir .. "fixtures/hand_played_clicks.txt") do
    local v = tonumber(line)
    if v then b[#b + 1] = v; if (#b - 1) % 4 == 0 then d[#d + 1] = v end end
  end
  local item = T.open({ tempo = 100, timebase = 1, items = { { file = T.wav("hand", b, 24), len = 24 } } })
  T.set(item, b, d, 98.4)
  T.check("c marker count == beats - 1", T.apply(item, "action=tempomap;tempomode=beats") == #b - 1)
  -- the first click is 3 ms after the project start: the bar line takes it over
  T.near("c steps of exactly 1 quarter", T.max_dev({ table.unpack(b, 3) }, function(t, i) return T.qn(t) - T.qn(b[i + 1]) - 1 end), 0, 1e-3)
  T.near("c every 4th click on a bar line", T.max_dev({ table.unpack(d, 2) }, T.bar_distance), 0, 1e-4)
  T.check("c variable bars", T.apply(item, "action=tempomap;tempomode=bars") == #d)
  T.near("c bars: every 4th click on a bar line", T.max_dev({ table.unpack(d, 2) }, T.bar_distance), 0, 1e-4)
end

-- (i) Sync to reference: both items on one grid, nothing outside them is touched.
-- RED on v2.0.3: reference not at a bar line (grid snapped away), every tempo marker of the
-- project deleted, alignment lost when the slave would have to start before 0, 6/8 reference.
local r = reaper
return function(T)
  local function heard(item, t)  -- project time of a source time that has a stretch marker
    local x = T.info(item)
    for _, m in ipairs(T.stretch(item)) do if math.abs(m.src - t) < 1e-5 then return x.pos + m.pos / x.rate end end
  end
  local function case(tag, o)
    local b, d = T.beats(0.53, 0.6, 26, o.per_bar or 4)
    local b2, d2 = T.beats(o.slave_t0 or 0.9, 0.5, 30, o.per_bar or 4)
    local ref, item = T.open({ timebase = 1, markers = o.markers, items = {
      { file = T.wav("s1", b, 17), pos = o.ref_pos or 1, len = 17 }, { file = T.wav("s2", b2, 17), pos = o.pos or 3, len = 17 } } })
    T.set(ref, b, d, 100, o.num, o.den); T.set(item, b2, d2, 120, o.num, o.den)
    local _, guid = r.GetSetMediaItemInfo_String(ref, "GUID", "", false)
    T.check("i " .. tag .. ": applied", T.apply(item, "action=sync;ref=" .. guid) > 0)
    local worst, down = 0, 0
    for i = 1, 26 do
      local x, y = heard(ref, b[i]), heard(item, b2[i])
      if x and y then
        worst = math.max(worst, math.abs((y - x) - (heard(item, b2[1]) - heard(ref, b[1]))))
      else worst = 99 end
    end
    for i = 1, #d do down = math.max(down, T.bar_distance(heard(ref, d[i]) or 99), T.bar_distance(heard(item, d2[i]) or 99)) end
    T.check("i " .. tag .. ": beats of both items run in parallel", worst < 0.001, string.format("max %.2f ms", worst * 1000))
    T.check("i " .. tag .. ": all downbeats on bar lines", down < 0.001, string.format("max %.2f ms", down * 1000))
    return ref, item, d, d2
  end
  local ref, item, d, d2 = case("reference at 1.0", {})
  T.near("i first downbeats coincide", heard(item, d2[1]) or -1, heard(ref, d[1]) or -2, 0.001)
  case("slave needs an earlier start than 0", { ref_pos = 0, slave_t0 = 2.9, pos = 0 })
  case("6/8", { num = 6, den = 8, per_bar = 2 })
  T.near("i 6/8: grid tempo in quarters", (select(3, r.TimeMap_GetTimeSigAtTime(0, 5))), 150, 0.01)
  case("song 2 of a project", { ref_pos = 41, pos = 44, markers = { { 0, 90 }, { 10, 95 }, { 20, 101 }, { 90, 77 } } })
  local kept = {}
  for _, m in ipairs(T.tempo_markers()) do kept[string.format("%.3f/%.0f", m.t, m.bpm)] = true end
  T.check("i tempo markers of other songs kept", kept["0.000/90"] and kept["10.000/95"] and kept["20.000/101"] and kept["90.000/77"])
end

-- (d) Project timebase "beats": tempo changes must not stretch or move audio items, and
-- tempo markers behind the item stay where they are.
-- RED on v2.0.3: the other items (all of them for Set session and sync) were time-stretched,
-- e.g. rate 1.0 -> 0.857, and later tempo markers moved from 20.0 to 23.6 s.
return function(T)
  local b, d = T.beats(0.53, 0.6, 18, 4)
  local b2, d2 = T.beats(0.9, 0.5, 22, 4)
  local f1, f2 = T.wav("tb1", b, 12), T.wav("tb2", b2, 12)
  local function same(tag, x, y, what)
    T.check(tag, math.abs(x.pos - y.pos) < 1e-6 and math.abs(x.len - y.len) < 1e-6 and math.abs(x.rate - y.rate) < 1e-9,
      string.format("%s pos %.4f->%.4f len %.4f->%.4f rate %.4f->%.4f", what, x.pos, y.pos, x.len, y.len, x.rate, y.rate))
  end
  for _, tempoenv in ipairs({ 0, 1 }) do
    for _, spec in ipairs({ "action=tempomap;tempomode=constant", "action=tempomap;tempomode=beats", "action=setsession", "action=sync" }) do
      local tag = "d envelope timebase " .. tempoenv .. ", " .. spec .. ": "
      local ref, item, other, later = T.open({ timebase = 1, tempoenv = tempoenv,
        markers = spec ~= "action=setsession" and { { 0, 120 }, { 20, 140 }, { 30, 90 } } or nil,
        items = { { file = f1, len = 12 }, { file = f2, len = 12 }, { file = f1, len = 12 }, { file = f1, pos = 25, len = 6 } } })
      T.set(ref, b, d, 100); T.set(item, b2, d2, 120)
      local target = spec == "action=sync" and item or ref
      if spec == "action=sync" then
        local _, guid = reaper.GetSetMediaItemInfo_String(ref, "GUID", "", false)
        spec = spec .. ";ref=" .. guid
      end
      local r0, o0, l0, i0 = T.info(ref), T.info(other), T.info(later), T.info(item)
      T.check(tag .. "applied", T.apply(target, spec) > 0)
      same(tag .. "analysed / reference item", r0, T.info(ref), "ref")
      same(tag .. "unrelated item", o0, T.info(other), "other")
      same(tag .. "item behind the map", l0, T.info(later), "later")
      -- Audio that plays along with the map, and other pieces of the recording, stay with it in later edits of the map
      local held = spec ~= "action=setsession"
      T.check(tag .. (held and "pinned to time" or "timebase setting restored"),
        T.info(other).attach == (held and 0 or o0.attach) and T.info(later).attach == (held and 0 or l0.attach),
        T.info(other).attach .. " " .. T.info(later).attach)
      if target == item then
        T.near(tag .. "slave rate", T.info(item).rate, 100 / 120, 1e-6)
        T.near(tag .. "slave length", T.info(item).len, i0.len * 1.2, 1e-5)
      else same(tag .. "second item", i0, T.info(item), "second") end
      if not spec:find("setsession") then
        local m = T.tempo_markers()
        T.near(tag .. "tempo marker behind the item stays", m[#m - 1] and m[#m - 1].t, 20, 1e-6)
        T.near(tag .. "last tempo marker stays", m[#m] and m[#m].t, 30, 1e-6)
      end
    end
  end
end

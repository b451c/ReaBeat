-- (p) Automation, automation items, project markers and regions stay at their times whatever the
-- timebase of the project or track is; the timebase settings themselves are kept.
-- RED on bb3b773: with timebase beats a point at 40 s moved to 47.9 s while the audio stayed.
local r = reaper
return function(T)
  local b, d = T.beats(0.53, 0.6, 30, 4)
  local b2, d2 = T.beats(0.9, 0.5, 36, 4)
  -- (not as long as a number of beats: audio cut to the tempo of the project goes along with "Set project tempo", test 4)
  local f, f2 = T.wav("po", {}, 20.2), T.wav("pp", {}, 20.2)
  for _, project in ipairs({ 0, 1, 2 }) do for _, track in ipairs({ -1, 1, 2 }) do
    for _, act in ipairs({ "tempomap;tempomode=constant", "tempomap;tempomode=beats", "setsession", "sync" }) do
      local name = string.format("p project %d, track %d, %s: ", project, track, act)
      local item, ref, other = T.open({ timebase = project, items = { { file = f, len = 20 }, { file = f2, pos = 3, len = 20 }, { file = f, pos = 30, len = 5 } } })
      T.set(item, b, d, 100); T.set(ref, b2, d2, 120)
      for i = 0, 2 do r.SetMediaTrackInfo_Value(r.GetTrack(0, i), "C_BEATATTACHMODE", track) end
      r.SetMediaItemInfo_Value(other, "C_BEATATTACHMODE", 1); r.SetMediaItemInfo_Value(other, "C_AUTOSTRETCH", 1)
      local tr = r.GetTrack(0, 2)
      r.SetOnlyTrackSelected(tr); r.Main_OnCommand(40406, 0)
      local env = r.GetTrackEnvelopeByName(tr, "Volume")
      for _, t in ipairs({ 10, 40 }) do r.InsertEnvelopePoint(env, t, 0.5, 0, 0, false, true) end
      r.Envelope_SortPoints(env); r.InsertAutomationItem(env, -1, 50, 6)
      r.AddProjectMarker(0, false, 33, 0, "M", 1); r.AddProjectMarker(0, true, 40, 50, "R", 2); r.UpdateTimeline()
      local function dump()
        local o = {}
        for i = 0, r.CountEnvelopePoints(env) - 1 do o[#o + 1] = string.format("%.4f", (select(2, r.GetEnvelopePoint(env, i)))) end
        o[#o + 1] = string.format("AI %.4f+%.4f", r.GetSetAutomationItemInfo(env, 0, "D_POSITION", 0, false), r.GetSetAutomationItemInfo(env, 0, "D_LENGTH", 0, false))
        for i = 0, 1 do local _, _, p, e, n = r.EnumProjectMarkers(i); o[#o + 1] = string.format("%s %.4f-%.4f", n, p, e) end
        local x = T.info(other)
        o[#o + 1] = string.format("item %.4f+%.4f x%.4f %g/%g", x.pos, x.len, x.rate, x.attach, r.GetMediaItemInfo_Value(other, "C_AUTOSTRETCH"))
        o[#o + 1] = "track " .. r.GetMediaTrackInfo_Value(tr, "C_BEATATTACHMODE")
        return table.concat(o, " ")
      end
      local before = dump()
      T.apply(item, "action=" .. act .. (act == "sync" and ";ref=" .. T.guid(ref) or ""))
      T.check(name .. "everything stays", dump() == before, dump() == before and nil or before .. " -> " .. dump())
      -- and it still follows later edits of the user, i.e. the settings are back
      local moves = project > 0 or track > 0
      r.SetTempoTimeSigMarker(0, -1, 25, -1, -1, 77, 0, 0, false); r.UpdateTimeline()
      T.check(name .. "own timebase active again", (math.abs(select(2, r.GetEnvelopePoint(env, r.CountEnvelopePoints(env) - 1)) - 40) > 0.01) == moves)
    end
  end end
end

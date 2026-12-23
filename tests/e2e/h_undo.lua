-- (h) One undo restores the project after every action.
-- Guard test: GREEN on v2.0.3 as well, RED when an action opens a second undo point.
local r = reaper
return function(T)
  local b, d = T.beats(0.53, 0.6, 18, 4)
  local b2, d2 = T.beats(0.9, 0.5, 22, 4)
  local f1, f2 = T.wav("un1", b, 12), T.wav("un2", b2, 12)
  -- (Set session is refused in a project with a tempo map: o_match_and_session.lua)
  for _, spec in ipairs({ "action=stretch;quantize=off", "action=stretch;quantize=grid", "action=tempomap;tempomode=constant",
      "action=tempomap;tempomode=beats", "action=match;align=1", "action=setsession", "action=click", "action=sync" }) do
    local item, ref = T.open({ timebase = 1, tempoenv = 1, markers = spec ~= "action=setsession" and { { 0, 120 }, { 20, 140 }, { 30, 90 } } or nil,
      items = { { file = f1, pos = 1, len = 11, offs = 0.5 }, { file = f2, len = 12 }, { file = f1, pos = 25, len = 6 } } })
    T.set(item, b, d, 100); T.set(ref, b2, d2, 120)
    local _, guid = r.GetSetMediaItemInfo_String(ref, "GUID", "", false)
    r.Undo_OnStateChangeEx2(0, "baseline", -1, -1)
    local before = T.snapshot()
    T.apply(item, spec .. (spec == "action=sync" and ";ref=" .. guid or ""))
    T.check("h " .. spec .. ": changed something", T.snapshot() ~= before)
    r.Undo_DoUndo2(0)
    T.check("h " .. spec .. ": one undo restores everything", T.snapshot() == before)
  end
end

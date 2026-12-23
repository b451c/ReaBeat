-- (m) Another extension loaded a different ONNX Runtime. ReaBeat must load anyway and detect with its own copy.
-- The load order is REAPER's choice; "before ReaBeat" is the hard case (and the usual one on Linux and Windows).
-- Runs only when the runner got the ortclash extension; k_detect repeats the full detection test.
local r = reaper
return function(T)
  local info = r.OrtClash_Info and r.OrtClash_Info() or "extension not loaded"
  T.check("m another ONNX Runtime is loaded", info:find("^ONNX Runtime ") ~= nil, info)
  local clicks = T.beats(0.5, 0.5, 60, 4)
  local item = T.open({ items = { { file = T.wav("clash", clicks, 31), pos = 0, len = 31 } } })
  local n, reason, _, tempo = r.ReaBeat_Test_Detect(item, "", "")
  if n == -2 then T.log("SKIP  m: model not installed"); return end
  T.check("m detection works", n >= 58, n > 0 and tostring(n) or reason)
  T.near("m tempo", tempo, 120, 0.05)
end

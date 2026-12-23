-- (z) Another extension loaded a different ONNX Runtime. ReaBeat must load anyway and detect with its own copy.
-- The hard case is an extension that loads before ReaBeat; the runners arrange that.
-- Runs only when the runner got the ortclash extension; k_detect repeats the full detection test.
local r = reaper
return function(T)
  local info = r.OrtClash_Info and r.OrtClash_Info() or "extension not loaded"
  T.check("z another ONNX Runtime was there first", info:find("loaded before ReaBeat", 1, true) ~= nil, info)
  local clicks = T.beats(0.5, 0.5, 60, 4)
  local item = T.open({ items = { { file = T.wav("clash", clicks, 31), pos = 0, len = 31 } } })
  local n, reason, _, tempo = r.ReaBeat_Test_Detect(item, "", "")
  if n == -2 then T.log("SKIP  z: model not installed"); return end
  T.check("z detection works", n >= 58, n > 0 and tostring(n) or reason)
  T.near("z tempo", tempo, 120, 0.05)
end

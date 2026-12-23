-- (y) No ONNX Runtime file next to the plugin: ReaBeat loads, everything except detection works,
-- and detection says what is missing. Runs alone, started with "none" as the runner's ORT argument.
local r = reaper
return function(T)
  local item = T.open({ items = { { file = T.wav("click", { 0.5, 1, 1.5, 2 }, 3), pos = 0, len = 3 } } })
  local code, reason = r.ReaBeat_Test_Detect(item, "", "")
  T.check("y detection fails with its own code", code == -6, tostring(code))
  T.check("y the reason names the missing file",
    reason:find("reabeat_onnxruntime-", 1, true) ~= nil and reason:find("is missing", 1, true) ~= nil, reason)
  T.check("y same text in the status", T.status():find(reason, 1, true) ~= nil, T.status())
  T.set(item, { 0.5, 1, 1.5, 2 }, { 0.5 }, 120)
  T.check("y actions still work", T.apply(item, "action=stretch;quantize=off") >= 4)
end

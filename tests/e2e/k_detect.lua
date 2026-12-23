-- (k) The real detection, then an action on its result, with the ReaBeat window closed.
-- Needs the model (~/.reabeat/models or next to the plugin); skipped without it.
local r = reaper
local function numbers(csv)
  local o = {}
  for v in csv:gmatch("[^,]+") do o[#o + 1] = tonumber(v) end
  return o
end
return function(T)
  if not T.check("k detect hook registered", r.ReaBeat_Test_Detect ~= nil) then return end
  local bpm, offs = 123.4, 1.75
  local clicks = T.beats(0.5, 60 / bpm, 130, 4)
  local file = T.wav("detect", clicks, clicks[#clicks] + 1)
  local item = T.open({ items = { { file = file, pos = 1, len = 50, offs = offs } } })

  local n, beats_csv, downbeats_csv, tempo, num, den, confidence = r.ReaBeat_Test_Detect(item, "", "")
  T.log("      " .. T.status())
  if n == -2 then T.log("SKIP  k: model not installed"); return end
  local beats, downbeats = numbers(beats_csv), numbers(downbeats_csv)
  T.check("k beats found", n >= 128 and n <= 135, tostring(n))
  T.check("k beat list complete (longer than 1024 characters)", #beats == n and #beats_csv > 1024, #beats .. " of " .. n)
  T.near("k tempo", tempo, bpm, 0.05)
  T.check("k meter and confidence", num > 0 and den > 0 and confidence > 0.9, string.format("%d/%d %.2f", num, den, confidence))

  -- source-absolute: the trimmed item start must not shift anything. (The model may add a
  -- beat before the first and after the last click, so look from the clicks.)
  local worst, sum = 0, 0
  for _, c in ipairs(clicks) do
    local best = math.huge
    for _, b in ipairs(beats) do if math.abs(b - c) < math.abs(best) then best = b - c end end
    worst = math.max(worst, math.abs(best)); sum = sum + best
  end
  T.near("k a beat at every click", worst, 0, 0.012)
  local step = 60 / bpm
  T.near("k no beat off the click grid", T.max_dev(beats, function(b)
    local x = (b - clicks[1]) / step
    return (x - math.floor(x + 0.5)) * step end), 0, 0.03)
  T.log(string.format("      mean offset %+.1f ms, largest %.1f ms", sum / #clicks * 1000, worst * 1000))
  T.near("k every downbeat is a beat", T.max_dev(downbeats, function(d)
    local best = math.huge
    for _, b in ipairs(beats) do best = math.min(best, math.abs(b - d)) end
    return best end), 0, 1e-6)

  for _, mode in ipairs({ "constant", "beats" }) do
    T.check("k tempo map (" .. mode .. ") from the detected beats", T.apply(item, "action=tempomap;tempomode=" .. mode) > 0)
    T.near("k clicks on the project's beats (" .. mode .. ")", T.max_dev(clicks, function(c)
      if c < offs + 1 or c > offs + 49 then return 0 end  -- outside the trimmed item
      local q = T.qn(1 + c - offs)
      return (q - math.floor(q + 0.5)) * step end), 0, 0.015)
  end
  T.check("k stretch markers from the detected beats", T.apply(item, "action=stretch;quantize=off") > 90)
  T.near("k markers sit on detected beats", T.max_dev(T.stretch(item), function(m)
    local best = math.abs(m.src - offs)  -- a marker at the item start is allowed
    for _, b in ipairs(beats) do best = math.min(best, math.abs(b - m.src)) end
    return best end), 0, 1e-5)

  -- a failure is a code plus a reason, and no earlier result stays behind
  local silent = T.open({ items = { { file = T.wav("silent", {}, 5), pos = 0, len = 5 } } })
  T.set(silent, { 1, 2, 3 }, { 1 }, 60)
  local code, reason = r.ReaBeat_Test_Detect(silent, "", "")
  T.check("k silence gives an error", code == -4 and reason:lower():find("silent") ~= nil, code .. " " .. reason)
  T.check("k nothing to apply after a failure", T.apply(silent, "action=stretch;quantize=off") == -1)
end

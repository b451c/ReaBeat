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
  local whole = T.open({ items = { { file = file, pos = 1, len = clicks[#clicks] + 1 } } })

  local n, beats_csv, downbeats_csv, tempo, num, den, confidence = r.ReaBeat_Test_Detect(whole, "", "")
  T.log("      " .. T.status())
  if n == -2 then T.log("SKIP  k: model not installed"); return end
  local beats, downbeats = numbers(beats_csv), numbers(downbeats_csv)
  T.check("k beats found", n >= 128 and n <= 135, tostring(n))
  T.check("k beat list complete (longer than 1024 characters)", #beats == n and #beats_csv > 1024, #beats .. " of " .. n)
  T.near("k tempo", tempo, bpm, 0.05)
  T.check("k meter and confidence", num > 0 and den > 0 and confidence > 0.9, string.format("%d/%d %.2f", num, den, confidence))

  -- An item that plays a part of the file gets the beats of that part, at the same places in
  -- the file: the trimmed start must not shift anything
  local item = T.open({ items = { { file = file, pos = 1, len = 50, offs = offs } } })
  local n2, part_csv, _, tempo2 = r.ReaBeat_Test_Detect(item, "", "")
  local part, inside = numbers(part_csv), {}
  for _, b in ipairs(beats) do if b >= offs and b <= offs + 50 then inside[#inside + 1] = b end end
  T.check("k a trimmed item gets its own beats", n2 == #inside and part[1] >= offs - 0.002 and part[#part] <= offs + 50.002,
    string.format("%d, wanted %d", n2, #inside))
  T.near("k at the same places in the file", T.max_dev(part, function(b)
    local best = math.huge
    for _, w in ipairs(inside) do best = math.min(best, math.abs(w - b)) end
    return best end), 0, 0.005)
  T.near("k and the same tempo", tempo2, tempo, 0.02)

  -- (The model may add a beat before the first and after the last click, so look from the clicks.)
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

  -- 100 BPM for a minute, then 130: each part has its own BPM, and Match Tempo uses it. Up to
  -- 2.1.3 both items got the one BPM of the whole file.
  local two = T.beats(0.5, 0.6, 100, 4)
  for _, c in ipairs((T.beats(60.5, 60 / 130, 130, 4))) do two[#two + 1] = c end
  local recording = T.wav("two tempi", two, 121)
  for _, case in ipairs({ { 20.3, 100 }, { 75.3, 130 } }) do
    local from, want = case[1], case[2]
    local cut = T.open({ tempo = 120, items = { { file = recording, pos = 2, len = 24, offs = from } } })
    local count, _, _, own = r.ReaBeat_Test_Detect(cut, "", "")
    T.near("k part at " .. want .. " BPM: its own tempo", own, want, 0.1)
    T.near("k part at " .. want .. " BPM: only its beats", count, 24 * want / 60, 1)
    T.check("k part at " .. want .. " BPM: Match Tempo", T.apply(cut, "action=match;align=0") > 0)
    T.near("k part at " .. want .. " BPM: rate", T.info(cut).rate, 120 / want, 0.001)
    -- the same part again, now that the item is shorter or longer on the timeline
    local again, _, _, same = r.ReaBeat_Test_Detect(cut, "", "")
    T.check("k part at " .. want .. " BPM: the same after Match Tempo", again == count and math.abs(same - own) < 0.01, again .. " beats, " .. same)
  end
  -- one bar out of a steady song: the BPM is that of the song
  local bar = T.open({ items = { { file = file, pos = 0, len = 4 * step - 0.05, offs = clicks[41] - 0.02 } } })
  local four, _, _, exact = r.ReaBeat_Test_Detect(bar, "", "")
  T.check("k one bar: four beats", four == 4, tostring(four))
  T.near("k one bar: the BPM of the song", exact, bpm, 0.1)

  -- a failure is a code plus a reason, and no earlier result stays behind
  local silent = T.open({ items = { { file = T.wav("silent", {}, 5), pos = 0, len = 5 } } })
  T.set(silent, { 1, 2, 3 }, { 1 }, 60)
  local code, reason = r.ReaBeat_Test_Detect(silent, "", "")
  T.check("k silence gives an error", code == -4 and reason:lower():find("silent") ~= nil, code .. " " .. reason)
  T.check("k nothing to apply after a failure", T.apply(silent, "action=stretch;quantize=off") == -1)
end

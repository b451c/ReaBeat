-- (f) /2 and x2 change the displayed tempo, not the beats: Straight must not stretch more.
-- RED on v2.0.3 for /2: jitter decided which beats survived the duplicate filter
-- (65 of 100 kept) and single gaps were stretched up to 2.00x.
return function(T)
  local b, d, seed = {}, {}, 7
  for i = 0, 99 do
    seed = (seed * 1103515245 + 12345) % 2147483648
    b[#b + 1] = 0.5 + i * 0.6 + (seed / 2147483648 - 0.5) * 0.016
    if i % 4 == 0 then d[#d + 1] = b[#b] end
  end
  local file = T.wav("half", b, 61)
  for _, bpm in ipairs({ 100, 50, 200 }) do
    for _, downs in ipairs({ 0, 1 }) do
      local tag = string.format("f BPM %d%s: ", bpm, downs == 1 and ", downbeats only" or "")
      local item = T.open({ items = { { file = file, len = 61 } } })
      T.set(item, b, d, 100)
      T.check(tag .. "one marker per beat", T.apply(item, "action=stretch;quantize=straight;userBpm=" .. bpm .. ";downbeatsOnly=" .. downs) == (downs == 1 and #d or #b))
      local lo, hi, m = 9, 0, T.stretch(item)
      for i = 2, #m do
        local ratio = (m[i].src - m[i - 1].src) / (m[i].pos - m[i - 1].pos)
        lo, hi = math.min(lo, ratio), math.max(hi, ratio)
      end
      T.check(tag .. "ratios within 0.97-1.03", lo >= 0.97 and hi <= 1.03, string.format("%.3f-%.3f", lo, hi))
    end
  end
end

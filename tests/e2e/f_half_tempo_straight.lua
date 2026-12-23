-- (f) The displayed BPM may be an octave away from the beats: after /2 or x2, and for material
-- above 185 BPM, where the reported tempo is folded down. Straight must follow the beats.
-- RED on v2.0.3 when the BPM is an octave low: jitter decided which beats survived the
-- duplicate filter (65 of 100 kept) and single gaps were stretched up to 2.00x.
return function(T)
  local function run(tag, step, jitter, n, bpms)
    local b, d, seed = {}, {}, 7
    for i = 0, n - 1 do
      seed = (seed * 1103515245 + 12345) % 2147483648
      b[#b + 1] = 0.5 + i * step + (seed / 2147483648 - 0.5) * 2 * jitter
      if i % 4 == 0 then d[#d + 1] = b[#b] end
    end
    local file, len = T.wav("half", b, b[#b] + 1), b[#b] + 1
    for _, bpm in ipairs(bpms) do
      for _, spec in ipairs({ "downbeatsOnly=0", "downbeatsOnly=1" }) do
        local name = string.format("f %s, BPM %g, %s: ", tag, bpm, spec)
        local item = T.open({ items = { { file = file, len = len } } })
        T.set(item, b, d, bpm)
        local want = spec == "downbeatsOnly=1" and #d or #b
        local got = T.apply(item, "action=stretch;quantize=straight;" .. spec)
        T.check(name .. "no beat dropped", got == want, got .. " of " .. want)
        local lo, hi, m = 9, 0, T.stretch(item)
        for i = 2, #m do
          local ratio = (m[i].src - m[i - 1].src) / (m[i].pos - m[i - 1].pos)
          lo, hi = math.min(lo, ratio), math.max(hi, ratio)
        end
        T.check(name .. "ratios within 0.97-1.03", lo >= 0.97 and hi <= 1.03, string.format("%.3f-%.3f", lo, hi))
        T.near(name .. "total length kept", (m[#m].pos - m[1].pos) - (m[#m].src - m[1].src), 0, 0.02)
      end
    end
  end
  run("100 BPM", 0.6, 0.008, 100, { 100, 50, 200 })
  run("194.2 BPM", 60 / 194.2, 0.004, 195, { 194.2, 97.1 })
end

-- (a) Stretch markers on a trimmed item must not move the audio.
-- RED on v2.0.3: it wrote the marker position source-absolute, so everything played
-- D_STARTOFFS / playrate late (1.75 s at rate 1.0, 1.17 s at rate 1.5).
return function(T)
  local clicks = T.beats(0.5, 0.5, 24, 4)
  local file = T.wav("trim", clicks, 13)
  for _, rate in ipairs({ 1.0, 1.5 }) do
    local tag = string.format("a rate %.1f: ", rate)
    local item = T.open({ items = { { file = file, pos = 1, len = 9 / rate, offs = 1.75, rate = rate } } })
    local before = T.render_onsets("trim_before", 12)
    local b, d = T.beats(0.5, 0.5, 24, 4)
    T.set(item, b, d, 120)
    -- The item plays 1.75 to 10.75 s: 18 beats. Those outside get markers too, it may become longer again
    T.check(tag .. "the 18 beats of the item are reported", T.apply(item, "action=stretch;quantize=off") == 18)
    T.check(tag .. "all 24 beats get a marker", reaper.GetTakeNumStretchMarkers(reaper.GetActiveTake(item)) == 24)
    local x = T.info(item)
    T.near(tag .. "pos == srcpos - D_STARTOFFS", T.max_dev(T.stretch(item), function(m) return m.pos - (m.src - x.offs) end), 0, 1e-6)
    local diff = T.onset_diff(before, T.render_onsets("trim_after", 12))
    T.check(tag .. "rendered audio unchanged (5 ms)", diff and diff <= 0.005, diff and string.format("%.0f ms", diff * 1000) or "different number of clicks")
  end
end

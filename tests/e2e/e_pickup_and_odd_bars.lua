-- (e) Pickup beats and bars of irregular length: every downbeat starts a bar.
-- RED on v2.0.3: Variable - beats ignored downbeats (bar lines one beat early after a pickup);
-- Variable - bars assumed a full bar between any two downbeats.
return function(T)
  local function run(tag, b, d, pos)
    local file = T.wav("pickup", b, b[#b] + 1)
    for _, mode in ipairs({ "beats", "bars" }) do
      local name = "e " .. tag .. ", " .. mode .. ": "
      local item = T.open({ items = { { file = file, pos = pos or 0, len = b[#b] + 1 } } })
      T.set(item, b, d, 100)
      T.check(name .. "applied", T.apply(item, "action=tempomap;tempomode=" .. mode) > 0)
      T.near(name .. "downbeats on bar lines", T.max_dev(d, function(t) return T.bar_distance((pos or 0) + t) end), 0, 1e-4)
      local from = mode == "beats" and 1 or nil
      for i, t in ipairs(b) do if not from and math.abs(t - d[1]) < 1e-9 then from = i end end
      local q = T.qn((pos or 0) + b[from])
      T.near(name .. "beats on quarters", T.max_dev({ table.unpack(b, from) }, function(t, i) return T.qn((pos or 0) + t) - q - (i - 1) end), 0, 1e-3)
    end
  end
  for _, k in ipairs({ 1, 2, 3 }) do run(k .. " pickup beat(s)", T.beats(0.53, 0.6, 24, 4, k)) end
  run("pickup, item at 7.3", (function() return T.beats(0.2, 0.6, 24, 4, 1) end)(), select(2, T.beats(0.2, 0.6, 24, 4, 1)), 7.3)
  -- one bar of 3 and one of 7 beats
  local b = T.beats(0.53, 0.6, 26, 4)
  run("bars of 4,3,7,4,4", b, { b[1], b[5], b[8], b[15], b[19], b[23] })
end

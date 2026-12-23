-- (b) The grid lands on the beats and the first downbeat starts a bar.
-- RED on v2.0.3: REAPER moves a marker with a time signature to the nearest bar line
-- (0.53 -> 0.0), so the whole grid was off by the distance to the old bar line.
local r = reaper
return function(T)
  local function case(tag, o)
    local num, den, qpb = o.num or 4, o.den or 4, o.qpb or 1
    local b, d = T.beats(o.t0, o.step, o.n or 33, o.per_bar or 4)
    local file = T.wav("phase", b, b[#b] + 1)
    local pos = o.pos or 0
    for _, mode in ipairs({ "constant", "bars", "beats" }) do
      local name = "b " .. tag .. ", " .. mode .. ": "
      local item = T.open({ items = { { file = file, pos = pos, len = b[#b] + 1 } } })
      T.set(item, b, d, 60 / o.step, num, den)
      T.check(name .. "markers inserted", T.apply(item, "action=tempomap;tempomode=" .. mode) > 0)
      if not o.snapped then T.near(name .. "first downbeat on a bar line", T.bar_distance(pos + d[1]), 0, 1e-5) end
      T.near(name .. "later downbeats on bar lines", T.max_dev({ table.unpack(d, 2) }, function(t) return T.bar_distance(pos + t) end), 0, 1e-4)
      -- a grid start moved to a bar line is absorbed by the first interval (beat or bar)
      local from = o.snapped and (mode == "bars" and 1 + (o.per_bar or 4) or 2) or 1
      local q = T.qn(pos + b[from])
      T.near(name .. "beat phase", T.max_dev({ table.unpack(b, from) }, function(t, i) return T.qn(pos + t) - q - (i - 1) * qpb end), 0, 1e-3)
      local n, dn = r.TimeMap_GetTimeSigAtTime(0, pos + d[2] + 0.1)
      T.check(name .. "time signature", n == num and dn == den, n .. "/" .. dn)
    end
  end
  case("first beat 0.53", { t0 = 0.53, step = 0.6 })
  case("item at 5.1", { t0 = 0.2, step = 0.55, pos = 5.1 })
  case("12 ms after a bar line", { t0 = 2.012, step = 0.6, snapped = true })
  case("3/4", { t0 = 0.53, step = 0.6, num = 3, per_bar = 3 })
  case("6/8", { t0 = 0.53, step = 0.6, num = 6, den = 8, per_bar = 2, qpb = 1.5 })
end

-- (v) After a passage at another tempo, Project grid and Sync came back to the nearest grid
-- line. The beats behind it were right, but the bar could be one beat out (three of 53 real
-- songs). Now the line is taken that puts the downbeats behind the passage on bar lines.
-- RED on ba866ed.
return function(T)
  local silent = T.wav("quiet", {}, 150)
  -- 40 beats of 0.6 s in bars of 4, a passage of n gaps, then bars of the given lengths
  local function song(n, gap, bars)
    local b, d, t = {}, {}, 0.5
    for i = 0, 39 do b[#b + 1] = t; if i % 4 == 0 then d[#d + 1] = t end; t = t + 0.6 end
    local first = #b + 1    -- the passage goes from here to beat `last`
    for _ = 1, n do b[#b + 1] = t; t = t + gap end
    local last = #b + 1
    for _, len in ipairs(bars) do
      if len > 0 then d[#d + 1] = t end
      for _ = 1, math.abs(len) do b[#b + 1] = t; t = t + 0.6 end
    end
    return b, d, first, last
  end
  local function same(len, count) local o = {}; for i = 1, count do o[i] = len end; return o end
  local function on_line(t) local q = T.qn(t); return math.abs(q - math.floor(q + 0.5)) end
  local function counted(item, b, first, last) return T.qn(T.heard(item, b[last])) - T.qn(T.heard(item, b[first])) end

  -- { name, gaps, length of a gap, bars behind it, grid beats of the passage }
  for _, c in ipairs({
      { "11.25 beats, bars go on after 12", 15, 0.45, same(4, 15), 12 },
      { "9.75 beats, bars go on after 9", 13, 0.45, { -3, table.unpack(same(4, 15)) }, 9 },
      { "one gap of 1.49 beats, bars go on after 2", 1, 0.894, { -2, table.unpack(same(4, 15)) }, 2 },
      { "one gap of 1.49 beats, bars go on after 1", 1, 0.894, { -3, table.unpack(same(4, 15)) }, 1 },
      { "11.25 beats, bars behind it disagree", 15, 0.45, same(5, 12), 11 },
      { "11.25 beats, no downbeat behind it", 15, 0.45, { -60 }, 11 },
      { "11.25 beats, three downbeats behind it", 15, 0.45, { 4, 4, 4, -40 }, 11 },
      { "9 beats, the bar line is too far away", 12, 0.45, same(4, 15), 9 },
    }) do
    local name, n, gap, bars, count = table.unpack(c)
    local b, d, first, last = song(n, gap, bars)
    local moves = name:find("go on") ~= nil
    local function check(tag, item)
      T.near(tag .. "grid beats of the passage", counted(item, b, first, last), count, 0.001)
      T.near(tag .. "beats behind it on the grid", T.max_dev(b, function(t, i) return i >= last and on_line(T.heard(item, t)) or 0 end), 0, 0.001)
      if moves then T.near(tag .. "every downbeat on a bar line", T.max_dev(d, function(t) return T.bar_distance(T.heard(item, t)) end), 0, 0.001) end
    end
    for _, tempo in ipairs({ 100, 104 }) do
      local item = T.open({ tempo = tempo, items = { { file = silent, len = b[#b] + 1 } } })
      T.set(item, b, d, 100); T.apply(item, "action=stretch;quantize=grid")
      check("v " .. name .. ", " .. tempo .. " BPM project: ", item)
    end
    local s, sd = T.beats(0.3, 0.5, 170, 4)
    for _, where in ipairs({ "reference", "slave" }) do
      local one, two = T.open({ items = { { file = silent, len = b[#b] + 1 }, { file = silent, pos = 3, len = 85 } } })
      T.set(one, b, d, 100); T.set(two, s, sd, 120)
      local ref, slave = one, two; if where == "slave" then ref, slave = two, one end
      T.apply(slave, "action=sync;ref=" .. T.guid(ref))
      check("v " .. name .. ", sync, in the " .. where .. ": ", one)
      T.near("v " .. name .. ", sync, in the " .. where .. ": the other item on the grid", T.max_dev(s, function(t) return on_line(T.heard(two, t)) end), 0, 0.001)
    end
  end

  -- twelve such gaps, each asking for half a beat more: that does not add up
  do
    local b, d, t = {}, {}, 0.5
    for _ = 1, 12 do
      for i = 0, 18 do b[#b + 1] = t; if i % 4 == 0 then d[#d + 1] = t end; t = t + (i == 18 and 0.894 or 0.6) end
    end
    local item = T.open({ tempo = 100, items = { { file = silent, len = 145 } } })
    T.set(item, b, d, 100); T.apply(item, "action=stretch;quantize=grid")
    T.near("v twelve gaps of 1.49 beats: the audio stays within 1.5 beats", T.max_dev(b, function(x) return T.heard(item, x) - x - (T.heard(item, b[1]) - b[1]) end), 0, 0.92)
    T.near("v twelve gaps of 1.49 beats: beats on the grid", T.max_dev(b, function(x) return on_line(T.heard(item, x)) end), 0, 0.001)
  end
end

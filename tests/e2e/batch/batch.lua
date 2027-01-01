-- Acceptance run on real songs: detect, apply every action to a fresh item, and
-- measure the result from what REAPER holds (stretch markers, tempo markers,
-- MIDI notes), never from the beat list alone. Started by run_macos.sh here.
--
-- Rates are playback rates between two stretch markers (source / item time, 1 = unchanged).
-- Shifts are seconds between where a marker is and where it was without stretching.
-- raw/NNN.txt holds the plain lists, one per line: name, then the values.
local r = reaper
local dir = debug.getinfo(1, "S").source:match("^@(.*[/\\])")
local T = dofile(dir .. "../lib.lua")
local out = os.getenv("REABEAT_BATCH") .. "/"
local EDGE = 10        -- seconds at both ends that count as intro / ending
local ON_GRID = 0.030  -- seconds

local function open(name) return assert(io.open(out .. name, "w")) end
local csv = { tracks = open("tracks.csv"), stretch = open("stretch.csv"), tempo = open("tempo.csv"), click = open("click.csv"),
  match = open("match.csv") }
local status = open("status.txt")
csv.tracks:write("track,file,length,detect_seconds,beats,downbeats,bpm,meter,confidence\n")
csv.stretch:write("track,action,markers,share_outside_0.93_1.07,share_outside_0.7_1.3,longest_outside_0.93_1.07,",
  "longest_outside_0.7_1.3,slowest,fastest,worst_10s_rate,worst_10s_at,largest_shift,largest_shift_at,last_shift,beats_on_grid\n")
csv.tempo:write("track,action,markers,jumps_15,jumps_30,jumps_30_body,largest_jump,largest_jump_at,",
  "downbeats_on_bars,beats_on_grid,item_moved,jumps_30_at,signature,signature_share\n")
csv.click:write("track,action,notes,beats,notes_on_beats,beats_with_note,worst_ms\n")
csv.match:write("track,action,rate,item_moved,start_moved,length_change,first_downbeat_off_bar,nearest_bar,bar_in_status\n")

-- How every plain success text of ActionRunner.cpp begins; some have details behind it. Anything
-- else - a warning, an error, the remark that only one pass of a loop was done - fails the check.
local SUCCESS = {
  "^Inserted %d+ stretch markers %(straight%)", "^Inserted %d+ stretch markers %(bars%)",
  "^Inserted %d+ stretch markers %(project grid%)", "^Inserted %d+ tempo markers?",
  "^MIDI click track: %d+ notes %- add an instrument to hear it", "^Item now plays at [%d.]+ BPM %(rate [%d.]+x%)",
  "^Grid set to [%d.]+ BPM, but many beats leave it%. If the tempo changes, use Variable %- bars$",   -- a song played without a click
}
-- Match had nothing to do. Nothing was applied, so the hook returns 0 (-1 in builds before that)
local FOLLOWS = "The item already follows the project grid - nothing to change"
local function plain_success(text)
  if text:find("looped item", 1, true) then return false end
  for _, pattern in ipairs(SUCCESS) do if text:find(pattern) then return true end end
  return false
end

local function row(file, ...)
  local t = { ... }
  for i, v in ipairs(t) do
    t[i] = type(v) == "number" and (v % 1 == 0 and string.format("%d", v) or string.format("%.4f", v))
      or '"' .. tostring(v):gsub('"', "'") .. '"'
  end
  file:write(table.concat(t, ","), "\n"); file:flush()
end

local function numbers(text)
  local t = {}
  for v in text:gmatch("[^,]+") do t[#t + 1] = tonumber(v) end
  return t
end

-- Distance from x to the nearest value of a sorted list
local function nearest(list, x)
  local lo, hi = 1, #list
  while lo < hi do
    local mid = (lo + hi) // 2
    if list[mid] < x then lo = mid + 1 else hi = mid end
  end
  return math.min(math.abs((list[lo] or 1e9) - x), math.abs((list[lo - 1] or 1e9) - x))
end

local function share(list, fn)
  local n = 0
  for _, v in ipairs(list) do if fn(v) then n = n + 1 end end
  return #list > 0 and n / #list or 0
end

-- A new project with the song at 0. ids: item and take GUID of the detected item,
-- so that the stored detection result belongs to this item as well.
local function fresh(file, ids, tempo, pos)
  T.open({ items = {}, timebase = 1, tempo = tempo })
  r.SetMediaTrackInfo_Value(r.GetMasterTrack(0), "B_MUTE", 1)
  r.InsertTrackAtIndex(0, false)
  local item = r.AddMediaItemToTrack(r.GetTrack(0, 0))
  local take = r.AddTakeToMediaItem(item)
  local source = r.PCM_Source_CreateFromFile(file)
  assert(source, "REAPER cannot open the file")
  r.SetMediaItemTake_Source(take, source)
  r.SetMediaItemInfo_Value(item, "D_LENGTH", (r.GetMediaSourceLength(source)))
  r.SetMediaItemInfo_Value(item, "D_POSITION", pos or 0)
  if ids then
    r.GetSetMediaItemInfo_String(item, "GUID", ids[1], true)
    r.GetSetMediaItemTakeInfo_String(take, "GUID", ids[2], true)
  end
  return item, { T.guid(item), select(2, r.GetSetMediaItemTakeInfo_String(take, "GUID", "", false)) }
end

-- Is a project time on a beat of REAPER's grid? parts = 2: or halfway between two
local function on_beat(t, parts)
  local num, den = r.TimeMap_GetTimeSigAtTime(0, t)
  local _, bar = r.TimeMap2_timeToBeats(0, t + 1e-5)
  local start = r.TimeMap2_beatsToTime(0, 0, bar)
  local count = (r.TimeMap2_timeToQN(0, t) - r.TimeMap2_timeToQN(0, start)) * den / 4
  -- beats of an x/8 meter are dotted quarters: any multiple of an eighth will do
  local line = r.TimeMap2_QNToTime(0, r.TimeMap2_timeToQN(0, start) + math.floor(count * parts + 0.5) / parts * 4 / den)
  return math.abs(line - t) <= ON_GRID
end

-- Share of the beats that are on the grid. times: where they are heard. Detected beats
-- may be eighths at the BPM shown (above 185 per minute)
local function share_on_grid(times)
  if #times < 2 then return 0 end
  local gaps = {}
  for i = 2, #times do
    local _, den = r.TimeMap_GetTimeSigAtTime(0, times[i])
    gaps[#gaps + 1] = (r.TimeMap2_timeToQN(0, times[i]) - r.TimeMap2_timeToQN(0, times[i - 1])) * den / 4
  end
  table.sort(gaps)
  local parts = gaps[#gaps // 2 + 1] < 0.75 and 2 or 1
  return share(times, function(t) return on_beat(t, parts) end)
end

local function map(list, fn)
  local t = {}
  for i, v in ipairs(list) do t[i] = fn(v) end
  return t
end

-- The BPM shown must be that of the beats. Half or double is right only where a steady song
-- is outside 78-185 BPM; a piece that drifts far is never folded into that range.
local function check_bpm(id, bpm, beats)
  local t = {}
  for i = 2, #beats do t[#t + 1] = beats[i] - beats[i - 1] end
  if #t < 8 then return end
  table.sort(t)
  local function at(share) return t[1 + math.floor(share * (#t - 1))] end
  local usual, drift = 60 / at(0.5), at(0.9) / at(0.1)
  local ratio = bpm / usual
  local folded = drift < 1.4 and (usual < 79 or usual > 184)
  T.check(id .. " BPM is that of the beats", folded or ratio > 0.625 and ratio < 1.6,
    string.format("shown %.1f, beats at %.1f, slowest / fastest %.2f", bpm, usual, drift))
end

local function measure_stretch(id, action, item, raw, beats)
  local m, x = T.stretch(item), T.info(item)
  local time, wide, wild, run_wide, run_wild, long_wide, long_wild = 0, 0, 0, 0, 0, 0, 0
  local slow, fast, worst, worst_at, shift, shift_at = 1, 1, 1, 0, 0, 0
  raw:write(action, ".pos"); for _, v in ipairs(m) do raw:write(string.format(" %.6f", v.pos)) end
  raw:write("\n", action, ".src"); for _, v in ipairs(m) do raw:write(string.format(" %.6f", v.src)) end
  raw:write("\n")
  local j = 1
  for i, v in ipairs(m) do
    local s = v.pos - (v.src - x.offs)
    if math.abs(s) > math.abs(shift) then shift, shift_at = s, v.src end
    if i > 1 then
      local len = v.pos - m[i - 1].pos
      local rate = (v.src - m[i - 1].src) / math.max(len, 1e-9)
      slow, fast = math.min(slow, rate), math.max(fast, rate)
      if rate < 0.93 or rate > 1.07 then wide = wide + len; run_wide = run_wide + len else run_wide = 0 end
      if rate < 0.7 or rate > 1.3 then wild = wild + len; run_wild = run_wild + len else run_wild = 0 end
      long_wide, long_wild = math.max(long_wide, run_wide), math.max(long_wild, run_wild)
    end
    while j < i and v.src - m[j + 1].src >= 10 do j = j + 1 end
    if v.src - m[j].src >= 10 then
      local rate = (v.src - m[j].src) / math.max(v.pos - m[j].pos, 1e-9)
      if math.abs(math.log(rate)) > math.abs(math.log(worst)) then worst, worst_at = rate, m[j].src end
    end
  end
  row(csv.stretch, id, action, #m, wide / x.len, wild / x.len, long_wide, long_wild, slow, fast, worst, worst_at,
    shift, shift_at, #m > 0 and m[#m].pos - (m[#m].src - x.offs) or 0,
    share_on_grid(map(beats, function(b) return T.heard(item, b) end)))
end

local function measure_tempo(id, action, item, beats, downbeats, raw)
  local x, m = T.info(item), {}
  local first = x.pos + (beats[1] - x.offs) / x.rate
  for _, v in ipairs(T.tempo_markers()) do
    -- Not part of the map: the project's old tempo before the first beat and behind the item
    local old = v.t < x.pos + 1e-6 and v.bpm == 120 and (first > x.pos + 0.005 or action == "map-constant")
    if not old and v.t > x.pos - 1e-6 and v.t < x.pos + x.len - 1e-3 then m[#m + 1] = v end
  end
  raw:write(action, ".time"); for _, v in ipairs(m) do raw:write(string.format(" %.6f", v.t)) end
  raw:write("\n", action, ".bpm"); for _, v in ipairs(m) do raw:write(string.format(" %.4f", v.bpm)) end
  raw:write("\n")
  local j15, j30, body, worst, worst_at, where = 0, 0, 0, 1, 0, {}
  for i = 2, #m do
    local jump = math.max(m[i].bpm / m[i - 1].bpm, m[i - 1].bpm / m[i].bpm)
    if jump > 1.15 then j15 = j15 + 1 end
    if jump > 1.30 then
      j30 = j30 + 1
      where[#where + 1] = string.format("%.1f", m[i].t)
      if m[i].t > x.pos + EDGE and m[i].t < x.pos + x.len - EDGE then body = body + 1 end
    end
    if jump > worst then worst, worst_at = jump, m[i].t end
  end
  local function heard(t) return x.pos + (t - x.offs) / x.rate end
  -- The signature at most of the downbeats
  local signature, most, counts = "", 0, {}
  for _, d in ipairs(downbeats) do
    local num, den = r.TimeMap_GetTimeSigAtTime(0, heard(d) + 1e-4)
    local s = num .. "/" .. den
    counts[s] = (counts[s] or 0) + 1
    if counts[s] > most then signature, most = s, counts[s] end
  end
  raw:write(action, ".sig"); for _, v in ipairs(m) do raw:write(string.format(" %d/%d", v.num, v.den)) end; raw:write("\n")
  row(csv.tempo, id, action, #m, j15, j30, body, worst, worst_at,
    share(downbeats, function(d) return T.bar_distance(heard(d)) <= ON_GRID end),
    share_on_grid(map(beats, heard)),
    math.max(math.abs(x.pos), math.abs(x.rate - 1)), table.concat(where, " "),
    signature, #downbeats > 0 and most / #downbeats or 0)
end

local function measure_click(id, action, item, beats, raw)
  local track = r.GetTrack(0, 1)
  local notes, audible = {}, {}
  for i = 0, track and r.CountTrackMediaItems(track) - 1 or -1 do
    local take = r.GetActiveTake(r.GetTrackMediaItem(track, i))
    if take and r.TakeIsMIDI(take) then
      for n = 0, select(2, r.MIDI_CountEvts(take)) - 1 do
        local _, _, _, ppq = r.MIDI_GetNote(take, n)
        notes[#notes + 1] = r.MIDI_GetProjTimeFromPPQPos(take, ppq)
      end
    end
  end
  table.sort(notes)
  for i, b in ipairs(beats) do audible[i] = T.heard(item, b) end
  raw:write(action, ".notes"); for _, v in ipairs(notes) do raw:write(string.format(" %.6f", v)) end; raw:write("\n")
  local worst = 0
  for _, n in ipairs(notes) do worst = math.max(worst, nearest(audible, n)) end
  row(csv.click, id, action, #notes, #beats,
    share(notes, function(n) return nearest(audible, n) <= ON_GRID end),
    share(audible, function(b) return nearest(notes, b) <= ON_GRID end), worst * 1000)
end

local function song(id, file, title)
  local item, ids = fresh(file)
  local start = r.time_precise()
  local n, b, d, bpm, num, den, confidence = r.ReaBeat_Test_Detect(item, "", "")
  local seconds = r.time_precise() - start
  status:write(string.format("%s detect -> %d  (%s)  %s\n", id, n, T.status(), title)); status:flush()
  if not T.check(id .. " detected", n > 0, n > 0 and string.format("%d beats, %.1f s", n, seconds) or b) then return end
  local beats, downbeats = numbers(b), numbers(d)
  row(csv.tracks, id, title, T.info(item).len, seconds, #beats, #downbeats, bpm, num .. "/" .. den, confidence)
  check_bpm(id, bpm, beats)
  local raw = open("raw/" .. id .. ".txt")
  raw:write("beats ", b:gsub(",", " "), "\ndownbeats ", d:gsub(",", " "), "\n")

  local function apply(it, action, spec)
    local from = r.time_precise()
    local count = r.ReaBeat_Test_Apply(it, spec)
    status:write(string.format("%s %s -> %d  (%s)  %.2f s\n", id, action, count, T.status(), r.time_precise() - from)); status:flush()
    local nothing_to_do = count <= 0 and spec:find("action=match", 1, true) and T.status() == FOLLOWS
    T.check(id .. " " .. action, nothing_to_do or count > 0 and plain_success(T.status()), T.status())
    return nothing_to_do or count > 0
  end
  -- Where the first downbeat is: signed distance to the nearest bar line, number of that bar
  local function first_bar(it)
    if not downbeats[1] then return 0, 0 end
    local t = T.heard(it, downbeats[1])
    local _, m = r.TimeMap2_timeToBeats(0, t)
    local a, b = r.TimeMap2_beatsToTime(0, 0, m), r.TimeMap2_beatsToTime(0, 0, m + 1)
    if t - a <= b - t then return t - a, m + 1 end
    return t - b, m + 2
  end
  local function match(it, action, align, more)
    local was = T.info(it)
    if not apply(it, action, "action=match;align=" .. align .. (more or "")) then return end
    local x, text = T.info(it), T.status()
    local off, bar = first_bar(it)
    local tail = text:match("^Item now plays at [%d.]+ BPM %(rate [%d.]+x%)(.*)$")
    if tail then tail = tail:gsub("^, counted as [%d.]+ BPM, not [%d.]+", "") end  -- a fast song in half time
    if tail then tail = tail:gsub("%. Many of its beats leave the grid%. .*$", "") end
    local said = tail and tonumber(tail:match("^, first downbeat on bar (%-?%d+) of the project$"))
    row(csv.match, id, action, x.rate, x.pos - was.pos, x.offs - was.offs, x.len - was.len, string.format("%.6f", off), bar, said or "")
    if tail then
      -- 30 ms is what the plugin calls on the bar; the exact distance is in match.csv
      local beside = tonumber(tail:match("^, first downbeat (%d+) ms off the bar$"))
      T.check(id .. " " .. action .. ": the bar in the status", tail == "" or (align == 1
          and (said == bar and math.abs(off) < ON_GRID or beside and math.abs(math.abs(off) * 1000 - beside) < 1 and math.abs(off) >= ON_GRID - 0.0005)),
        string.format("first downbeat %.1f ms from bar %d, status '%s'", off * 1000, bar, text))
    end
    return x, was, off, said
  end
  local function prepared(what, ...)
    local it, done = fresh(file, ids), true
    for _, spec in ipairs({ ... }) do done = r.ReaBeat_Test_Apply(it, spec) > 0 and done end
    T.check(id .. " before match on " .. what, done and #T.tempo_markers() > 0 and (select("#", ...) < 2 or #T.stretch(it) > 0),
      string.format("%d tempo markers, %d stretch markers", #T.tempo_markers(), #T.stretch(it)))
    return it
  end
  -- An item lying on a tempo map made from itself is in time with the project already: Match to
  -- Project changes nothing, with and without "Align first downbeat to bar". After Project grid
  -- the numbers are only written down: with alignment a song may move if most of its downbeats
  -- are not on bar lines.
  local function match_after(mode)
    for align = 0, 1 do
      local suffix = mode .. (align == 1 and "-align" or "")
      local it = prepared(suffix, "action=tempomap;tempomode=" .. mode)
      local x, was = match(it, "match-on-" .. suffix, align)
      if x then
        local name = id .. " match-on-" .. suffix
        T.near(name .. ": rate", x.rate, 1, 1e-9)
        T.near(name .. ": position", x.pos, was.pos, 1e-9)
        T.near(name .. ": start in the source", x.offs, was.offs, 1e-9)
        T.near(name .. ": length", x.len, was.len, 1e-9)
      end
      it = prepared(suffix .. " and grid", "action=tempomap;tempomode=" .. mode, "action=stretch;quantize=grid")
      match(it, "match-after-grid-on-" .. suffix, align)
    end
  end
  -- In a project at another tempo the item is aligned, but its start is never cut.
  -- typed: the BPM to play at, given by the user instead of the project's
  local function match_at(tempo, pos, typed)
    local name = "match-" .. (typed and "typed" or "at-" .. tempo) .. (pos and "-from-" .. pos or "") .. "-align"
    local x, was, off, said = match(fresh(file, ids, tempo, pos), name, 1, typed and string.format(";target=%.6f", typed))
    if not x then return end
    T.check(id .. " " .. name .. ": not before the project start", x.pos >= 0, string.format("%.6f", x.pos))
    T.near(id .. " " .. name .. ": start in the source", x.offs, was.offs, 1e-9)
    T.near(id .. " " .. name .. ": plays the same part of the source", x.len * x.rate, was.len, 1e-6)
    if typed and downbeats[1] then
      -- Only one bar can be on a line of the project: that of the first downbeat. An item that
      -- would begin up to 30 ms before the project stays at 0, and the status names no bar.
      local held = x.pos == 0 and off > 0.001 and off < ON_GRID and not said
      T.check(id .. " " .. name .. ": first downbeat on a bar line", held or math.abs(off) <= 0.002 and said ~= nil,
        string.format("%.1f ms%s, status '%s'", off * 1000, held and ", item left at 0" or "", T.status()))
    end
  end
  for _, mode in ipairs({ "straight", "bars" }) do
    local it = fresh(file, ids)
    if apply(it, mode, "action=stretch;quantize=" .. mode) then measure_stretch(id, mode, it, raw, beats) end
  end
  -- A part that begins at a downbeat, somewhere between two bar lines: nothing of it may be cut off
  for _, mode in ipairs({ "straight", "bars", "grid" }) do for _, pos in ipairs({ 0.4, 3, 7.7 }) do
    local it = fresh(file, ids, 113)
    local cut = downbeats[math.min(6, #downbeats)]
    if cut then
      local rate = T.info(it).rate
      r.SetMediaItemTakeInfo_Value(r.GetActiveTake(it), "D_STARTOFFS", cut)
      r.SetMediaItemInfo_Value(it, "D_POSITION", pos)
      r.SetMediaItemInfo_Value(it, "D_LENGTH", 20 / rate)
      r.ReaBeat_Test_Apply(it, "action=stretch;quantize=" .. mode)
      local x, name = T.info(it), string.format("%s part at %g, %s", id, pos, mode)
      T.check(name .. ": the first beat is still in the item", T.heard(it, cut) >= x.pos - 0.0011, string.format("%.1f ms, %s", (T.heard(it, cut) - x.pos) * 1000, T.status()))
      if mode == "grid" then
        T.check(name .. ": and at its start", T.heard(it, cut) <= x.pos + 0.0305, string.format("%.1f ms", (T.heard(it, cut) - x.pos) * 1000))
      end
    end
  end end
  local it = fresh(file, ids)
  if apply(it, "map-constant", "action=tempomap;tempomode=constant") then
    measure_tempo(id, "map-constant", it, beats, downbeats, raw)
    if apply(it, "grid", "action=stretch;quantize=grid") then measure_stretch(id, "grid", it, raw, beats) end
  end
  match_after("constant")
  for _, mode in ipairs({ "beats", "bars" }) do
    it = fresh(file, ids)
    if apply(it, "map-" .. mode, "action=tempomap;tempomode=" .. mode) then
      measure_tempo(id, "map-" .. mode, it, beats, downbeats, raw)
      if mode == "bars" and apply(it, "click", "action=click") then measure_click(id, "click", it, beats, raw) end
      local grid = "grid-on-" .. mode
      if apply(it, grid, "action=stretch;quantize=grid") then measure_stretch(id, grid, it, raw, beats) end
    end
    match_after(mode)
  end
  match_at(120); match_at(100)
  match_at(120, 0, bpm * 1.05); match_at(120, 7.3, bpm * 1.05)
  raw:close()
end

local files, titles = {}, {}
for line in io.lines(out .. "files.txt") do
  if line ~= "" then
    files[#files + 1] = string.format("%smedia/%03d.%s", out, #files, line:match("[^.]*$"))
    titles[#titles + 1] = line:match("[^/\\]*$")
  end
end

local k = 0
local function step()
  k = k + 1
  if r.ReaBeat_Test_Detect and k <= #files then
    local ok, err = xpcall(song, debug.traceback, string.format("%03d", k - 1), files[k], titles[k])
    if not ok then T.check(titles[k] .. " ran to the end", false, tostring(err)) end
    return r.defer(step)
  end
  T.check("test hook registered", r.ReaBeat_Test_Detect ~= nil, "REABEAT_TEST_API=1")
  T.finish()
  for _, f in pairs(csv) do f:close() end
  status:close()
  r.Main_openProject("noprompt:" .. dir .. "../empty.rpp"); r.Main_OnCommand(40004, 0)
end
r.defer(step)

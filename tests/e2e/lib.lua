-- Shared helpers for the ReaBeat E2E tests. Needs only stock REAPER functions and
-- the hook that ReaBeat registers when REABEAT_TEST_API=1 is set at start.
-- Works in the folder given by REABEAT_E2E_WORK (generated media, projects, renders).
local r = reaper
local T = { passed = 0, failed = 0 }
local dir = debug.getinfo(1, "S").source:match("^@(.*[/\\])")
local work = (os.getenv("REABEAT_E2E_WORK") or (dir .. "work")) .. "/"
local log
local wav_serial = 0

function T.log(line)
  log = log or assert(io.open(work .. "results.txt", "w"))
  log:write(line, "\n"); log:flush()
  r.ShowConsoleMsg(line .. "\n")
end

function T.check(name, ok, detail)
  if ok then T.passed = T.passed + 1 else T.failed = T.failed + 1 end
  T.log((ok and "PASS  " or "FAIL  ") .. name .. (detail and ("  [" .. detail .. "]") or ""))
  return ok
end

function T.near(name, got, want, tol)
  return T.check(name, got ~= nil and math.abs(got - want) <= tol,
    string.format("got %s, want %.6f +/- %g", got and string.format("%.6f", got) or "nil", want, tol))
end

function T.finish()
  T.log(string.format("RESULT %d passed, %d failed", T.passed, T.failed))
  if log then log:close(); log = nil end
end

-- 16-bit mono WAV with a short burst at every time
function T.wav(name, times, dur)
  local sr, burst, out = 44100, {}, {}
  for i = 0, 1322 do
    local v = math.floor(0.6 * 32767 * math.sin(2 * math.pi * 1000 * i / sr) * (1 - i / 1323))
    burst[#burst + 1] = string.pack("<i2", v)
  end
  burst = table.concat(burst)
  local pos = 0
  for _, t in ipairs(times) do
    local at = math.floor(t * sr + 0.5)
    if at >= pos then
      out[#out + 1] = string.rep("\0\0", at - pos); out[#out + 1] = burst
      pos = at + 1323
    end
  end
  out[#out + 1] = string.rep("\0\0", math.max(0, math.floor(dur * sr) - pos))
  local data = table.concat(out)
  -- own file per call: Windows cannot overwrite a file that the open project still uses
  wav_serial = wav_serial + 1
  name = string.format("%s_%d", name, wav_serial)
  local f = assert(io.open(work .. name .. ".wav", "wb"))
  f:write("RIFF", string.pack("<I4", 36 + #data), "WAVEfmt ", string.pack("<I4I2I2I4I4I2I2", 16, 1, 1, sr, sr * 2, 2, 16),
    "data", string.pack("<I4", #data), data)
  f:close()
  return work .. name .. ".wav"
end

-- Open a generated project. o: tempo, timebase (1 = beats), tempoenv (1 = beats),
-- measoffs (measure offset of the project), markers = {{time, bpm}, ...}, items = {{file, pos, len, offs, rate, extra}, ...}
-- (one track per item). Returns the items.
function T.open(o)
  local tb = o.timebase or 0
  local L = { '<REAPER_PROJECT 0.1 "7.0" 1700000000', "  TIMELOCKMODE " .. tb,
    "  TEMPOENVLOCKMODE " .. (o.tempoenv or 0), "  SAMPLERATE 44100 1 0",
    string.format("  PROJOFFS 0 %d 0", o.measoffs or 0), string.format("  TEMPO %.10f 4 4", o.tempo or 120) }
  if o.markers then
    L[#L + 1] = "  <TEMPOENVEX\n    ACT 1 -1\n    VIS 1 0 1\n    DEFSHAPE 1 -1 -1"
    for _, m in ipairs(o.markers) do L[#L + 1] = string.format("    PT %.10f %.10f 1", m[1], m[2]) end
    L[#L + 1] = "  >"
  end
  for i, it in ipairs(o.items) do
    L[#L + 1] = string.format('  <TRACK\n    NAME t%d\n    <ITEM\n      POSITION %.10f\n      LENGTH %.10f\n      LOOP 0\n      %s\n      NAME i%d\n      SOFFS %.10f\n      PLAYRATE %.10f 1 0 -1 0 0.0025\n      <SOURCE WAVE\n        FILE "%s"\n      >\n    >\n  >',
      i, it.pos or 0, it.len, it.extra or "SEL 0", i, it.offs or 0, it.rate or 1, it.file)
  end
  L[#L + 1] = ">"
  local path = work .. "case.rpp"
  local f = assert(io.open(path, "w")); f:write(table.concat(L, "\n"), "\n"); f:close()
  r.Main_openProject("noprompt:" .. path)
  local items = {}
  for i = 0, r.CountMediaItems(0) - 1 do items[#items + 1] = r.GetMediaItem(0, i) end
  return table.unpack(items)
end

local function csv(t)
  local o = {}
  for i, v in ipairs(t) do o[i] = string.format("%.9f", v) end
  return table.concat(o, ",")
end

function T.set(item, beats, downbeats, bpm, num, den)
  return r.ReaBeat_Test_SetBeats(item, csv(beats), csv(downbeats), bpm, num or 4, den or 4)
end

function T.status() return r.ReaBeat_Test_GetStatus("") end

function T.apply(item, spec)
  local n = r.ReaBeat_Test_Apply(item, spec)
  T.log(string.format("      apply %s -> %d  (%s)", spec, n, T.status()))
  return n
end

-- n beats from t0, every `every`-th one a downbeat starting at index `first`
function T.beats(t0, step, n, every, first)
  local b, d = {}, {}
  for i = 0, n - 1 do
    b[#b + 1] = t0 + i * step
    if i >= (first or 0) and (i - (first or 0)) % every == 0 then d[#d + 1] = b[#b] end
  end
  return b, d
end

function T.info(item)
  local tk = r.GetActiveTake(item)
  return { pos = r.GetMediaItemInfo_Value(item, "D_POSITION"), len = r.GetMediaItemInfo_Value(item, "D_LENGTH"),
    rate = r.GetMediaItemTakeInfo_Value(tk, "D_PLAYRATE"), offs = r.GetMediaItemTakeInfo_Value(tk, "D_STARTOFFS"),
    attach = r.GetMediaItemInfo_Value(item, "C_BEATATTACHMODE") }
end

function T.stretch(item)
  local tk, o = r.GetActiveTake(item), {}
  for i = 0, r.GetTakeNumStretchMarkers(tk) - 1 do
    local _, pos, src = r.GetTakeStretchMarker(tk, i)
    o[#o + 1] = { pos = pos, src = src }
  end
  return o
end

function T.tempo_markers()
  local o = {}
  for i = 0, r.CountTempoTimeSigMarkers(0) - 1 do
    local _, t, _, _, bpm, num, den = r.GetTempoTimeSigMarker(0, i)
    o[#o + 1] = { t = t, bpm = bpm, num = num, den = den }
  end
  return o
end

-- Distance to the nearest bar line / beat number inside the bar / quarter-note position
function T.bar_distance(t)
  local _, m = r.TimeMap2_timeToBeats(0, t)
  return math.min(math.abs(t - r.TimeMap2_beatsToTime(0, 0, m)), math.abs(t - r.TimeMap2_beatsToTime(0, 0, m + 1)))
end
-- (asked 10 us late: quarters jump at a partial measure, and beats are stored as floats)
function T.qn(t) return r.TimeMap2_timeToQN(0, t + 1e-5) end

function T.max_dev(list, fn)
  local worst = 0
  for i, v in ipairs(list) do worst = math.max(worst, math.abs(fn(v, i))) end
  return worst
end

-- The grid at a time: distance to the nearest bar line, tempo, signature
function T.grid(t)
  local num, den, bpm = r.TimeMap_GetTimeSigAtTime(0, t + 1e-5)
  return { off = T.bar_distance(t), bpm = bpm, sig = num .. "/" .. den }
end

-- Smallest and largest playback rate between two stretch markers (1 = unchanged)
function T.rates(item)
  local m, lo, hi = T.stretch(item), 99, 0
  for i = 2, #m do
    local v = (m[i].src - m[i - 1].src) / (m[i].pos - m[i - 1].pos)
    lo, hi = math.min(lo, v), math.max(hi, v)
  end
  return lo, hi
end

-- Project time at which a source time plays, from REAPER's stretch markers
function T.heard(item, src)
  local x, m = T.info(item), T.stretch(item)
  local pos = src - x.offs
  if #m > 0 then
    local k = 1
    while k < #m - 1 and m[k + 1].src <= src do k = k + 1 end
    if src <= m[1].src or #m == 1 then pos = m[1].pos + src - m[1].src
    elseif src >= m[#m].src then pos = m[#m].pos + src - m[#m].src
    else pos = m[k].pos + (src - m[k].src) * (m[k + 1].pos - m[k].pos) / (m[k + 1].src - m[k].src) end
  end
  return x.pos + pos / x.rate
end

function T.guid(item) return select(2, r.GetSetMediaItemInfo_String(item, "GUID", "", false)) end

-- Everything an action may change, as text
function T.snapshot()
  local o = { "tracks " .. r.CountTracks(0), string.format("bpm %.6f", r.GetProjectTimeSignature2(0)) }
  for i = 0, r.CountMediaItems(0) - 1 do
    local it = r.GetMediaItem(0, i); local x = T.info(it)
    o[#o + 1] = string.format("item %d %.6f %.6f %.6f %.6f %g", i, x.pos, x.len, x.rate, x.offs, x.attach)
    for _, m in ipairs(T.stretch(it)) do o[#o + 1] = string.format(" sm %.6f %.6f", m.pos, m.src) end
  end
  for _, m in ipairs(T.tempo_markers()) do o[#o + 1] = string.format("tm %.6f %.6f %d/%d", m.t, m.bpm, m.num, m.den) end
  return table.concat(o, "\n")
end

-- Render the master mix (0..len) and return the start times of all bursts (1 ms grid)
function T.render_onsets(name, len)
  os.remove(work .. name .. ".wav")
  for k, v in pairs({ RENDER_SETTINGS = 0, RENDER_BOUNDSFLAG = 0, RENDER_STARTPOS = 0, RENDER_ENDPOS = len,
      RENDER_SRATE = 44100, RENDER_CHANNELS = 1, RENDER_ADDTOPROJ = 0 }) do r.GetSetProjectInfo(0, k, v, true) end
  r.GetSetProjectInfo_String(0, "RENDER_FILE", work, true)
  r.GetSetProjectInfo_String(0, "RENDER_PATTERN", name, true)
  r.GetSetProjectInfo_String(0, "RENDER_FORMAT", "evaw", true)
  r.Main_OnCommand(42230, 0)
  local f = io.open(work .. name .. ".wav", "rb")
  if not f then return nil end
  local d = f:read("a"); f:close()
  local p, ch, sr, bits, data = 13
  while p < #d - 8 do
    local id, size = d:sub(p, p + 3), string.unpack("<I4", d, p + 4)
    if id == "fmt " then _, ch, sr, _, _, bits = string.unpack("<I2I2I4I4I2I2", d, p + 8) end
    if id == "data" then data = p + 8; break end
    p = p + 8 + size + size % 2
  end
  local bytes, onsets, quiet = bits // 8, {}, 1e9
  local hop, frame = math.floor(sr / 1000), bytes * ch
  for ms = 0, (#d - data) // (frame * hop) - 1 do
    local peak = 0
    for i = 0, hop - 1, 4 do
      local v = string.unpack("<i" .. bytes, d, data + (ms * hop + i) * frame) / 2 ^ (bits - 1)
      peak = math.max(peak, math.abs(v))
    end
    if peak > 0.05 then
      if quiet > 100 then onsets[#onsets + 1] = ms / 1000 end
      quiet = 0
    else quiet = quiet + 1 end
  end
  return onsets
end

-- Largest difference between two onset lists, or nil if the counts differ
function T.onset_diff(a, b)
  if not a or not b or #a ~= #b or #a == 0 then return nil end
  return T.max_dev(a, function(v, i) return v - b[i] end)
end

T.dir, T.work = dir, work
return T

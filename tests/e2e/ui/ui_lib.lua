-- Helpers shared by the ReaBeat UI tests. The runner copies a test to
-- Scripts/__startup.lua of a private REAPER profile (see run_ui_test.py); needs
-- REABEAT_TEST_API=1 so that the ReaBeat_Test_* functions exist.

local U = {}
U.OUT = os.getenv("REABEAT_E2E_OUT")
U.SEP = package.config:sub(1, 1)
U.NAME = "Zażółć gęślą jaźń.wav"  -- made by run_ui_test.py
U.WAV = U.OUT .. U.SEP .. U.NAME
local OUT, SEP = U.OUT, U.SEP
local passed, failed = 0, 0

local function log(s)
  local f = io.open(OUT .. SEP .. "results.txt", "a")
  f:write(s .. "\n"); f:close()
end

local function check(name, ok, detail)
  if ok then passed = passed + 1 else failed = failed + 1 end
  log((ok and "PASS  " or "FAIL  ") .. name .. (detail and ("   [" .. tostring(detail) .. "]") or ""))
  return ok
end

-- ---- state ----------------------------------------------------------------

local function state()
  local line = reaper.ReaBeat_Test_UiState("")
  local t = { raw = line }
  for k, v in line:gmatch("([^=;]+)=([^;]*)") do t[k] = v end
  return t
end

local function nums(s)
  local r = {}
  for n in (s or ""):gmatch("-?[%d%.]+") do r[#r + 1] = tonumber(n) end
  return r
end

local function rect(s)
  local n = nums(s)
  if #n < 4 then return nil end
  return { x = n[1], y = n[2], w = n[3], h = n[4] }
end

local function sleep(sec)
  local t = reaper.time_precise() + sec
  while reaper.time_precise() < t do coroutine.yield() end
end

local function waitFor(fn, timeout)
  local t = reaper.time_precise() + timeout
  while true do
    if fn() then return true end
    if reaper.time_precise() > t then return false end
    coroutine.yield()
  end
end

local function round(v) return math.floor(v + 0.5) end

-- Centre and the four corners of a painted rect, a few pixels inside
local function points(r)
  local m = 4
  return {
    { "centre", r.x + r.w / 2, r.y + r.h / 2 },
    { "top-left", r.x + m, r.y + m }, { "top-right", r.x + r.w - m, r.y + m },
    { "bottom-left", r.x + m, r.y + r.h - m }, { "bottom-right", r.x + r.w - m, r.y + r.h - m },
  }
end

local function click(x, y, button, clicks)
  local function try() return reaper.ReaBeat_Test_UiClick(round(x), round(y), button or 1, clicks or 1) end
  local ret = try()
  -- Another window in front (shared test machine): wait for it to go away. If it
  -- stays, the check fails and names it.
  if ret == 2 then
    log("NOTE  waiting: " .. state().hit)
    local t0 = reaper.time_precise()
    waitFor(function() ret = try(); return ret ~= 2 end, 30)
    log(string.format("NOTE  waited %.1f s, now: %s", reaper.time_precise() - t0, state().hit))
  end
  return ret
end

local function clickOn(control)
  local r = rect(state()[control])
  if not r then return false end
  click(r.x + r.w / 2, r.y + r.h / 2)
  return state().hit == control
end

local function detect()
  if state().detected == "1" then return true end
  clickOn("detect")
  return waitFor(function() local s = state(); return s.detected == "1" and s.detecting == "0" end, 90)
end

local function setMode(control, mode)
  if state().mode ~= mode then clickOn(control) end
  return state().mode == mode
end

local function snapshot(name)
  local f = io.open(OUT .. SEP .. name .. ".state.txt", "w")
  f:write(state().raw); f:close()
  check(name .. " snapshot written", reaper.ReaBeat_Test_UiSnapshot(OUT .. SEP .. name .. ".png") == 1)
end

-- Inserts the test file on a new last track at time 0; returns item, take
local function addItem()
  local n = reaper.CountTracks(0)
  reaper.InsertTrackAtIndex(n, false)
  local track = reaper.GetTrack(0, n)
  reaper.SetOnlyTrackSelected(track)
  reaper.SetEditCurPos(0, false, false)
  reaper.InsertMedia(U.WAV, 0)
  local item = reaper.GetTrackMediaItem(track, 0)
  return item, item and reaper.GetActiveTake(item)
end

local function selectOnly(item)
  reaper.SelectAllMediaItems(0, false)
  if item then reaper.SetMediaItemSelected(item, true) end
  reaper.UpdateArrange()
  -- As a mouse click does. Undo restores the selection of the last undo point,
  -- so without this one the next undo would bring back an older selection.
  reaper.Undo_OnStateChangeEx2(0, "Change media item selection", -1, -1)
  sleep(0.5)  -- the window polls the selection
end

-- Runs the test as a coroutine, then quits REAPER with the window still open
local function run(main)
  reaper.SetMediaTrackInfo_Value(reaper.GetMasterTrack(0), "B_MUTE", 1)  -- real audio device on macOS
  local co = coroutine.create(main)
  local startAt = reaper.time_precise() + 1.5

  local function finish()
    log(string.format("SUMMARY passed=%d failed=%d", passed, failed))
    log("QUIT with the ReaBeat window open")
    reaper.Main_openProject("noprompt:" .. OUT .. SEP .. "blank.rpp")
    reaper.defer(function() reaper.Main_OnCommand(40004, 0) end)
  end

  local function tick()
    if reaper.time_precise() < startAt then return reaper.defer(tick) end
    local ok, err = coroutine.resume(co)
    if not ok then
      failed = failed + 1
      log("FAIL  script error: " .. tostring(err) .. "\n" .. debug.traceback(co))
      return finish()
    end
    if coroutine.status(co) == "dead" then return finish() end
    reaper.defer(tick)
  end
  tick()
end

for name, f in pairs({ log = log, check = check, state = state, nums = nums, rect = rect, sleep = sleep,
                       waitFor = waitFor, points = points, click = click, clickOn = clickOn, detect = detect,
                       setMode = setMode, snapshot = snapshot, addItem = addItem, selectOnly = selectOnly,
                       run = run }) do U[name] = f end
return U

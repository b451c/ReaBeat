-- ReaBeat UI end-to-end test. Runs as Scripts/__startup.lua inside a private
-- REAPER profile (see run_ui_test.py); needs REABEAT_TEST_API=1 so that the
-- ReaBeat_Test_* functions exist.
--
-- Everything is asserted on observable effects: REAPER's own stretch marker
-- count, the detection starting, the window size reported by the OS.

local OUT = os.getenv("REABEAT_E2E_OUT")
local SEP = package.config:sub(1, 1)
local NAME = "Zażółć gęślą jaźń.wav"  -- made by run_ui_test.py
local WAV = OUT .. SEP .. NAME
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

local function inside(px, py, r)
  return px >= r.x and px < r.x + r.w and py >= r.y and py < r.y + r.h
end

-- ---- helpers on the test item ------------------------------------------

local take
local function markerCount() return reaper.GetTakeNumStretchMarkers(take) end
local function clearMarkers()
  local n = markerCount()
  if n > 0 then reaper.DeleteTakeStretchMarkers(take, 0, n) end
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

local function workAreaHeight()
  local _, t, _, b = reaper.my_getViewport(0, 0, 0, 0, 0, 0, 0, 0, true)
  return math.abs(b - t)
end

-- ---- checks at one scale --------------------------------------------------

-- The layout needs about 520 logical pixels; on a low screen a large scale
-- cannot show everything
local function tooLow(scale)
  return nums(state().client)[2] / scale < 520
end

local function clicksHitControls(tag, scale)
  -- Detect: a click must start a detection (and a second one cancel it)
  for _, p in ipairs(points(rect(state().detect))) do
    click(p[2], p[3])
    local s = state()
    check(tag .. " Detect " .. p[1], s.detecting == "1", "hit=" .. s.hit)
    if s.detecting == "1" then
      clickOn("detect")
      waitFor(function() return state().detecting == "0" end, 60)
    end
  end

  -- The position where the control would be WITHOUT the scale must be dead
  if scale > 1 then
    local r = rect(state().detect)
    local px, py = (r.x + r.w / 2) / scale, (r.y + r.h / 2) / scale
    if not inside(px, py, r) then
      click(px, py)
      local s = state()
      check(tag .. " unscaled Detect position is not Detect", s.detecting == "0" and s.hit ~= "detect"
            and s.hit ~= "none" and not s.hit:find("covered"), "hit=" .. s.hit)
      if s.detecting == "1" then clickOn("detect"); waitFor(function() return state().detecting == "0" end, 60) end
    end
  end

  if not check(tag .. " detection completes", detect(), state().status) then return end
  if tooLow(scale) then log("SKIP  " .. tag .. " lower controls: the screen is too low"); return end

  -- Mode radios: the action mode must change
  for _, p in ipairs({ 1, 2, 3, 4, 5 }) do
    setMode("stretch", "2")
    local pt = points(rect(state().tempomap))[p]
    click(pt[2], pt[3])
    local s = state()
    check(tag .. " Tempo Map radio " .. pt[1], s.mode == "1", "mode=" .. s.mode .. " hit=" .. s.hit)
  end

  check(tag .. " stretch marker mode selected", setMode("stretch", "2"), "mode=" .. state().mode)

  -- Apply: REAPER itself must have stretch markers afterwards
  for i = 1, 5 do
    clearMarkers()
    local pt = points(rect(state().apply))[i]
    click(pt[2], pt[3])
    check(tag .. " Apply " .. pt[1], markerCount() > 10, markerCount() .. " markers, hit=" .. state().hit)
  end

  if scale > 1 then
    clearMarkers()
    local r = rect(state().apply)
    local px, py = (r.x + r.w / 2) / scale, (r.y + r.h / 2) / scale
    if not inside(px, py, r) then
      click(px, py)
      check(tag .. " unscaled Apply position is not Apply", markerCount() == 0 and state().hit ~= "apply"
            and state().hit ~= "none" and not state().hit:find("covered"), "hit=" .. state().hit)
    end
  end
  clearMarkers()
end

local function snapshot(name)
  local f = io.open(OUT .. SEP .. name .. ".state.txt", "w")
  f:write(state().raw); f:close()
  check(name .. " snapshot written", reaper.ReaBeat_Test_UiSnapshot(OUT .. SEP .. name .. ".png") == 1)
end

-- ---- the test -------------------------------------------------------------

local function main()
  log("REAPER " .. reaper.GetAppVersion())
  if not check("test API registered", reaper.APIExists("ReaBeat_Test_UiState")) then return end

  check("closed window: state is open=0", state().open == "0", state().raw)
  check("closed window: click returns 0", click(10, 10) == 0)
  check("closed window: snapshot returns 0", reaper.ReaBeat_Test_UiSnapshot(OUT .. SEP .. "x.png") == 0)

  reaper.InsertTrackAtIndex(0, false)
  reaper.SetOnlyTrackSelected(reaper.GetTrack(0, 0))
  reaper.InsertMedia(WAV, 0)
  local item = reaper.GetMediaItem(0, 0)
  if not check("test item inserted", item ~= nil) then return end
  take = reaper.GetActiveTake(item)
  reaper.SetMediaItemSelected(item, true)
  reaper.UpdateArrange()

  local cmd = reaper.NamedCommandLookup("_ReaBeat_ShowWindow")
  reaper.Main_OnCommand(cmd, 0)
  check("window opens", state().open == "1" and state().visible == "1", state().raw)
  check("model loads and Detect becomes available",
        waitFor(function() local s = state(); return s.detectEnabled == "1" and s.detectText == "Detect Beats" end, 30),
        state().detectText .. " / " .. state().status)

  waitFor(function() return state().source ~= "Select an audio item in REAPER" end, 2)
  check("non-ASCII file name", state().source == NAME .. "  (1:00)", state().source)

  -- JUCE event delivery (on Windows and macOS there is no pump of our own)
  local a = state(); sleep(1.0); local b = state()
  check("JUCE timers fire", tonumber(b.ticks) - tonumber(a.ticks) >= 10, a.ticks .. " -> " .. b.ticks)
  check("JUCE async callbacks complete", tonumber(b.asyncDone) >= tonumber(b.asyncPosted) - 1 and tonumber(b.asyncDone) > 0,
        b.asyncDone .. " of " .. b.asyncPosted)

  for _, pct in ipairs({ 100, 125, 150, 200 }) do
    local scale, tag = pct / 100, pct .. "%"
    reaper.ReaBeat_Test_UiSetScale(pct)
    sleep(0.4)
    local s = state()
    local c, p, wnd = nums(s.client), nums(s.peer), rect(s.window)
    local limit = workAreaHeight()
    check(tag .. " client width follows the scale", math.abs(c[1] - 500 * scale) <= 2, s.client)
    check(tag .. " client height follows the scale (or fills the work area)",
          math.abs(c[2] - 660 * scale) <= 3 or (660 * scale > limit - 60 and wnd.h <= limit), s.client .. " limit " .. limit)
    check(tag .. " content covers the client area", math.abs(p[1] - c[1]) <= 1 and math.abs(p[2] - c[2]) <= 1, s.peer .. " vs " .. s.client)

    clicksHitControls(tag, scale)

    s = state()
    local r = rect(s.apply)
    c = nums(s.client)
    if tooLow(scale) then log("SKIP  " .. tag .. " Apply is inside the window: the screen is too low")
    else check(tag .. " Apply is inside the window", r and r.y + r.h <= c[2] and r.x + r.w <= c[1], tostring(s.apply) .. " in " .. s.client) end
    snapshot("scale-" .. pct)
  end

  -- BPM field through the real key path
  reaper.ReaBeat_Test_UiSetScale(125); sleep(0.3)
  setMode("stretch", "2")
  clickOn("bpm")
  local before = state().bpmText
  local how = reaper.ReaBeat_Test_UiType("\1" .. "127,5")
  check("typing 127,5 into BPM gives 127.5", state().bpmText == "127.5", before .. " -> " .. state().bpmText .. " (path " .. how .. ")")
  check("typing went through the peer's key path", how == 1, "path " .. how)
  clearMarkers()
  reaper.ReaBeat_Test_UiType("\1" .. "5")
  clickOn("apply")
  check("BPM 5 is refused", markerCount() == 0, markerCount() .. " markers, status: " .. state().status)
  clickOn("bpm")
  reaper.ReaBeat_Test_UiType("\1" .. "120.0")

  -- Return ends typing; Space is play/stop and Enter is Apply even right after
  -- a button was clicked (they used to press that button again)
  reaper.ReaBeat_Test_UiType("\n")
  setMode("tempomap", "1"); clickOn("stretch")
  -- Playback has to keep running, so watch it for a second
  local function watchPlay(want, seconds)
    local t0, last, trace = reaper.time_precise(), nil, {}
    repeat
      local now = reaper.GetPlayState()
      if now ~= last then
        trace[#trace + 1] = string.format("%.2fs:%d@%.2f", reaper.time_precise() - t0, now, reaper.GetPlayPosition())
        last = now
      end
      coroutine.yield()
    until reaper.time_precise() - t0 > seconds
    return last & 1 == want, table.concat(trace, " ") .. string.format(" cursor=%.2f", reaper.GetCursorPosition())
  end
  reaper.SetEditCurPos(0, false, false)  -- at the project end REAPER would stop at once
  local ret = reaper.ReaBeat_Test_UiType(" ")
  local ok, trace = watchPlay(1, 1)
  check("Space starts playback", ok, "path " .. ret .. " " .. trace)
  if ok then
    reaper.ReaBeat_Test_UiType(" ")
    ok, trace = watchPlay(0, 1)
    check("Space stops playback", ok, trace)
  end
  clearMarkers()
  reaper.ReaBeat_Test_UiType("\n")
  check("Enter applies", markerCount() > 10, markerCount() .. " markers")
  clearMarkers(); sleep(1.5)  -- the window notices and returns to beat mode

  -- Playback: beat flash / playhead need the 50 ms timer
  reaper.SetEditCurPos(0, false, false)
  reaper.Main_OnCommand(1007, 0); sleep(1.5)
  snapshot("playing-125")
  reaper.Main_OnCommand(1016, 0); sleep(0.3)

  -- Right double-click: two deletions, nothing added
  local w = rect(state().wave)
  if state().markerMode == "0" and w then
    local n0 = tonumber(state().beats)
    click(w.x + w.w * 0.5, w.y + w.h * 0.4, 2, 2)
    local n1 = tonumber(state().beats)
    check("right double-click only deletes", n1 == n0 - 2, n0 .. " -> " .. n1)
  else
    check("right double-click only deletes", false, "not in beat mode: " .. state().markerMode)
  end

  -- The dialog destroyed from outside (js_ReaScriptAPI, optional)
  if reaper.APIExists("JS_Window_Destroy") then
    local h = reaper.JS_Window_Find("ReaBeat", true)
    if check("found the ReaBeat dialog", h ~= nil) then
      reaper.JS_Window_Destroy(h); sleep(0.5)
      check("destroyed dialog: state is open=0", state().open == "0")
      reaper.Main_OnCommand(cmd, 0); sleep(0.7)
      local s = state()
      check("reopened after destruction, with content", s.open == "1" and s.peer == s.client, tostring(s.peer) .. " vs " .. tostring(s.client))
      local before = state()
      local hitIt = clickOn("tempomap")
      s = state()
      check("reopened window reacts", hitIt and s.mode == "1", string.format("hit=%s mode=%s radio=%s | before: visible=%s window=%s | after: visible=%s window=%s client=%s",
        s.hit, s.mode, tostring(before.tempomap), before.visible, tostring(before.window), s.visible, tostring(s.window), tostring(s.client)))
    end
  end

  -- Hide and show: same place, same size
  local w0 = state().window
  reaper.Main_OnCommand(cmd, 0); sleep(0.3)
  check("toggle hides the window", state().visible ~= "1")
  reaper.Main_OnCommand(cmd, 0); sleep(0.5)
  check("window comes back where it was", state().window == w0, w0 .. " -> " .. tostring(state().window))

  -- Docked
  setMode("stretch", "2")  -- now: in the docker this radio can lie below the taskbar
  reaper.ReaBeat_Test_UiSetScale(150); sleep(0.3)
  local floating = state().window
  reaper.ReaBeat_Test_UiDock(1); sleep(1.0)
  local s = state()
  check("docked", s.docked == "1" and s.visible == "1", s.raw)
  local c, p = nums(s.client), nums(s.peer)
  check("docked content covers the client area", math.abs(p[1] - c[1]) <= 1 and math.abs(p[2] - c[2]) <= 1, s.peer .. " vs " .. s.client)
  if detect() then
    local r = rect(state().tempomap)
    check("docked: stretch mode still selected", state().mode == "2", state().mode)
    local pt = r and points(r)[1]
    if check("docked 150%: radio is visible", r and r.y + r.h < c[2], tostring(state().tempomap)) then
      click(pt[2], pt[3]); check("docked 150%: Tempo Map radio", state().mode == "1", state().hit)
    end
    r = rect(state().detect)
    for _, q in ipairs(points(r)) do
      click(q[2], q[3]); local d = state()
      check("docked 150%: Detect " .. q[1], d.detecting == "1", "hit=" .. d.hit)
      if d.detecting == "1" then clickOn("detect"); waitFor(function() return state().detecting == "0" end, 60) end
    end
    detect()
  end
  snapshot("docked-150")

  reaper.Main_OnCommand(cmd, 0); sleep(0.5)
  check("docked: toggle hides", state().visible ~= "1")
  reaper.Main_OnCommand(cmd, 0); sleep(0.7)
  check("docked: toggle shows again", state().visible == "1" and state().docked == "1", state().raw)

  reaper.ReaBeat_Test_UiDock(0); sleep(0.7)
  s = state()
  check("undocked", s.docked == "0" and s.visible == "1")
  check("floating position restored", s.window == floating, floating .. " -> " .. s.window)
  snapshot("undocked-150")

  -- Going to 200% and back must not change the window (200% may not fit the screen)
  reaper.ReaBeat_Test_UiSetScale(100); sleep(0.3)
  local size = state().client
  reaper.ReaBeat_Test_UiSetScale(200); sleep(0.3)
  reaper.ReaBeat_Test_UiSetScale(100); sleep(0.3)
  check("100% -> 200% -> 100% keeps the size", state().client == size and size == "500,660", size .. " -> " .. state().client)

  -- A size chosen by the user scales along and is saved when REAPER quits with
  -- the window open (the runner reads the saved value: 540 690)
  check("user resize", reaper.ReaBeat_Test_UiResize(540, 690) == 1 and state().client == "540,690", state().client)
end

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

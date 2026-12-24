-- ReaBeat UI test 1: every control reacts where it is painted, at every UI
-- scale, floating and docked; window life cycle; typing and shortcuts.
--
-- Everything is asserted on observable effects: REAPER's own stretch marker
-- count, the detection starting, the window size reported by the OS.

local U = dofile(os.getenv("REABEAT_E2E_DIR") .. "/ui_lib.lua")
local OUT, SEP, NAME, WAV = U.OUT, U.SEP, U.NAME, U.WAV
local log, check, state, nums, rect = U.log, U.check, U.state, U.nums, U.rect
local sleep, waitFor, points, click, clickOn = U.sleep, U.waitFor, U.points, U.click, U.clickOn
local detect, setMode, snapshot, reveal = U.detect, U.setMode, U.snapshot, U.reveal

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

local function workAreaHeight()
  local w = rect(state().window)
  local _, t, _, b = reaper.my_getViewport(0, 0, 0, 0, w.x, w.y, w.x + w.w, w.y + w.h, true)
  return math.abs(b - t)
end

-- ---- checks at one scale --------------------------------------------------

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

  -- Mode radios: the action mode must change
  for _, p in ipairs({ 1, 2, 3, 4, 5 }) do
    setMode("stretch", "2")
    local pt = points(reveal("tempomap"))[p]
    click(pt[2], pt[3])
    local s = state()
    check(tag .. " Tempo Map radio " .. pt[1], s.mode == "1", "mode=" .. s.mode .. " hit=" .. s.hit)
  end

  check(tag .. " stretch marker mode selected", setMode("stretch", "2"), "mode=" .. state().mode)

  -- Apply: REAPER itself must have stretch markers afterwards
  for i = 1, 5 do
    clearMarkers()
    local pt = points(reveal("apply"))[i]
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

  U.place(U.FLOATPOS)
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
          math.abs(c[2] - 710 * scale) <= 3 or (710 * scale > limit - 60 and wnd.h <= limit), s.client .. " limit " .. limit)
    check(tag .. " content covers the client area", math.abs(p[1] - c[1]) <= 1 and math.abs(p[2] - c[2]) <= 1, s.peer .. " vs " .. s.client)

    if U.BACKING then
      check(tag .. " on the display asked for", tonumber(s.backing) == U.BACKING and tonumber(s.layerScale) == U.BACKING,
            "window " .. tostring(s.backing) .. " layer " .. tostring(s.layerScale) .. " display " .. tostring(s.display))
    end

    clicksHitControls(tag, scale)

    s = state()
    local r = rect(s.apply)
    c = nums(s.client)
    check(tag .. " Apply is inside the window", r and r.y + r.h <= c[2] and r.x + r.w <= c[1], tostring(s.apply) .. " in " .. s.client)
    snapshot("scale-" .. pct)
    if U.BACKING then snapshot("scale-" .. pct .. "-pixels", U.BACKING) end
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

  -- Right double-click: the beat goes, its neighbour stays, nothing is added
  local w = rect(state().wave)
  if state().markerMode == "0" and w then
    local n0 = tonumber(state().beats)
    click(w.x + w.w * 0.5, w.y + w.h * 0.4, 2, 2)
    local n1 = tonumber(state().beats)
    check("right double-click deletes one beat", n1 == n0 - 1, n0 .. " -> " .. n1)
  else
    check("right double-click deletes one beat", false, "not in beat mode: " .. state().markerMode)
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
    if state().edited == "1" then  -- asks before it replaces edited beats; not the point here
      clickOn("detect"); clickOn("detect")
      waitFor(function() return state().detecting == "0" end, 60)
    end
    local r = reveal("tempomap")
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
  check("100% -> 200% -> 100% keeps the size", state().client == size and (size == "500,710" or workAreaHeight() < 760), size .. " -> " .. state().client)

  -- A size chosen by the user scales along and is saved when REAPER quits with
  -- the window open (the runner reads the saved value: 540 690)
  check("user resize", reaper.ReaBeat_Test_UiResize(540, 690) == 1 and state().client == "540,690", state().client)
end

U.run(main)

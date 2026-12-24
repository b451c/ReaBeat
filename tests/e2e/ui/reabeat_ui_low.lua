-- ReaBeat UI test 4: low windows. Every control can be reached and reacts where
-- it is painted, and Apply is always in view: floating at fixed low sizes, and
-- in a low docker. Run with --dockheight 300.

local U = dofile(os.getenv("REABEAT_E2E_DIR") .. "/ui_lib.lua")
local check, state, rect, nums, sleep = U.check, U.state, U.rect, U.nums, U.sleep
local click, wheel, reveal, setMode = U.click, U.wheel, U.reveal, U.setMode

local function wholeInView(s, id)
  local r, v = rect(s[id]), rect(s["vis." .. id])
  return r and v and math.abs(r.w - v.w) < 0.6 and math.abs(r.h - v.h) < 0.6
end

-- Points at the centre and all corners of a control
local function reachable(id)
  local r = reveal(id)
  if not r then return id .. ": cannot be scrolled into view" end
  for _, p in ipairs(U.points(r)) do
    click(p[2], p[3], 1, 0)
    if state().hit ~= id then return id .. " " .. p[1] .. ": " .. state().hit end
  end
end

local function middle(id)
  local r = rect(state()["vis." .. id])
  if r then return r.x + r.w / 2, r.y + r.h / 2 end
end

local function everything(tag, take)
  for _, m in ipairs(U.MODES) do
    local name = tag .. " " .. m[1]
    if check(name .. " can be selected", setMode(m[1], m[2]), state().hit) then
      local s = state()
      check(name .. ": Apply and status in view", wholeInView(s, "apply") and wholeInView(s, "statusRect"),
            "apply " .. s.apply .. " status " .. s.statusRect .. " in " .. s.client)
      -- As left by the click on the action: its first option is in view
      -- (MIDI Click Track has none, and its hint gives way in a low window)
      local first, last = U.OPTIONS[m[1]][1] or m[1], U.OPTIONS[m[1]][#U.OPTIONS[m[1]]] or m[1]
      check(name .. ": first option in view after the click", wholeInView(s, first), tostring(s[first]) .. " view " .. s.viewport)
      local span = rect(s[last]).y + rect(s[last]).h - rect(s[m[1]]).y
      if span <= rect(s.viewport).h then
        check(name .. ": all options in view after the click", wholeInView(s, last), tostring(s[last]) .. " view " .. s.viewport)
      end
      U.checkLayout(name, s)
      U.snapshot(tag:gsub("%W+", "-") .. "-" .. m[1])

      local bad = {}
      for _, list in ipairs({ U.ALWAYS, U.OPTIONS[m[1]] }) do
        for _, id in ipairs(list) do
          -- Below 200 px the header is one row: no title, no Support button
          local gone = nums(s.content)[2] < 200 and (id == "title" or id == "support")
          if not gone then bad[#bad + 1] = reachable(id) end
        end
      end
      check(name .. ": every control reachable, all corners", #bad == 0, table.concat(bad, "; "))
    end
  end

  -- The wheel: scrolls over the actions, zooms over the waveform
  setMode("stretch", "2")
  local s = state()
  if tonumber(s.contentH) > tonumber(s.viewH) then
    reveal("strength")
    local x, y = middle("strength")
    local y0, v0 = state().scrollY, state().strengthValue
    wheel(x, y, 0.1)
    s = state()
    check(tag .. " wheel over the strength slider scrolls, value unchanged", s.scrollY ~= y0 and s.strengthValue == v0,
          y0 .. " -> " .. s.scrollY .. ", " .. v0 .. " -> " .. s.strengthValue)
  else
    U.log("NOTE  " .. tag .. ": everything fits, no scrolling")
  end
  reveal("wave")
  local x, y = middle("wave")
  local before = state()
  wheel(x, y, 0.3)
  s = state()
  check(tag .. " wheel over the waveform zooms", s.view ~= before.view and s.scrollY == before.scrollY, before.view .. " -> " .. s.view)
  for _ = 1, 4 do wheel(x, y, -0.3) end

  -- Real clicks on Apply, every corner
  for i, p in ipairs(U.points(reveal("apply"))) do
    reaper.DeleteTakeStretchMarkers(take, 0, reaper.GetTakeNumStretchMarkers(take))
    click(p[2], p[3])
    local n = reaper.GetTakeNumStretchMarkers(take)
    check(tag .. " Apply " .. p[1], n > 10, n .. " markers")
  end
  reaper.DeleteTakeStretchMarkers(take, 0, reaper.GetTakeNumStretchMarkers(take))
  sleep(1.3)  -- back to beat mode
end

U.run(function()
  U.log("REAPER " .. reaper.GetAppVersion())
  local item, take = U.addItem()
  reaper.Main_OnCommand(reaper.NamedCommandLookup("_ReaBeat_ShowWindow"), 0)
  U.selectOnly(item)
  U.waitFor(function() return state().detectEnabled == "1" and state().detectText == "Detect Beats" end, 30)
  if not check("detection", U.detect(), state().status) then return end

  local s = state()
  check("default size: nothing scrolls", s.contentH == s.viewH, s.contentH .. " / " .. s.viewH)

  -- width, height at 100% and the scale: from "a few rows too low" to a strip
  for _, c in ipairs({ { 500, 420, 100 }, { 500, 300, 100 }, { 500, 200, 100 }, { 380, 300, 100 }, { 500, 200, 150 } }) do
    reaper.ReaBeat_Test_UiSetScale(c[3]); sleep(0.3)
    reaper.ReaBeat_Test_UiResize(c[1] * c[3] // 100, c[2] * c[3] // 100); sleep(0.3)
    s = state()  -- Windows itself keeps the window at its minimum size, 380 x 300
    if nums(s.content)[2] > c[2] + 1 then U.log("NOTE  " .. c[2] .. " px wanted, the system gives " .. s.content) end
    everything(string.format("%dx%d at %d%%", c[1], c[2], c[3]), take)
  end

  for _, pct in ipairs({ 100, 150 }) do
    reaper.ReaBeat_Test_UiSetScale(pct); sleep(0.3)
    reaper.ReaBeat_Test_UiDock(1); sleep(1.0)
    s = state()
    check("docked " .. pct .. "%", s.docked == "1" and s.visible == "1" and nums(s.client)[2] <= 320, s.client)
    everything("docked " .. pct .. "%", take)
    reaper.ReaBeat_Test_UiDock(0); sleep(0.7)
  end
end)

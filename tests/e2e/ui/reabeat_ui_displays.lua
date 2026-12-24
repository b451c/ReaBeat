-- ReaBeat UI test: a second display with another pixel density (macOS, Retina).
-- The window opens on the main display, then at REABEAT_E2E_FLOATPOS, then on
-- the main display again; its logical size must stay, menus must open next to it.
--   --set "REABEAT_E2E_FLOATPOS=1700 -60 540 700" --set REABEAT_E2E_BACKING=2
-- The hits test (reabeat_ui_e2e.lua) takes the same two settings.

local U = dofile(os.getenv("REABEAT_E2E_DIR") .. "/ui_lib.lua")
local check, state, nums, rect, sleep = U.check, U.state, U.nums, U.rect, U.sleep

local function menuOpensHere(tag)
  if not check(tag .. " stretch options", U.setMode("stretch", "2"), state().mode) then return end
  local combo = U.reveal("quantize")
  U.click(combo.x + combo.w / 2, combo.y + combo.h / 2)
  U.waitFor(function() return state().popups ~= "-" end, 3)
  local s = state()
  local p, d = rect(s.popups), rect(s.display)
  check(tag .. " list opens on the same display", p and p.x >= d.x and p.y >= d.y and p.x + p.w <= d.x + d.w and p.y + p.h <= d.y + d.h,
        s.popups .. " in " .. s.display)
  U.click(5, 5)  -- closes it
  check(tag .. " list closes", U.waitFor(function() return state().popups == "-" end, 3), state().popups)
end

U.run(function()
  U.log("REAPER " .. reaper.GetAppVersion())
  if not check("test API registered", reaper.APIExists("ReaBeat_Test_UiState")) then return end
  if not check("a second display is named", U.FLOATPOS and U.BACKING, "REABEAT_E2E_FLOATPOS, REABEAT_E2E_BACKING") then return end
  U.selectOnly(U.addItem())
  local size = U.FLOATPOS:match("(%d+ %d+)$")
  local main = "200 900 " .. size
  U.place(main)
  reaper.Main_OnCommand(reaper.NamedCommandLookup("_ReaBeat_ShowWindow"), 0)
  U.waitFor(function() return state().detectEnabled == "1" end, 30)
  if not check("detection", U.detect(), state().status) then return end

  local first
  for _, pct in ipairs({ 100, 150 }) do
    reaper.ReaBeat_Test_UiSetScale(pct); sleep(0.4)
    local wanted
    for i, at in ipairs({ { "main", main }, { "second", U.FLOATPOS }, { "main again", main } }) do
      local tag = pct .. "% " .. at[1]
      -- Docking and undocking creates the window anew at the saved position
      reaper.ReaBeat_Test_UiDock(1); sleep(0.7)
      U.place(at[2])
      reaper.ReaBeat_Test_UiDock(0); sleep(1)
      local s = state()
      local c, p = nums(s.client), nums(s.peer)
      wanted = wanted or s.client
      first = first or s.backing
      check(tag .. " display", tonumber(s.backing) == (i == 2 and U.BACKING or tonumber(first)) and s.layerScale == s.backing,
            "window " .. s.backing .. " layer " .. s.layerScale .. " display " .. s.display .. " window " .. s.window)
      check(tag .. " size in points stays", s.client == wanted, wanted .. " -> " .. s.client)
      check(tag .. " content covers the client area", math.abs(p[1] - c[1]) <= 1 and math.abs(p[2] - c[2]) <= 1, s.peer .. " vs " .. s.client)
      U.checkLayout(tag, s)
      menuOpensHere(tag)
    end
  end
  check("the displays differ", tonumber(first) ~= U.BACKING, first .. " and " .. U.BACKING)
end)

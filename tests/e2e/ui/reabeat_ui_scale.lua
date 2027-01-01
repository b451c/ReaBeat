-- The scale of a window whose user never picked one. Linux: that of REAPER's own windows
-- (run_ui_test.py --swellscale), down to an entry of the menu. EXPECT_SCALE is the wanted value.
local U = dofile(os.getenv("REABEAT_E2E_DIR") .. "/ui_lib.lua")
local want = tonumber(os.getenv("EXPECT_SCALE") or "1")
U.run(function()
  U.check("no scale saved yet", reaper.GetExtState("ReaBeat", "uiscale") == "")
  local item = U.addItem()
  reaper.Main_OnCommand(reaper.NamedCommandLookup("_ReaBeat_ShowWindow"), 0)
  U.selectOnly(item)
  if not U.check("the model loads", U.waitFor(function() return U.state().detectEnabled == "1" end, 60), U.state().status) then return end
  local s = U.state()
  U.check("starts at the scale of REAPER", tonumber(s.uiScale) == want, s.uiScale .. ", want " .. want)
  local c = U.nums(s.client)
  U.check("the window has the size for it", math.abs(c[1] - 500 * want) <= 2 and c[2] <= 710 * want + 2, s.client)
  U.check("looking does not save it", reaper.GetExtState("ReaBeat", "uiscale") == "")
  for _, p in ipairs(U.points(U.rect(s.detect))) do
    U.click(p[2], p[3]); s = U.state()
    U.check("Detect " .. p[1], s.detecting == "1", "hit=" .. s.hit)
    if s.detecting == "1" then U.clickOn("detect"); U.waitFor(function() return U.state().detecting == "0" end, 60) end
  end
  U.check("detection completes", U.detect(), U.state().status)
  U.snapshot("start-scale")
  reaper.ReaBeat_Test_UiSetScale(125); U.sleep(0.3)
  U.check("a picked scale is saved and used", U.state().uiScale == "1.25" and reaper.GetExtState("ReaBeat", "uiscale") == "1.25", U.state().uiScale)
end)

-- ReaBeat UI test 3: something ReaBeat needs is missing (ONNX Runtime, model
-- and network). The window must open, say what is wrong and never crash.
--   --set EXPECT_STATUS=text      must appear in the status line and in the empty window
--   --set EXPECT_BUTTON=text      Detect button afterwards
--   --set EXPECT_ENABLED=0|1

local U = dofile(os.getenv("REABEAT_E2E_DIR") .. "/ui_lib.lua")
local check, state = U.check, U.state
local STATUS, BUTTON, ENABLED = os.getenv("EXPECT_STATUS"), os.getenv("EXPECT_BUTTON"), os.getenv("EXPECT_ENABLED")

local function failedAsExpected()
  local s = state()
  return s.status:find(STATUS, 1, true) and s.detectText == BUTTON and s.detectEnabled == ENABLED
end

U.run(function()
  U.log("REAPER " .. reaper.GetAppVersion())
  if not check("test API registered", reaper.APIExists("ReaBeat_Test_UiState")) then return end
  local item = U.addItem()
  reaper.Main_OnCommand(reaper.NamedCommandLookup("_ReaBeat_ShowWindow"), 0)
  U.selectOnly(item)
  check("window opens", state().open == "1" and state().visible == "1")
  local function report() return state().detectText .. " / " .. state().detectEnabled .. " / " .. state().status end
  check("says what is wrong", U.waitFor(failedAsExpected, 60), report())
  U.clickOn("detect")
  U.sleep(1)
  check("a click changes nothing for the worse", U.waitFor(failedAsExpected, 60) and state().detected == "0", report())
  local s = state()
  check("the empty window explains it", s.emptyErrorText:find(STATUS, 1, true) ~= nil and s.emptyText ~= "" and s.emptyText ~= "-",
        s.emptyErrorText .. " / " .. s.emptyText)
  U.checkLayout("broken", s)
  U.snapshot("broken")
end)

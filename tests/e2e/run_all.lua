-- Runs every ReaBeat E2E test in this folder and writes results.txt to REABEAT_E2E_WORK.
-- REABEAT_E2E_ONLY=<letters> limits the run, REABEAT_E2E_QUIT=1 closes REAPER at the end.
-- Usually started by run_linux.sh; needs REAPER started with REABEAT_TEST_API=1.
local r = reaper
local dir = debug.getinfo(1, "S").source:match("^@(.*[/\\])")
local T = dofile(dir .. "lib.lua")
local only = os.getenv("REABEAT_E2E_ONLY") or ""

local function main()
  T.log("REAPER " .. r.GetAppVersion() .. ", partial-measure flag " .. (r.GetSetTempoTimeSigMarkerFlag and "yes" or "no (signature set by index)"))
  if not r.ReaBeat_Test_Apply then
    T.check("test hook registered", false, "ReaBeat not loaded or REABEAT_TEST_API=1 not set")
  else
    for _, name in ipairs({ "a_trimmed_item", "b_tempo_map_phase", "c_hand_played", "d_timebase_beats", "e_pickup_and_odd_bars",
        "f_half_tempo_straight", "g_click_track", "h_undo", "i_sync", "j_quantize_match_checks", "k_detect",
        "l_count_based_grid", "l_other_tempo", "m_grid_behind_item", "n_whole_item_on_grid", "o_match_and_session",
        "p_other_objects_stay", "q_meters_loops_trims", "r_long_material", "s_starts_at_zero" }) do
      if only == "" or only:find(name:sub(1, 1), 1, true) then
        T.log("--- " .. name)
        local ok, err = xpcall(function() dofile(dir .. name .. ".lua")(T) end, debug.traceback)
        if not ok then T.check(name .. " ran to the end", false, tostring(err)) end
      end
    end
  end
  T.finish()
  if os.getenv("REABEAT_E2E_QUIT") == "1" then
    r.Undo_CanUndo2(0); r.Main_openProject("noprompt:" .. dir .. "empty.rpp"); r.Main_OnCommand(40004, 0)
  end
end
r.defer(main)

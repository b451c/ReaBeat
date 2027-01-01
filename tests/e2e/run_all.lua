-- Runs every ReaBeat E2E test in this folder and writes results.txt to REABEAT_E2E_WORK.
-- REABEAT_E2E_ONLY=<letters> limits the run, REABEAT_E2E_QUIT=1 closes REAPER at the end.
-- REABEAT_E2E_NO_ORT=1: started without the ONNX Runtime file, only test y runs.
-- REABEAT_ORTCLASH_LIB: started with the ortclash extension, test z runs too.
-- Usually started by run_linux.sh, run_macos.sh or run_windows.py; needs REAPER started with REABEAT_TEST_API=1.
local r = reaper
local dir = debug.getinfo(1, "S").source:match("^@(.*[/\\])")
local T = dofile(dir .. "lib.lua")
local only = os.getenv("REABEAT_E2E_ONLY") or ""
local no_ort = os.getenv("REABEAT_E2E_NO_ORT") == "1"
local clash = (os.getenv("REABEAT_ORTCLASH_LIB") or "") ~= ""

local function wanted(letter)
  if letter == "y" or no_ort then return letter == "y" and no_ort end
  if letter == "z" then return clash end
  return only == "" or only:find(letter, 1, true) ~= nil
end

local function main()
  T.log("REAPER " .. r.GetAppVersion() .. ", partial-measure flag " .. (r.GetSetTempoTimeSigMarkerFlag and "yes" or "no (signature set by index)"))
  T.check("ReaBeat action registered", r.NamedCommandLookup("_ReaBeat_ShowWindow") ~= 0)
  if not r.ReaBeat_Test_Apply then
    T.check("test hook registered", false, "ReaBeat not loaded or REABEAT_TEST_API=1 not set")
  else
    for _, name in ipairs({ "0_cut_behind_the_one", "1_grid_keeps_the_music", "2_midi_and_the_grid", "3_recorded_together", "4_what_a_user_expects", "5_kits_loops_pieces", "a_trimmed_item", "b_tempo_map_phase", "c_hand_played", "d_timebase_beats", "e_pickup_and_odd_bars",
        "f_half_tempo_straight", "g_click_track", "h_undo", "i_sync", "j_quantize_match_checks", "k_detect",
        "l_count_based_grid", "m_grid_behind_item", "n_whole_item_on_grid", "o_match_and_session",
        "p_other_objects_stay", "q_meters_loops_trims", "r_long_material", "s_starts_at_zero", "t_other_tempo", "u_odd_beats_and_octaves", "v_bar_after_run", "w_tempo_warning", "x_match_in_time", "y_ort_missing", "z_ort_clash" }) do
      if wanted(name:sub(1, 1)) then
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

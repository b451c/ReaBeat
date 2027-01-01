-- ReaBeat UI test 5: the layout in every size that matters. No two controls
-- overlap and no text is cut, for all actions and with a reference item, at
-- 100 to 200 %, floating, narrow, and docked wide and low. Then the empty
-- states. Run with --seconds 24 --dockheight 260.

local U = dofile(os.getenv("REABEAT_E2E_DIR") .. "/ui_lib.lua")
local check, state, rect, nums, sleep = U.check, U.state, U.rect, U.nums, U.sleep
local LONG = "Inserted 120 markers, but the project is at 120 BPM and the item at 100. "
  .. "Undo, then Match Tempo first. 3 other items with the same start and end stayed as they were: undo, select them too, Apply again"

-- Apply stays where it is, whatever is selected
local function sameApply(tag, seen)
  local pos = {}
  for _, s in ipairs(seen) do pos[s.apply] = true end
  local n = 0
  for _ in pairs(pos) do n = n + 1 end
  check(tag .. ": Apply does not move", n == 1, n .. " positions")
end

local function allActions(tag, pictures)
  local seen = {}
  for _, m in ipairs(U.MODES) do
    if check(tag .. " " .. m[1] .. " selected", U.setMode(m[1], m[2]), state().hit) then
      reaper.ReaBeat_Test_UiStatus(LONG)
      local s = state()
      U.checkLayout(tag .. " " .. m[1], s)
      seen[#seen + 1] = s
      if pictures then U.snapshot(tag:gsub("[^%w]+", "-") .. "-" .. m[1]) end
    end
  end
  -- Match Tempo with another item as reference
  U.setMode("match", "0")
  reaper.ReaBeat_Test_UiCombo("matchto", 2); sleep(0.3)
  local s = state()
  check(tag .. " reference: note instead of target and align", s.refNote ~= "-" and s.target == "-" and s.align == "-"
        and s.applyText == "Apply: Sync to reference", s.applyText)
  U.checkLayout(tag .. " reference", s)
  seen[#seen + 1] = s
  if pictures then U.snapshot(tag:gsub("[^%w]+", "-") .. "-reference") end
  reaper.ReaBeat_Test_UiCombo("matchto", 1); sleep(0.3)
  sameApply(tag, seen)
  -- Texts of the results row at their longest
  reaper.ReaBeat_Test_UiCombo("meter", 7); sleep(0.2)
  U.checkLayout(tag .. " 12/8", state())
  reaper.ReaBeat_Test_UiCombo("meter", 1); sleep(0.2)
end

-- The docker is as wide as REAPER's main window
local function dockedWidth(want)
  for _ = 1, 3 do
    local w = nums(state().client)[1]
    if math.abs(w - want) <= 1 then break end
    reaper.ReaBeat_Test_UiResizeMain(want - w)
    sleep(0.8)
  end
  -- Windows makes no window wider than the desktop: then as wide as that allows
  local w = nums(state().client)[1]
  local left, _, right = reaper.my_getViewport(0, 0, 0, 0, 0, 0, 0, 0, false)
  if w < want - 1 and w >= right - left - 10 then
    U.log("NOTE  " .. want .. " px wanted, the desktop allows " .. w)
    return w
  end
  return math.abs(w - want) <= 1 and w
end

U.run(function()
  U.log("REAPER " .. reaper.GetAppVersion())
  local b = U.addItem("another recording")
  local a = U.addItem()

  -- The choices of the last session; nonsense is ignored
  for key, value in pairs({ action = "2", quantize = "3", markers = "2", stretchmode = "9", tempomode = "x", strength = "60",
                            align = "0", tooltips = "0" }) do
    reaper.SetExtState("ReaBeat", key, value, false)
  end
  reaper.Main_OnCommand(reaper.NamedCommandLookup("_ReaBeat_ShowWindow"), 0)
  U.waitFor(function() return state().detectText == "Detect Beats" end, 30)

  local r = state()
  check("saved choices are used", r.mode == "2" and r.choices == "1,2,3,1,0" and r.strengthValue == "60.0" and r.tooltipsOn == "0",
        r.mode .. " / " .. r.choices .. " / " .. r.strengthValue .. " / " .. r.tooltipsOn)

  -- Empty states
  local mute = reaper.CountTracks(0)
  reaper.InsertTrackAtIndex(mute, false)
  local midi = reaper.CreateNewMIDIItemInProj(reaper.GetTrack(0, mute), 0, 8)
  local function empty(name, item, text, source)
    U.selectOnly(item)
    local s = state()
    check("empty: " .. name, s.emptyText == text and s.emptyErrorText == "" and s.source:find(source, 1, true) ~= nil,
          s.emptyText .. " / " .. s.source)
    check("empty: " .. name .. ", button", s.detectEnabled == (name == "audio item" and "1" or "0")
          and s.detectGold == s.detectEnabled, s.detectEnabled .. s.detectGold)
    U.checkLayout("empty: " .. name, s)
    U.snapshot("empty-" .. name:gsub(" ", "-"))
  end
  empty("nothing selected", nil, "Select an audio item in REAPER, then click Detect Beats.", "Select an audio item in REAPER")
  empty("MIDI item", midi, "This item has no audio to analyse (MIDI or empty).", "MIDI or empty item  (0:08)")
  empty("audio item", a, "Click Detect Beats to find the beats in this item.", U.NAME .. "  (0:24)")

  if not check("detection", U.detect(), state().status) then return end
  local s = state()
  check("alone: the list says how to get a reference",
        s.matchEntries:find("Detect another item to use it as reference (off)", 1, true) ~= nil, s.matchEntries)
  U.selectOnly(b)
  if not check("second detection", U.detect(), state().status) then return end
  U.setMode("match", "0")  -- the list shortens long names to its own width
  s = state()
  check("the other item is offered: track, name, tempo", s.matchEntries:find("|2: .+ %- %d+%.%d BPM$") ~= nil, s.matchEntries)

  for _, pct in ipairs({ 100, 125, 150, 200 }) do
    reaper.ReaBeat_Test_UiSetScale(pct); sleep(0.4)
    allActions("default " .. pct .. "%", true)
    reaper.ReaBeat_Test_UiResize(380 * pct // 100, 710 * pct // 100); sleep(0.4)
    s = state()
    check("380 px wide at " .. pct .. "%", math.abs(nums(s.content)[1] - 380) <= 1, s.content)
    allActions("380 wide " .. pct .. "%", pct == 100)
    reaper.ReaBeat_Test_UiResize(500 * pct // 100, 710 * pct // 100); sleep(0.4)
  end

  -- The minimum size, as the system enforces it for a mouse drag
  for _, pct in ipairs({ 200, 100 }) do
    reaper.ReaBeat_Test_UiSetScale(pct); sleep(0.4)
    local m = nums(state().minSize)
    check("minimum size at " .. pct .. "%", math.abs(m[1] - 3.8 * pct) <= 1 and math.abs(m[2] - 3 * pct) <= 1, state().minSize)
  end

  reaper.ReaBeat_Test_UiDock(1); sleep(1.0)
  for _, w in ipairs({ 1400, 700 }) do
    for _, pct in ipairs({ 100, 125, 150, 200 }) do
      reaper.ReaBeat_Test_UiSetScale(pct); sleep(0.3)
      local real = dockedWidth(w)
      if check("docker " .. w .. " px wide", real, state().client) then
        s = state()
        check("docked " .. w .. " at " .. pct .. "%: about 260 px high", nums(s.client)[2] >= 230 and nums(s.client)[2] <= 280, s.client)
        local two = real / pct * 100 - 32 >= 844
        U.setMode("match", "0")
        local wave, bpm = rect(state().wave), rect(state().bpm)
        if two then check("docked " .. w .. " at " .. pct .. "%: waveform left of the controls", bpm.x > wave.x + wave.w, state().wave .. " / " .. state().bpm) end
        if two and pct == 100 then
          s = state()
          check("docked 1400x260: nothing scrolls", s.contentH == s.viewH, s.contentH .. " / " .. s.viewH)
        end
        allActions("docked " .. w .. " " .. pct .. "%", pct == 100)
      end
    end
  end
  reaper.ReaBeat_Test_UiSetScale(100)
  reaper.ReaBeat_Test_UiDock(0); sleep(0.7)
end)

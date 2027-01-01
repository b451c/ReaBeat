# ReaBeat Roadmap

Tracking deferred fixes and feature requests by user/source. Anything actionable lives here so it doesn't fall out of memory between sessions.

Updated: 2027-01-01

## Done in v2.0.3 (released 2026-07-31, see CHANGELOG)

- Daodan #4 — middle-mouse pan + draggable/clickable scroll thumb
- Cancel button during detection (cooperative cancellation runs through the whole pipeline)
- Daodan #9 + notabot — manual time signature dropdown (Auto/2/4/3/4/4/4/6/8/9/8/12/8)
- flark + poydepzaj1616 — UI scale 100-200% (title menu, persisted)
- poydepzaj1616 — keyboard hijack: JUCE message pump now gated on window visibility
- bobo198504 — Unicode home dir fix (MultiByteToWideChar) shipped
- Model download corruption class (append-to-partial, truncation passing validation, portable shadowing)
- takeOffset/srcpos convention fix (stretch markers on trimmed items)
- Confidence vs octave-corrected tempo, tempo-map measure-per-beat, matchTempo length/dialog, sync effective BPM, OOM guards, drag OOB safety, N key, ruler double-click, playhead warp — full list in CHANGELOG

## Done in v2.1.0 (see CHANGELOG)

- Daodan #9, rest: Auto restores the detected bars after a manual time signature, also after an item switch
- Onset refinement removed instead of made streaming: beats are more even without it, and long files are analysed like short ones
- Match to Project and the Project grid warning use the tempo where the item plays, not the one at the project start
- "Set project tempo" (was "Set session") converts x/8 meters to quarter notes
- UI scale through JUCE's desktop scale factor instead of `setTransform`, which JUCE ignores for mouse clicks in the top-level window
- Unit tests in `tests/unit`, tests of the actions and the window in a real REAPER in `tests/e2e`
- Audio is read and resampled in blocks; the full-rate signal is never in memory as a whole

## Done in v2.1.1 (see CHANGELOG)

- One beat level in pieces that speed up or slow down a lot (`LevelPath`). Open: places where the model loses the pulse for more than 16 beats, or for more than 4 where the beat level changes

## Done in v2.1.2 (see CHANGELOG)

- BPM and bars of pieces that drift far, red gaps compared with the beats around them (`BeatGaps.h`)
- Open: half time that begins with one stray beat between two others is not seen as half time, so it is not filled; the window marks it as gaps

## Done in v2.1.9 (see CHANGELOG)

Items recorded together, MIDI and a new grid, results in the project file. Known limits, left as they are for now:

- Pieces of a cut take change their speed together with Match Tempo only. Stretch markers are set piece by piece, so crossfades between
  the pieces can change a little.
- A tempo map made piece by piece can get one short extra bar at a cut. One map for the uncut take has none.
- A tempo map replaces the tempo markers inside the item, also those the user made (undo brings them back).
- Regions and markers stay where they are after Match Tempo; only "Set project tempo" takes them along.
- Overdubs count as recorded together only if they are grouped or selected.
- Fixed lanes and comping: only the item itself is looked at, not the comp.

## Planned for 2.2.0: functions for scripts

Today a script can only open the window (`ReaBeat_ShowWindow`). The functions in `src/TestApi.cpp` exist only when REAPER starts with `REABEAT_TEST_API=1`, block REAPER while they detect, load the model at every call and may change with every version.

Goal: ReaScripts, and agents that drive REAPER through ReaScript, can do what the window does without clicking in it, for example match twenty loops to the project tempo.

Proposed functions (names to be settled before the release, they cannot change afterwards):

- start a detection for an item, cancel it, ask for progress and for the reason of a failure
- get the result: beats, downbeats, BPM, meter, confidence, number of gaps; for the part the item plays, in project time and in source time
- replace the beats, downbeats, BPM or meter of a result
- run an action with its options (Match Tempo, Insert Tempo Map, Insert Stretch Markers, MIDI Click Track, Sync, Set project tempo) and read the status text and the number of changes
- the version of these functions, so that a script can check what it can use

What it takes:

- Detection in the background without the window: one worker that keeps the model loaded, several items in a queue, REAPER stays usable; scripts ask with `defer`
- One store of results for the window and the functions: a result made by a script shows in the window, beats edited in the window reach the script
- The same checks, refusals and single undo point as Apply (`ActionRunner::run`); no dialogs
- Options by name, never by number; new ones are only added, unknown ones are refused with a message
- A failure is never silent: code and text for no audio, model missing or still downloading, ONNX Runtime missing, item changed since the detection
- The test hooks stay as they are, separate from the public functions

Documentation: a page with the functions and working examples (match a folder of loops, tempo map from one item, click track), and a short section for agents: which action fits which request, how to check the result afterwards, when the beats need a look first (confidence under 50 %, gaps, x/8 meters, a tempo that is half or double).

Tests: every function in a real REAPER on the three systems, with the window open and closed, the project closed during a detection, and the same results as the window on real songs.

Not planned: an MCP server. Whoever can run a ReaScript in REAPER can use the functions directly, and ReaBeat stays without a server.

## Model research (2026-07-30)

No practically-available model beats beat_this final0. BeatFM (arXiv 2508.09790, ICME 2025: +0.6 beat F1 / +4.1 downbeat F1 on GTZAN vs Beat This trained WITHOUT its extra data) and HingeNet (2508.09788) have NO public code/checkpoints and need 250M+ param foundation models (MERT/MusicFM) + DBN — impractical for CPU plugin. Watch for code releases.

**Ensemble final0+1+2 ("High accuracy" mode): REJECTED 2026-07-31** (user decision) — expected ~+0.3-0.5% F1 does not justify 3x inference time, +158 MB model downloads, and a 3-model ModelManager/InferenceProcessor rework. Revisit only if a future model change re-opens the accuracy conversation.

---

## UX polish (forum feedback)

### Linux, REAPER 7.0: size of the floating window
On REAPER 7.0 for Linux a changed window size is not saved on quit (7.79 and 7.86 save it). Same in 2.1.1; the window opens at its usual size.

### Linux: keys after a list opened from a BPM field
**Symptom:** on Linux, about 1 in 80 times, the keyboard stays with the BPM field after a list opened from it closes, so
Space does not play until the next click.
**Cause:** GTK takes the focus for a moment after a click and JUCE then returns the keys to their previous owner.
**Status:** a fix exists (the window remembers what the last click, Tab or Return chose). It changes the focus handling
on every system, so it waits for tests with a real keyboard and mouse on macOS and Windows.

### Daodan #5 - Item persistence after deselect
**Source:** Daodan post #2
**Effort:** ~30 min + careful pointer-safety testing
**Risk:** MEDIUM (cached MediaItem* can be deleted by user)
**Status:** Partly done

The result, with all edits, is kept and comes back when the item is selected again. Open: keep the waveform of the last item visible while nothing is selected (`MainComponent::updateSelectedItem` clears it).

- Every Apply already checks the item with `ReaperActions::isValid`
- Mark the shown result as "deselected", refresh on next select

---

## Detection robustness

### Sliding-window BPM for variable-tempo material
**Source:** Alex (90-min symphony)
**Effort:** Large (1-2 days)
**Risk:** HIGH

Current `TempoEstimator` returns a single BPM for the whole detection. For Beethoven-length classical or any score with tempo changes this is meaningless. Compute BPM in sliding windows (e.g. 30 s) and let the user pick "constant" vs "variable" output.

- New `TempoEstimator::computeVariable(beats, windowSec)` returning `vector<{time, bpm}>`
- "Insert Tempo Map" - Variable mode already exists per bar and per beat; add windowed mid-grain mode
- UI: small line plot under BPM label showing tempo curve

---

### Variable-beats tempo map: level out single odd intervals
**Source:** batch run over 53 songs, 2026-12-24
**Effort:** ~1 day
**Risk:** MEDIUM (the grid leaves the beat for a moment)

The network sometimes moves its pulse by half a beat: one interval of about 1.5 or 0.7 beats, then the old tempo again. "Variable - beats" writes it as two tempo jumps. Of 106 jumps over 30 % (first and last 10 s excluded, 18 songs) 73 are such pairs.

- Follow a change over 30 % only when at least four intervals in a row agree; otherwise spread the odd one over the five beats around it, both ends fixed
- Rough simulation: 37 of the 106 jumps left; inside those five beats the grid is up to about 0.2 s off the beat
- The simulation did not keep the ends fixed where such places overlap (rubato, unreliable detection): test those first

### Bar length from the downbeat output's autocorrelation
**Source:** same run
**Effort:** ~1 day
**Risk:** MEDIUM (changes bars and time signature)

`TimeSigDetector` counts beats between detected downbeats and takes the most common number. More robust: the shortest lag whose autocorrelation of the downbeat probability, sampled on the beats, reaches 75 % of the best lag (at least 0.25).

- Changes 6 of 53 songs: three from 2/4 to 4/4, one from 3/4 to 4/4, one from 2 to 6 and one from 3 to 6 beats per bar; not checked by ear
- `DownbeatCleaner` then has to thin out downbeats to match
- Do not add a plain "prefer 4/4" rule instead: one song (4/4 at 128 BPM, tapped as three beats at 96) has right bar lines only with 3

---

## Open user issues (no fix yet)

### bobo198504 - Detect Beats stays grayed out on Windows 11 (Unicode home dir suspected)
**Source:** GitHub issue #1
**Status:** Both suspected causes are fixed since v2.0.3, awaiting retest by reporter

1. Model download failing silently: progress, errors and "Try again" are shown in the window, the file is checked by size and SHA-256 (`ModelManager`)
2. Unicode home directory: the path is converted with `MultiByteToWideChar` in `BeatDetector::loadModel`

### reaperfreaker - Debian Trixie not loading
**Source:** Forum post #6
**Status:** Awaiting diagnostics

Need from user:
- `ldd ~/.config/REAPER/UserPlugins/reaper_reabeat-x86_64.so`
- `REAPER --loglevel=verbose 2>&1 | grep -i reabeat` (if REAPER supports a verbose flag)
- `dmesg | tail -20` after attempting to load

Candidate causes:
- glibc/libstdc++ ABI: we build on Ubuntu 22.04 (glibc 2.35) - Debian Trixie has 2.41, should be forward-compatible
- Wayland-only session: REAPER under native Wayland can't open X11 socket, our XBridge fails
- Missing system libs: `libfreetype6`, `libfontconfig1` (libcurl is optional since v2.1.0)

Mitigations to consider:
- Build on Ubuntu 20.04 instead of 22.04 (older glibc baseline)
- `-static-libstdc++ -static-libgcc` link flags

### reaperfreaker - macOS Mojave 10.14 support
**Source:** Forum post #6 (separate from Debian)
**Status:** Open, not yet implemented

Plugin currently builds with `CMAKE_OSX_DEPLOYMENT_TARGET=10.15` for the Intel build. ORT 1.16.3 (now bundled for darwin64) actually supports `minos 10.14` per `otool -l`, so the ORT dep is fine. Only the plugin's own deployment target is blocking Mojave.

To enable Mojave:
- Lower `CMAKE_OSX_DEPLOYMENT_TARGET` to 10.14 in `.github/workflows/build.yml` macOS-x86_64 matrix entry
- Verify no C++20 features used that require macOS 10.15+ (probably fine - main culprit would be filesystem APIs)
- Test that built plugin actually loads on Mojave (REAPER 7+ supports Mojave per their forums)

Effort: ~30 min. Risk: LOW (worst case we revert to 10.15). Trigger if reaperfreaker confirms he still uses Mojave.

---

## Long-term ideas

- **Exception-safe undo blocks** - Undo_BeginBlock/EndBlock pairs are not RAII; a bad_alloc between them leaks an open undo block. Low practical risk, noted in audit.
- **Compound meter heuristic in `TimeSigDetector`** (BPM > 130 && bar=2 → 6/8 hint). Better than nothing, but Daodan #9 dropdown is more honest.
- **CI maintenance**:
  - GitHub removes the `ubuntu-22.04` image on 2027-04-17. It sets our glibc minimum (2.35); move to a container with an old glibc rather than to a newer runner image
  - ONNX Runtime: stay at 1.28.x or older (official 1.29+ builds ship with telemetry on by default). macOS is held back by the OS minimum: 1.19.2 on arm64, 1.16.3 on Intel

---

## Post-v2.0.2 verification still needed

Not yet confirmed by external users:
- 80icio retest on Catalina Intel (was ORT 1.20.1 incompatibility - now 1.16.3)
- fightclxb / squibs retest on Windows 11 (was missing VC++ Redist - the plugin itself no longer needs it, `onnxruntime.dll` still does)
- plush2 retest of Insert Stretch Markers on Windows 11 (was silent fail - now status messages)
- Mercado_Negro retest on macOS Tahoe + M4 (was MIDI item false-enable - now disabled)
- gkurtenbach retest of Insert Tempo Map preserving other-item markers
- bobo198504 retest of Detect Beats button (waiting since GitHub Issue #1 reply)
- Daodan retest of 5 UX points (item drag, suggestion color, N hint, dock activate, download progress)
- Alex retest of long-file detection (fix shipped in v2.0.2)

# Changelog

All notable changes to ReaBeat are documented here. Based on [Keep a Changelog](https://keepachangelog.com/). Adheres to [Semantic Versioning](https://semver.org/).

## [2.1.9] - 2027-01-01

ReaBeat now looks at what lies around the item: the other microphones, MIDI, the next item, automation.

### Added
- **Items recorded together change together.** Group the microphones of a drum kit in REAPER, or select them all, and detect one of them: Match Tempo, Insert Stretch Markers and Sync give all of them exactly the same change, so they stay in phase. The line with the file name shows how many items come along. Until now only the analysed item changed. If items with the same start and end lie beside it and are neither grouped nor selected, the status line says that they stayed as they were. Selected MIDI goes along only if it was played with the recording, and a loop detected at another tempo is left alone. Edits of single stretch markers are made in all items that have the same markers.
- **With several items selected the window stays with the one you detected.** Until now it always showed the topmost one, so adding the other microphones to the selection took the beats away. In a group, a click on another track shows the item there.
- **MIDI and a new grid.** A tempo map, Sync and "Set project tempo" move MIDI, because REAPER stores it in beats. ReaBeat now compares the notes with the old grid and with the recording: a part programmed on the grid follows the new one, a part played along with the recording keeps its timing. The new **MIDI** list beside the tempo map modes sets it by hand.
- **Results are kept in the project file**: beats, your corrections, meter and BPM are there again when the project is opened. After a correction REAPER asks before it closes the project without saving. Parts you split off and copies of an item bring their beats along.
- **Match Tempo on a take that was cut into pieces**, or on loop copies side by side: select them all, and they change their speed together and still join without a gap.

### Changed
- **The end of an item goes along with its music** when stretch markers make it longer or shorter. Until now the length stayed, so the last hits were cut off or extra audio appeared. It never runs into the next item; the status line says how much does not fit.
- **Looped items**: stretch markers, tempo maps and the click track now cover every pass, not only the first.
- **Strength below 100 % with "Project grid"** reduces the looseness of the beats, but the item as a whole goes onto the grid. Until now a song half a bar beside the grid ended a quarter of a bar beside it.
- **"Set project tempo"**: loops and other audio files that are cut to the old tempo and lie on its grid, and markers and regions on its beat lines, go along like the MIDI (in projects with REAPER's timebase "beats"). Recordings stay as they are.
- **MIDI Click Track** again on the same item updates the click track that is there and keeps its instrument, instead of adding a second one.
- "Match to:" lists only items of the project you are in.
- **The status line says when an action is not the right one for the item**: a constant tempo map, or Match Tempo, on a recording whose tempo changes; Quantize "Bars" with markers on the downbeats only, which moves nothing. "Project grid" on an item at another tempo now advises Match Tempo instead of a new tempo for the whole project.
- Undo in the window says what it brought back, or that there is nothing to undo there. Apply says when it replaced stretch markers you had edited by hand.

### Fixed
- **Slow songs played at half speed.** A song of 72 BPM can be detected as 144. Match Tempo in a project at 72 then halved its speed, and Sync did the same with two takes of 76 and 80 BPM. ReaBeat now counts it in the octave closest to the target and says so: "counted as 72.0 BPM, not 144.0". A BPM you corrected and a target you typed are used as they are.
- **"Set project tempo" after Match Tempo** set the BPM of the file, not the one that is heard, so the grid did not fit the item.
- **After a tempo map or Sync, a later change of the tempo pulled the other microphones away** from the analysed one. Audio that plays along with the map is now pinned to time like the item itself, unless you chose a timebase for it.
- **Sync moved a short part to the start of the song.** A part that lies further inside the reference, such as a solo of another take, now stays there and goes to the nearest bar.
- Match Tempo and "Project grid" say when the item now runs into the next one or begins before the previous one ends.
- Track automation goes along with the item when REAPER's option "Move envelope points with media items" is on. Snap offset and take envelopes stay at their place in the music.
- Match Tempo changed the pitch of items with "Preserve pitch" off, and left the other takes of the item at the old speed.
- The click track of the last track in a folder landed outside the folder.

## [2.1.8] - 2027-01-01

### Fixed
- **Linux: the window was very small on a high-resolution display.** Until a scale was picked under Options > UI scale, ReaBeat always started at 100 %. It now starts at the scale REAPER uses for its own windows (at most 200 %), as on Windows. A scale you picked stays.

## [2.1.7] - 2027-01-01

Follow-up to 2.1.6 for stretch markers on an item that does not start on a bar line.

### Fixed
- **Insert Stretch Markers with "Project grid" could cut off the start of the music.** The first downbeat goes to the nearest bar line, which can be up to half a bar before the item. The item itself stayed where it was, so everything before its old start was no longer heard (in one test the first two beats), and the status line did not say so. The item now goes along with its music, keeps its length, and the status says how far: "Inserted 24 stretch markers (project grid), item moved 876 ms left". An item whose first downbeat is within 30 ms of a bar line stays in place unless its first beat would be cut off, and so does one whose downbeats are on the bar lines already, for example on a variable tempo map made from it. At the start of the project there is no room to the left: what the item has before its first beat may be lost there, and the status line says how much. If a beat would be lost, the music goes to the next bar line instead.
- **"Straight (even BPM grid)"** and "Bars" could cut off the attack of the first beat (10 to 50 ms) when the item was cut exactly at a beat played a little late. That beat now stays in the item.

Detection, Match Tempo, tempo maps, Sync and the click track are unchanged.

## [2.1.6] - 2027-01-01

Follow-up to 2.1.5 for items cut close to a bar line and for Match Tempo on music without a steady tempo.

### Fixed
- **An item cut a few milliseconds behind a bar line lost its first bar.** Cut by hand or right at the attack, an item often starts just behind the detected beat. ReaBeat then left that beat out: one bar less in the window, no click on the first beat, and a tempo map that began with a bar of three beats. A beat up to 30 ms before the start of an item now belongs to it, in the window, in the counts and in every action.
- A bar line just before the start of an item that was made shorter was drawn at the left edge with the number 0.
- An item cut a little behind its last bar line showed the number of a bar that "9 beats, 2 bars" did not count.
- **"Align first downbeat to bar" on an item that speeds up or slows down** put the middle of the item on the bar lines and its first downbeat up to a second beside one. If less than two thirds of the beats fit one even grid, the first downbeat itself now goes to a bar line. Steady songs are aligned as before, by the grid most of their beats are on, so that a wrongly read intro does not shift the song; if their first downbeat is not on a bar line, the status line says how far off it is.
- A tempo map keeps the bar line an item starts on when the first beat is up to 30 ms before it (20 ms until now). A short item right behind a tempo change is matched to the tempo it lies in, even if its first beat is just before the change.

Items that play their whole file give the same beats, bar lines and BPM as before.

## [2.1.5] - 2027-01-01

Follow-up to 2.1.4 for items that play a part of their file.

### Fixed
- **An item that was made shorter after a detection** still showed the waveform and the numbers of the longer one, and "Inserted 47 stretch markers" counted markers outside the item. The window now goes along with the item: waveform, bar numbers, beats, bars and gaps are those it plays, and the status line counts its markers. Nothing is lost, a longer item gets everything back. (Beats outside the item still get stretch markers, as before, so that it can be made longer later.)
- **BPM of a part in a piece without one steady tempo** - a small difference was ignored: a passage that runs from 114 to 122 BPM kept the 118.6 of the whole file, although 117.7 fits it better. Such a part now gets its own BPM whenever its beats stay closer to it. Parts of steady songs keep the exact BPM of the song (checked on 53 songs).
- An item cut to exactly eight bars said "9 bars": the bar line at its very end was counted as a bar.
- The number of a bar line close to the right edge of the waveform was cut off.

Items that play their whole file give the same beats, bar lines and BPM as before.

## [2.1.4] - 2026-12-31

### Fixed
- **An item that plays a part of its file got the beats and the BPM of the whole file.** An item cut out of a piece whose tempo changes showed the BPM of the entire recording, and Match Tempo, the constant tempo map and "Set project tempo" used it; only Glue helped. The window now shows, counts and edits what the item plays, and the BPM is that of this part. The model still hears the music around it, so a short cut gets the same beats and bars as in the whole song. In a steady song every part keeps the exact BPM of the song.
- **Long recordings:** of a file over 10 minutes only the item and its surroundings are read. A song cut out of a two-hour set takes seconds and little memory, and splitting an item that is too long for the memory now really helps.
- The progress bar of a second detection started where the last one had ended.
- The percentage was gold on the gold part of the progress bar.
- Beat lines ran through the bar numbers.
- A click in the waveform right after a detection could move the edit cursor to a wrong place.
- Loud recordings were drawn with flat tops in the waveform. The loudest place now sets the height; only a click far above everything else is cut off.

### Changed
- If the item is made longer after a detection, or cut to a part at another tempo than the BPM shown, the status line asks you to detect again. Shortening an item otherwise needs no new detection: Apply uses the beats you can hear.

Items that play their whole file give the same beats, bars and BPM as before (checked on 53 songs).

## [2.1.3] - 2026-12-31

### Fixed
- **The window could keep the recording of a project that was closed** - after another project was opened in the same tab, ReaBeat sometimes still showed the previous file, Detect analysed that file, and Apply wrote its beats into the item of the new project. It happened when REAPER gave the new item the memory address of the old one. ReaBeat now also compares the identity of the item and the length of its recording. If you worked on several projects in a row, look at the markers or tempo map written there: beats that do not fit the audio at all come from this; undo or remove them and detect again.
- The same for an item whose file was replaced by another recording: its old beats are no longer shown. A file that was only renamed or moved keeps them.

Detection and actions are the same as in 2.1.2.

## [2.1.2] - 2026-12-31

Follow-up to 2.1.1 for pieces that speed up or slow down a lot.

### Fixed
- **BPM at half of the beats** (2.1.1) - a piece that ends above 185 BPM showed half of its tempo (92.7 instead of 185.4 in the second half of "In the Hall of the Mountain King", with 2/4 instead of 4/4), and Match Tempo to a typed BPM used that number. The beats themselves were right. Such pieces now show the tempo of their beats.
- **Bars of two, three or five beats** where the model marks half bars, or one wrong bar line at the start. The bars of such a piece are now counted in beats, in the position that fits most of the bar lines the model found.
- **False "gaps - press N"** - the slow part of a piece that speeds up was marked red as if beats were missing. An interval is now compared with the beats around it as well.
- **An extra beat right behind the last one** at the end of a recording is removed.

Pieces without large changes of tempo give the same beats, bars and BPM as before (checked on 53 songs).

## [2.1.1] - 2026-12-31

Detection of pieces that speed up or slow down a lot. Nothing else has changed.

### Fixed
- **Every other beat was missing after a long accelerando** - above some 170 BPM the model may tap only every second beat (Grieg's "In the Hall of the Mountain King" from 2:00 on, for example), and ReaBeat left it that way when the tempo of the piece had changed a lot before. The pulse is now followed from place to place, so a piece that speeds up or slows down far keeps one beat from start to end, and the bars are counted on. The same for a fast beginning that slows down.
- **The slow part of a piece that speeds up or slows down a lot could get twice as many beats, or its fast part half of them**, although the model had found them all.
- **Bar lines in such pieces** could lie one or two beats apart where the tempo was far from the one shown. A bar is now as long as the beats around it say.

Pieces without large changes of tempo give the same beats, bars and BPM as before (checked on 53 songs).

## [2.1.0] - 2026-12-24

A full review of the actions, the detection pipeline, the window and the packaging, checked by an automated suite that drives a real REAPER on macOS, Windows and Linux (`tests/e2e`, about 1500 checks, REAPER 7.0 to 7.86) and by a run over 53 real songs. New: MIDI Click Track, offline packages, a tidier window.

### Upgrade notes
- **Projects made with 2.0.3 on items trimmed at the start:** the stretch markers written by 2.0.3 are in the wrong place and stay so in saved projects. Select the item and Apply again.
- **The ONNX Runtime file has a new name** (`reabeat_onnxruntime-x64.dll`, `libreabeat_onnxruntime-...`). ReaPack and the offline packages take care of it. After a manual update the old `onnxruntime.dll` / `libonnxruntime.*` may stay; delete it only if no other extension uses it.
- **The numbers between stretch markers now show the playback rate, as REAPER does.** Where 2.0.3 showed 1.25x you now see 0.80x. The colours mean the same as before.
- **Windows** still needs the Microsoft Visual C++ 2015-2022 x64 runtime (ONNX Runtime uses it). If it is missing, ReaBeat now opens and says so instead of taking REAPER down.

### Fixed - critical
- **ReaBeat did not load on REAPER older than about 7.67** (Hypex) - 2.0.3 asked REAPER for every API function it knows and refused to start when one was missing. It now asks only for what it uses; checked on REAPER 7.0.
- **Stretch markers moved the audio of items trimmed at the start** (2.0.3 regression) - a marker's position counts from the item start, not from the start of the file.
- **Linux: crash together with other extensions** (GitHub #4, ReaScriptAPI) - ReaBeat exported the symbols of its bundled libraries (HarfBuzz and others), which then replaced those of other extensions. Only the entry point is exported now.
- **Crash or failed load next to another ONNX Runtime** - ReaBeat now loads its own copy, under its own file name, from its own folder. Before, REAPER could crash on Windows, or ReaBeat did not load on Linux, when another extension or plug-in had loaded a different version first.
- **Windows: REAPER crashed when `onnxruntime.dll` was missing or could not load.** The window now opens and the status line names the file and says what to do.
- **Up to 30 seconds of a song could be left without beats** when the model read that part at another beat level (most often double time). Such parts are now brought in line with the rest of the song.
- **UI scale 125-200 %: controls reacted in the wrong place** (GitHub #3) - clicks landed where the control would be at 100 %. The window now also grows with the scale.

### Fixed - tempo map, Sync, Match Tempo
- **Tempo map drifted or lost markers on material with larger tempo changes** (Daodan) - rewritten: one marker per bar or beat at the detected position, pickups and irregular bars keep the downbeats on bar lines, a single wrong or missing beat no longer creates a wrong tempo.
- **Inserting a tempo map changed the rest of the project** - bars, tempo and meter behind the item, and the tempo markers of the next song, now stay as they were.
- **Items, automation, markers and regions moved or stretched** when a tempo map, Sync or "Set project tempo" changed the tempo in projects with timebase "beats". They stay in place.
- **Sync and Project grid lost or doubled beats** on material played without a click - beats are now counted along the grid instead of being snapped to the nearest line.
- **Sync** keeps the tempo markers of other songs, uses the corrected BPM of the reference and works in 6/8, 9/8 and 12/8.
- **Items at the project start jumped one bar to the right** in Sync and Match Tempo because of rounding errors.
- **Match Tempo and "Set project tempo" in x/8 meters** used the wrong note value.
- **"Match to: Project"** uses the project tempo under the item (where the tempo changes: the one most of the item lies on), not the one at the project start. An item that already sits on its own tempo map keeps its speed.
- **"Match to: Project" changed an item that was in time already** - for example an item on a tempo map made from it. Such an item is now left exactly as it is, and the status line says so.
- **"Align first downbeat to bar" no longer cuts the start of the item.** If the item would have to begin before the project start, it goes to the next bar (a difference of up to 30 ms is left as it is). In a project with tempo changes the downbeat goes to the nearest bar line. The status line names the bar the first downbeat is on.
- **A constant tempo map hung on the first downbeat alone** - when that one beat was slightly early or late, every bar line was off by the same amount. The grid is now placed where most beats are.
- **Bar length was wrong when the BPM shown is half or double the beat rate** - the time signature written now always puts the detected downbeats on bar lines (for example 3/4 at 100 instead of 6/4 at 100), also after /2 and x2.

### Fixed - stretch markers
- **A part detected in double time or 3 against 2 was stretched** and moved everything after it by many seconds (Straight; double and half time also in Project grid and Sync). Such a part now keeps its rate.
- **/2 and x2 distorted Straight quantize**; Bars and Project grid went wrong on irregular bars; "Downbeats only" inserted more than the downbeats.
- **Project grid could count beats double after two short gaps in a row** and move the rest of the item by many seconds.
- **Straight, Project grid and Sync leave a passage at another tempo alone** (more than a quarter faster or slower than the item) instead of forcing it onto the grid beat by beat; gradual drift is still followed.
- **Project grid and Sync: after a passage at another tempo the bars are back on bar lines** where the item's downbeats agree on it.
- **A slightly early first beat no longer shifts the whole Straight grid** - its position comes from the first 16 beats.

### Fixed - detection
- **Beats are placed between the model's frames** (interpolated) instead of being snapped to the strongest spectral change nearby, which made them less even. This also removes the difference between files shorter and longer than 10 minutes.
- **Breaks, drum fills and quiet passages** between steady sections keep an even beat.
- **Files with only a metronome** show bars of four beats instead of a bar on every beat.
- **Audio above 11 kHz folded back into the analysis** (aliasing) - the resampler now filters properly before the model sees the audio.
- **One misread passage no longer bends the BPM of the whole song** - the tempo that most beats agree on wins.
- **BPM stays accurate on very long files.** Damaged samples (NaN/Inf) no longer blank out part of a file.
- **Confidence** is computed from beats that were really detected, so it can read lower than in 2.0.3.
- **Decimal BPM in file names** ("128.5 bpm") is recognised.

### Fixed - window
- **Opening the window blocked REAPER** while the model loaded.
- **A typed BPM is used exactly**; /2 and x2 no longer round. BPM fields accept a decimal comma and the range 20-960.
- **Cancelling a new detection** keeps the previous result and all manual edits. Detecting again asks before it discards edited beats, and undo brings them back.
- **Changing the time signature** keeps zoom, marker mode and undo history, and can be undone. Bar lines set by hand come back with undo after a BPM change counted the bars again.
- **Cmd/Ctrl+Z in the ReaBeat window** also undoes and redoes the last Apply. Space and Enter work wherever the focus is, also right after a click on a button or a list; a Space typed into a BPM field no longer changes the BPM.
- **Linux:** N (next gap) and Ctrl+Z work in the waveform.
- **Hiding a docked window** no longer leaves an empty tab. The floating window remembers position and size and has a minimum size.
- **A quick double right-click** no longer adds a beat or marker. Non-ASCII file names are shown correctly. Long status messages are shown in full.
- **Low windows and dockers:** the controls scroll, Apply and the status line always stay visible.
- **Long files draw much faster**; no background work while the window is hidden.
- **Model download:** can be cancelled and repeated ("Try again"), is verified by size and checksum, and a damaged file is replaced.

- **Linux: the floating window could come back empty** after closing and opening it.
- **Linux: a click from REAPER into ReaBeat lost the keyboard** - menus closed by themselves, a typed BPM was lost and Enter ran Apply instead. Tooltips now also show while REAPER has the focus.
- **An open menu stayed on screen** when the window was docked or closed.
- **A double-click in the gap of a missing beat** adds the beat instead of toggling the bar line next to it.

### Fixed - platforms and packaging
- **Apple Silicon: 2.0.3 needed macOS 14.** ReaBeat runs on macOS 11 and newer again.
- **Linux: libcurl is no longer needed to load ReaBeat**, only for the automatic model download.
- **README pointed to an Extensions menu entry that did not exist** (GitHub #2) - it exists now.

### Added
- **MIDI Click Track** (Anti) - a fourth action: a MIDI item with one note per detected beat, accented on downbeats, that stays on the beats whatever the project tempo is.
- **BEATS | MARKERS switch** - go back from the stretch markers to the detected beats, correct one and Apply again.
- **Extensions menu entry** "ReaBeat: Show/Hide Window".
- **Options menu** - docking, UI scale, tooltips, user guide. ReaBeat remembers the last used action and its options.
- **Help line under the waveform** - what the mouse does at this spot and how many gaps are left.
- **Offline packages** - a `.ReaperPkg` for REAPER 7.86 and newer (also one with the model included) and a `.ReaPackArchive` for ReaPack, each for all platforms.
- **Automated tests** - `tests/unit` (C++), `tests/e2e` (a real REAPER, all actions), `tests/e2e/ui` (the window) and `tests/e2e/batch` (real songs). They replace `tests/reaproof`.

### Changed
- **New layout** - the four actions stay in place, their options open in one panel, Apply is always visible and names the action. A low, wide docker shows two columns. Text, beat lines and markers are easier to read.
- **"Set session" is now "Set project tempo", "Met" is "Metronome"**; clearer messages and empty states. "Set project tempo" is refused in a project that has a tempo map.
- **"Match to" lists items by track and position**; with a reference item selected the window says that both items and the project tempo will change.
- **Switching the active take switches the detection**; BPM corrections survive deselecting; marker edit mode is remembered per item. Reversed, section and locked items are refused with a message.
- **Detection is faster** - about 40 % on typical songs in our measurements.
- **Manual install needs no renaming** - put the two files for your system from the release page into UserPlugins.
- **Licences clarified** - the model is MIT (the README said CC BY-NC-SA). The source stays MIT; the released binaries are AGPLv3 because they include JUCE.

### Known limits
- A "Variable" tempo map follows the detected beats literally, so a single uneven interval shows as a tempo jump. Use "Constant" for steady material, or correct the beat first.
- A tempo map with one marker per beat on very long material (thousands of beats) takes REAPER tens of seconds to insert.
- On REAPER older than 7.19 later manual tempo edits can move time-signature markers.
- An item cannot start before the project start; looped items are handled for their first pass only.
- If a file is replaced on disk while REAPER has it open, set the item offline and online again before detecting.
- Compound meters (6/8, 9/8, 12/8) are still not detected automatically; pick them from the list.

## [2.0.3] - 2026-07-31

Full-code correctness audit round: 5 critical fixes, ~30 bug fixes, 4 new features. Verified by an automated end-to-end suite driving a real REAPER instance (`tests/reaproof/`) - including stretch markers on trimmed items, detection mid-selection-change, tempo map ranges and cancellation.

### Fixed - critical
- **Stretch markers landed `D_STARTOFFS` seconds late on trimmed items** - detection beat times are source-file positions, but every Insert Stretch Markers mode added the take offset on top when writing `srcpos`. Invisible in ReaBeat's own display (the readback subtracted it again) but wrong against the actual audio for any slip-edited/trimmed item, and it made multi-track sync mix two coordinate conventions (tempo map used the correct one) - guaranteed drift. All marker read/write paths now share one convention: `srcpos` = source-absolute beat time, no offset.
- **Detection result could attach to the wrong item** - selecting another item while detection ran displayed and cached item A's beats under item B's GUID (Apply would then stretch B with A's beats, and B's cache was poisoned). Results now carry the GUID they were started for; on mismatch they're cached for the original item only, with a status note.
- **Crash risk while dragging markers** - the periodic ~1 s marker re-read (and the forced re-read after add/move/delete) could replace/shrink the marker arrays mid-gesture; a stale drag index then read out of bounds. Re-reads are now deferred while any mouse gesture is active and all drag indices are bounds-checked.
- **Corrupt model cached as valid forever** - a killed download left a partial file that the next download APPENDED to (JUCE `FileOutputStream` appends to existing files); the resulting oversized file could pass the size check. Downloads now go to a temp `.part` file with completeness verification (Content-Length + write status) and atomic rename. Likely the root cause of several "Detect stays grey / model not loaded" reports.
- **Out-of-memory during resample/mel could kill all of REAPER** - the v2.0.2 OOM guard covered only the file-read stage; `bad_alloc` from the resampler or mel spectrogram on very long files escaped the thread and terminated the process. Now caught and reported like the read stage.

### Fixed
- **Windows: non-ASCII user folders broke model loading** (GitHub #1, bobo198504) - the model path was byte-copied into a wide string; now converted properly with `MultiByteToWideChar(CP_UTF8)`. A Windows username with Polish/Cyrillic/CJK characters no longer prevents the model from loading.
- **REAPER shortcuts needed several presses; persisted after closing ReaBeat** (poydepzaj1616) - the JUCE message pump ran unconditionally forever and could dispatch REAPER's own keyboard events past REAPER's accelerator handling. The pump now runs only while the ReaBeat window is visible.
- **Confidence reported ~0% for clean slow/fast tracks** - it compared beat intervals against the octave-corrected BPM (a perfect 70 BPM track was scored against 140). Now measured against the median inter-beat interval.
- **"Variable - beats" tempo map created a new measure on every beat** - the time signature was passed with every tempo marker; now only the first marker carries it.
- **Match Tempo extended trimmed items to full source length** - item length is now scaled from its current length (`oldLen * oldRate / newRate`), not recomputed from the source file. Same fix in the multi-track sync pipeline.
- **Match Tempo could show a blocking dialog hidden behind the plugin window** - extreme-ratio rejection now reports via the status bar (the always-on-top window made the modal invisible and REAPER appeared frozen).
- **Tempo map wrote markers outside the item** - beats from trimmed-away source regions inserted markers beyond the cleared range (even piling up at position 0 for pre-trim beats). Insertion is now clipped to the item's window.
- **Multi-track sync used two different reference tempos** when the reference item's playrate wasn't 1.0 - the grid got the effective BPM but the slave playrate targeted the raw BPM. Both now use the effective BPM, and a failed reference lookup no longer leaves an empty undo point.
- **Manual beat edits were lost when clicking empty arrange space** - deselecting saves edits to the cache like switching items always did; the item-deleted path does too.
- **Pre-detection errors were invisible** - the status bar (and tooltip toggle) had no layout before the first detection, so "Failed to load model" / "Download failed" rendered into a zero-size label. Now always laid out.
- **N key never advanced past the current gap** - the scan skipped by the gap's end beat, which always re-found the same gap after zooming to it. It now advances by gap start, and wrap-around actually works.
- **Double-click in the ruler inserted beats/markers** - the "guaranteed safe seek zone" now also guards double-clicks (rapid seek-clicking could add a real REAPER stretch marker).
- **Playhead drifted visually in marker mode** - it was drawn through the linear time map, ignoring stretch markers; seek used the marker-aware map. Both now share the same mapping (beat-flash timing fixed too).
- **Auto-follow overrode manual scrolling before the first beat** - follow is now re-enabled only on the stop-to-play transition.
- **Filename BPM hints misread numbers** - "1984_bpm_120" now reads 120 (all matches are tried, not just the first), "loop_44100_bpm" no longer reads 100 out of a sample rate, and date-like tokens no longer set the meter hint.
- **Gap filling could accept a gap while under-filling it** - logit-hint matching counted two hints near one grid slot twice; slots are now matched one-to-one (this re-created the exact 0.51x stretch-ratio symptom the interpolator exists to fix).
- Assorted hardening: take pointer re-validated every poll (stale-take crash after take deletion/switch), detection/download threads are now cooperatively cancellable (closing the window no longer force-kills a thread mid-inference), stretch-marker dedup iterates to a fixpoint, Bars/Project-grid source matching respects the false-positive filter, `interpolateDst` preserves the stretch offset with a single marker, marker drags clamp between neighbors, density-culled beats are no longer invisible drag targets, mel/inference/tempo/meter modules guard degenerate inputs, BPM octave buttons clamp to 20-999, dedup/cache side-maps are pruned with the cache, dead docker window handles are cleared on `WM_DESTROY`, and the Windows floating window now sizes its client area (not the outer frame) to the designed 500x660.

### Added
- **Time signature dropdown** (Daodan #9, notabot) - "Auto / 2/4 / 3/4 / 4/4 / 6/8 / 9/8 / 12/8" next to BPM. Auto shows the neural meter; picking a meter recomputes downbeats from it (compound meters treat the model's dotted-quarter taps as main beats: 6/8 = 2 per bar). Tempo map insertion converts to REAPER's quarter-note BPM for /8 meters. The override persists per item.
- **UI scale** (flark, poydepzaj1616) - 100/125/150/200% under the ReaBeat title menu; scales all text, controls and the waveform together. Persisted across sessions.
- **Cancel button** (Alex S. and every long-file user) - the Detect button turns into Cancel while detection runs; the whole pipeline (file read, inference, refinement, model download) stops cooperatively within a moment. No more waiting out a mis-clicked detection of a 90-minute stem.
- **Middle-mouse pan + draggable scroll thumb** (Daodan #4) - drag the waveform with the middle button (standard DAW gesture), or grab/click the position bar at the bottom edge to scrub the view when zoomed.

---

## [2.0.2] - 2026-05-20

Forum feedback round: load failures, long-file crashes, Apply silent failures, UX polish.

### Fixed
- **Long-file detection crash** (Alex S.) - chunked audio read (60 s blocks instead of one huge allocation) plus `OnsetRefinement` skipped past 10 min. A 90-minute drum stem now detects instead of immediately re-enabling the Detect button after a `bad_alloc`.
- **Plugin not loading on Windows** (fightclxb, squibs) - MSVC C/C++ runtime is now statically linked, so users no longer need to install the Visual C++ Redistributable separately.
- **Plugin not loading on macOS Catalina / Intel** (80icio, reaperfreaker) - bundled ONNX Runtime downgraded to 1.16.3 for `darwin64`, the last release that runs on macOS 10.15. ARM build stays on 1.24.4.
- **Apply Stretch Markers silent failure** (plush2) - status bar now reports "Inserted N markers" or an explicit error ("No beats detected", "Failed to insert stretch markers") instead of doing nothing.
- **Tempo Map wiped unrelated markers** (gkurtenbach) - only tempo markers inside the item's time range are deleted now; markers belonging to other items or to manual edits are preserved.
- **Tempo Map stretched the source item** (Daodan #1) - `C_BEATATTACHMODE` is set to Time after inserting tempo markers, so audio doesn't rescale when the project grid changes.
- **Detect Beats enabled on MIDI items** (Mercado_Negro) - button is now disabled when the selected item has no audio source; the source label shows `[No audio source]` and a tooltip explains why.

### Added
- **Visual download progress bar** (Daodan #7) - first-run model download now shows the same progress bar used by detection, not just a status text.
- **"Press N for next gap" hint** (Daodan #6) - small hint under the BEATS badge while gaps exist, so the shortcut is discoverable.
- **Portable model location** (akademie) - model can be placed next to the plugin binary (`UserPlugins/beat_this_final0.onnx` or `UserPlugins/ReaBeat/models/`) for portable REAPER setups; `~/.reabeat/models/` still works as the default download target.

### Changed
- **Beat drag hit-test** widened from 8 px to 12 px (Daodan #2) - easier to grab beats in clustered passages without being overly ambiguous.
- **Gap suggestion lines** changed from red (`0x40d94848`) to teal (`0xc080e0d0`) - readable against the red gap tint instead of blending into it (Daodan #3).
- **Docked window auto-activates** after `DockWindowAddEx` so it shows up immediately after toggling, no extra tab click needed (Daodan #8).

---

## [2.0.1] - 2026-04-17

Cross-platform fixes and improvements.

### Fixed
- **Dockable window on all platforms** - Linux uses SWELL_CreateXBridgeWindow, Windows uses dual-mode Win32 dialog (WS_CHILD for docked, WS_POPUP for floating)
- **macOS rpath** - CI build path no longer leaks into binary (fixes Intel Mac loading)
- **Async model download** - UI stays responsive during 79MB model download
- **ARM build** - `-fsigned-char` flag (WDL/SWELL assumes signed char)
- **Windows ORT pre-load** - cleaner delay-load via shlwapi (prevents System32 v1.17 conflict)
- **Debug logging removed** - no more `/tmp/reabeat_debug.log` on Linux

---

## [2.0.0] - 2026-04-14

Complete rewrite as native C++ REAPER extension. No Python, no server, no installer.

### Added
- **Native REAPER extension** - single .dylib/.dll/.so file in UserPlugins, zero dependencies
- **Interactive waveform editor** - mirrored RMS waveform with beat overlay, bar numbers, time ruler
- **Beat editing mode** - drag beats, add (double-click), delete (right-click), toggle downbeat status
- **Marker editing mode** - after Apply, edit individual REAPER stretch markers directly on waveform
- **Gap highlighting** - red tint over missing-beat regions with RMS peak suggestion lines
- **Click-to-seek** - click waveform to jump REAPER cursor (accounts for stretch markers)
- **Live playhead** - tracks playback position with auto-follow
- **Beat flash indicator** - gold dot pulses on each beat during playback
- **Metronome toggle** - button in header syncs REAPER metronome
- **Quantize Strength slider** (0-100%) - partial quantization matching Pro Tools, Ableton, Cubase, Logic, Studio One
- **Straight quantize mode** - mathematical grid from detected BPM, best for modern produced music
- **Bars quantize mode** - downbeat subdivision with variable bar lengths, for live recordings
- **Project grid quantize mode** - snap to REAPER's project grid for multi-track sync
- **Multi-track sync** - select reference item, one click syncs tempo map + playrate + alignment + stretch markers on both tracks
- **Set session tempo** - one button syncs REAPER project BPM
- **Beat interpolation** - fills missing beats in quiet sections using sub-threshold model logits
- **Beat consistency pass** - removes isolated false-positive beats (validated +0.5% on 53-track test)
- **Onset refinement** - snaps each beat to nearest audio transient (+/-30ms, spectral flux)
- **BPM from filename** - parses patterns like "120bpm", shows hint if different from detected
- **Keyboard shortcuts** - Space (play/stop), Enter (apply), N (next gap), Cmd+Z/Shift+Z (undo/redo)
- **Tooltips** - toggleable, 600ms delay
- **Support menu** - Ko-fi, Buy Me a Coffee, PayPal, GitHub links
- **Model auto-download** - 79MB ONNX model downloaded on first launch to ~/.reabeat/models/
- **Async model download** - UI stays responsive during model download with progress updates
- **Dockable window** - supports REAPER's docker on all platforms (macOS, Windows, Linux)
- **Per-item detection cache** - switch items without re-detecting

### Changed
- **Same beat-this model** (CPJKU, ISMIR 2024) - same accuracy, now running via ONNX Runtime instead of PyTorch
- **Same three action modes** - Match Tempo, Insert Tempo Map, Insert Stretch Markers
- **Same phase-aware BPM** - circular mean + linear regression, octave correction 78-185 BPM
- **Quantize modes renamed** - "Constant tempo" is now "Bars", "Session grid" is now "Project grid" (industry-standard terminology)

### Fixed
- **Mel spectrogram normalization** - restored sqrt(n_fft) division matching torchaudio normalized="frame_length". Without this, model hallucinated beats on some tracks (714 vs 413 on test case).
- **Multi-track sync undo** - entire pipeline now in single undo block (was: 3 separate operations, some without undo)
- **Null pointer crashes** - guards added for item deselection during detection, deleted items in sync, division by zero on tempo=0
- **PreventUIRefresh safety** - RAII guard ensures REAPER UI never freezes on exception
- **BeatInterpolator hint double-add** - prevented same logit hint from filling multiple expected positions
- **Detection cache limit** - evicts entries beyond 50 items to prevent unbounded memory growth
- **Windows ORT DLL conflict** - delay-load + pre-load from UserPlugins prevents System32 v1.17 mismatch
- **Linux window rendering** - SWELL_CreateXBridgeWindow bridges SWELL HWND to X11 for JUCE embedding
- **Windows docking** - dual-mode Win32 dialog (WS_CHILD for docked, WS_POPUP for floating)

### Removed
- Python backend, TCP server, Lua scripts, installer scripts (preserved on `v1-lua` branch)
- Experimental SuperFlux onset refinement (no measurable improvement)
- Experimental logit-guided downbeat fill (-0.1% regression on batch test)

---

## [1.3.1] - 2026-04-12

Restored Insert Tempo Map with improved reliability.

### Added
- Insert Tempo Map: three modes (Constant, Variable-bars, Variable-beats)
- Downbeat cleaning: removes erroneous extras, fills gaps

## [1.3.0] - 2026-04-11

Simplified UI, precision improvements, beat detection overhaul.

### Changed
- Removed Insert Tempo Map and Match & Quantize (edge case features)
- Clearer tooltips

### Added
- Onset refinement via librosa (+/-30ms snap)
- BPM editable by user
- GPU auto-detection and CUDA install

## [1.2.1] - 2026-04-10

Quantize to grid fix, multi-item cache.

## [1.1.0] - 2026-04-09

Stretch markers, quantize modes, downbeat support.

## [1.0.1] - 2026-04-08

Bug fixes for installer and server launch.

## [1.0.0] - 2026-04-08

Initial release. Lua UI + Python backend + TCP server.

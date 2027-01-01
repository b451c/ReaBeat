# ReaBeat

[![License: MIT source, AGPLv3 binaries](https://img.shields.io/badge/License-MIT%20source%20%7C%20AGPLv3%20binaries-yellow.svg)](#license)
[![Latest Release](https://img.shields.io/github/v/release/b451c/ReaBeat)](https://github.com/b451c/ReaBeat/releases/latest)
[![macOS](https://img.shields.io/badge/macOS-arm64%20%7C%20Intel-blue)]()
[![Windows](https://img.shields.io/badge/Windows-x64-blue)]()
[![Linux](https://img.shields.io/badge/Linux-x86__64%20%7C%20aarch64-blue)]()

Neural beat detection and tempo mapping for [REAPER](https://www.reaper.fm/). State-of-the-art machine learning meets professional audio workflow.

![ReaBeat](images/baner.png)

## Why ReaBeat?

REAPER has no built-in beat detection. ReaBeat adds it as a native extension: the plugin and the ONNX Runtime library next to it in UserPlugins, plus a neural network model (79 MB) that it downloads once. It uses [beat-this](https://github.com/CPJKU/beat_this) (CPJKU, ISMIR 2024) - a neural network with some of the best published F1 scores for beat and downbeat tracking.

**No Python. No server. Everything runs on your computer.**

<div align="center">
  <img src="images/ReaBeat_3.0.png" alt="ReaBeat: detected beats with one gap to fix, and the stretch markers after Apply">
  <br><br>
  <img src="images/ReaBeat_docked.png" alt="ReaBeat docked: waveform on the left, actions on the right">
</div>

## Features

### Detection
- **Neural beat detection** - beat-this model (ISMIR 2024, state-of-the-art accuracy)
- **Automatic downbeat detection** - neural downbeats, not naive every-4th-beat
- **Time signature** - detected from downbeat spacing, plus a manual override dropdown (Auto / 2/4 / 3/4 / 4/4 / 6/8 / 9/8 / 12/8) that recomputes bars. Pick the meter there when Auto is wrong: 6/8, 9/8 and 12/8 are not detected, and a 3/4 dance can come out as 2/4. A recording without a recognisable meter (a bare click, for example) gets 4/4 bars from its first beat
- **Cancellable** - the Detect button turns into Cancel while detection runs
- **BPM from filename** - parses "120bpm" patterns, shows hint if different from detected
- **Results are kept** - switch items without re-detecting, and save the project: beats, hand-made corrections, meter and BPM are in the project file. Split parts and copies of an item bring their beats along

### Four Action Modes
- **Match Tempo** - adjust playrate to target BPM (pitch preserved). Match to project tempo or to another detected item for multi-track sync.
- **Insert Tempo Map** - sync REAPER's grid to audio. Constant, variable-bars, or variable-beats (follows every tempo change in the performance). Only tempo markers inside the item are replaced; markers elsewhere in the project are preserved. No audio item in the project is moved or stretched when the grid changes. MIDI programmed on the grid follows it, MIDI played along with the recording keeps its timing; ReaBeat tells them apart by the notes, or you choose. A variable map follows the detected beats literally: one uneven interval shows as a tempo jump, so use Constant for steady material or correct the beat first.
- **Insert Stretch Markers** - quantize audio to a grid:
  - **Straight** - mathematical grid from detected BPM (default, best for modern music)
  - **Bars** - downbeat subdivision with variable bar lengths (live recordings)
  - **Project grid** - beat by beat onto REAPER's project grid (multi-track sync)
  - **Off** - markers at the detected beats, nothing is moved
  - The item ends where its music ends, also when it got longer or shorter, and never runs into the next item
  - **Strength** slider (0-100%) - partial quantization, industry standard
  - Looped items get markers in every pass
  - Projects made with 2.0.3 on items trimmed at the start: Apply again, 2.0.3 wrote those markers in the wrong place
- **MIDI Click Track** - creates a track below the item with one MIDI note on every detected beat, downbeats on a different note and louder. It follows the timing of the recording without changing the project tempo. Apply again after a correction and it is updated. Add an instrument to the new track to hear it.

### Recorded together, changed together
Group or select the microphones of a drum kit, detect one of them, and Match Tempo, stretch markers and Sync give all of them the same change, so they stay in phase. Match Tempo does the same for a take that is cut into pieces: select them all, and they still join without a gap. MIDI and, if REAPER's option for it is on, track automation go along.

### Interactive Waveform Editor
- **Beat editing** - drag, add (double-click), delete (right-click), toggle downbeat
- **Marker editing** - after Apply, edit individual stretch markers directly in REAPER; the **BEATS | MARKERS** switch in the corner goes back to the beats. The numbers between the markers show the playback rate, as REAPER does
- **Gap highlighting** - red tint over missing-beat regions with teal suggestion lines at the strongest transients; the line under the waveform counts them, **N** jumps to the next one
- **Seek** - click waveform to set REAPER cursor (accounts for stretch markers)
- **Zoom/scroll** - mouse wheel zoom, shift+scroll / trackpad swipe / middle-mouse drag to pan, clickable+draggable scroll thumb at the bottom edge
- **Playhead tracking** - auto-follow during playback
- **UI scale** - 100/125/150/200% (Options menu), persisted across sessions

### Multi-Track Sync
- Select reference item from "Match to:" dropdown
- One click: tempo map + playrate + downbeat alignment + stretch markers on both tracks
- Single Ctrl+Z undoes the entire operation

### Quality
- **Beats between the model's frames** - the network works in steps of 20 ms; each beat is placed between them by interpolation, at any length of audio
- **One beat level** - passages that the model reads in double time or 3 against 2 are brought in line with the rest of the song
- **Beat interpolation** - fills gaps in quiet sections using sub-threshold model hints
- **Consistency pass** - removes isolated false-positive beats
- **Octave correction** - [/2] [x2] buttons, 78-185 BPM range (pieces that speed up or slow down a lot show the tempo of their beats)
- **Editable BPM** - click to override detected tempo

## Keyboard Shortcuts

| Action | Shortcut |
|--------|----------|
| Play/Stop | Space |
| Apply action | Enter |
| Next gap | N |
| Undo | Cmd+Z / Ctrl+Z |
| Redo | Cmd+Shift+Z / Ctrl+Shift+Z |
| Pan waveform | Middle-mouse drag / Shift+scroll |

## Installation

### Requirements

- **REAPER 7.0 or newer.** REAPER 6 loads the extension but is not supported.
- **macOS** 11 or newer on Apple Silicon, 10.15 or newer on Intel.
- **Windows** 10 or newer, 64-bit, with the Microsoft Visual C++ 2015-2022 x64 runtime. Most computers already have it; if ReaBeat says that its ONNX Runtime file did not load, install [vc_redist.x64.exe](https://aka.ms/vs/17/release/vc_redist.x64.exe) from Microsoft and restart REAPER.
- **Linux** x86_64 or aarch64 with glibc 2.35 or newer (Ubuntu 22.04, Debian 12 or later). See [Linux packages](#linux-packages).

### ReaPack (recommended)

1. Install [ReaPack](https://reapack.com/) if you haven't already
2. Extensions > ReaPack > Import repositories...
3. Paste: `https://raw.githubusercontent.com/b451c/ReaBeat/main/index.xml`
4. Extensions > ReaPack > Browse packages > search "ReaBeat"
5. Right-click > Install
6. Restart REAPER

### Offline package

For a computer without an internet connection. Download the package from [Releases](https://github.com/b451c/ReaBeat/releases/latest) on another computer and copy it over.

**`.ReaperPkg`** - REAPER 7.86 or newer, one file for every platform, no ReaPack needed. The file ending in `-with-model` also contains the neural network model, so nothing is downloaded later.

1. Actions > Show action list, run **File: Import configuration/package...** and choose the file
2. Click **Install**, then **OK**, and let REAPER restart

To update, import the newer file the same way. To remove ReaBeat, import the file again and click **Remove all files in package**. If ReaPack installed ReaBeat, update and remove it with ReaPack instead.

**`.ReaPackArchive`** - for ReaPack users: Extensions > ReaPack > Manage repositories > Import/export > **Import offline archive...**, then restart REAPER. The model is not included, see [First Run](#first-run).

### Manual Install

1. Download **both files** for your platform from [Releases](https://github.com/b451c/ReaBeat/releases/latest). Keep their names.
2. Put both in REAPER's `UserPlugins` folder (REAPER: Options > Show REAPER resource path).
3. Restart REAPER.

| Platform | Both files | UserPlugins folder |
|----------|------------|--------------------|
| macOS (Apple Silicon) | `reaper_reabeat-arm64.dylib`<br>`libonnxruntime-macOS-arm64.dylib` | `~/Library/Application Support/REAPER/UserPlugins/` |
| macOS (Intel) | `reaper_reabeat-x86_64.dylib`<br>`libonnxruntime-macOS-x86_64.dylib` | `~/Library/Application Support/REAPER/UserPlugins/` |
| Windows 64-bit | `reaper_reabeat-x64.dll`<br>`onnxruntime.dll` | `%APPDATA%\REAPER\UserPlugins\` |
| Linux x86_64 | `reaper_reabeat-x86_64.so`<br>`libonnxruntime.so.1-Linux-x86_64` | `~/.config/REAPER/UserPlugins/` |
| Linux aarch64 | `reaper_reabeat-aarch64.so`<br>`libonnxruntime.so.1-Linux-aarch64` | `~/.config/REAPER/UserPlugins/` |

**macOS blocks files downloaded with a web browser.** When REAPER starts, macOS reports that `reaper_reabeat-*.dylib` was not opened, and ReaBeat is missing from the action list. Click **Done**, not Move to Trash. Then remove the quarantine flag from both files and restart REAPER:

```bash
cd ~/Library/Application\ Support/REAPER/UserPlugins
xattr -dr com.apple.quarantine reaper_reabeat-*.dylib libonnxruntime*.dylib
```

ReaPack and both offline packages do not need this step.

**Names of the ONNX Runtime file.** Other extensions and plug-ins can bring their own version of ONNX Runtime into the same REAPER, so ReaBeat never relies on one that is already loaded. It loads its own copy from the folder it is in and uses the first of these names it finds:

| Platform | ReaPack and `.ReaperPkg` | Release page | 2.0.3 and older |
|----------|--------------------------|--------------|-----------------|
| macOS (Apple Silicon) | `libreabeat_onnxruntime-arm64.dylib` | `libonnxruntime-macOS-arm64.dylib` | `libonnxruntime.1.24.4.dylib` |
| macOS (Intel) | `libreabeat_onnxruntime-x86_64.dylib` | `libonnxruntime-macOS-x86_64.dylib` | `libonnxruntime.1.16.3.dylib` |
| Windows 64-bit | `reabeat_onnxruntime-x64.dll` | `onnxruntime.dll` | `onnxruntime.dll` |
| Linux x86_64 | `libreabeat_onnxruntime-x86_64.so` | `libonnxruntime.so.1-Linux-x86_64` | `libonnxruntime.so.1` |
| Linux aarch64 | `libreabeat_onnxruntime-aarch64.so` | `libonnxruntime.so.1-Linux-aarch64` | `libonnxruntime.so.1` |

After updating by hand or with a `.ReaperPkg` you can delete the file under an older name, unless another extension uses it. ReaPack cleans up by itself.

### Linux packages

```bash
sudo apt install libfreetype6 libfontconfig1 libcurl4
```

Most desktop distributions already have them. `libcurl4` is needed only for the automatic model download; without it ReaBeat opens and asks you to place the model file by hand (see below).

### First Run

The first time its window opens, ReaBeat downloads the neural network model (~79MB) to `~/.reabeat/models/`. A progress bar in the plugin window shows the download status; until it completes the **Detect Beats** button reads **Cancel** and stops the download. If the download fails, click **Try again**. This happens once; subsequent launches use the cached model.

**Portable / offline install:** if `~/.reabeat/models/` is not usable (portable REAPER, restricted network), place `beat_this_final0.onnx` directly in your UserPlugins folder next to the plugin binary. ReaBeat will load the model from there and skip the download. The file is available from the [v2.0.0-model release](https://github.com/b451c/ReaBeat/releases/tag/v2.0.0-model).

**Long items:** detection has been tested on 30+ minute drum stems and full-length classical material. Items of any length are analysed the same way. Of a file over 10 minutes only the part the item plays and the music around it are read, so a song cut out of a long set is quick. If the memory is not enough, ReaBeat says so: split the item and detect the parts.

### Uninstall

Remove ReaBeat the way you installed it: in ReaPack, with **Remove all files in package** in the `.ReaperPkg` window, or by deleting the two files from UserPlugins while REAPER is closed. Then restart REAPER. These stay, delete them by hand if you want nothing left:

- the ONNX Runtime file under an older name (table above), if you ever updated by hand and no other extension uses it
- the model: the `.reabeat` folder in your home directory (`~/.reabeat`, on Windows `%USERPROFILE%\.reabeat`), and `beat_this_final0.onnx` in UserPlugins if you put it there
- the settings (docking, UI scale, tooltips, last used action and options): the `[ReaBeat]` section of `reaper-extstate.ini` in the REAPER resource path; edit it while REAPER is closed

## Usage

### Open ReaBeat

**Actions > Show action list**, search for "ReaBeat" and run **ReaBeat: Show/Hide Window**. From there you can also assign a shortcut or a toolbar button. The same entry is in the **Extensions** menu (since 2.1.0).

### Steps

1. Select a media item in REAPER
2. Open ReaBeat
3. Click **Detect Beats**
4. Review beats on the waveform - edit if needed (drag, double-click, right-click)
5. Choose an action: Match Tempo, Tempo Map, Stretch Markers or MIDI Click Track
6. Adjust settings (quantize mode, strength, stretch mode)
7. Click **Apply**
8. In marker edit mode: fine-tune individual stretch markers directly

## Building from Source

```bash
git clone https://github.com/b451c/ReaBeat.git
cd ReaBeat
git submodule update --init    # JUCE, WDL, reaper-sdk
```

Unpack [ONNX Runtime](https://github.com/microsoft/onnxruntime/releases) to `vendor/onnxruntime/` (headers in `include/`, library in `lib/`), or point CMake at another copy with `-DREABEAT_ORT_DIR=/path/to/onnxruntime`. The releases use 1.24.4 on Windows and Linux, 1.19.2 on Apple Silicon and 1.16.3 on Intel Macs. CMake stops with an error when it finds no ONNX Runtime; `-DREABEAT_ALLOW_NO_ORT=ON` builds without detection.

```bash
mkdir build && cd build
cmake .. -DCMAKE_BUILD_TYPE=Release
cmake --build .
```

CMake puts the ONNX Runtime library next to the built plugin under the name the plugin looks for. Copy both files to REAPER's UserPlugins folder and restart REAPER.

## Architecture

```
reaper_reabeat.dylib / .dll / .so
    |
    +-- ReaperPluginEntry()       REAPER extension entry point
    +-- JUCE UI                   Window, controls, waveform editor
    +-- MelSpectrogram            PocketFFT, Slaney mel, matching torchaudio
    +-- ONNX Inference            Chunked, 50fps, beat-this model
    +-- Postprocessing            Peak detection, one beat level, gap filling, tempo, bars
    +-- REAPER API                Direct calls (no TCP, no Lua wrapper)
```

| Module | Purpose |
|--------|---------|
| `BeatDetector` | High-level detection orchestration |
| `Resampler` | Band-limited conversion to 22050 Hz |
| `MelSpectrogram` | FFT + mel filterbank (PocketFFT) |
| `InferenceProcessor` | ONNX chunked inference with overlap |
| `Postprocessor` | Peak detection + deduplication |
| `MetricalLevel`, `LevelPath`, `PulseBridge` | One beat level for the whole piece, also when it speeds up or slows down a lot; steady pulse across breaks and fills |
| `BeatInterpolator` | Fill missing beats in quiet sections |
| `BeatConsistency` | Remove isolated false-positive beats |
| `TempoEstimator` | BPM from the even grid that most beats are on |
| `TimeSigDetector`, `DownbeatCleaner` | Time signature and bars |
| `ReaperActions` | All REAPER API operations (undo blocks) |
| `OrtRuntime` | Loads ReaBeat's own copy of ONNX Runtime by full path and reports why it did not load |
| `MainComponent` | Full UI with waveform editor |
| `ModelManager` | Model download and caching |

## Tested On

Version 2.1.9, with the automated suites in `tests/` (detection, every action and the window in a real REAPER, real songs):

| Platform | OS | Architecture | REAPER |
|----------|----|-------------|--------|
| macOS | macOS 27.3 | Apple M1 Pro (arm64) | 7.86 |
| Windows | Windows 11 Pro | x64 | 7.0, 7.79, 7.86 |
| Linux | Ubuntu 24.04 | x86_64 | 7.75, 7.79, 7.86 |

The macOS Intel build was run under Rosetta 2 (detection, every action and packaging). The Linux aarch64 build comes from the same sources and release workflow, but was not run for this release.

## Previous Version (v1.3.1)

The Lua/Python version is preserved on the [`v1-lua` branch](https://github.com/b451c/ReaBeat/tree/v1-lua) and at the [`v1.3.1` tag](https://github.com/b451c/ReaBeat/releases/tag/v1.3.1). It requires Python + uv + beat-this. See the [v1 README](https://github.com/b451c/ReaBeat/blob/v1-lua/README.md) for installation.

## Support

If ReaBeat saves you time, consider supporting development:

- [Ko-fi](https://ko-fi.com/quickmd)
- [Buy Me a Coffee](https://buymeacoffee.com/bsroczynskh)
- [PayPal](https://www.paypal.com/paypalme/b451c)

## License

ReaBeat is free and open source.

- **Source code** of ReaBeat: [MIT](LICENSE).
- **Released binaries** contain [JUCE](https://juce.com/), used under the AGPLv3, so the binaries as a whole are distributed under the [GNU AGPLv3](LICENSES/AGPL-3.0.txt). The complete source is this repository at the tag of the release.
- **Model**: [beat_this](https://github.com/CPJKU/beat_this) by the Institute of Computational Perception, JKU Linz (MIT, code and weights).

ReaBeat also uses [ONNX Runtime](https://onnxruntime.ai/) (MIT), [PocketFFT](https://gitlab.mpcdf.mpg.de/mtr/pocketfft) (BSD-3-Clause), WDL/SWELL and the REAPER SDK by Cockos, and the libraries bundled in JUCE. All notices: [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

## Links

- [REAPER Forum Thread (v2)](https://forum.cockos.com/showthread.php?t=308368)
- [REAPER Forum Thread (v1, Lua/Python)](https://forum.cockos.com/showthread.php?t=308240)
- [GitHub Repository](https://github.com/b451c/ReaBeat)
- [beat-this Paper (ISMIR 2024)](https://github.com/CPJKU/beat_this)


---

Made by [falami.studio](https://falami.studio/lab/reabeat/) — audio production & engineering studio.

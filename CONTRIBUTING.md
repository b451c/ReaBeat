# Contributing to ReaBeat

Thank you for considering contributing to ReaBeat! Here's how you can help.

## Getting Started

### Prerequisites
- C++20 compiler (Clang 14+, GCC 12+, MSVC 2022+)
- CMake 3.22+
- ONNX Runtime, unpacked to `vendor/onnxruntime/` or anywhere else with `-DREABEAT_ORT_DIR=/path` (versions: see `.github/workflows/build.yml`)

### Building

```bash
git clone https://github.com/b451c/ReaBeat.git
cd ReaBeat
git submodule update --init
# Download ONNX Runtime to vendor/onnxruntime/
mkdir build && cd build
cmake .. -DCMAKE_BUILD_TYPE=Debug
cmake --build .
```

The build directory then holds the plugin and the ONNX Runtime library under the name the plugin looks for. Copy both to REAPER's UserPlugins folder and restart REAPER.

Tests: `tests/unit/run.sh` (no REAPER needed) and `tests/e2e/run_linux.sh`, `run_macos.sh`, `run_windows.py` (an own REAPER instance with an own profile; the usage is at the top of each file). `tests/e2e/batch/run_macos.sh` (macOS only) runs a folder of your own songs through REAPER and measures the result of every action.

The plugin never links ONNX Runtime. `src/OrtRuntime.cpp` loads the copy next to the plugin by full path, because other extensions may bring their own version into the same REAPER. Every ONNX Runtime call must come after `OrtRuntime::isUsable()` returned true; nothing that calls it may be initialised statically.

## Code Style

- C++20, no exceptions in hot paths
- JUCE coding conventions for UI components
- All REAPER API calls wrapped in undo blocks
- `-Wall -Wextra` clean (zero warnings)
- No blocking dialogs (always-on-top window hides them)

## Pull Request Process

1. Fork the repository
2. Create your feature branch (`git checkout -b feature/my-feature`)
3. Test in REAPER (unit tests verify code, not features)
4. Commit with clear messages
5. Push and open a Pull Request

## Reporting Bugs

Please include:
- REAPER version and OS
- Steps to reproduce
- Expected vs actual behavior
- Audio file details (genre, length, BPM) if detection-related

## Feature Requests

Open an issue with the `enhancement` label. Describe the use case, not just the feature.

## Releasing (maintainers)

1. Set `REABEAT_VERSION` at the top of `CMakeLists.txt` (the only place with the version number) and add the version to `CHANGELOG.md`. CI refuses a tag that does not match both.
2. Run the Build workflow by hand from `main`. It does everything except publishing.
3. Push the tag. Wait until the release has all 12 files.
4. In a local checkout, add the version block to `index.xml`. Do not push it yet.
5. Build the offline packages from the published files: [tools/README.md](tools/README.md).
6. In a clean REAPER profile test a new install, an update from the previous version through ReaPack, and the `.ReaperPkg`. Then upload the packages.
7. Push `index.xml` to `main` last. ReaPack users get the version from that moment on.
8. Install and update once more through the public ReaPack repository, then announce the release.

Rules:

- Never replace or delete files of a published release, never reuse a version number. A fix gets a new number. The offline packages are the only files added later.
- Every link in `index.xml` points to a tag, never to `main`. Dates are UTC: `YYYY-MM-DDTHH:MM:SSZ`.
- No `hash` attributes in `index.xml`: installs on Linux fail with them.
- Do not rename the repository (`name="ReaBeat"`), the category or the package `reaper_reabeat`. Existing installs would be orphaned.
- Keep the old versions in `index.xml`.
- The installed name of the ONNX Runtime file is written in four places: `src/OrtRuntime.cpp`, `CMakeLists.txt`, `ort_file` in `build.yml` and `file=` in `index.xml`. CI compares the first three. It must stay unique per platform and must not be a name another extension could use.
- ONNX Runtime stays at 1.28.x or older; the macOS versions are limited by the oldest supported macOS (see `build.yml`).

## Licenses

ReaBeat's source is MIT, contributions are accepted under the same license. The binaries include JUCE and are distributed under the AGPLv3. When you add a dependency, add its license text to `THIRD_PARTY_NOTICES.md`.

## Architecture

See the Architecture section in [README.md](README.md) for module overview. Key principles:
- Detection pipeline is pure C++ (no Python dependency)
- All state changes are undoable (REAPER undo blocks)
- Beat positions are absolute seconds, not derived from tempo

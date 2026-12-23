#!/bin/bash
# Unit tests of the detection core. No REAPER, no JUCE, no CMake.
#
#   tests/unit/run.sh [name filter]
#
# The vendor/ submodules must be present (PocketFFT and REAPER SDK headers).
# With ONNX Runtime (vendor/onnxruntime, or set ORT_DIR) its loader is tested as well, and with the model
# (default ~/.reabeat/models/, or set REABEAT_MODEL) the detector end to end.
#
# Windows, in a Visual Studio x64 prompt at the repository root, with onnxruntime.dll copied to the
# current directory as reabeat_onnxruntime-x64.dll and REABEAT_MODEL set:
#   cl /std:c++20 /O2 /EHsc /MT /DNOMINMAX /DREABEAT_HAS_ONNX=1 /DORT_API_MANUAL_INIT /DUNIT_TEST_DIR=\"tests/unit\"
#      /Isrc /Itests/unit /Ivendor /Ivendor/reaper-sdk/sdk /Ivendor/WDL /Ivendor/WDL/WDL /I<onnxruntime>/include
#      tests/unit/main.cpp tests/unit/reaper_api.cpp tests/unit/test_*.cpp src/Beat*.cpp src/DownbeatCleaner.cpp
#      src/FilenameParser.cpp src/Inference*.cpp src/MelSpectrogram.cpp src/MeterOverride.cpp src/OrtRuntime.cpp
#      src/Postprocessor.cpp src/Resampler.cpp src/TempoEstimator.cpp src/TimeSigDetector.cpp /Fe:unit.exe
set -eu

here="$(cd "$(dirname "$0")" && pwd)"
repo="$(cd "$here/../.." && pwd)"
src="$repo/src"
vendor="$repo/vendor"
out="$(mktemp -d)"
trap 'rm -rf "$out"' EXIT

CXX="${CXX:-c++}"
flags=(-std=c++20 -O2 -Wall -DNOMINMAX "-DUNIT_TEST_DIR=\"$here\""
       "-I$src" "-I$here" "-I$vendor" "-I$vendor/reaper-sdk/sdk" "-I$vendor/WDL" "-I$vendor/WDL/WDL")
core=()
for name in BeatConsistency BeatDetector BeatInterpolator DownbeatCleaner FilenameParser \
            MelSpectrogram MeterOverride Postprocessor Resampler TempoEstimator TimeSigDetector; do
    core+=("$src/$name.cpp")
done

"$CXX" "${flags[@]}" -DREABEAT_HAS_ONNX=0 \
    "$here"/{main,reaper_api}.cpp "$here"/test_{audio,beats,metadata}.cpp "${core[@]}" -o "$out/unit"
"$out/unit" "$@"

ort="${ORT_DIR:-$vendor/onnxruntime}"
export REABEAT_MODEL="${REABEAT_MODEL:-$HOME/.reabeat/models/beat_this_final0.onnx}"
if [ ! -d "$ort/lib" ]; then
    echo "skipped: ONNX Runtime loader and detector tests (no ONNX Runtime)"
    exit 0
fi

# The real loader (src/OrtRuntime.cpp): nothing links against ONNX Runtime, the
# library is found next to the test program under one of the accepted names.
case "$(uname -s)-$("$CXX" -dumpmachine)" in
    Darwin-*x86_64*)              lib=libonnxruntime.dylib; name=libreabeat_onnxruntime-x86_64.dylib ;;
    Darwin-*)                     lib=libonnxruntime.dylib; name=libreabeat_onnxruntime-arm64.dylib ;;
    Linux-aarch64*|Linux-arm64*)  lib=libonnxruntime.so;    name=libreabeat_onnxruntime-aarch64.so ;;
    *)                            lib=libonnxruntime.so;    name=libreabeat_onnxruntime-x86_64.so ;;
esac
case "$name" in
    *.dylib)   asset="libonnxruntime-macOS-${name#*-}" ;;
    *aarch64*) asset=libonnxruntime.so.1-Linux-aarch64 ;;
    *)         asset=libonnxruntime.so.1-Linux-x86_64 ;;
esac
flags+=(-DREABEAT_HAS_ONNX=1 -DORT_API_MANUAL_INIT "-I$ort/include")
libs=(-pthread)
[ "$(uname -s)" = Darwin ] || libs+=(-ldl)

mkdir "$out/loader"
"$CXX" "${flags[@]}" "$here/ort_status.cpp" "$src/OrtRuntime.cpp" "${libs[@]}" -o "$out/loader/ort_status"
expect() {  # <description> <text the loader's answer must contain>
    local answer
    answer="$("$out/loader/ort_status" 2>/dev/null)" || answer="crashed: $answer"
    case "$answer" in
        *"$2"*) echo "ok    Loader: $1" ;;
        *) echo "FAIL  Loader: $1: got '$answer', expected '$2'"; exit 1 ;;
    esac
}
expect "no library" "$name is missing"
echo "not a library" > "$out/loader/$name"
expect "damaged library" "$name is damaged"
rm "$out/loader/$name"
cp -L "$ort/lib/$lib" "$out/loader/$asset"
expect "release page name" "usable"
mv "$out/loader/$asset" "$out/loader/$name"
expect "installed name, eight threads at once" "usable"

if [ ! -f "$REABEAT_MODEL" ]; then
    echo "skipped: detector tests (no model)"
    exit 0
fi
"$CXX" "${flags[@]}" \
    "$here"/{main,reaper_api}.cpp "$here"/test_model.cpp "${core[@]}" \
    "$src"/{InferenceProcessor,InferenceThreads,OrtRuntime}.cpp "${libs[@]}" -o "$out/loader/model"
"$out/loader/model"

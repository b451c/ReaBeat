#!/bin/bash
# Unit tests of the detection core. No REAPER, no JUCE, no CMake.
#
#   tests/unit/run.sh [name filter]
#
# The vendor/ submodules must be present (PocketFFT and REAPER SDK headers).
# With ONNX Runtime (vendor/onnxruntime, or set ORT_DIR) and the model (default ~/.reabeat/models/, or set
# REABEAT_MODEL) the detector is tested end to end as well.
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
            MelSpectrogram MeterOverride MetricalLevel Postprocessor PulseBridge Resampler TempoEstimator TimeSigDetector; do
    core+=("$src/$name.cpp")
done

"$CXX" "${flags[@]}" -DREABEAT_HAS_ONNX=0 \
    "$here"/{main,reaper_api}.cpp "$here"/test_{audio,beats,level,metadata}.cpp "${core[@]}" -o "$out/unit"
"$out/unit" "$@"

ort="${ORT_DIR:-$vendor/onnxruntime}"
export REABEAT_MODEL="${REABEAT_MODEL:-$HOME/.reabeat/models/beat_this_final0.onnx}"
if [ ! -d "$ort/lib" ] || [ ! -f "$REABEAT_MODEL" ]; then
    echo "skipped: detector tests (no ONNX Runtime or no model)"
    exit 0
fi
"$CXX" "${flags[@]}" -DREABEAT_HAS_ONNX=1 "-I$ort/include" \
    "$here"/{main,reaper_api}.cpp "$here"/test_model.cpp "${core[@]}" \
    "$src"/{InferenceProcessor,InferenceThreads,OrtRuntime}.cpp \
    "-L$ort/lib" -lonnxruntime "-Wl,-rpath,$ort/lib" -o "$out/model"
"$out/model"

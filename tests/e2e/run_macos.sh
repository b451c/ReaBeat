#!/bin/bash
# Run the E2E tests in an own REAPER instance with an own profile (macOS).
# usage: run_macos.sh <REAPER.app> <reaper_reabeat-*.dylib> <libonnxruntime.*.dylib> <new work dir> [test letters]
# Opens a REAPER window for about a minute. Uses the default audio devices without reconfiguring them.
# Stops only the REAPER it started. Exit code 0 = all tests passed.
# REABEAT_E2E_SCRIPT runs another script instead of run_all.lua, REABEAT_E2E_TIMEOUT is in seconds (300).
set -u
[ $# -ge 4 ] || { sed -n 2,6p "$0"; exit 2; }
HERE=$(cd "$(dirname "$0")" && pwd); REAPER="$1/Contents/MacOS/REAPER"
mkdir "$4" || exit 2
WORK=$(cd "$4" && pwd); P=$WORK/profile
mkdir -p "$P/UserPlugins" "$P/Scripts" "$WORK/novst"
cp "$2" "$3" "$P/UserPlugins/" || exit 2
# Both devices and a rate must be set, or a fresh profile stops on the audio device dialog.
printf '[reaper]\ndefsplash=0\nsplashupdcheck=0\nautosavemode=0\nloadlastproj=0\nvstpath=%s\ncoreaudioindevnew=<default system devices>\ncoreaudiooutdevnew=<default system devices>\ncoreaudiosrate=48000\ncoreaudiosrateuse=0\ncoreaudiobs=512\ncoreaudiobsuse=0\ncoreaudioignprojsr=1\n[nag]\nnag=65535\n[verchk]\nlastt=2000000000\n' "$WORK/novst" > "$P/reaper.ini"
printf 'dofile("%s")\n' "${REABEAT_E2E_SCRIPT:-$HERE/run_all.lua}" > "$P/Scripts/__startup.lua"
REABEAT_TEST_API=${REABEAT_TEST_API-1} REABEAT_E2E_WORK=$WORK REABEAT_E2E_QUIT=1 REABEAT_E2E_ONLY=${5:-} \
  "$REAPER" -newinst -nosplash -ignoreerrors -cfgfile "$P/reaper.ini" > "$WORK/reaper.log" 2>&1 &
PID=$!
for _ in $(seq "${REABEAT_E2E_TIMEOUT:-300}"); do kill -0 $PID 2>/dev/null || break; sleep 1; done
if kill -0 $PID 2>/dev/null; then echo "TIMEOUT, stopping own pid $PID"; kill $PID; sleep 2; kill -9 $PID 2>/dev/null; fi
cat "$WORK/results.txt"
grep -q '^RESULT .* 0 failed$' "$WORK/results.txt"

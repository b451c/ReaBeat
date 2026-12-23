#!/bin/bash
# Run the E2E tests in an own REAPER instance with an own profile.
# usage: run_linux.sh <reaper binary> <plugin .so> <libonnxruntime.so.1> <new work dir> [test letters]
# Needs DISPLAY. Stops only the REAPER it started. Exit code 0 = all tests passed.
set -u
[ $# -ge 4 ] || { sed -n 2,5p "$0"; exit 2; }
HERE=$(cd "$(dirname "$0")" && pwd); REAPER=$1
mkdir "$4" || exit 2
WORK=$(cd "$4" && pwd); P=$WORK/profile
mkdir -p "$P/UserPlugins" "$P/Scripts" "$WORK/novst"
# REAPER loads only files named reaper_*
cp "$2" "$P/UserPlugins/reaper_reabeat.so" && cp "$3" "$P/UserPlugins/" || exit 2
printf '[reaper]\ndefsplash=0\nsplashupdcheck=0\nautosavemode=0\nloadlastproj=0\nlinux_audio_mode=2\nvstpath=%s\n[verchk]\nlastt=2000000000\n' "$WORK/novst" > "$P/reaper.ini"
printf 'dofile("%s/run_all.lua")\n' "$HERE" > "$P/Scripts/__startup.lua"
REABEAT_TEST_API=${REABEAT_TEST_API-1} REABEAT_E2E_WORK=$WORK REABEAT_E2E_QUIT=1 REABEAT_E2E_ONLY=${5:-} \
  "$REAPER" -newinst -nosplash -ignoreerrors -cfgfile "$P/reaper.ini" > "$WORK/reaper.log" 2>&1 &
PID=$!
for _ in $(seq ${REABEAT_E2E_TIMEOUT:-900}); do kill -0 $PID 2>/dev/null || break; sleep 1; done
if kill -0 $PID 2>/dev/null; then echo "TIMEOUT, stopping own pid $PID"; kill $PID; sleep 2; kill -9 $PID 2>/dev/null; fi
cat "$WORK/results.txt"
grep -q '^RESULT .* 0 failed$' "$WORK/results.txt"

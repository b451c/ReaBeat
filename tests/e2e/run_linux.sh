#!/bin/bash
# Run the E2E tests in an own REAPER instance with an own profile.
# usage: run_linux.sh <reaper binary> <plugin .so> <libonnxruntime> <new work dir> [test letters] [ortclash .so] [other libonnxruntime]
#   ONNX Runtime: the library under any file name, or "none" to test ReaBeat without it.
#   The last two arguments load another extension with another ONNX Runtime first (ortclash/build.sh).
# Needs DISPLAY. Stops only the REAPER it started. Exit code 0 = all tests passed.
set -u
[ $# -ge 4 ] || { sed -n 2,7p "$0"; exit 2; }
HERE=$(cd "$(dirname "$0")" && pwd); REAPER=$1
mkdir "$4" || exit 2
WORK=$(cd "$4" && pwd); P=$WORK/profile
mkdir -p "$P/UserPlugins" "$P/Scripts" "$WORK/novst"
# REAPER loads only files named reaper_*
cp "$2" "$P/UserPlugins/reaper_reabeat.so" || exit 2
if [ "$3" = none ]; then export REABEAT_E2E_NO_ORT=1
else cp "$3" "$P/UserPlugins/libreabeat_onnxruntime-$(uname -m).so" || exit 2; fi
if [ $# -ge 7 ]; then
  # REAPER loads extensions in directory order, which is not alphabetical here: take a name that comes before ReaBeat
  for i in $(seq 50); do
    CLASH=reaper_ortclash$i.so; cp "$6" "$P/UserPlugins/$CLASH" || exit 2
    # shellcheck disable=SC2010
    ls -f "$P/UserPlugins" | grep '^reaper_' | head -1 | grep -qx "$CLASH" && break
    rm "$P/UserPlugins/$CLASH"
  done
  REABEAT_ORTCLASH_LIB=$(realpath "$7") || exit 2; export REABEAT_ORTCLASH_LIB
fi
printf '[reaper]\ndefsplash=0\nsplashupdcheck=0\nautosavemode=0\nloadlastproj=0\nlinux_audio_mode=2\nvstpath=%s\n[verchk]\nlastt=2000000000\n' "$WORK/novst" > "$P/reaper.ini"
printf 'dofile("%s/run_all.lua")\n' "$HERE" > "$P/Scripts/__startup.lua"
REABEAT_TEST_API=${REABEAT_TEST_API-1} REABEAT_E2E_WORK=$WORK REABEAT_E2E_QUIT=1 REABEAT_E2E_ONLY=${5:-} \
  "$REAPER" -newinst -nosplash -ignoreerrors -cfgfile "$P/reaper.ini" > "$WORK/reaper.log" 2>&1 &
PID=$!
for _ in $(seq ${REABEAT_E2E_TIMEOUT:-900}); do kill -0 $PID 2>/dev/null || break; sleep 1; done
if kill -0 $PID 2>/dev/null; then echo "TIMEOUT, stopping own pid $PID"; kill $PID; sleep 2; kill -9 $PID 2>/dev/null; fi
cat "$WORK/results.txt"
grep -q '^RESULT .* 0 failed$' "$WORK/results.txt"

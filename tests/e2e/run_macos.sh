#!/bin/bash
# Run the E2E tests in an own REAPER instance with an own profile (macOS).
# usage: run_macos.sh <REAPER.app> <reaper_reabeat-*.dylib> <libonnxruntime> <new work dir> [test letters] [ortclash .dylib] [other libonnxruntime]
#   ONNX Runtime: the library under any file name, or "none" to test ReaBeat without it.
#   The last two arguments load another extension with another ONNX Runtime first (ortclash/build.sh).
# An x86_64 plugin runs in the Intel part of REAPER (Rosetta on Apple Silicon).
# Opens a REAPER window for about a minute. Uses the default audio devices without reconfiguring them.
# Stops only the REAPER it started. Exit code 0 = all tests passed.
# REABEAT_E2E_SCRIPT runs another script instead of run_all.lua, REABEAT_E2E_TIMEOUT is in seconds (900).
set -u
[ $# -ge 4 ] || { sed -n 2,10p "$0"; exit 2; }
HERE=$(cd "$(dirname "$0")" && pwd); REAPER="$1/Contents/MacOS/REAPER"
mkdir "$4" || exit 2
WORK=$(cd "$4" && pwd); P=$WORK/profile
mkdir -p "$P/UserPlugins" "$P/Scripts" "$WORK/novst"
ARCH=$(lipo -archs "$2") && cp "$2" "$P/UserPlugins/" || exit 2
if [ "$3" = none ]; then export REABEAT_E2E_NO_ORT=1
else cp "$3" "$P/UserPlugins/libreabeat_onnxruntime-$ARCH.dylib" || exit 2; fi
# The list of plug-ins REAPER has scanned already: without it the new profile makes REAPER scan every plug-in of this
# Mac again, at every start. Default: a copy of the one in your own REAPER profile, or REABEAT_E2E_VSTCACHE=<file>.
LIST=reaper-vstplugins$([ "$ARCH" = arm64 ] && echo _arm64 || echo 64).ini
# The list of the other processor does as well.
CACHE=${REABEAT_E2E_VSTCACHE:-$HOME/Library/Application Support/REAPER/$LIST}
[ -f "$CACHE" ] || CACHE=$(ls "$HOME/Library/Application Support/REAPER/"reaper-vstplugins{64,_arm64}.ini 2>/dev/null | head -1)
if [ -f "$CACHE" ]; then cp "$CACHE" "$P/$LIST" || exit 2
else echo "no plug-in list ($CACHE): REAPER will scan all plug-ins of this Mac now" >&2; fi
if [ $# -ge 7 ]; then
  # REAPER loads extensions in directory order, which is not alphabetical here: take a name that comes before ReaBeat
  for i in $(seq 50); do
    CLASH=reaper_ortclash$i.dylib; cp "$6" "$P/UserPlugins/$CLASH" || exit 2
    # shellcheck disable=SC2010
    ls -f "$P/UserPlugins" | grep '^reaper_' | head -1 | grep -qx "$CLASH" && break
    rm "$P/UserPlugins/$CLASH"
  done
  REABEAT_ORTCLASH_LIB=$(realpath "$7") || exit 2; export REABEAT_ORTCLASH_LIB
fi
# Empty VST2/CLAP folders (the keys depend on the processor). REAPER still scans /Library/Audio/Plug-Ins/VST3.
# Both devices and a rate must be set, or a fresh profile stops on the audio device dialog.
printf '[reaper]\ndefsplash=0\nsplashupdcheck=0\nautosavemode=0\nloadlastproj=0\nvstpath_arm64=%s\nvstpath64=%s\nclap_path_macos-aarch64=%s\nclap_path_macos-x86_64=%s\ncoreaudioindevnew=<default system devices>\ncoreaudiooutdevnew=<default system devices>\ncoreaudiosrate=48000\ncoreaudiosrateuse=0\ncoreaudiobs=512\ncoreaudiobsuse=0\ncoreaudioignprojsr=1\n[nag]\nnag=65535\n[verchk]\nlastt=2000000000\n' "$WORK/novst" "$WORK/novst" "$WORK/novst" "$WORK/novst" > "$P/reaper.ini"
printf 'dofile("%s")\n' "${REABEAT_E2E_SCRIPT:-$HERE/run_all.lua}" > "$P/Scripts/__startup.lua"
REABEAT_TEST_API=${REABEAT_TEST_API-1} REABEAT_E2E_WORK=$WORK REABEAT_E2E_QUIT=1 REABEAT_E2E_ONLY=${5:-} \
  arch "-$ARCH" "$REAPER" -newinst -nosplash -ignoreerrors -cfgfile "$P/reaper.ini" > "$WORK/reaper.log" 2>&1 &
PID=$!
for _ in $(seq ${REABEAT_E2E_TIMEOUT:-900}); do kill -0 $PID 2>/dev/null || break; sleep 1; done
if kill -0 $PID 2>/dev/null; then echo "TIMEOUT, stopping own pid $PID"; kill $PID; sleep 2; kill -9 $PID 2>/dev/null; fi
cat "$WORK/results.txt"
grep -q '^RESULT .* 0 failed$' "$WORK/results.txt"

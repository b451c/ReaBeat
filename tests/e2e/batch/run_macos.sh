#!/bin/bash
# Detect real songs in a real REAPER, apply every action and measure what REAPER holds afterwards (macOS).
# usage: run_macos.sh <REAPER.app> <reaper_reabeat-*.dylib> <libonnxruntime> <new work dir> <folder | list.txt>
# The last argument is a folder with audio files or a text file with one path per line.
# Results in the work dir: tracks.csv, stretch.csv, tempo.csv, click.csv, match.csv, status.txt, raw/ (see batch.lua).
# There is a runner for macOS only; batch.lua itself does not depend on the system.
# Takes up to a minute per song. Own profile, no playback. Exit code 0 = every song was detected, every action
# ended with a plain success text, Match to Project left an item on its own tempo map as it was and never cut one.
set -u
[ $# -eq 5 ] || { sed -n 2,8p "$0"; exit 2; }
HERE=$(cd "$(dirname "$0")" && pwd)
mkdir "$4" || exit 2
OUT=$(cd "$4" && pwd); mkdir "$OUT/media" "$OUT/raw"
if [ -d "$5" ]; then
  find "$(cd "$5" && pwd)" -type f \( -iname '*.wav' -o -iname '*.flac' -o -iname '*.mp3' -o -iname '*.aif*' -o -iname '*.ogg' -o -iname '*.m4a' -o -iname '*.opus' \) ! -name '._*' | sort > "$OUT/files.txt"
else
  cp "$5" "$OUT/files.txt" || exit 2
fi
# REAPER sees links, so it writes its peak files here and not next to the songs
N=0
while IFS= read -r file || [ -n "$file" ]; do
  [ -f "$file" ] || { echo "not found: $file"; exit 2; }
  ln -s "$file" "$OUT/media/$(printf %03d $N).${file##*.}"
  N=$((N + 1))
done < "$OUT/files.txt"
REABEAT_BATCH=$OUT REABEAT_E2E_SCRIPT=$HERE/batch.lua REABEAT_E2E_TIMEOUT=$((120 + 90 * N)) \
  "$HERE/../run_macos.sh" "$1" "$2" "$3" "$OUT/run"

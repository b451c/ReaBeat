#!/bin/bash
# Build the test extension on Linux or macOS. usage: build.sh <output file>
# Then: run_linux.sh ... <work dir> <test letters> <output file> <another libonnxruntime>
set -eu
[ $# -eq 1 ] || { sed -n 2,3p "$0"; exit 2; }
# CC and CFLAGS as usual; a macOS build for the other processor: CFLAGS="-arch x86_64"
dl=(); [ "$(uname -s)" = Darwin ] || dl=(-ldl)
# shellcheck disable=SC2086
"${CC:-cc}" -shared -fPIC -O2 -Wall ${CFLAGS:-} -o "$1" "$(dirname "$0")/ortclash.c" ${dl[@]+"${dl[@]}"}

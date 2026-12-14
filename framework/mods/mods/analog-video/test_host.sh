#!/bin/sh
# Host unit + end-to-end synthetic IQ->CVBS->mock-VOP test for mod_analog_video.
set -eu
cd "$(dirname "$0")"
OUT="${TMPDIR:-/tmp}/wtfg3_analog_video_test"
gcc -std=c11 -O2 -Wall -Wextra -Werror -I../.. -o "$OUT" test_host.c
"$OUT"
rm -f "$OUT"

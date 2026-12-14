#!/bin/sh
# Host test for mod_menu_inject (x86-64, no device).
set -eu
cd "$(dirname "$0")"
OUT="${TMPDIR:-/tmp}/wtfg3_menu_inject_test"
gcc -O2 -Wall -Wextra -I../.. -DWTFG3_MENU_TEST -DWTFG3_LOADER -rdynamic \
    -o "$OUT" test_menu_inject.c menu_inject.c
"$OUT"

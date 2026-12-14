#!/bin/sh
set -eu
cd "$(dirname "$0")"
OUT="${TMPDIR:-/tmp}/wtfg3_loader_health_test"
gcc -O2 -Wall -Wextra -rdynamic -I../.. -o "$OUT" test_health.c
"$OUT"
OUT2="${TMPDIR:-/tmp}/wtfg3_hookkit_test"
gcc -O2 -Wall -Wextra -o "$OUT2" test_hookkit.c
"$OUT2"
OUT3="${TMPDIR:-/tmp}/wtfg3_loader_config_test"
gcc -O2 -Wall -Wextra -o "$OUT3" test_loader.c
"$OUT3"
OUT4="${TMPDIR:-/tmp}/wtfg3_mctutorial_guard_test"
gcc -O2 -Wall -Wextra -pthread -o "$OUT4" test_mctutorial_guard.c
# Optional real-image suite: WTFG3_MCT_REAL_LIB=<local stock libapp_util.so 38460>
"$OUT4"
sh ./test_mct_smoke.sh

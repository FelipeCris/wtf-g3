#!/bin/sh
set -eu

cd "$(dirname "$0")"
out=${OUT:-../../build}
mkdir -p "$out"
sanitizers=
if [ "${SANITIZE:-0}" = 1 ]; then
    sanitizers="-fsanitize=address,undefined -fno-omit-frame-pointer"
fi
cc=${CC:-cc}
"$cc" -std=c11 -g -O1 -Wall -Wextra -Werror $sanitizers -I../.. \
    -o "$out/test_panel_stock" ../panel-keydiag/test_stock.c
"$cc" -std=c11 -g -O1 -Wall -Wextra -Werror $sanitizers -I../.. -Itest_support \
    -o "$out/test_control_panel" test_control_panel.c control_panel_runtime.c key_sound.c \
    panel_content.c panel_io.c settings_store.c ../../ew_panel_log.c -lpthread
# Per-mod log file and panel-keydiag startup sequence, in a scratch directory.
scratch=$(cd "$out" && pwd)/panel-log-test
rm -rf "$scratch"
"$cc" -std=c11 -g -O1 -Wall -Wextra -Werror $sanitizers -I../.. -Itest_support \
    -I../panel-keydiag -DWTFG3_PANEL_DIR="\"$scratch\"" \
    -o "$out/test_panel_log" ../panel-keydiag/test_panel_log.c ../../ew_panel_ew.c \
    ../../ew_panel_log.c -ldl -lpthread
# Drawer scan diagnostics, census, crash trace and fail-safes with fake EW views,
# plus the control-panel runtime gate driven through the real hooks (v0.3.1).
"$cc" -std=c11 -g -O1 -Wall -Wextra -Werror $sanitizers -I../.. -I. -Itest_support \
    -DWTFG3_PANEL_DIR="\"$scratch\"" \
    -o "$out/test_panel_scan" ../panel-keydiag/test_panel_scan.c control_panel_runtime.c \
    ../../ew_panel_log.c -ldl -lpthread
"$out/test_panel_stock"
"$out/test_control_panel"
"$out/test_panel_log"
"$out/test_panel_scan"

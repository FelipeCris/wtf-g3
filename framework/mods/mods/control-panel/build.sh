#!/bin/sh
set -eu

cd "$(dirname "$0")"
out=${OUT:-../../build}
mkdir -p "$out"
"${NDK_CC:-${CC:-aarch64-linux-android28-clang}}" -O2 -Wall -Wextra -Werror \
    -fPIC -fvisibility=hidden -I../.. -shared -Wl,-z,nodelete -Wl,--no-undefined \
    -Wl,--exclude-libs,ALL \
    -o "$out/mod_control_panel.so" control_panel.c control_panel_runtime.c key_sound.c \
    panel_content.c panel_io.c settings_store.c ../../ew_panel_ew.c ../../ew_panel_log.c -ldl -llog

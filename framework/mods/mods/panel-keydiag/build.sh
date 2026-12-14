#!/bin/sh
set -eu

cd "$(dirname "$0")"
out=${OUT:-../../build}
mkdir -p "$out"
"${NDK_CC:-${CC:-aarch64-linux-android28-clang}}" -O2 -Wall -Wextra -Werror \
    -fPIC -fvisibility=hidden -I../.. -shared -Wl,-z,nodelete -Wl,--no-undefined \
    -Wl,--exclude-libs,ALL \
    -o "$out/mod_panel_keydiag.so" panel_keydiag.c ../../ew_panel_ew.c \
    ../../ew_panel_log.c -ldl -llog

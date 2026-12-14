#!/bin/sh
# Build mod_analog_compositor.so for DJI Goggles 3 (Android 9, aarch64/bionic).
# Requires the NDK r25c API 28 compiler. Symbols from the linked VOP backend
# stay hidden (-fvisibility=hidden).
set -eu
cd "$(dirname "$0")"
OUT="${OUT:-../../build}"
mkdir -p "$OUT"
if [ -z "${NDK_CC:-}" ]; then
    if command -v aarch64-linux-android28-clang >/dev/null 2>&1; then
        NDK_CC=aarch64-linux-android28-clang
    elif command -v aarch64-linux-android28-clang.cmd >/dev/null 2>&1; then
        NDK_CC=aarch64-linux-android28-clang.cmd
    else
        echo 'Set NDK_CC to the NDK r25c aarch64-linux-android28-clang compiler.' >&2
        exit 1
    fi
fi

# nodelete: the worker thread and the plane must outlive a loader dlclose.
"$NDK_CC" -std=c11 -O2 -Wall -Wextra -Werror -fPIC -fvisibility=hidden \
    -I../.. -DWTFG3_LOADER -shared -Wl,-z,defs,-z,nodelete \
    -o "$OUT/mod_analog_compositor.so" \
    analog_compositor.c ../../../sdr/dji_vop_display.c -ldl

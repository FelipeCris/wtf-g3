#!/bin/sh
# Requires the NDK r25c API 28 compiler (Android 9, aarch64/bionic).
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

# EW can cache an XRef during installation. Keep its callbacks mapped even
# if a failed transaction rolls back and the loader closes this library.
"$NDK_CC" -std=c11 -O2 -Wall -Wextra -Werror -fPIC -fvisibility=hidden \
    -I../.. -DWTFG3_LOADER -shared -Wl,-z,defs,-z,nodelete \
    -o "$OUT/mod_analog_source.so" analog_source.c -ldl

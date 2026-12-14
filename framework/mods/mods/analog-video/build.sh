#!/bin/sh
# Build mod_analog_video.so for aarch64/bionic (G3 API 28).
# Uses multi-TU linking against framework/sdr/{fm_cvbs_demod,dji_vop_display}.c.
set -eu
cd "$(dirname "$0")"
OUT="${OUT:-../../build}"
mkdir -p "$OUT"
SDR="../../../sdr"

build() {
    cc="$1"
    "$cc" -O2 -Wall -Wextra -fPIC -fvisibility=hidden -I../.. \
        -DWTFG3_ANALOG_VIDEO_EXTERNAL_SDR -shared \
        -o "$OUT/mod_analog_video.so" \
        analog_video.c "$SDR/fm_cvbs_demod.c" "$SDR/dji_vop_display.c"
}

if command -v aarch64-linux-android28-clang >/dev/null 2>&1; then
    build aarch64-linux-android28-clang
else
    echo "no aarch64-linux-android28-clang on PATH; running host syntax check only" >&2
    gcc -std=c11 -fsyntax-only -Wall -Wextra -I../.. test_host.c
    exit 0
fi

file "$OUT/mod_analog_video.so" || true
nm -D --defined-only "$OUT/mod_analog_video.so" | grep -E 'wtfg3_mod_entry' || true

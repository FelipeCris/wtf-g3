#!/bin/sh
# Host tests for the G3 analog compositor (no device). Links the VOP backend
# from framework/sdr with its host-test switch.
# Override SANITIZERS for toolchains without ASan (e.g. SANITIZERS= on MinGW).
set -eu
cd "$(dirname "$0")"
OUT="${OUT:-../../build}"
mkdir -p "$OUT"
CC="${CC:-cc}"
SANITIZERS="${SANITIZERS--fsanitize=address,undefined}"
OPT=-O1
case "${1:-}" in
    --bench-nv12|--bench-test-nv12|--bench-argb) OPT=-O2 ;;
esac
# Word splitting is intentional for the sanitizer/compiler flags.
"$CC" -std=c11 -g "$OPT" -Wall -Wextra -Werror $SANITIZERS -DWTFG3_VOP_HOST_TEST \
    -o "$OUT/test_analog_compositor.exe" \
    test_analog_compositor.c ../../../sdr/dji_vop_display.c
"$OUT/test_analog_compositor.exe" "$@"

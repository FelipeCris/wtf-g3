#!/bin/sh
# Portable host tests. Override SANITIZERS for toolchains without ASan.
set -eu
cd "$(dirname "$0")"
OUT="${OUT:-../../build}"
mkdir -p "$OUT"
CC="${CC:-cc}"
SANITIZERS="${SANITIZERS--fsanitize=address,undefined}"
# Word splitting is intentional for the sanitizer/compiler flags.
"$CC" -std=c11 -g -O1 -Wall -Wextra -Werror $SANITIZERS \
    -o "$OUT/test_analog_source.exe" test_analog_source.c
"$OUT/test_analog_source.exe"

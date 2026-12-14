#!/usr/bin/env bash
# ==============================================================================
# run-host-tests.sh -- compile and run a plugin's host unit tests (pure logic).
#
# Builds every test_*.c / *_test.c in framework/plugins/<name>/ (or a given dir)
# with the HOST compiler (native x86_64, NOT the NDK) and runs each one. Use for
# pure-logic units (config resolution, parsers, state machines) that must be
# testable off-device, the same way Frente 3's test_loader.c is.
#
# Tooling only: no hardware, no network. Runs under Git Bash or WSL; needs a
# host C compiler (cc / gcc / clang).
#
# Usage:
#   framework/buildkit/run-host-tests.sh helloworld
#   framework/buildkit/run-host-tests.sh path/to/plugin -DSOME_FLAG -Iextra/inc
# Extra args after the plugin are passed verbatim to the compiler.
# ==============================================================================
set -u

PLUGIN="${1:-}"
if [ -z "$PLUGIN" ]; then
    echo "usage: $0 <plugin-name-or-dir> [extra cc flags...]" >&2
    exit 2
fi
shift || true
EXTRA_FLAGS=("$@")

# Repo root = two levels up from this script.
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"

# Resolve plugin dir.
if [ -d "$PLUGIN" ]; then
    PLUGIN_DIR="$(cd "$PLUGIN" && pwd)"
else
    PLUGIN_DIR="$REPO_ROOT/framework/plugins/$PLUGIN"
fi
if [ ! -d "$PLUGIN_DIR" ]; then
    echo "ERROR: plugin dir not found: $PLUGIN (looked in framework/plugins/ and as a path)" >&2
    exit 1
fi
PLUGIN_NAME="$(basename "$PLUGIN_DIR")"

# Pick a host compiler (respect an exported $CC first).
HOSTCC=""
for c in "${CC:-}" cc gcc clang; do
    if [ -n "$c" ] && command -v "$c" >/dev/null 2>&1; then HOSTCC="$c"; break; fi
done
if [ -z "$HOSTCC" ]; then
    echo "ERROR: no host C compiler found (cc/gcc/clang). On Windows use WSL or install mingw/clang." >&2
    exit 1
fi

# Collect host tests.
shopt -s nullglob
TESTS=()
for f in "$PLUGIN_DIR"/test_*.c "$PLUGIN_DIR"/*_test.c; do
    [ -e "$f" ] && TESTS+=("$f")
done
if [ ${#TESTS[@]} -eq 0 ]; then
    echo "No host tests (test_*.c / *_test.c) in $PLUGIN_DIR"
    exit 0
fi

echo "Plugin:   $PLUGIN_NAME"
echo "Compiler: $HOSTCC ($($HOSTCC --version 2>/dev/null | head -1))"
echo "Tests:    ${#TESTS[@]}"
echo ""

OUT_DIR="$PLUGIN_DIR/build/host-tests"
mkdir -p "$OUT_DIR"

FAIL=0
FW_INCLUDE="$REPO_ROOT/framework/include"
INC_ARGS=("-I$PLUGIN_DIR")
[ -d "$FW_INCLUDE" ] && INC_ARGS+=("-I$FW_INCLUDE")

for t in "${TESTS[@]}"; do
    name="$(basename "$t" .c)"
    bin="$OUT_DIR/$name"
    printf '  [build] %s ... ' "$name"
    if "$HOSTCC" -std=c11 -O2 -Wall -Wextra "${INC_ARGS[@]}" "${EXTRA_FLAGS[@]}" "$t" -o "$bin" 2> "$OUT_DIR/$name.cc.log"; then
        echo "ok"
    else
        echo "COMPILE FAILED"; sed 's/^/      /' "$OUT_DIR/$name.cc.log"; FAIL=1; continue
    fi
    printf '  [run]   %s ... ' "$name"
    if "$bin"; then
        echo "PASS"
    else
        echo "FAIL (exit $?)"; FAIL=1
    fi
done

echo ""
if [ "$FAIL" -eq 0 ]; then echo "ALL HOST TESTS PASSED"; else echo "SOME HOST TESTS FAILED" >&2; fi
exit "$FAIL"

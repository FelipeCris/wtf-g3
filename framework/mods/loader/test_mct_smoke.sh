#!/bin/sh
# Host smoke test of the McTutorial guard wired into the real loader.c
# self_lib constructor (real /proc/self/maps I/O, real pthread mutex/calloc
# ops).  On a host there is no stock AArch64 libapp_util.so, so every case
# must end in a fail-safe "skipped"/"opted out" status and never write.
#   1. no libapp_util.so mapped          -> "libapp_util.so not mapped"
#   2. a host .so named libapp_util.so   -> "unexpected ELF layout" (x86_64)
#   3. opt-out flag present              -> "opted out by flag"
set -eu
cd "$(dirname "$0")"
T="${TMPDIR:-/tmp}/wtfg3_mct_smoke"
rm -rf "$T"
mkdir -p "$T/state" "$T/lib"
gcc -O2 -Wall -Wextra -fPIC -fvisibility=hidden -I.. -shared -pthread \
    -o "$T/libwtfg3_loader.so" loader.c
printf 'int wtfg3_fake_app_util(void){return 0;}\n' > "$T/fake.c"
gcc -O2 -fPIC -shared -o "$T/lib/libapp_util.so" "$T/fake.c"
cat > "$T/driver.c" <<'EOF'
#include <dlfcn.h>
#include <stdio.h>
#include <unistd.h>
int main(int argc, char **argv)
{
    if (argc > 2 && !dlopen(argv[2], RTLD_NOW)) { fprintf(stderr, "%s\n", dlerror()); return 2; }
    if (!dlopen(argv[1], RTLD_NOW)) { fprintf(stderr, "%s\n", dlerror()); return 2; }
    sleep(1); /* let the self_lib worker write its first log lines */
    return 0;
}
EOF
gcc -O2 -o "$T/driver" "$T/driver.c" -ldl

run_case() { # $1=label $2=expected substring $3=optional preload lib
    rm -f "$T/state/loader.log"
    WTFG3_ALLOW_ANY_EXE=1 WTFG3_STATE_DIR="$T/state" WTFG3_SELF_LIB_DELAY_MS=0 \
        "$T/driver" "$T/libwtfg3_loader.so" ${3:-}
    if grep -q "mctutorial-guard: $2" "$T/state/loader.log"; then
        echo "PASS smoke $1: $(grep 'mctutorial-guard:' "$T/state/loader.log" | sed 's/^\[[^]]*\] //')"
    else
        echo "FAIL smoke $1"; cat "$T/state/loader.log"; exit 1
    fi
}

run_case no-lib "skipped: libapp_util.so not mapped"
run_case host-elf "skipped: unexpected ELF layout" "$T/lib/libapp_util.so"
touch "$T/state/mctutorial-guard-off"
run_case opt-out "opted out by flag" "$T/lib/libapp_util.so"
echo "mct smoke: 3 cases passed"

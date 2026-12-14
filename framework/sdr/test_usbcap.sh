#!/usr/bin/env bash
# test_usbcap.sh -- host tests for the USB capture tool (usbmon + frida backup).
# Run in WSL/Linux/Git-Bash:  bash framework/sdr/test_usbcap.sh
# Nothing here touches hardware. Outputs go to build/usbcap (ignored by git).
set -uo pipefail
cd "$(dirname "$0")"
O=build/usbcap
mkdir -p "$O"
rc=0
step() { echo; echo "=== $*"; }
ok()   { echo "  PASS $*"; }
bad()  { echo "  FAIL $*"; rc=1; }

# 1) Parser unit self-tests (text + UBC1 + reassembly + truncation).
step "usbmon_parse.py selftest"
if python3 usbmon_parse.py selftest; then ok "selftest"; else bad "selftest"; fi

# 2) End-to-end against the committed synthetic sample (fastboot-style).
step "reassemble synthetic sample usbmon_sample.txt (ep1 OUT, min-len 20)"
EXP=39e3d7b6b5d075d37d053ad89b24b41bef4f3c29760c84447cab3f3be1882241
python3 usbmon_parse.py reassemble usbmon_sample.txt --ep 1 --dir o \
    --min-len 20 --out "$O/sample_image.bin" >/dev/null 2>&1
if [ -f "$O/sample_image.bin" ]; then
  GOT=$(sha256sum "$O/sample_image.bin" | cut -d' ' -f1)
  SZ=$(wc -c < "$O/sample_image.bin")
  [ "$SZ" = "64" ] && ok "reassembled 64 B image" || bad "image size=$SZ (want 64)"
  [ "$GOT" = "$EXP" ] && ok "reassembled image sha256 matches" || bad "sha=$GOT"
else
  bad "no output produced"
fi

# 2b) The command frame is skipped and IN traffic never leaks into OUT.
step "summary + direction isolation on the sample"
python3 usbmon_parse.py summary usbmon_sample.txt >/dev/null 2>&1 && ok "summary ran" || bad "summary failed"
IN=$(python3 usbmon_parse.py reassemble usbmon_sample.txt --ep 2 --dir o 2>/dev/null \
     | awk '/^captured_bytes/{print $2}')
[ "$IN" = "0" ] && ok "ep2 has no OUT data (IN not leaked)" || bad "ep2 OUT captured=$IN"

# 3) CLI argument validation.
step "CLI argument validation"
python3 usbmon_parse.py reassemble usbmon_sample.txt >/dev/null 2>&1
[ $? -ne 0 ] && ok "reassemble without --ep is rejected" || bad "missing --ep not rejected"
python3 usbmon_parse.py reassemble usbmon_sample.txt --ep 1 --dir x >/dev/null 2>&1
[ $? -ne 0 ] && ok "invalid --dir rejected" || bad "invalid --dir accepted"
python3 usbmon_parse.py >/dev/null 2>&1
[ $? -eq 2 ] && ok "no subcommand -> usage (rc 2)" || bad "no-subcommand rc wrong"
python3 usbmon_parse.py summary /no/such/file >/dev/null 2>&1
[ $? -ne 0 ] && ok "missing capture file errors" || bad "missing file not an error"

# 4) UBC1 round-trip through a file on disk (parser reads what a capture would be).
step "UBC1 file round-trip"
python3 - "$O/rt.ubc" <<'PY'
import struct, sys, hashlib
import usbmon_parse as U
img = bytes((i*3+1) & 0xff for i in range(200))
with open(sys.argv[1], "wb") as f:
    f.write(U.UBC1_MAGIC + struct.pack("<HH", 1, 0))
    for n, off in enumerate(range(0, len(img), 64)):
        blk = img[off:off+64]
        f.write(U._UBC1_REC.pack(0x100+n, 5000+n, 0x53, 3, 0x01, 4, 2,
                                 -115, len(blk), len(blk)))
        f.write(blk)
recs = U.load_records(sys.argv[1])
payload, rep = U.reassemble(recs, ep=1, direction="o")
assert payload == img, "UBC1 reassembly mismatch"
assert rep["complete"], "UBC1 marked incomplete"
print("  PASS UBC1 file reassembly (%d B, sha=%s)" % (len(payload),
      hashlib.sha256(payload).hexdigest()[:12]))
PY
[ $? -eq 0 ] || bad "UBC1 file round-trip"

# 5) Cross-compile the on-device binary reader (static asserts verify the
#    mon_bin header layout). Skipped if no aarch64 clang is available.
step "cross-compile usbmon_cap.c (aarch64)"
AARCH64_FLAGS="--target=aarch64-linux-gnu -mcpu=cortex-a53 -O2 -Wall -Wextra -fno-stack-protector -nostdlib -nostdinc -fno-builtin -static -Wl,--build-id=none -Wl,-z,noseparate-code -Wl,-z,max-page-size=4096"
if command -v clang >/dev/null 2>&1; then
  if clang $AARCH64_FLAGS -o "$O/usbmon_cap" usbmon_cap.c 2>"$O/cc.log"; then
    ok "usbmon_cap built ($(wc -c < "$O/usbmon_cap") B; 64-byte header asserts passed)"
  else
    bad "usbmon_cap build failed:"; sed 's/^/    /' "$O/cc.log"
  fi
else
  echo "  SKIP (no clang; install NDK r25c or aarch64 clang to build usbmon_cap)"
fi

# 6) frida backup script syntax (if node is available).
step "usb_dump_frida.js syntax"
if command -v node >/dev/null 2>&1; then
  node --check usb_dump_frida.js && ok "node --check" || bad "frida JS syntax"
else
  echo "  SKIP (no node)"
fi

echo
[ $rc -eq 0 ] && echo "test_usbcap: ALL GREEN" || echo "test_usbcap: FAILURES"
exit $rc

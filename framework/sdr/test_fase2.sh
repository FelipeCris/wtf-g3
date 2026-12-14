#!/usr/bin/env bash
# test_fase2.sh — host tests + hook builds for the G3 analog phase 2 (FM-S8 streaming).
# Run in WSL/Linux:  bash framework/sdr/test_fase2.sh
# Outputs go to framework/sdr/build/fase2 (ignored by git). Never touches hardware.
set -euo pipefail
cd "$(dirname "$0")"
O=build/fase2
mkdir -p "$O"
rc=0
step() { echo; echo "=== $*"; }

step "ring + async URB reader (test_s2_usb_stream)"
gcc -std=c11 -O2 -Wall -Wextra -Werror -pthread s2_usb_stream.c test_s2_usb_stream.c -o "$O/t_ustream"
"$O/t_ustream" || rc=1

if [ -f test_fm_s8.c ]; then
  step "FM-S8 discriminator + record parser + FM->CVBS (test_fm_s8)"
  gcc -std=c11 -O2 -Wall -Wextra -Werror -D_DEFAULT_SOURCE s2_fm_stream.c fm_cvbs_demod.c test_fm_s8.c -lm -o "$O/t_fms8"
  "$O/t_fms8" || rc=1
fi

if [ -f test_s2_fm_rx.c ]; then
  step "daemon FM-S8 session vs fake hook (test_s2_fm_rx)"
  gcc -std=c11 -O2 -Wall -Wextra -Werror -D_DEFAULT_SOURCE s2_fm_rx.c s2_fm_stream.c s2_usb_stream.c \
      s2_usb_bulk.c fm_cvbs_demod.c test_s2_fm_rx.c -lm -o "$O/t_fmrx"
  "$O/t_fmrx" || rc=1
fi

if [ -f test_s2_ap_hook_fm.c ]; then
  step "hook FM-S8 code on host: tasks + simulated DMA + fake USB (test_s2_ap_hook_fm, ~15 s)"
  gcc -std=c11 -O2 -Wall -Wextra -Werror -D_DEFAULT_SOURCE -DTARGET_G3_1400 -DS2_FM_LEASE_MS=1500 -pthread \
      s2_fm_stream.c fm_cvbs_demod.c test_s2_ap_hook_fm.c -lm -o "$O/t_hookfm"
  "$O/t_hookfm" || rc=1
fi

if [ -f test_s2_raw_rx.c ]; then
  step "RAW1 daemon session vs fake hook emitting the ring format + A53 FM/CVBS (test_s2_raw_rx)"
  gcc -std=c11 -O2 -Wall -Wextra -Werror -D_DEFAULT_SOURCE s2_raw_rx.c s2_raw_stream.c s2_usb_stream.c       s2_usb_bulk.c fm_cvbs_demod.c test_s2_raw_rx.c -lm -o "$O/t_rawrx"
  "$O/t_rawrx" || rc=1
fi

if [ -f test_s2_ap_hook_raw.c ]; then
  step "hook RAW1 code on host: raw task + simulated DMA + fake USB + A53 decode (test_s2_ap_hook_raw, ~15 s)"
  gcc -std=c11 -O2 -Wall -Wextra -Werror -D_DEFAULT_SOURCE -DTARGET_G3_1400 -DS2_FM_LEASE_MS=1500 -DS2_RAW_LEASE_MS=1500       -pthread s2_fm_stream.c s2_raw_stream.c fm_cvbs_demod.c test_s2_ap_hook_raw.c -lm -o "$O/t_hookraw"
  "$O/t_hookraw" || rc=1
fi

if [ -f test_fm_s8_m7.c ] && command -v arm-none-eabi-gcc >/dev/null 2>&1 && command -v qemu-arm >/dev/null 2>&1; then
  step "M7 asm path of s2_fm_s8.h (QSUB16/SEL/SMUAD/SMUSDX/LDM) under qemu-arm (test_fm_s8_m7)"
  arm-none-eabi-gcc -mcpu=cortex-m7 -mthumb -O2 -ffreestanding -fno-builtin -nostdlib -static -Wall -Wextra -Werror \
      -Wl,-e,_start -Wl,-Ttext=0x10000 test_fm_s8_m7.c -o "$O/t_m7.elf"
  qemu-arm "$O/t_m7.elf" || rc=1
else
  step "SKIP test_fm_s8_m7 (needs arm-none-eabi-gcc + qemu-arm: sudo apt-get install -y qemu-user)"
fi

step "regression: test_fm_cvbs"
gcc -O3 -Wall -Wextra fm_cvbs_demod.c test_fm_cvbs.c -lm -o "$O/t_fmcvbs"
"$O/t_fmcvbs" | tail -6 || rc=1

step "regression: test_dji_vop_display"
gcc -std=c11 -O2 -Wall -Wextra -DWTFG3_VOP_HOST_TEST dji_vop_display.c test_dji_vop_display.c -o "$O/t_vop"
"$O/t_vop" | tail -1 || rc=1

step "regression: test_s2_shareram (G3 + N3)"
gcc -std=c11 -O2 -Wall -Wextra -Werror -DTARGET_G3_1400 test_s2_shareram.c -o "$O/t_sr_g3" && "$O/t_sr_g3" | tail -1 || rc=1
gcc -std=c11 -O2 -Wall -Wextra -Werror test_s2_shareram.c -o "$O/t_sr_n3" && "$O/t_sr_n3" | tail -1 || rc=1

step "regression: s2_ap_bringup.py --selftest"
python3 s2_ap_bringup.py --selftest 2>&1 | tail -1 || rc=1

if command -v arm-none-eabi-gcc >/dev/null 2>&1; then
  step "hook builds (arm-none-eabi-gcc $(arm-none-eabi-gcc -dumpversion))"
  CF="-mcpu=cortex-m7 -mthumb -Os -ffreestanding -fno-builtin -nostdlib -Wall -Wextra"
  arm-none-eabi-gcc $CF -T s2_ap_hook.ld s2_ap_hook.c -o "$O/s2_ap_hook.elf" 2>/dev/null
  arm-none-eabi-objcopy -O binary "$O/s2_ap_hook.elf" "$O/s2_ap_hook.bin"
  arm-none-eabi-gcc $CF -DTARGET_G3_1400 -T s2_ap_hook.ld s2_ap_hook.c -o "$O/s2_ap_hook_g3.elf" 2>/dev/null
  arm-none-eabi-objcopy -O binary "$O/s2_ap_hook_g3.elf" "$O/s2_ap_hook_g3.bin"
  for e in s2_ap_hook s2_ap_hook_g3; do
    sz=$(stat -c %s "$O/$e.bin"); sha=$(sha256sum "$O/$e.bin" | cut -d' ' -f1)
    und=$(arm-none-eabi-nm -u "$O/$e.elf" | wc -l)
    ent=$(arm-none-eabi-nm "$O/$e.elf" | awk '/ T wtfg3_omc_hook$/{print $1}')
    echo "$e.bin size=$sz sha256=$sha undefined=$und entry=$ent"
    [ "$und" = "0" ] || { echo "FAIL: undefined symbols in $e"; rc=1; }
    [ "$ent" = "00051000" ] || { echo "FAIL: entry of $e is $ent"; rc=1; }
  done
  arm-none-eabi-size "$O/s2_ap_hook.elf" "$O/s2_ap_hook_g3.elf"
  N3_BASE=e0388fc9b1fca68283b27683fa1bb932dfe81e9cf9fc90739303984dc904c95f
  n3=$(sha256sum "$O/s2_ap_hook.bin" | cut -d' ' -f1)
  if [ "$n3" = "$N3_BASE" ]; then echo "N3 hook byte-identical to baseline 4032a11: YES"
  else echo "FAIL: N3 hook changed vs baseline ($n3)"; rc=1; fi
fi

echo
[ $rc -eq 0 ] && echo "test_fase2: ALL GREEN" || echo "test_fase2: FAILURES"
exit $rc

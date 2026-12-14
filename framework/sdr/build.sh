#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"

CFLAGS="-mcpu=cortex-m7 -mthumb -Os -ffreestanding -fno-builtin -nostdlib -Wall -Wextra"

arm-none-eabi-gcc $CFLAGS -T s2_sdr.ld s2_sdr_agent.c -o s2_sdr_agent.elf
arm-none-eabi-objcopy -O binary s2_sdr_agent.elf s2_sdr_agent.bin
echo "Built s2_sdr_agent.bin ($(stat -c%s s2_sdr_agent.bin) bytes)"

arm-none-eabi-gcc $CFLAGS -T s2_ap_hook.ld s2_ap_hook.c -o s2_ap_hook.elf
arm-none-eabi-objcopy -O binary s2_ap_hook.elf s2_ap_hook.bin
echo "Built s2_ap_hook.bin ($(stat -c%s s2_ap_hook.bin) bytes)"

# Check entry symbol is exact 0x00051000
arm-none-eabi-nm s2_ap_hook.elf | grep -E "wtfg3_omc_hook|wtfg3_sdr_task|__bss"

arm-none-eabi-gcc $CFLAGS -DTARGET_G3_1400 -T s2_ap_hook.ld s2_ap_hook.c -o s2_ap_hook_g3.elf
arm-none-eabi-objcopy -O binary s2_ap_hook_g3.elf s2_ap_hook_g3.bin
echo "Built s2_ap_hook_g3.bin ($(stat -c%s s2_ap_hook_g3.bin) bytes)"

arm-none-eabi-nm s2_ap_hook_g3.elf | grep -E "wtfg3_omc_hook|wtfg3_sdr_task|__bss"

# Cross-compile freestanding static aarch64 USB 3.0 client & SDR daemon for N3 E3T Linux
if command -v clang >/dev/null 2>&1; then
    AARCH64_FLAGS="--target=aarch64-linux-gnu -mcpu=cortex-a53 -O2 -Wall -Wextra -fno-stack-protector -nostdlib -nostdinc -fno-builtin -static -Wl,--build-id=none -Wl,-z,noseparate-code -Wl,-z,max-page-size=4096"
    if [ -f s2_usb3_ctl.c ]; then
        clang $AARCH64_FLAGS -o s2_usb3_ctl s2_usb3_ctl.c
        echo "Built s2_usb3_ctl ($(stat -c%s s2_usb3_ctl) bytes)"
    fi
    if [ -f s2_sdr_daemon.c ]; then
        clang --target=aarch64-linux-gnu -mcpu=cortex-a53 -O3 -Wall -Wextra -fno-stack-protector -ffreestanding -fno-builtin -nostdlib -static -Wl,--build-id=none -Wl,-z,noseparate-code -Wl,-z,max-page-size=4096 -o s2_sdr_daemon s2_sdr_daemon.c s2_mrc.c s2_usb_bulk.c fm_cvbs_demod.c s2_usb_stream.c s2_fm_stream.c s2_fm_rx.c s2_raw_stream.c s2_raw_rx.c
        echo "Built s2_sdr_daemon ($(stat -c%s s2_sdr_daemon) bytes)"
    fi
    if [ -f dji_vop_display.c ] && [ -f dji_vop_probe.c ]; then
        clang --target=aarch64-linux-gnu -mcpu=cortex-a53 -O2 -Wall -Wextra -fno-stack-protector -ffreestanding -fno-builtin -nostdlib -static -Wl,--build-id=none -Wl,-z,noseparate-code -Wl,-z,max-page-size=4096 -o dji_vop_probe dji_vop_probe.c dji_vop_display.c
        echo "Built dji_vop_probe ($(stat -c%s dji_vop_probe) bytes)"
    fi
    if [ -f fm_cvbs_demod.c ]; then
        clang --target=aarch64-linux-gnu -mcpu=cortex-a53 -O3 -Wall -Wextra -ffreestanding -fno-builtin -c fm_cvbs_demod.c -o /tmp/fm_cvbs_demod_aarch64.o
        echo "Verified aarch64 cross-compile of fm_cvbs_demod.c ($(stat -c%s /tmp/fm_cvbs_demod_aarch64.o) bytes)"
        rm -f /tmp/fm_cvbs_demod_aarch64.o
    fi
fi

if [ -f test_s2_shareram.c ] && command -v gcc >/dev/null 2>&1; then
    gcc -std=c11 -O2 -Wall -Wextra -Werror -DTARGET_G3_1400 test_s2_shareram.c -o /tmp/test_s2_shareram_g3
    /tmp/test_s2_shareram_g3
    rm -f /tmp/test_s2_shareram_g3
    gcc -std=c11 -O2 -Wall -Wextra -Werror test_s2_shareram.c -o /tmp/test_s2_shareram_n3
    /tmp/test_s2_shareram_n3
    rm -f /tmp/test_s2_shareram_n3
fi

if [ -f test_s2_diversity.c ] && command -v gcc >/dev/null 2>&1; then
    gcc -std=c11 -O2 -Wall -Wextra -Werror test_s2_diversity.c -o /tmp/test_s2_diversity
    /tmp/test_s2_diversity
    rm -f /tmp/test_s2_diversity
fi

if [ -f s2_mrc.c ] && [ -f test_s2_mrc.c ] && command -v gcc >/dev/null 2>&1; then
    gcc -std=c11 -O2 -Wall -Wextra -Werror s2_mrc.c test_s2_mrc.c -lm -o /tmp/test_s2_mrc
    /tmp/test_s2_mrc
    rm -f /tmp/test_s2_mrc
fi

if [ -f s2_vid_mode.c ] && [ -f test_s2_vid_mode.c ] && command -v gcc >/dev/null 2>&1; then
    gcc -std=c11 -O2 -Wall -Wextra -Werror s2_vid_mode.c test_s2_vid_mode.c -o /tmp/test_s2_vid_mode
    /tmp/test_s2_vid_mode
    rm -f /tmp/test_s2_vid_mode
fi

if [ -f fm_cvbs_demod.c ] && [ -f test_fm_cvbs.c ] && command -v gcc >/dev/null 2>&1; then
    gcc -O3 -Wall -Wextra fm_cvbs_demod.c test_fm_cvbs.c -lm -o /tmp/test_fm_cvbs_build
    /tmp/test_fm_cvbs_build
    rm -f /tmp/test_fm_cvbs_build
fi

if [ -f dji_vop_display.c ] && [ -f test_dji_vop_display.c ] && command -v gcc >/dev/null 2>&1; then
    gcc -std=c11 -O2 -Wall -Wextra -DWTFG3_VOP_HOST_TEST dji_vop_display.c test_dji_vop_display.c -o /tmp/test_dji_vop_build
    /tmp/test_dji_vop_build
    rm -f /tmp/test_dji_vop_build
fi

if [ -f die-usb/build.sh ] && command -v clang >/dev/null 2>&1; then
    sh die-usb/build.sh
fi

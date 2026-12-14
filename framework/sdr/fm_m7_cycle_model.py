#!/usr/bin/env python3
"""fm_m7_cycle_model.py - static cycle model of the FM-S8 producer on the Sparrow2 M7.

Not a measurement: it bounds what each kernel can reach for an unknown core clock and
uncached-read latency, so the next goggles test (DIAG + STAT v2) can be read against it.
docs/temas/FM_S8_M7_RATE.md, "Modelo de ciclos".

Instruction counts per input instant, from the arm-none-eabi-gcc 14.2.1 disassembly of
s2_ap_hook_g3.bin (loop bodies only):
  v1     ~75  s2_fm_s8_demod in the hook that ran on 2026-12-10 (-Os), + 1 uncached LDR
  fast   64.2 fm_kernel_fast (-O2, 4 samples/iteration, 1 UDIV/sample) + gather
  lut6   36   s2_fm_lut6_core (hand-written Thumb-2, no division)       + gather
  fast/2 33.1 fm_kernel_half (per input instant)                        + gather
  lut6/2 18.8 fm_kernel_lut6_half (C, per input instant)                + gather
Gather: LDM of 8 words (4 instants) + STM of 4 + 2 loop instructions = 1 instr/instant,
plus one 32-B uncached burst per 4 instants.

Model per instant: CPI * instr + read, with
  v1 read     = L                      (one uncached LDR, the core stalls)
  gather read = (L + 3 * beat) / 4     (one 4-beat burst per 4 instants)
The producer gets ~85 % of the core (TX task, USB, stock tasks).
Calibration: the v1 hook delivered 3.63 MS/s at busy 902 permille -> capacity ~4.0 MS/s.
"""
import itertools

RATE = 15.36e6
SHARE = 0.85
KERNELS = [  # name, instructions per instant, read model
    ('v1', 75.0, 'ldr'),
    ('fast', 64.2 + 1.0, 'burst'),
    ('lut6', 36.0 + 1.0, 'burst'),
    ('fast/2', 33.1 + 1.0, 'burst'),
    ('lut6/2', 18.8 + 1.0, 'burst'),
]


def cycles(instr, read, f_hz, lat_ns, cpi, beat=2.0):
    lat = lat_ns * 1e-9 * f_hz
    r = lat if read == 'ldr' else (lat + 3.0 * beat) / 4.0
    return cpi * instr + r


def main():
    print('f(MHz) L(ns) CPI | budget cyc/inst | capacity MS/s (and x real time, 85 %% share)')
    print('                 |                 | ' + '  '.join('%-14s' % k[0] for k in KERNELS))
    for f_mhz, lat_ns, cpi in itertools.product((400, 600, 800, 1000), (60, 90), (0.7, 1.0)):
        f = f_mhz * 1e6
        caps = []
        for name, instr, read in KERNELS:
            c = cycles(instr, read, f, lat_ns, cpi)
            caps.append(f / c / 1e6)
        v1 = caps[0]
        mark = ' <- consistent with the field v1 (4.0 MS/s +-15 %)' if abs(v1 - 4.0) <= 0.6 else ''
        cells = '  '.join('%5.1f (%4.2fx) ' % (c, c * SHARE * 1e6 / RATE) for c in caps)
        print('%5d %5d %4.1f | %15.1f | %s%s' % (f_mhz, lat_ns, cpi, f / RATE, cells, mark))


if __name__ == '__main__':
    main()

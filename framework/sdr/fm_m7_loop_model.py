#!/usr/bin/env python3
"""fm_m7_loop_model.py - discrete model of fm_run_session() (s2_ap_hook_fm.h, STAT v1).

Reproduces what the v1 STAT counters report for a given DMA rate and per-sample
producer cost, so the field numbers of the first goggles test can be compared with
each hypothesis (docs/temas/FM_S8_M7_RATE.md):

  (a) DMA at 15.36 MS/s, producer slower than real time  -> the DMA laps the 1.25 MiB
      ring between two pointer reads, `avail` aliases, rate_meas_hz under-reads;
  (b) DMA really slower (e.g. 5.2 MS/s), same producer;
  (c) tick != 1 ms is modelled by --tick-ms.

Pure host model, no hardware. Usage:
  python3 fm_m7_loop_model.py                 # table for the default scenarios
  python3 fm_m7_loop_model.py --ns 247 --rate 15.36e6 --secs 2
"""
import argparse
import math

RING = 0x00140000          # S2_IQ_RING_I8_LEN (G3), bytes
INST = 8                   # bytes per DMA instant
BLK = 8192                 # instants per FM-S8 record
MAXB = 16                  # FM_MAX_BLOCKS


def run(rate, ns_per_sample, secs=2.0, tick_ms=1.0, delay_frac=0.5, seed_off=0.0):
    """Return dict with the v1 STAT fields after `secs` seconds of wall time.

    rate            DMA instants per second (wall clock)
    ns_per_sample   producer wall time per demodulated sample (includes preemption)
    tick_ms         real duration of one M7 tick
    delay_frac      VTASK_DELAY(1) mean wait as a fraction of a tick
    """
    ring_inst = RING // INST
    t = seed_off                                   # wall seconds
    tick = lambda tt: int(tt * 1000.0 / tick_ms)   # XTASK_GET_TICK()
    W = lambda tt: rate * tt                       # instants written so far
    rd = int(W(t)) % ring_inst
    inst = 0
    out = gap = overruns = 0
    t0 = tick(t)
    last_stat = t0
    stat_base = 0
    busy = 0
    stats = []
    max_pass = 0.0
    while t < secs:
        now = tick(t)
        wr = int(W(t)) % ring_inst
        avail = (wr - rd) % ring_inst
        if avail > ring_inst * 3 // 4:
            new = (wr - ring_inst // 4) % ring_inst
            skip = (new - rd) % ring_inst
            rd = new
            inst += skip
            gap += skip
            overruns += 1
            avail = ring_inst // 4
        tb = tick(t)
        tp = t
        blocks = 0
        while avail >= BLK and blocks < MAXB:
            t += BLK * ns_per_sample * 1e-9
            rd = (rd + BLK) % ring_inst
            inst += BLK
            out += BLK
            avail -= BLK
            blocks += 1
        max_pass = max(max_pass, t - tp)
        busy += tick(t) - tb
        now = tick(t)
        if now - last_stat >= 1000:
            dma_inst = inst + avail
            dt = now - last_stat
            stats.append(dict(rate=(dma_inst - stat_base) * 1000 // dt,
                              busy=busy * 1000 // dt))
            last_stat = now
            stat_base = dma_inst
            busy = 0
        # VTASK_DELAY(1): until the next tick boundary (mean delay_frac of a tick)
        t += tick_ms * 1e-3 * delay_frac
    return dict(out_per_s=out / secs, gap=gap, overruns=overruns,
                mean_skip=(gap / overruns if overruns else 0),
                stats=stats, max_pass_ms=max_pass * 1e3,
                ring_ms=ring_inst / rate * 1e3)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--rate', type=float)
    ap.add_argument('--ns', type=float)
    ap.add_argument('--secs', type=float, default=2.0)
    ap.add_argument('--tick-ms', type=float, default=1.0)
    a = ap.parse_args()
    field = dict(out_per_s=3632110, rate=5216835, busy=902, overruns=26, gap=2816914)
    print('field (first goggles test, ~2 s session): S8 out %.2f MS/s (host clock), '
          'rate_meas %.2f MHz, busy %d permille, overruns %d, gap %d (mean %.0f)' %
          (field['out_per_s'] / 1e6, field['rate'] / 1e6, field['busy'], field['overruns'],
           field['gap'], field['gap'] / field['overruns']))
    if a.rate and a.ns:
        scen = [(a.rate, a.ns, a.tick_ms)]
    else:
        scen = [(15.36e6, 247.0, 1.0), (15.36e6, 230.0, 1.0), (15.36e6, 260.0, 1.0),
                (5.2e6, 247.0, 1.0), (5.2e6, 230.0, 1.0),
                (15.36e6, 247.0, 2.94), (15.36e6, 60.0, 1.0)]
    for rate, ns, tk in scen:
        r = run(rate, ns, a.secs, tk)
        st = r['stats'][-1] if r['stats'] else dict(rate=0, busy=0)
        print('DMA %5.2f MS/s  cost %5.0f ns/sample  tick %.2f ms -> out %.2f MS/s, '
              'STAT rate %.2f MHz, busy %4d, overruns %3d, gap %8d (mean %6.0f), '
              'pass %.1f ms vs ring %.2f ms' %
              (rate / 1e6, ns, tk, r['out_per_s'] / 1e6, st['rate'] / 1e6, st['busy'],
               r['overruns'], r['gap'], r['mean_skip'], r['max_pass_ms'], r['ring_ms']))


if __name__ == '__main__':
    main()

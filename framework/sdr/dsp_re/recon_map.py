#!/usr/bin/env python3
"""Reconnaissance memory map of the Sparrow2 die via the LK UART console.

Reads a SMALL window (default 256 B) at each stride step across one or more
address ranges, classifying every probe as mapped / entropy / sha16 / int16
range. Purpose: find, by *temporal diff* (run twice) and *state diff* (stock vs
alt firmware staged), which regions are stable (=code) vs changing (=buffers),
and locate the decrypted DSP core image (its RAM address is undocumented; the
dsp.img header load_addr 0x73200000 is the shared IQ buffer, not the code).

Reuses the proven boot/console infra from sparrow2_lk_dump.py (parent dir).

SAFETY: only sweep RANGES you pass. Do NOT blind-sweep peripheral register
space (reads can have side effects). Everything is volatile; power-cycle or
`setprop dji.sdrs_agent_service 1` restores stock. No flash writes.

Usage (on the goggles host, during an authorized session):
  python -I recon_map.py --outdir <dir> --label stock_t1 \
     --pre-cmd "mb 0x6110bcc9 0x57" \
     --stage modem-pub_key:/vendor/modem_firmware/sparrow2/bootarea.img \
     --stage dsp:/data/local/tmp/dsp.img ... \
     --range 0x70000000:0x7b000000:0x100000 \
     --range 0x20000000:0x20200000:0x10000
Then run again (same state) as *_t2, and repeat with the alt dsp staged.
Compare the .tsv files offline with diff_recon.py.
"""
from __future__ import annotations
import argparse, collections, hashlib, math, os, struct, sys, time
from pathlib import Path

# Import the vetted console/boot helpers from the sibling dumper.
sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
import sparrow2_lk_dump as lk  # noqa: E402


def entropy(b: bytes) -> float:
    if not b:
        return 0.0
    c = collections.Counter(b)
    n = len(b)
    return -sum((v / n) * math.log2(v / n) for v in c.values())


def i16_range(b: bytes) -> tuple[int, int]:
    n = len(b) // 2
    if n == 0:
        return 0, 0
    d = struct.unpack("<%dh" % n, b[: n * 2])
    return min(d), max(d)


def parse_range(spec: str) -> tuple[int, int, int]:
    a, b, s = spec.split(":")
    return int(a, 0), int(b, 0), int(s, 0)


def main() -> int:
    ap = argparse.ArgumentParser(description="Sparrow2 LK recon memory map")
    ap.add_argument("--outdir", required=True)
    ap.add_argument("--label", required=True, help="snapshot label, e.g. stock_t1")
    ap.add_argument("--range", action="append", default=[], dest="ranges",
                    help="start:end:stride (hex/dec), repeatable")
    ap.add_argument("--window", type=int, default=256)
    ap.add_argument("--timeout", type=float, default=1.0, help="per-probe LK timeout (s)")
    ap.add_argument("--repeat", type=int, default=1,
                    help="number of time-snapshots in the SAME LK session (labels _t1.._tN)")
    ap.add_argument("--repeat-gap", type=float, default=45.0,
                    help="seconds to wait between repeated snapshots")
    ap.add_argument("--contiguous", action="store_true",
                    help="read each range as a CONTIGUOUS dump_region per --window block "
                         "(robust: avoids blind probes into unmapped space that hang the LK). "
                         "A range stops at the first block that fails to read.")
    ap.add_argument("--stage", action="append", default=[])
    ap.add_argument("--pre-cmd", action="append", default=[])
    ap.add_argument("--die-probe", default="/data/local/tmp/die_probe")
    ap.add_argument("--bootarea", default="/vendor/modem_firmware/sparrow2/bootarea.img")
    args = ap.parse_args()

    ranges = [parse_range(r) for r in args.ranges]
    if not ranges:
        print("No --range given", file=sys.stderr)
        return 1
    probes = [a + k * s for a, b, s in ranges for k in range((b - a + s - 1) // s)]
    print(f"[*] {len(probes)} probes, window={args.window}B", flush=True)

    outdir = Path(args.outdir)
    outdir.mkdir(parents=True, exist_ok=True)
    transport, product = lk.detect_goggles_transport()
    print(f"[*] {product} at transport {transport}", flush=True)

    console = None
    try:
        lk_node = lk.boot_sparrow2_to_lk(transport, args.die_probe, args.bootarea)
        console = lk.LkConsole(transport)
        time.sleep(0.3)
        console.drain(0.3)
        console.sync_prompt()
        print("[+] LK ']' synced", flush=True)

        for pc in args.pre_cmd:
            print(f"[*] pre-cmd: {pc}", flush=True)
            console.send_cmd(pc)
            console.drain(0.3)
            console.sync_prompt()

        for item in args.stage:
            part, devpath = item.split(":", 1)
            print(f"[*] stage {part} <= {devpath}", flush=True)
            out = lk.run_adb(transport,
                             f"DIE_PROBE_ALLOW_SEND=1 {args.die_probe} {lk_node} "
                             f"fbflash {part} {devpath}", timeout=30.0)
            print(out.strip(), flush=True)
            console.drain(0.5)
            if "OKAY" not in out:
                raise RuntimeError(f"fbflash {part} failed:\n{out}")
            console.sync_prompt()

        def sweep(label: str) -> None:
            tsv = outdir / f"recon_{label}.tsv"
            mapped = 0
            with tsv.open("w") as f:
                f.write("addr\tmapped\tentropy\tsha16\ti16min\ti16max\n")
                t0 = time.monotonic()
                dead = False
                for i, addr in enumerate(probes):
                    if dead:
                        f.write(f"0x{addr:08x}\t0\t\t\t\t\n")
                        continue
                    data = console.dump_chunk(addr, args.window, timeout=args.timeout)
                    if data is None:
                        f.write(f"0x{addr:08x}\t0\t\t\t\t\n")
                        if args.contiguous:
                            # First unmapped read hangs the LK session irrecoverably:
                            # stop here; the border of the mapped block is this addr.
                            print(f"\n[!] 0x{addr:08x} unmapped -> LK session dead; "
                                  f"stopping sweep (mapped border reached)", flush=True)
                            dead = True
                        else:
                            try:
                                console.drain(0.2); console.sync_prompt()
                            except Exception:
                                pass
                    else:
                        mapped += 1
                        h = hashlib.sha256(data).hexdigest()[:16]
                        lo, hi = i16_range(data)
                        f.write(f"0x{addr:08x}\t1\t{entropy(data):.3f}\t{h}\t{lo}\t{hi}\n")
                    if i % 25 == 0:
                        el = time.monotonic() - t0
                        print(f"\r    [{label}] {i+1}/{len(probes)} mapped={mapped} "
                              f"[{(i+1)/max(el,1e-6):.1f} probe/s]", end="", flush=True)
                print("", flush=True)
            print(f"[+] wrote {tsv} ({mapped}/{len(probes)} mapped)", flush=True)

        if args.repeat <= 1:
            sweep(args.label)
        else:
            for t in range(1, args.repeat + 1):
                sweep(f"{args.label}_t{t}")
                if t < args.repeat:
                    print(f"[*] waiting {args.repeat_gap}s before next snapshot...", flush=True)
                    time.sleep(args.repeat_gap)
                    console.sync_prompt()
    finally:
        if console is not None:
            console.close()
        lk.restore_stock(transport)
    return 0


if __name__ == "__main__":
    sys.exit(main())

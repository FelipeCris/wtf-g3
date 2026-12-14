#!/usr/bin/env python3
"""Cross-compare Sparrow2 recon maps (from recon_map.py) across time and state.

Given snapshot .tsv files labelled like stock_t1, stock_t2, alt_t1, alt_t2,
classify each probed address:
  - mapped in all snapshots?
  - STABLE in time (sha16 equal between t1 and t2 of the same state) => code-like
  - CHANGING in time => live buffer (e.g. the IQ buffer at 0x73200000)
  - int16 range: +-1448 ~ IQ sample buffer; full +-32768 ~ code/other
  - DIFFERS between stock and alt (same address) => candidate third-party change

Highlights addresses that are mapped + time-stable + NOT IQ-ranged + differ
stock-vs-alt: the prime candidates for the decrypted DSP code region.

Usage:  python -I diff_recon.py <dir-with-tsvs>
        python -I diff_recon.py recon_stock_t1.tsv recon_stock_t2.tsv recon_alt_t1.tsv recon_alt_t2.tsv
"""
from __future__ import annotations
import glob, os, sys
from pathlib import Path


def load(tsv: str) -> dict[int, dict]:
    rows = {}
    with open(tsv) as f:
        next(f, None)
        for line in f:
            p = line.rstrip("\n").split("\t")
            if len(p) < 6:
                continue
            addr = int(p[0], 16)
            rows[addr] = {
                "mapped": p[1] == "1",
                "entropy": float(p[2]) if p[2] else None,
                "sha16": p[3] or None,
                "i16min": int(p[4]) if p[4] else None,
                "i16max": int(p[5]) if p[5] else None,
            }
    return rows


def label_of(path: str) -> str:
    b = os.path.basename(path)
    for pre in ("recon_", "map_"):
        if b.startswith(pre):
            b = b[len(pre):]
    return b.rsplit(".", 1)[0]


def is_iq(r: dict) -> bool:
    return (r.get("i16min") is not None and r["i16min"] >= -1600
            and r["i16max"] is not None and r["i16max"] <= 1600
            and r.get("entropy") is not None and 5.5 <= r["entropy"] <= 7.2)


def main() -> int:
    args = sys.argv[1:]
    if not args:
        print(__doc__)
        return 1
    files = []
    for a in args:
        if os.path.isdir(a):
            files += sorted(glob.glob(os.path.join(a, "*.tsv")))
        else:
            files.append(a)
    snaps = {label_of(f): load(f) for f in files}
    print("snapshots:", ", ".join(snaps))
    labels = list(snaps)
    # group by state (prefix before _t)
    states = {}
    for lb in labels:
        st = lb.split("_t")[0]
        states.setdefault(st, []).append(lb)
    addrs = sorted(set().union(*[set(s) for s in snaps.values()]))
    print(f"{len(addrs)} probed addresses; states={list(states)}\n")

    def stable_in_time(st: str, addr: int) -> bool | None:
        labs = states[st]
        if len(labs) < 2:
            return None  # need >=2 time snapshots of this state to judge
        shas = [snaps[l].get(addr, {}).get("sha16") for l in labs]
        if any(s is None for s in shas):
            return None  # not mapped in some snapshot
        return len(set(shas)) == 1

    print("== Candidatas a CODIGO DEL DSP (mapeado + estable en tiempo + NO IQ + difiere stock/alt) ==")
    cands = []
    for addr in addrs:
        present = all(snaps[l].get(addr, {}).get("mapped") for l in labels)
        if not present:
            continue
        # stable in time within each state
        st_stable = [stable_in_time(st, addr) for st in states]
        if not all(x is True for x in st_stable):
            continue
        # representative row per state (t1)
        reps = {st: snaps[states[st][0]][addr] for st in states}
        if any(is_iq(r) for r in reps.values()):
            continue
        # differ between the two states?
        shas = {r["sha16"] for r in reps.values()}
        if len(shas) > 1:
            cands.append((addr, reps))
    if not cands:
        print("  (ninguna)")
    for addr, reps in cands:
        desc = " ".join(f"{st}:e={reps[st]['entropy']},i16=[{reps[st]['i16min']},{reps[st]['i16max']}]"
                         for st in reps)
        print(f"  0x{addr:08x}  {desc}")

    print("\n== Resumen por direccion (muestra de las primeras 60 mapeadas) ==")
    shown = 0
    for addr in addrs:
        if not any(snaps[l].get(addr, {}).get("mapped") for l in labels):
            continue
        cells = []
        for st in states:
            r = snaps[states[st][0]].get(addr, {})
            if not r.get("mapped"):
                cells.append(f"{st}:--"); continue
            kind = "IQ" if is_iq(r) else "??"
            stb = stable_in_time(st, addr)
            cells.append(f"{st}:e{r['entropy']}/{kind}/{'stab' if stb else 'chng' if stb is False else '?'}")
        print(f"  0x{addr:08x}  " + "  ".join(cells))
        shown += 1
        if shown >= 60:
            print("  ...")
            break
    return 0


if __name__ == "__main__":
    sys.exit(main())

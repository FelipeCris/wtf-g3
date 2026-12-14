#!/usr/bin/env python3
"""flow_mitm_timeline.py - cronologia de flows.jsonl (solo lectura).

Uso: python -I flow_mitm_timeline.py <captures_dir> [--full]
Imprime por captura: tabla cronologica (ts relativo, kind, id, status, host, path corto, bytes, ms)
y resumen por host. Las query strings (auth_key) se acortan salvo --full.
"""
import json, sys, os, collections
from datetime import datetime

CAPS = ['dji-originalfirm-install', 'dji-originalfirm-install2', 'dji-originalfirm-install3']


def load(root, cap):
    p = os.path.join(root, cap, 'mitm-bodies', 'flows.jsonl')
    with open(p, encoding='utf-8') as f:
        return [json.loads(l) for l in f if l.strip()]


def short(path, full):
    if full:
        return path
    base, _, q = path.partition('?')
    return base + ('?<q>' if q else '')


def main():
    root = sys.argv[1]
    full = '--full' in sys.argv
    for cap in CAPS:
        rows = load(root, cap)
        t0 = datetime.fromisoformat(rows[0]['ts'])
        print(f'\n===== {cap}  ({len(rows)} eventos)  t0={rows[0]["ts"]}  tN={rows[-1]["ts"]}')
        for r in rows:
            ts = r.get('ts')
            dt = (datetime.fromisoformat(ts) - t0).total_seconds() if ts else float('nan')
            print(f"+{dt:8.2f}s {r.get('kind','?')[:4]} #{r.get('id','-')!s:<4} {r.get('status', r.get('method', ''))!s:<4} "
                  f"{r.get('host','?'):<28} {short(r.get('path',''), full)[:110]:<110} "
                  f"{r.get('body_bytes')!s:>10} {r.get('duration_ms', '')!s:>6} {r.get('error') or ''}")
        c = collections.Counter(r['host'] for r in rows)
        print('-- hosts:', dict(c))


if __name__ == '__main__':
    main()

#!/usr/bin/env python3
"""
extract_dsp_tables.py — extrae y caracteriza las TABLAS DE DATOS del DSP del tercero.

A diferencia del codigo (VLIW, que necesita desensamblador), las tablas de datos
salen fiables con lectura directa int16 LE. Este script localiza y caracteriza la
rampa/ventana monotona del tercero (cerca de 0x51da0 en dsp-plain-alt-predsp) y la
vuelca a CSV para poder portarla a la via M7 si resulta util.

Solo lectura sobre el .bin. Escribe un CSV (ponerlo en carpeta ignorada).

Uso:
  python -I extract_dsp_tables.py <dsp_plain.bin> <out.csv> [--base 0x51da0]
"""
import argparse
import math
import struct


def read_ramp(data, base):
    """Lee int16 LE desde base hasta (incluido) el primer 0; devuelve la lista."""
    vals = []
    off = base
    while off + 1 < len(data):
        x = struct.unpack_from("<h", data, off)[0]
        vals.append(x)
        off += 2
        if x == 0:
            break
    return vals


def characterize(vals):
    n = len(vals)
    a = vals[0] if n else 0
    out = {"n": n, "A": a, "first": vals[:6], "last": vals[-6:] if n >= 6 else vals}
    if n < 3 or a == 0:
        return out
    monotone = all(vals[k + 1] <= vals[k] for k in range(n - 1))
    steps = [vals[k + 1] - vals[k] for k in range(n - 1)]
    out["monotone_decreasing"] = monotone
    out["step_mean"] = sum(steps) / len(steps)
    out["step_min"] = min(steps)
    out["step_max"] = max(steps)

    def rms(f):
        return math.sqrt(sum((vals[k] - f(k)) ** 2 for k in range(n)) / n)

    models = {
        "lineal": lambda k: a * (1 - k / (n - 1)),
        "quarter_cos": lambda k: a * math.cos(math.pi / 2 * k / (n - 1)),
        "hann_half": lambda k: a * 0.5 * (1 + math.cos(math.pi * k / (n - 1))),
    }
    out["fit_rms_rel"] = {name: rms(f) / a for name, f in models.items()}
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("bin")
    ap.add_argument("out_csv")
    ap.add_argument("--base", default="0x51da0")
    args = ap.parse_args()
    base = int(args.base, 0)
    data = open(args.bin, "rb").read()

    vals = read_ramp(data, base)
    info = characterize(vals)

    with open(args.out_csv, "w", encoding="utf-8") as f:
        f.write("index,value_int16\n")
        for i, v in enumerate(vals):
            f.write("%d,%d\n" % (i, v))

    print("tabla en 0x%x: n=%d A=%d" % (base, info["n"], info["A"]))
    if "step_mean" in info:
        print("  monotona_decreciente=%s step_mean=%.2f [%d..%d]" % (
            info["monotone_decreasing"], info["step_mean"], info["step_min"], info["step_max"]))
        print("  ajuste (rms/A): " + ", ".join(
            "%s=%.4f" % (k, v) for k, v in info["fit_rms_rel"].items()))
    print("  primeros:", info["first"], " ultimos:", info["last"])
    print("CSV ->", args.out_csv)


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
"""Busca portadoras estrechas (audio u otras) en el flujo CVBS capturado del USB RX.

Entrada: una o mas carpetas con bloques `rx-<seq>-32768.bin` (los que guarda
`capture_usb_rx.py`). Solo lectura, sin dependencias externas (Python puro).

Por cada banda candidata baja a banda base, calcula el espectro y lista las
lineas mas fuertes con su indice de armonico de linea `h = f / fH`:
  - h entero            -> armonico de linea del propio video (no es portadora);
  - coincide con el alias de 2*fsc (fs - 2*fsc) -> segundo armonico de croma
    plegado por el muestreo (no es audio);
  - linea aislada fuera de esas rejillas -> candidata a subportadora.

Uso:  python usbrx_subcarrier_scan.py <carpeta> [<carpeta> ...] [--fh 15625.13]
"""
import array
import cmath
import glob
import math
import os
import re
import sys
from operator import mul

FS = 15360000          # muestras/s declaradas en la cabecera FMS1
PERIOD = 768           # periodo del fasor para centros multiplos de 20 kHz
DECIM = 64             # 15,36 MS/s -> 240 kHz
FSC_NOMINAL = 4433618.75
BANDS = (5.5e6, 6.0e6, 6.5e6, 7.0e6)   # 5,5/6,0/6,5 = subportadoras de audio habituales


def load(folder):
    files = glob.glob(os.path.join(folder, 'rx-*-32768.bin'))
    files.sort(key=lambda p: int(re.search(r'rx-(\d+)-', os.path.basename(p)).group(1)))
    samples, counters = array.array('h'), []
    for path in files:
        with open(path, 'rb') as fh:
            block = fh.read()
        if len(block) != 32768 or block[4:8] != b'FMS1':
            continue
        counters.append(int.from_bytes(block[0:4], 'little'))
        samples.frombytes(block[64:30784])
    gaps = sum(1 for i in range(1, len(counters)) if counters[i] != counters[i - 1] + 1)
    return samples, len(counters), gaps


def downconvert(x, fc):
    k = round(fc * PERIOD / FS)
    cos_t = [math.cos(2 * math.pi * k * i / PERIOD) for i in range(PERIOD)]
    sin_t = [-math.sin(2 * math.pi * k * i / PERIOD) for i in range(PERIOD)]
    out = []
    for base in range(0, len(x) - len(x) % PERIOD, PERIOD):
        blk = x[base:base + PERIOD]
        for j in range(0, PERIOD, DECIM):
            out.append(complex(sum(map(mul, blk[j:j + DECIM], cos_t[j:j + DECIM])),
                               sum(map(mul, blk[j:j + DECIM], sin_t[j:j + DECIM]))) / DECIM)
    return out


def fft(a):
    n = len(a)
    if n == 1:
        return a
    even, odd, half = fft(a[0::2]), fft(a[1::2]), n // 2
    tw = [cmath.exp(-2j * math.pi * k / n) * odd[k] for k in range(half)]
    return [even[k] + tw[k] for k in range(half)] + [even[k] - tw[k] for k in range(half)]


def scan(folder, fh_line):
    x, blocks, gaps = load(folder)
    if not blocks:
        print(f'== {folder}: sin bloques FMS1')
        return
    print(f'== {folder}: {blocks} bloques, saltos de contador={gaps}, {len(x) / FS * 1000:.1f} ms')
    alias_2fsc = FS - 2 * FSC_NOMINAL
    print(f'   referencia: alias de 2*fsc nominal = {alias_2fsc / 1e6:.5f} MHz')
    rate = FS / DECIM
    for fc in BANDS:
        z = downconvert(x, fc)
        m = len(z)
        n = 1 << (m - 1).bit_length()
        win = [0.5 - 0.5 * math.cos(2 * math.pi * i / m) for i in range(m)]
        spec = [abs(q) ** 2 for q in fft([z[i] * win[i] for i in range(m)] + [0j] * (n - m))]
        median = sorted(spec)[n // 2]
        peaks = []
        for i in range(n):
            off = (i if i < n // 2 else i - n) * rate / n
            if abs(off) <= 60000 and spec[i] >= spec[i - 1] and spec[i] >= spec[(i + 1) % n]:
                peaks.append((spec[i], fc + off))
        peaks.sort(reverse=True)
        cells = []
        for power, f in peaks[:6]:
            h = f / fh_line
            tag = ''
            if abs(h - round(h)) < 0.015:
                tag = ' [armonico de linea]'
            elif abs(f - alias_2fsc) < 500:
                tag = ' [alias 2*fsc]'
            cells.append(f'{f / 1e6:.5f} MHz {10 * math.log10(power / median):.0f} dB h={h:.2f}{tag}')
        print(f'   {fc / 1e6:.1f} MHz: ' + ' | '.join(cells))


def main(argv):
    fh_line = 15625.13
    folders = []
    it = iter(argv)
    for arg in it:
        if arg == '--fh':
            fh_line = float(next(it))
        else:
            folders.append(arg)
    if not folders:
        print(__doc__)
        return 2
    for folder in folders:
        scan(folder, fh_line)
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))

#!/usr/bin/env python3
"""flow_pml_coverage.py - cobertura temporal de logs PML no finalizados (primer/ultimo evento, fin de datos).

Uso: python -I flow_pml_coverage.py <pml...>
Primer evento: cabecera en 0x3A8 (offset de eventos guardado en 0x240).  Fin de datos: ultimo bloque de 1 MiB no nulo
(busqueda binaria sobre el final preasignado/cero).  Ultimo evento: ultimo FILETIME plausible (ventana
2026-11-25 14:00-22:00 UTC) en los ultimos 4 MiB de datos.  Solo lectura (mmap).
"""
import mmap, re, struct, sys, os, datetime

EPOCH = datetime.datetime(1601, 1, 1, tzinfo=datetime.timezone.utc)
W0 = int((datetime.datetime(2026, 11, 25, 14, 0, tzinfo=datetime.timezone.utc) - EPOCH).total_seconds() * 1e7)
W1 = int((datetime.datetime(2026, 11, 25, 22, 0, tzinfo=datetime.timezone.utc) - EPOCH).total_seconds() * 1e7)
FT = re.compile(rb'.{5}[\x7a-\x7f]\xdd\x01', re.S)
iso = lambda ft: (EPOCH + datetime.timedelta(microseconds=ft // 10)).strftime('%H:%M:%S.%f')[:-3]


def last_nonzero_block(m, step=1 << 20):
    lo, hi = 0, len(m) // step + 1
    # asume que los bloques a ceros forman un sufijo contiguo
    while lo < hi:
        mid = (lo + hi) // 2
        blk = m[mid * step:(mid + 1) * step]
        if blk.strip(b'\0'):
            lo = mid + 1
        else:
            hi = mid
    return max(0, lo - 1)


def main():
    for path in sys.argv[1:]:
        f = open(path, 'rb')
        m = mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ)
        hdr = m[:0x254]
        first_off = struct.unpack_from('<I', hdr, 0x240)[0]
        nev = struct.unpack_from('<I', hdr, 0x238)[0]
        ft0 = struct.unpack_from('<Q', m, first_off + 0x1C)[0]
        b = last_nonzero_block(m)
        seg_lo = max(first_off, b * (1 << 20) - (3 << 20)); seg_hi = min(len(m), (b + 1) * (1 << 20))
        seg = m[seg_lo:seg_hi].rstrip(b'\0')
        lastft = None
        for mt in FT.finditer(seg):
            q = mt.start() - 0x1C
            if q < 0 or q + 0x34 > len(seg):
                continue
            v = struct.unpack_from('<Q', seg, mt.start())[0]
            cls = struct.unpack_from('<I', seg, q + 8)[0]
            dep, _, dsz = struct.unpack_from('<HHI', seg, q + 0x28)
            if 1 <= cls <= 5 and dep < 256 and dsz < 1 << 20 and ft0 - 10**7 <= v <= ft0 + 18 * 10**9:
                lastft = v if lastft is None else max(lastft, v)   # cabecera de evento plausible
        print(f'{os.path.basename(os.path.dirname(path))}/{os.path.basename(path)} size={len(m)} '
              f'events_in_header={nev} first_event_off=0x{first_off:x} first_ts={iso(ft0)} '
              f'data_ends~{(b + 1)} MiB ({100.0 * (b + 1) * (1 << 20) / len(m):.0f}% del archivo) '
              f'last_ts~{iso(lastft) if lastft else None}')


if __name__ == '__main__':
    main()

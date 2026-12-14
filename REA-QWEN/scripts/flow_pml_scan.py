#!/usr/bin/env python3
"""flow_pml_scan.py - busqueda estatica de cadenas en logs Procmon (.pml) NO finalizados.

Contexto verificado: las cabeceras de estos PML tienen numero de eventos / offsets de tablas = 0 y la
cola esta a ceros (captura sin cerrar o copia truncada; procmon-3.pml de install2 mide exactamente 2 GiB).
No hay tabla de procesos ni array de offsets, por lo que ningun parser estandar funciona.

Layout de evento (validado empiricamente en el primer registro de install3):
  +0x00 u32 process_index   +0x04 u32 tid       +0x08 u32 class (1 Proc,2 Reg,3 FS,4 Prof,5 Net)
  +0x0C u16 operation       +0x0E 6B pad        +0x14 u64 duration(100ns)  +0x1C u64 FILETIME
  +0x24 u32 result          +0x28 u16 stack_depth  +0x2A u16 ?   +0x2C u32 detail_size  +0x30 u32 extra_off
  +0x34 stack (depth*8, 64-bit) ; luego 'detail_size' bytes de detalle ; luego 'extra' de tamano desconocido.
Como no se conoce el tamano del 'extra', no se recorre secuencialmente: para cada coincidencia de cadena se
busca hacia atras la cabecera valida cuyo bloque de detalle CONTIENE el offset de la coincidencia.

Solo lectura (mmap). Uso:
  python -I flow_pml_scan.py <archivo.pml> <patron1> [<patron2> ...] [--ctx N] [--max N]
Los patrones se buscan en ASCII y UTF-16LE.  La operacion se imprime como numero (sin nombre simbolico).
"""
import mmap, re, struct, sys, datetime

EPOCH = datetime.datetime(1601, 1, 1, tzinfo=datetime.timezone.utc)
W0 = int((datetime.datetime(2026, 11, 25, 14, 0, tzinfo=datetime.timezone.utc) - EPOCH).total_seconds() * 1e7)
W1 = int((datetime.datetime(2026, 11, 25, 22, 0, tzinfo=datetime.timezone.utc) - EPOCH).total_seconds() * 1e7)


def ft2iso(ft):
    return (EPOCH + datetime.timedelta(microseconds=ft // 10)).strftime('%H:%M:%S.%f')[:-3]


FT_RE = re.compile(rb'.{5}[\x7a-\x7f]\xdd\x01', re.S)


def find_record(m, h, back=6000):
    """Cabecera de evento mas cercana cuyo bloque de detalle contiene h (candidatos via FILETIME)."""
    lo = max(0x3A8, h - back)
    buf = m[lo:h + 1]
    cands = [mt.start() - 0x1C for mt in FT_RE.finditer(buf) if mt.start() >= 0x1C]
    for p in reversed(cands):
        if p + 0x34 > len(buf):
            continue
        cls = struct.unpack_from('<I', buf, p + 8)[0]
        if not 1 <= cls <= 5:
            continue
        ft = struct.unpack_from('<Q', buf, p + 0x1C)[0]
        if not W0 <= ft <= W1:
            continue
        dep, _, dsz = struct.unpack_from('<HHI', buf, p + 0x28)
        if dep > 256:
            continue
        ds = p + 0x34 + dep * 8
        if ds <= h - lo < ds + dsz:
            pi, tid = struct.unpack_from('<II', buf, p)
            op = struct.unpack_from('<H', buf, p + 12)[0]
            res = struct.unpack_from('<I', buf, p + 0x24)[0]
            return {'rec': lo + p, 'pi': pi, 'tid': tid, 'cls': cls, 'op': op, 'ft': ft, 'res': res,
                    'dsz': dsz, 'dstart': lo + ds}
    return None


def expand(m, h, utf16, ctx=200):
    """Devuelve la cadena (ruta) que contiene la coincidencia en h."""
    if utf16:
        lo = max(0, h - ctx * 2); hi = h + ctx * 2
        blob = m[lo:hi]
        # alinear a la paridad de h
        par = (h - lo) % 2
        s = blob.decode('utf-16le', 'replace') if par == 0 else blob[1:].decode('utf-16le', 'replace')
        k = (h - lo - par) // 2
    else:
        lo = max(0, h - ctx); hi = h + ctx
        s = m[lo:hi].decode('latin-1')
        k = h - lo
    a = k
    while a > 0 and 0x20 <= ord(s[a - 1]) < 0x7F:
        a -= 1
    b = k
    while b < len(s) and 0x20 <= ord(s[b]) < 0x7F:
        b += 1
    return s[a:b]


def main():
    args = sys.argv[1:]
    mx = 400
    if '--max' in args:
        i = args.index('--max'); mx = int(args[i + 1]); del args[i:i + 2]
    path, pats = args[0], args[1:]
    f = open(path, 'rb')
    m = mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ)
    print(f'# {path} size={len(m)}')
    seen = 0
    hits = []
    for pat in pats:
        for utf16, needle in ((False, pat.encode()), (True, pat.encode('utf-16le'))):
            i = 0
            while True:
                i = m.find(needle, i)
                if i < 0:
                    break
                hits.append((i, utf16, pat))
                i += 1
    hits.sort()
    last = -1
    for h, utf16, pat in hits:
        if h < last + 8:   # coincidencias solapadas del mismo string
            continue
        s = expand(m, h, utf16)
        r = find_record(m, h)
        last = h
        seen += 1
        if seen > mx:
            print('... (truncado por --max)'); break
        if r:
            print(f"@{h} {'U16' if utf16 else 'ASC'} t={ft2iso(r['ft'])} pi={r['pi']} tid={r['tid']} "
                  f"cls={r['cls']} op={r['op']} res=0x{r['res']:x} dsz={r['dsz']} :: {s}")
        else:
            print(f"@{h} {'U16' if utf16 else 'ASC'} (sin cabecera de evento localizada) :: {s}")


if __name__ == '__main__':
    main()

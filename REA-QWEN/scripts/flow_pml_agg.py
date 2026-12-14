#!/usr/bin/env python3
"""flow_pml_agg.py - agrega coincidencias de cadenas en un PML no finalizado por ruta / operacion / process_index.

Reutiliza la logica de flow_pml_scan.py (se carga por ruta porque se ejecuta con `python -I`).
Modos:
  paths <pml> <patron...>   agrega por ruta normalizada: ops (numero FS op), process_index, 1a/ultima hora
  procs <pml> <patron...>   lista eventos de clase 1 (Process) cuyas cadenas casan: indice de proceso -> imagen/cmdline

Operaciones FS (numeracion Procmon, tomada de memoria del formato -> VERIFICAR):
  6 QueryOpen, 18/19 FASTIO sync/CreateFileMapping, 20 CreateFile, 22 Close, 23 Read, 24 Write,
  25 QueryInformationFile, 26 SetInformationFile, 30 QueryVolumeInformation, 32 DirectoryControl, 38 QuerySecurity.
Las rutas se limpian con una heuristica (bytes basura tras el nombre) -> recuento aproximado.
"""
import sys, re, mmap, collections, importlib.util, os

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location('flow_pml_scan', os.path.join(HERE, 'flow_pml_scan.py'))
scan = importlib.util.module_from_spec(spec)
spec.loader.exec_module(scan)

EXT = re.compile(r'(\.(?:fw\.sig(?:\.cache)?|cfg\.sig(?:\.cache)?|json|log|tmp|bin|zip|xml|db|ini|dat|txt|exe|dll|cache|sig|cfg|fw|tar|gz|7z|dji|bak)\b)', re.I)


def norm(s):
    mt = re.search(r'[A-Za-z]:\\', s)
    if mt:
        s = s[mt.start():]
    else:
        # cadena relativa (p. ej. nombre de modulo): quitar basura inicial no alfanumerica
        s = re.sub(r'^[^A-Za-z0-9_\\\{]+', '', s)
    best = None
    for e in EXT.finditer(s):
        best = e
        break
    if best:
        return s[:best.end()]
    return s[:-1] if len(s) > 3 and not s.endswith('\\') else s


def run(mode, path, pats):
    f = open(path, 'rb')
    m = mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ)
    hits = []
    for pat in pats:
        for utf16, needle in ((False, pat.encode()), (True, pat.encode('utf-16le'))):
            i = 0
            while True:
                i = m.find(needle, i)
                if i < 0:
                    break
                hits.append((i, utf16))
                i += 1
    hits.sort()
    agg = collections.OrderedDict()
    last = -10
    for h, utf16 in hits:
        if h < last + 8:
            continue
        last = h
        r = scan.find_record(m, h)
        if not r:
            continue
        s = scan.expand(m, h, utf16)
        if mode == 'procs':
            if r['cls'] != 1:
                continue
            key = (r['pi'], r['op'], norm(s)[:200])
        else:
            key = norm(s)
        a = agg.setdefault(key, {'n': 0, 'ops': collections.Counter(), 'pi': collections.Counter(),
                                 't0': r['ft'], 't1': r['ft'], 'res': collections.Counter()})
        a['n'] += 1
        a['ops'][(r['cls'], r['op'])] += 1
        a['pi'][r['pi']] += 1
        a['res'][hex(r['res'])] += 1
        a['t0'] = min(a['t0'], r['ft']); a['t1'] = max(a['t1'], r['ft'])
    print(f'# {path} size={len(m)} hits={len(hits)} unique={len(agg)}')
    for k, a in agg.items():
        ops = ','.join(f'{c}.{o}x{n}' for (c, o), n in sorted(a['ops'].items()))
        pis = ','.join(f'{p}x{n}' for p, n in a['pi'].most_common(4))
        print(f"{scan.ft2iso(a['t0'])}..{scan.ft2iso(a['t1'])} n={a['n']} ops[{ops}] pi[{pis}] :: {k}")


if __name__ == '__main__':
    run(sys.argv[1], sys.argv[2], sys.argv[3:])
